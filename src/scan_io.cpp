#include "scan.h"
#include <bcrypt.h>
#include <algorithm>
#include <array>

namespace mop {
namespace {
int rate(const Fields& values,const Text& normal,int hour) {
    const auto& hours=values.at(L"hours");
    if (!hours.empty()) {
        int from=std::stoi(hours.substr(0,2)),to=std::stoi(hours.substr(3));
        if (from<to ? (hour>=from && hour<to) : (hour>=from || hour<to))
            return std::stoi(values.at(L"peak"));
    }
    return std::stoi(values.at(normal));
}
bool waitFor(long long millis,const Canceled& stopped) {
    while (millis>0) {
        if (stopped && stopped()) return false;
        DWORD step=DWORD(std::min(25LL,millis));
        Sleep(step);
        millis-=step;
    }
    return !stopped || !stopped();
}
unsigned long long ticks(FILETIME t) {
    return (std::uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;
}
unsigned long long threadTime() {
    FILETIME start{},end{},kernel{},user{};
    if (!GetThreadTimes(GetCurrentThread(),&start,&end,&kernel,&user)) return 0;
    return ticks(kernel)+ticks(user);
}
struct FileHandle {
    HANDLE value;
    ~FileHandle(){ if (value!=INVALID_HANDLE_VALUE) CloseHandle(value); }
};
struct Hash {
    BCRYPT_ALG_HANDLE provider{};
    BCRYPT_HASH_HANDLE hash{};
    ~Hash() {
        if (hash) BCryptDestroyHash(hash);
        if (provider) BCryptCloseAlgorithmProvider(provider,0);
    }
};
DWORD checksum(HANDLE input,const Charge& charge,Observation& item) {
    Hash h;
    if (BCryptOpenAlgorithmProvider(&h.provider,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0 ||
        BCryptCreateHash(h.provider,&h.hash,nullptr,0,nullptr,0,0)<0) return ERROR_INVALID_DATA;
    std::array<unsigned char,65536> buffer;
    for (auto left=item.size;left;) {
        auto chunk=DWORD(std::min<std::uint64_t>(buffer.size(),left));
        if (!charge(chunk)) return ERROR_CANCELLED;
        DWORD read=0;
        if (!ReadFile(input,buffer.data(),chunk,&read,nullptr)) return GetLastError();
        if (!read) return ERROR_HANDLE_EOF;
        if (BCryptHashData(h.hash,buffer.data(),read,0)<0) return ERROR_INVALID_DATA;
        left-=read;
    }
    unsigned char bytes[32]{};
    if (BCryptFinishHash(h.hash,bytes,sizeof(bytes),0)<0) return ERROR_INVALID_DATA;
    constexpr wchar_t hex[]=L"0123456789abcdef";
    for (auto byte:bytes) {
        item.digest+=hex[byte>>4];
        item.digest+=hex[byte&15];
    }
    return ERROR_SUCCESS;
}
}

long long ScanLimits::reserve(const Text& host,unsigned bytes,int hour,long long millis) {
    if (host.empty()) return 0;
    int global=rate(settings.values,L"bandwidth",hour),local=0;
    for (const auto& f:settings.hosts)
        if (!_wcsicmp(f.at(L"host").c_str(),host.c_str())) local=rate(f,L"limit",hour);
    if (!global && !local) return 0;
    std::lock_guard<std::mutex> guard(lock);
    // Accumulate fractional milliseconds in microseconds for small metadata reads.
    long long now=millis*1000, start=now;
    if (global) start=std::max(start,next[L""]);
    if (local) start=std::max(start,next[host]);
    auto duration=[&](int mb){ return (bytes+mb-1LL)/mb; };
    if (global) next[L""]=start+duration(global);
    if (local) next[host]=start+duration(local);
    return (start-now+999)/1000;
}
bool ScanLimits::admit(const Text& host,unsigned bytes,const Canceled& stopped) {
    if (host.empty()) return !stopped || !stopped();
    SYSTEMTIME local{};
    GetLocalTime(&local);
    return waitFor(reserve(host,bytes,local.wHour,GetTickCount64()),stopped);
}
CpuPacer::CpuPacer(int limit):percent(limit),previous(threadTime()) {}
long long CpuPacer::delay(long long used,int limit) {
    return used*(100-limit)/limit;
}
bool CpuPacer::pace(const Canceled& stopped) {
    if (percent==100) return !stopped || !stopped();
    auto current=threadTime();
    if (current<=previous || current-previous<10000) return !stopped || !stopped();
    auto duration=delay((current-previous)/10000,percent);
    previous=current;
    return waitFor(duration,stopped);
}

DWORD inspectFile(const fs::path& path,Observation& item,const PreviousFile& prior,bool full,
                  time_t now,long long interval,const Charge& charge) {
    if (!charge(512)) return ERROR_CANCELLED;
    // Deny writers and replacement during verification. Never follow a link
    // substituted between enumeration and opening the file.
    FileHandle handle{CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                                  FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr)};
    if (handle.value==INVALID_HANDLE_VALUE) return GetLastError();
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO basic{};
    if (!GetFileInformationByHandle(handle.value,&info) ||
        !GetFileInformationByHandleEx(handle.value,FileBasicInfo,&basic,sizeof(basic))) return GetLastError();
    if (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)) return ERROR_FILE_INVALID;
    auto index=(std::uint64_t(info.nFileIndexHigh)<<32)|info.nFileIndexLow;
    if (index && info.dwVolumeSerialNumber && ticks(info.ftCreationTime))
        item.physical=std::to_wstring(info.dwVolumeSerialNumber)+L"/"+std::to_wstring(index)+
                      L"/"+std::to_wstring(ticks(info.ftCreationTime));
    item.singleLink=info.nNumberOfLinks==1;
    item.changeTicks=basic.ChangeTime.QuadPart;
    if (item.size!=((std::uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow) ||
        item.modifiedTicks!=ticks(info.ftLastWriteTime)) return ERROR_RETRY;
    bool replaced=prior.known && !prior.physical.empty() && prior.physical!=item.physical;
    bool different=prior.known && (replaced || prior.size!=static_cast<long long>(item.size) ||
                                  prior.modified!=static_cast<long long>(item.modifiedTicks));
    bool changeStamp=prior.change && prior.change!=item.changeTicks;
    item.since=different?now:prior.since;
    bool eligible=item.oldEnough && (!item.since || now-item.since>=interval);
    if (eligible) {
        if (full || changeStamp || prior.digest.empty() || item.physical.empty()) {
            auto rc=checksum(handle.value,charge,item);
            if (rc!=ERROR_SUCCESS) return rc;
            if (!prior.digest.empty() && item.digest!=prior.digest) item.since=now;
        } else item.digest=prior.digest;
    }
    if (changeStamp) item.since=now;
    item.oldEnough=item.oldEnough && (!item.since || now-item.since>=interval);
    return ERROR_SUCCESS;
}
}
