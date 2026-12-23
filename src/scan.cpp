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
          std::uint64_t cutoff,const Observe& observe,const Canceled& canceled,const Checkpoints& checkpoints) {
    const auto& root=result.root;
    fs::path current;
    auto fail=[&](DWORD code,bool unavailable) {
        result.issues.push_back({current.wstring(),L"Windows error "+std::to_wstring(code)});
        if (!result.errors++) result.firstError=code;
        result.state=unavailable?ScanState::Unavailable:ScanState::Incomplete;
    };
    auto stop=[&]() {
        if (!canceled || !canceled()) return false;
        result.state=ScanState::Canceled;
        return true;
    };
    struct Step { fs::path path; bool finish=false; size_t failures=0; };
    std::vector<Step> pending(1);
    while (!pending.empty()) {
        if (stop()) return;
        if (checkpoints.charge && !checkpoints.charge(512)) { result.state=ScanState::Canceled; return; }
        auto step=std::move(pending.back());
        pending.pop_back();
        const auto& parent=step.path;
        if (step.finish) {
            if (checkpoints.finish && step.failures==result.errors+result.skippedLinks)
                checkpoints.finish(parent.wstring());
            continue;
        }
        if (checkpoints.completed.count(parent.wstring())) continue;
        current=parent;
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
            result.protectedPaths.push_back(parent.wstring());
            if (parent.empty()) result.state=ScanState::Incomplete;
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
        if (checkpoints.finish && !parent.empty())
            pending.push_back({parent,true,result.errors+result.skippedLinks});
        do {
            if (stop()) return;
            if (!wcscmp(item.cFileName,L".") || !wcscmp(item.cFileName,L"..")) continue;
            if (checkpoints.charge && !checkpoints.charge(256)) { result.state=ScanState::Canceled; return; }
            auto relative=parent/item.cFileName;
            current=relative;
            bool directory=(item.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
            if (rules.skip(root,relative,directory)) { ++result.excluded; continue; }
            if (item.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) {
                ++result.skippedLinks;
                result.protectedPaths.push_back(relative.wstring());
                continue;
            }
            if (directory) { pending.push_back({relative}); continue; }
            auto modified=ticks(item.ftLastWriteTime);
            auto size=(std::uint64_t(item.nFileSizeHigh)<<32)|item.nFileSizeLow;
            if (checkpoints.full) {
                WIN32_FILE_ATTRIBUTE_DATA fresh{};
                if (!GetFileAttributesExW((root/relative).c_str(),GetFileExInfoStandard,&fresh)) {
                    fail(GetLastError(),false);
                    continue;
                }
                if (fresh.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)) {
                    fail(ERROR_FILE_INVALID,false);
                    continue;
                }
                modified=ticks(fresh.ftLastWriteTime);
                size=(std::uint64_t(fresh.nFileSizeHigh)<<32)|fresh.nFileSizeLow;
            }
            Observation itemInfo{relative,size,modified,modified!=0 && modified<=cutoff};
            if (checkpoints.inspect) {
                auto error=checkpoints.inspect(itemInfo);
                if (error==ERROR_CANCELLED) { result.state=ScanState::Canceled; return; }
                if (error) { fail(error,false); continue; }
            }
            ++result.observed;
            observe(result,itemInfo);
        } while (FindNextFileW(search.handle,&item));
        DWORD code=GetLastError();
        current=parent;
        if (code!=ERROR_NO_MORE_FILES) fail(code,false);
    }
}
} // namespace

Text ScanRoot::role() const {
    return location==Location::Source?L"Source":location==Location::Plex?L"Plex":L"Quarantine";
}
std::vector<ScanRoot> scanRoots(const Settings& settings) {
    std::vector<ScanRoot> result;
    auto add=[&](Location role,const Fields& f) {
        result.push_back({role,f.at(L"path"),f.at(L"exclude"),std::stoll(f.at(L"minutes"))});
    };
    for (auto& f:settings.sources) add(Location::Source,f);
    for (auto& f:settings.plex) add(Location::Plex,f);
    auto& q=settings.values.at(L"Quarantine");
    if (!q.empty()) result.push_back({Location::Quarantine,q,L"",0});
    return result;
}

Included inclusionFilter(const Settings& settings,const ScanRoot& root) {
    Exclusions rules;
    rules.add(settings.values.at(L"exclude"));
    rules.add(root.exclude);
    auto temp=settings.values.at(L"temporary");
    if (!temp.empty()) temp=locationIdentity(temp);
    auto prefix=locationIdentity(root.path);
    return [rules,temp,prefix,base=fs::path(root.path)](const fs::path& relative) {
        if (!temp.empty() && (prefix+folded(relative.wstring())+L"\\").find(temp)==0) return false;
        if (rules.skip(base,relative,false)) return false;
        for (auto dir=relative.parent_path();!dir.empty() && dir!=dir.root_path();dir=dir.parent_path())
            if (rules.skip(base,dir,true)) return false;
        return true;
    };
}

ScanResult discoverRoot(const Settings& settings,const ScanRoot& root,const Observe& observe,
                        const Canceled& canceled,const Checkpoints& checkpoints) {
    auto& values=settings.values;
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    auto interval=std::stoull(values.at(L"stable"))*600000000ULL;
    auto cutoff=ticks(now)>interval?ticks(now)-interval:0;
    auto temp=values.at(L"temporary");
    if (!temp.empty()) temp=locationIdentity(temp);
    Exclusions global;
    global.add(values.at(L"exclude"));
    global.add(root.exclude);
    ScanResult result{root.location,fs::path(root.path).lexically_normal()};
    walk(result,global,temp,cutoff,observe,canceled,checkpoints);
    return result;
}

std::vector<ScanResult> discover(const Settings& settings,const Observe& observe,const Canceled& canceled) {
    if (!observe || !validate(settings).empty()) throw std::invalid_argument("Check scan settings");
    std::vector<ScanResult> results;
    for (auto& root:scanRoots(settings)) {
        results.push_back(discoverRoot(settings,root,observe,canceled,{}));
        if (results.back().state==ScanState::Canceled) break;
    }
    return results;
}
}
