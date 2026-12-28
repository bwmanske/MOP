#include "staging.h"
#include "coverage.h"
#include <algorithm>
#include <memory>
#include <objbase.h>

namespace mop {
namespace {
struct Hold { Text reason; };
struct Failure { DWORD code; };
void require(bool ok,const wchar_t* reason) { if (!ok) throw Hold{reason}; }
void check(BOOL ok) { if (!ok) throw Failure{GetLastError()}; }
struct Handle {
    HANDLE h;
    explicit Handle(HANDLE value):h(value){}
    Handle(const Handle&)=delete;
    ~Handle(){close();}
    void close(){if (h!=INVALID_HANDLE_VALUE) { CloseHandle(h);h=INVALID_HANDLE_VALUE; }}
};
using Lock=std::unique_ptr<Handle>;
Lock openFile(const fs::path& path,DWORD access,DWORD mode=OPEN_EXISTING,bool directory=false) {
    auto h=CreateFileW(path.c_str(),access,FILE_SHARE_READ|(directory?FILE_SHARE_WRITE:0),nullptr,mode,
        FILE_FLAG_OPEN_REPARSE_POINT|(directory?FILE_FLAG_BACKUP_SEMANTICS:FILE_FLAG_SEQUENTIAL_SCAN),nullptr);
    if (h==INVALID_HANDLE_VALUE) throw Failure{GetLastError()};
    return std::make_unique<Handle>(h);
}
struct Info {
    Text id;
    long long bytes,modified,changed;
};
Info info(HANDLE h,bool directory=false) {
    BY_HANDLE_FILE_INFORMATION i{};
    FILE_BASIC_INFO b{};
    check(GetFileInformationByHandle(h,&i));
    check(GetFileInformationByHandleEx(h,FileBasicInfo,&b,sizeof(b)));
    auto index=(uint64_t(i.nFileIndexHigh)<<32)|i.nFileIndexLow;
    require(!(i.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) &&
        bool(i.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)==directory &&
        (directory || (i.nNumberOfLinks==1 && i.dwVolumeSerialNumber && index && b.CreationTime.QuadPart)),
        L"Unsafe link or unreliable file identity");
    return {std::to_wstring(i.dwVolumeSerialNumber)+L"/"+std::to_wstring(index)+L"/"+
        std::to_wstring(b.CreationTime.QuadPart),(int64_t(i.nFileSizeHigh)<<32)|i.nFileSizeLow,
        b.LastWriteTime.QuadPart,b.ChangeTime.QuadPart};
}
Text host(const fs::path& p) {
    auto id=locationIdentity(p.wstring());
    if (id.rfind(L"\\\\",0)!=0 || id.rfind(L"\\\\?\\",0)==0) return {};
    return id.substr(2,id.find(L'\\',2)-2);
}
fs::path base(const fs::path& p) {
    auto root=p.root_path();
    if (!p.relative_path().empty() && p.root_name().wstring().rfind(L"\\\\",0)==0) root/=*p.relative_path().begin();
    return root;
}
bool presentFile(const fs::path& p) {
    if (GetFileAttributesW(p.c_str())!=INVALID_FILE_ATTRIBUTES) return true;
    auto e=GetLastError();
    if (e==ERROR_FILE_NOT_FOUND || e==ERROR_PATH_NOT_FOUND) return false;
    throw Failure{e};
}
void pin(const fs::path& folder,std::vector<Lock>& locks,bool create,const Canceled& stop) {
    auto dir=base(folder);
    auto tail=folder.lexically_relative(dir);
    for (auto& part:tail) {
        if (part==L".") continue;
        require(part!=L"..",L"Invalid folder");
        dir/=part;
        if (create && !presentFile(dir)) {
            if (stop && stop()) throw Failure{ERROR_CANCELLED};
            check(CreateDirectoryW(dir.c_str(),nullptr));
        }
        locks.push_back(openFile(dir,FILE_READ_ATTRIBUTES,OPEN_EXISTING,true));
        info(locks.back()->h,true);
    }
}
void seek(HANDLE file,long long pos) {
    LARGE_INTEGER offset{};offset.QuadPart=pos;
    check(SetFilePointerEx(file,offset,nullptr,FILE_BEGIN));
}
void publish(HANDLE h,const Text& path) {
    auto length=DWORD(path.size()*sizeof(wchar_t));
    std::vector<BYTE> bytes(sizeof(FILE_RENAME_INFO)+length);
    auto rename=reinterpret_cast<FILE_RENAME_INFO*>(bytes.data());
    rename->ReplaceIfExists=FALSE;
    rename->FileNameLength=length;
    memcpy(rename->FileName,path.data(),length);
    check(SetFileInformationByHandle(h,FileRenameInfo,rename,DWORD(bytes.size())));
}
void retire(HANDLE h) {
    FILE_DISPOSITION_INFO disposition{TRUE};
    check(SetFileInformationByHandle(h,FileDispositionInfo,&disposition,sizeof(disposition)));
}
bool matches(HANDLE h,const Transfer& t,const Charge& charge) {
    seek(h,0);
    Observation o{};
    o.size=t.size;
    auto code=checksum(h,charge,o);
    if (code) throw Failure{code};
    return info(h).bytes==t.size && o.digest==t.digest;
}
void attempt(Transfer& t,const Settings& s,const Checkpoint& save,const Canceled& stop,bool forceCopy,bool verifyOnly) {
    auto guard=[&] { if (stop && stop()) throw Failure{ERROR_CANCELLED}; };
    guard();
    fs::path src=t.source,dst=t.target;
    Text key=parseTitle(t.source).tv()?L"TV":L"Movie";
    fs::path root=s.values.at(key);
    auto inside=[](const fs::path& path,const fs::path& dir) {
        auto rel=path.lexically_relative(dir);
        return dir.is_absolute() && path.is_absolute() && !rel.empty() && rel!=L"." &&
            *rel.begin()!=L".." && path.lexically_normal()==path;
    };
    require(locationIssue(s).empty() && inside(dst,root) && inside(src,t.root) &&
        destinationIssue(t.target).empty() && destinationIssue(t.source).empty() &&
        src.extension()==dst.extension() && t.digest.size()==64 && t.size>0,
        L"Check the approved paths and revision");
    bool allowed=false;
    for (auto& r:scanRoots(s)) if (r.location==Location::Source && r.path==t.root)
        allowed=inclusionFilter(s,r)(src.lexically_relative(t.root));
    require(allowed,L"Source no longer in scope");
    auto volume=stagingVolume(dst);
    if (volume.empty() || !presentFile(t.root)) throw Failure{ERROR_NOT_READY};
    require(!t.volume.empty() && volume==t.volume,L"Destination volume changed");
    auto from=host(src),to=host(dst);
    bool rename=!forceCopy && t.temp.empty() && from.empty() && to.empty() && stagingVolume(src)==volume;
    ScanLimits limits(s);
    CpuPacer cpu(std::stoi(s.values.at(L"cpu")));
    auto read=[&](unsigned n){return cpu.pace(stop) && limits.admit(from,n,stop);};
    auto write=[&](unsigned n){return cpu.pace(stop) && limits.admit(to,n,stop);};
    std::vector<Lock> locks;
    pin(src.parent_path(),locks,false,stop);
    bool exists=presentFile(dst);
    if (exists) {
        require(!t.owner.empty(),L"Destination occupied");
        pin(dst.parent_path(),locks,false,stop);
    }
    Lock input;
    if (presentFile(src)) {
        require(!verifyOnly,L"Source reappeared during recovery");
        input=openFile(src,GENERIC_READ|DELETE);
        auto i=info(input->h);
        require((from.empty()?L"":from+L"/")+i.id==t.physical && i.modified==t.modified &&
            i.changed==t.changed && i.bytes==t.size && matches(input->h,t,read),L"Source changed");
    } else require(exists,L"Source missing");
    guard();
    if (!exists) {
        require(!verifyOnly,L"Published destination disappeared");
        ULARGE_INTEGER free{};
        auto place=dst.parent_path();
        while (place!=base(dst) && !presentFile(place)) place=place.parent_path();
        check(GetDiskFreeSpaceExW((place/L"").c_str(),&free,nullptr,nullptr));
        auto reserve=std::stoull(s.values.at(key+L"GB"))*1024*1024*1024;
        uint64_t needed=t.size;
        if (!t.temp.empty() && !t.owner.empty() && fs::path(t.temp).parent_path()==dst.parent_path()) {
            auto part=openFile(t.temp,GENERIC_READ);
            auto prior=info(part->h);
            require(prior.id==t.owner && prior.bytes<=t.size,L"Partial file changed");
            needed-=prior.bytes;
        }
        if (!rename && (free.QuadPart<reserve || free.QuadPart-reserve<needed))
            throw Failure{ERROR_DISK_FULL};
        pin(dst.parent_path(),locks,true,stop);
        guard();
        if (rename) {
            t.owner=info(input->h).id;
            save(t);
            guard();
            publish(input->h,t.target);
            input.reset();
        } else {
            if (t.temp.empty()) {
                GUID id{};wchar_t name[40]{};
                require(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id,name,40),L"Cannot allocate transfer name");
                t.temp=(dst.parent_path()/(Text(L".mop-")+name+L".part")).wstring();
                save(t);
            }
            fs::path tmp=t.temp;
            require(tmp.parent_path()==dst.parent_path() && tmp.filename().wstring().rfind(L".mop-{",0)==0 &&
                    tmp.extension()==L".part" && destinationIssue(t.temp).empty(),L"Invalid temporary path");
            guard();
            auto output=openFile(tmp,GENERIC_WRITE|GENERIC_READ|DELETE,t.owner.empty()?CREATE_NEW:OPEN_EXISTING);
            auto i=info(output->h);
            if (t.owner.empty()) {t.owner=i.id;save(t);}
            require(i.id==t.owner && i.bytes<=t.size,L"Partial file ownership or length changed");
            require(stagingVolume(dst)==volume,L"Drive changed while preparing a copy");
            seek(input->h,i.bytes);
            seek(output->h,i.bytes);
            std::vector<BYTE> buffer(256*1024);
            for (auto left=t.size-i.bytes;left;) {
                DWORD n=DWORD(std::min<long long>(left,buffer.size())),got=0,written=0;
                if (!read(n) || !write(n)) throw Failure{ERROR_CANCELLED};
                check(ReadFile(input->h,buffer.data(),n,&got,nullptr));
                if (!got) throw Failure{ERROR_HANDLE_EOF};
                guard();
                check(WriteFile(output->h,buffer.data(),got,&written,nullptr));
                if (written!=got) throw Failure{ERROR_WRITE_FAULT};
                left-=got;
            }
            check(FlushFileBuffers(output->h));
            if (!matches(output->h,t,write)) {
                guard();
                require(info(output->h).id==t.owner && info(input->h).changed==t.changed,L"Cannot confirm partial ownership");
                retire(output->h);
                output.reset();
                t.owner.clear();t.temp.clear();
                t.reason=L"Checksum mismatch · discarded verified job partial";
                save(t);
                throw Failure{ERROR_CRC};
            }
            guard();
            require(info(output->h).id==t.owner && info(input->h).changed==t.changed,L"Transfer identity changed");
            publish(output->h,t.target);
        }
    }
    // Reopen the final name and retain the lock through source retirement.
    auto finalFile=openFile(dst,GENERIC_READ);
    require(info(finalFile->h).id==t.owner && matches(finalFile->h,t,write),L"Final destination not verified");
    if (input) {
        require(!rename && !t.temp.empty() && !presentFile(t.temp),L"Ambiguous published copy");
        guard();
        require(info(input->h).changed==t.changed && info(finalFile->h).id==t.owner &&
            stagingVolume(dst)==volume,L"Recheck source and destination before retirement");
        guard();
        retire(input->h);
        input.reset();
    }
    require(!presentFile(src),L"Check source removal");
    t.phase=L"Staged";t.reason.clear();
}
}
Text stagingVolume(const fs::path& p) {
    if (!p.is_absolute()) return {};
    auto root=base(p);
    if (root.wstring().back()!=L'\\') root/=L"";
    DWORD serial=0;
    if (!GetVolumeInformationW(root.c_str(),nullptr,0,&serial,nullptr,nullptr,nullptr,0) || !serial) return {};
    return locationIdentity(root.wstring())+std::to_wstring(serial);
}
void transfer(Transfer& t,const Settings& s,const Checkpoint& save,const Canceled& stop,bool forceCopy,bool verifyOnly) {
    if (s.on(L"dry") || (t.phase!=L"Approved" && t.phase!=L"Waiting")) return;
    for (;;) {
        try {
            attempt(t,s,save,stop,forceCopy,verifyOnly);
        } catch (const Hold& h) {
            t.phase=L"Review";t.reason=h.reason;
        } catch (const Failure& f) {
            t.phase=L"Waiting";
            t.reason=f.code==ERROR_CRC?L"Checksum mismatch":L"Windows error "+std::to_wstring(f.code);
            if (f.code==ERROR_CANCELLED) t.reason=L"Interrupted";
            else if (f.code==ERROR_DISK_FULL || f.code==ERROR_HANDLE_DISK_FULL) t.reason=L"Waiting for free space";
            else if (f.code==ERROR_NOT_READY || f.code==ERROR_BAD_NETPATH || f.code==ERROR_NETNAME_DELETED ||
                     f.code==ERROR_NETWORK_UNREACHABLE || f.code==ERROR_BAD_NET_NAME) t.reason=L"Waiting for drive";
            else if (++t.failures<=3) { save(t);continue; }
            else t.phase=L"Review";
        }
        save(t);
        return;
    }
}
}
