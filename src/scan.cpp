#include "scan.h"
#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace mop {
namespace {
Text folded(Text s) {
    std::replace(s.begin(),s.end(),L'/',L'\\');
    CharUpperBuffW(s.data(),DWORD(s.size()));
    return s;
}

bool matches(const Text& pattern,const Text& value) {
    size_t p=0,v=0,star=Text::npos,retry=0;
    while (v<value.size()) {
        if (p<pattern.size() && pattern[p]==L'*') { star=p++; retry=v; }
        else if (p<pattern.size() && (pattern[p]==L'?' || pattern[p]==value[v])) { ++p; ++v; }
        else if (star!=Text::npos) { p=star+1; v=++retry; }
        else return false;
    }
    return pattern.find_first_not_of(L'*',p)==Text::npos;
}

struct Exclusions {
    std::vector<Text> patterns;
    void add(const Text& rules) {
        std::wistringstream list(folded(rules));
        for (Text rule;std::getline(list,rule,L';');) {
            auto first=rule.find_first_not_of(L" \t");
            if (first==Text::npos) continue;
            auto last=rule.find_last_not_of(L" \t\\");
            if (last==Text::npos || last<first) throw std::invalid_argument("Invalid scan exclusion");
            patterns.push_back(rule.substr(first,last-first+1));
        }
    }
    bool skip(const fs::path& root,const fs::path& relative,bool directory) const {
        auto name=folded(relative.filename().wstring());
        auto ext=folded(relative.extension().wstring());
        for (const auto& rule:patterns) {
            if (rule.find(L'\\')!=Text::npos) {
                auto path=fs::path(rule).is_absolute()?root/relative:relative;
                if (matches(rule,folded(path.wstring()))) return true;
            } else if (matches(rule,name) || (!directory && !ext.empty() &&
                       (rule==ext || rule==ext.substr(1)))) return true;
        }
        return false;
    }
};

std::uint64_t ticks(FILETIME t) {
    return (std::uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;
}
struct Search {
    HANDLE handle=INVALID_HANDLE_VALUE;
    ~Search() { if (handle!=INVALID_HANDLE_VALUE) FindClose(handle); }
};

void walk(ScanResult& result,const Exclusions& rules,const Text& temporary,
          std::uint64_t cutoff,const Observe& observe,const Canceled& canceled) {
    const auto& root=result.root;
    auto fail=[&](DWORD code,bool unavailable) {
        if (!result.errors++) result.firstError=code;
        result.state=unavailable?ScanState::Unavailable:ScanState::Incomplete;
    };
    auto stop=[&]() {
        if (!canceled || !canceled()) return false;
        result.state=ScanState::Canceled;
        return true;
    };
    std::vector<fs::path> pending(1);
    while (!pending.empty()) {
        if (stop()) return;
        auto parent=std::move(pending.back());
        pending.pop_back();
        auto dir=parent.empty()?root:root/parent;
        if (!temporary.empty() && locationIdentity(dir.wstring()).find(temporary)==0) {
            ++result.excluded;
            continue;
        }
        DWORD attributes=GetFileAttributesW(dir.c_str());
        if (attributes==INVALID_FILE_ATTRIBUTES) {
            fail(GetLastError(),parent.empty());
            continue;
        }
        if (!(attributes&FILE_ATTRIBUTE_DIRECTORY)) {
            fail(ERROR_DIRECTORY,parent.empty());
            continue;
        }
        if (attributes&FILE_ATTRIBUTE_REPARSE_POINT) {
            ++result.skippedLinks;
            result.state=ScanState::Incomplete;
            continue;
        }
        WIN32_FIND_DATAW item{};
        Search search;
        search.handle=FindFirstFileExW((dir/L"*").c_str(),FindExInfoBasic,&item,
                                       FindExSearchNameMatch,nullptr,0);
        if (search.handle==INVALID_HANDLE_VALUE) {
            DWORD code=GetLastError();
            if (code!=ERROR_FILE_NOT_FOUND) fail(code,parent.empty());
            continue;
        }
        do {
            if (stop()) return;
            if (!wcscmp(item.cFileName,L".") || !wcscmp(item.cFileName,L"..")) continue;
            auto relative=parent/item.cFileName;
            bool directory=(item.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
            if (rules.skip(root,relative,directory)) { ++result.excluded; continue; }
            if (item.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) {
                ++result.skippedLinks;
                result.state=ScanState::Incomplete;
                continue;
            }
            if (directory) { pending.push_back(relative); continue; }
            auto modified=ticks(item.ftLastWriteTime);
            auto size=(std::uint64_t(item.nFileSizeHigh)<<32)|item.nFileSizeLow;
            ++result.observed;
            observe(result,{relative,size,modified,modified!=0 && modified<=cutoff});
        } while (FindNextFileW(search.handle,&item));
        DWORD code=GetLastError();
        if (code!=ERROR_NO_MORE_FILES) fail(code,false);
    }
}
} // namespace

std::vector<ScanResult> discover(const Settings& settings,const Observe& observe,const Canceled& canceled) {
    if (!observe || !validate(settings).empty()) throw std::invalid_argument("Check scan settings");
    auto& values=settings.values;
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    auto interval=std::stoull(values.at(L"stable"))*600000000ULL;
    auto cutoff=ticks(now)>interval?ticks(now)-interval:0;
    auto temp=values.at(L"temporary");
    if (!temp.empty()) temp=locationIdentity(temp);
    Exclusions global;
    global.add(values.at(L"exclude"));
    std::vector<ScanResult> results;
    auto scan=[&](Location role,const Text& path,const Text& exclusions) {
        auto rules=global;
        rules.add(exclusions);
        results.push_back({role,fs::path(path).lexically_normal()});
        walk(results.back(),rules,temp,cutoff,observe,canceled);
        return results.back().state!=ScanState::Canceled;
    };
    for (const auto& source:settings.sources)
        if (!scan(Location::Source,source.at(L"path"),source.at(L"exclude"))) return results;
    for (const auto& plex:settings.plex)
        if (!scan(Location::Plex,plex.at(L"path"),plex.at(L"exclude"))) return results;
    if (!values.at(L"Quarantine").empty()) scan(Location::Quarantine,values.at(L"Quarantine"),L"");
    return results;
}
}
