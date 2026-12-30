#include "coverage.h"
#include <algorithm>
#include <cwctype>
#include <tuple>

namespace mop {
namespace {
Text lower(Text s) {
    if (!s.empty()) CharLowerBuffW(s.data(),DWORD(s.size()));
    return s;
}
Text pathKey(Text s) {
    std::replace(s.begin(),s.end(),L'/',L'\\');
    // Expand local drive mappings without opening a server-supplied path.
    if (s.size()>2 && s[1]==L':' && s[2]==L'\\' && iswalpha(s[0])) {
        wchar_t remote[32768]{};
        DWORD length=32768;
        if (WNetGetConnectionW(s.substr(0,2).c_str(),remote,&length)==NO_ERROR)
            s=remote+s.substr(2);
    }
    return lower(s);
}
Text edition(Text name) {
    name=lower(name);
    if (name==L"theatrical" || name==L"theatrical cut") return {};
    if (name==L"director's cut" || name==L"director’s cut") return L"directors cut";
    return name;
}
Text digits(int n,int width=2) {
    auto s=std::to_wstring(n);
    if (s.size()<size_t(width)) s.insert(0,size_t(width)-s.size(),L'0');
    return s;
}
}
Text cleanMediaName(Text s) {
    std::replace(s.begin(),s.end(),L':',L'-');
    s.erase(std::remove_if(s.begin(),s.end(),[](wchar_t ch){
        return ch<32 || wcschr(L"<>\"/\\|?*",ch);
    }),s.end());
    return s;
}
namespace {
Text episodeName(const Candidate& c,int n,Text* air=nullptr) {
    auto prefix=L"E"+std::to_wstring(n)+L" ";
    size_t at=0;
    while (at<c.episodes.size()) {
        auto end=c.episodes.find(L"   /   ",at);
        auto part=c.episodes.substr(at,end-at);
        if (part.rfind(prefix,0)==0) {
            auto year=part.rfind(L" (");
            if (year!=Text::npos && part.back()==L')') {
                if (air) *air=part.substr(year+2,part.size()-year-3);
                part.resize(year);
            }
            if (air) return part.substr(prefix.size());
            return cleanMediaName(part.substr(prefix.size()));
        }
        if (end==Text::npos) break;
        at=end+7;
    }
    return {};
}
Text target(const MediaItem& m,const Settings& s) {
    auto& e=m.evidence;
    auto root=s.values.at(e.tv()?L"TV":L"Movie");
    if (root.empty() || m.title.year.size()!=4 || m.title.year.find_first_not_of(L"0123456789")!=Text::npos) return {};
    auto title=cleanMediaName(m.title.title);
    if (title.empty()) return {};
    auto base=title+L" ("+m.title.year+L")";
    auto ext=fs::path(m.copy.path).extension().wstring();
    fs::path path(root);
    if (!e.tv()) {
        auto prefix=edition(e.edition).empty()?Text{}:cleanMediaName(e.edition)+L" - ";
        return (path/(prefix+base+ext)).wstring();
    }
    if (e.episodes.empty() || e.season<0) return {};
    auto number=L"S"+digits(e.season);
    if (!e.season) path=path/base/L"Season 00";
    else path/=base+L" "+number+L" E"+digits(m.total);
    Text names;
    for (int n:e.episodes) {
        auto name=episodeName(m.title,n);
        if (name.empty()) return {};
        number+=L"E"+digits(n,m.total>=100?3:2);
        if (!names.empty()) names+=L" $ ";
        names+=name;
    }
    return (path/(number+L"-"+names+ext)).wstring();
}
Text identity(const MediaItem& m,int ep) {
    if (m.title.id.empty()) return {};
    return m.title.provider+L"/"+m.title.id+L"/"+edition(m.evidence.edition)+L"/"+
        std::to_wstring(m.evidence.season)+L"/"+std::to_wstring(ep);
}
bool reliable(const MediaItem& m) {
    return !m.copy.conflict && !m.copy.held && !m.evidence.ambiguous && !m.title.id.empty() &&
        !m.title.title.empty() && (m.evidence.tv()?m.title.provider==L"TheTVDB" && m.title.complete &&
        !m.evidence.episodes.empty():m.title.provider==L"TMDB");
}
}
Text spelling(const Text& input) {
    if (input.empty()) return {};
    int size=NormalizeString(NormalizationD,input.c_str(),-1,nullptr,0);
    if (size<=0) return input;
    Text text(size,0);
    int actual=NormalizeString(NormalizationD,input.c_str(),-1,text.data(),size);
    if (actual<=0) return input;
    text.resize(actual-1);
    text.erase(std::remove_if(text.begin(),text.end(),[](wchar_t ch){
        WORD type=0;
        return GetStringTypeW(CT_CTYPE3,&ch,1,&type) && (type&C3_NONSPACING);
    }),text.end());
    return text;
}
Text destinationIssue(const Text& name) {
    fs::path path(name);
    if (name.empty() || !path.is_absolute()) return L"Check destination, release year and episode titles";
    if (name.size()>=MAX_PATH) return L"Review a shorter destination path";
    for (auto& p:path.relative_path()) {
        auto part=p.wstring();
        if (part.empty() || part.size()>255 || part.back()==L' ' || part.back()==L'.' || cleanMediaName(part)!=part)
            return L"Invalid Windows name";
        auto stem=lower(part.substr(0,part.find(L'.')));
        while (!stem.empty() && stem.back()==L' ') stem.pop_back();
        if (stem==L"con" || stem==L"prn" || stem==L"aux" || stem==L"nul" ||
           (stem.size()==4 && (stem.rfind(L"com",0)==0 || stem.rfind(L"lpt",0)==0) &&
            wcschr(L"123456789¹²³",stem.back()))) return L"Reserved Windows name";
    }
    return {};
}
Text Proposal::key() const {
    return std::to_wstring(source.file)+L"/"+std::to_wstring(source.revision)+L"/"+identity;
}
bool Proposal::matches(const Proposal& p) const {
    return source.unchanged(p.source) && identity==p.identity && episode==p.episode &&
        proposed==p.proposed && status==p.status && detail==p.detail && group==p.group && block==p.block && eligible==p.eligible;
}
Coverage reconcile(const std::vector<MediaItem>& items,const std::vector<Comparison>& pairs,
                   const PlexSnapshot& server,bool diskComplete,const Settings& settings,const Canceled& stop) {
    Coverage out;
    out.diskComplete=diskComplete;out.serverComplete=server.complete;
    out.message=server.message()+(diskComplete?L" · Disk checked":L" · Plex folders incomplete");
    std::map<Text,std::vector<const PlexPart*>> byPath;
    std::set<Text> diskPaths,coveredGroups,uncertain,unmatchedTitles;
    auto uncertainRecord=[&](const Text& id,const Text& title,const Text& label,int season,int episode) {
        auto suffix=L"/"+edition(label)+L"/"+std::to_wstring(season)+L"/"+std::to_wstring(episode);
        if (!id.empty()) uncertain.insert(Text(season<0?L"TMDB/":L"TheTVDB/")+id+suffix);
        else if (!title.empty()) unmatchedTitles.insert(lower(title)+suffix);
    };
    std::map<Text,std::vector<const MediaItem*>> verified;
    std::map<Text,int> sources;
    std::map<Text,std::set<int>> seasons;
    std::map<std::pair<long long,long long>,const Comparison*> comparisons;
    for (auto& p:pairs) {
        if (stop && stop()) return {};
        comparisons[{p.a.file,p.b.file}]=&p;
        comparisons[{p.b.file,p.a.file}]=&p;
    }
    if (server.complete) for (auto& part:server.parts) {
        if (stop && stop()) return {};
        byPath[pathKey(part.path)].push_back(&part);
    }
    auto group=[](const MediaItem& m) {
        if (m.title.id.empty()) return Text(L"Unresolved titles");
        return m.title.title+L" ("+m.title.year+L")"+(m.evidence.tv()?L" · S"+digits(m.evidence.season):Text{})+
            L" · "+m.title.provider+L" "+m.title.id;
    };
    for (auto& m:items) {
        if (stop && stop()) return {};
        auto& e=m.evidence;
        auto episodes=e.tv()?e.episodes:std::vector<int>{-1};
        if (m.copy.role==L"Source") {
            if (reliable(m)) for (auto n:episodes) {
                ++sources[identity(m,n)];
                if (e.tv()) seasons[group(m)].insert(n);
            }
            continue;
        }
        if (m.copy.role!=L"Plex") continue;
        auto key=pathKey(m.copy.path);
        diskPaths.insert(key);
        auto& parts=byPath[key];
        if (episodes.empty()) episodes.push_back(-1);
        for (int n:episodes) {
            Proposal p;
            p.group=group(m);p.source=m.copy;p.identity=identity(m,n);
            p.episode=e.tv()?(n<0?L"Unknown episode":L"E"+digits(n)):e.edition;
            p.detail=L"Plex drive · "+m.copy.path;
            if (!parts.empty()) p.detail+=L" · Server: "+parts.front()->title+L" "+parts.front()->edition;
            bool found=false,conflict=false;
            for (auto part:parts) {
                bool same=!part->id.empty() && part->id==m.title.id;
                if (!same || part->season!=e.season ||
                    (!part->edition.empty() && edition(part->edition)!=edition(e.edition)) ||
                    std::find(episodes.begin(),episodes.end(),part->episode)==episodes.end()) conflict=true;
                else if (part->episode==n) found=true;
            }
            if (m.copy.held) p.status=L"Check inventory revision";
            else if (!server.complete) p.status=L"Server unavailable";
            else if (parts.empty()) { p.status=L"Disk only";out.unrecognized=true; }
            else if (!reliable(m) || conflict || !found) p.status=L"Conflict · review records";
            else {
                p.status=L"Verified on disk and in Plex";
                verified[p.identity].push_back(&m);
                coveredGroups.insert(p.group);
            }
            if (p.status!=L"Verified on disk and in Plex") {
                uncertainRecord(m.title.id,m.title.title.empty()?e.title:m.title.title,e.edition,e.season,n);
                for (auto part:parts) if (conflict || part->episode==n)
                    uncertainRecord(part->id,part->title,part->edition,part->season,part->episode);
            }
            out.rows.push_back(std::move(p));
        }
    }
    if (server.complete) for (auto& part:server.parts) {
        if (stop && stop()) return {};
        if (diskPaths.count(pathKey(part.path))) continue;
        Proposal p;
        p.group=L"Plex discrepancies";p.source.path=part.path;p.source.role=L"Server";
        p.status=diskComplete?L"Server only · check path":L"Disk verification pending";
        p.detail=part.title;
        if (part.season>=0) p.episode=L"S"+digits(part.season)+L"E"+digits(part.episode);
        uncertainRecord(part.id,part.title,part.edition,part.season,part.episode);
        out.rows.push_back(std::move(p));
    }
    for (auto& m:items) if (m.copy.role==L"Source") {
        if (stop && stop()) return {};
        auto& e=m.evidence;
        auto episodes=e.episodes;
        if (episodes.empty()) episodes.push_back(-1);
        auto path=target(m,settings);
        for (int n:episodes) {
            Proposal p;
            p.source=m.copy;p.group=group(m);p.identity=identity(m,n);p.target=p.proposed=path;
            p.identified=reliable(m);
            p.seriesName=m.title.title;
            p.releaseYear=m.title.year;
            if (e.tv() && n>=0) {
                p.episodeName=episodeName(m.title,n,&p.airYear);
                p.number=L"S"+digits(e.season)+L"e"+digits(n,m.total>=100?3:2);
                p.seasonFolder=e.season?L"Season "+digits(e.season):L"Specials";
                p.parts=int(episodes.size());
                p.interval=1+int(std::find(episodes.begin(),episodes.end(),n)-episodes.begin());
            } else if (!edition(e.edition).empty()) p.editionName=e.edition;
            p.confidence=!m.copy.verified.empty()?L"User Verified":m.title.id.empty()?L"Unresolved":
                std::to_wstring(m.title.score)+L"% accepted";
            p.episode=e.tv()?(n<0?L"Unknown episode":L"E"+digits(n)+L" "+episodeName(m.title,n)):e.edition.empty()?L"Theatrical":e.edition;
            auto hits=verified.find(p.identity);
            if (!p.identified) p.status=L"Review identification or episode order";
            else if (!diskComplete || !server.complete || !(e.tv()?server.shows:server.movies))
                p.status=L"Verification pending";
            else if (uncertain.count(p.identity) || unmatchedTitles.count(lower(m.title.title)+L"/"+
                     edition(e.edition)+L"/"+std::to_wstring(e.season)+L"/"+std::to_wstring(n)))
                p.status=L"Conflict · resolve disk and Plex records";
            else if (hits!=verified.end()) {
                p.status=L"Existing in Plex";
                for (auto h:hits->second) {
                    auto it=comparisons.find({m.copy.file,h->copy.file});
                    if (it==comparisons.end()) { p.detail=L"Compare quality before choosing";continue; }
                    auto& pair=*it->second;
                    auto advice=recommendation(pair);
                    p.detail=Text(m.copy.file==pair.a.file?L"Source A · ":L"Source B · ")+advice;
                    if (advice.rfind(m.copy.file==pair.a.file?L"Consider A":L"Consider B",0)==0) {
                        p.status=L"Potential upgrade · review only";break;
                    }
                }
            } else {
                p.eligible=true;
                p.status=!e.tv()?L"New movie or edition":coveredGroups.count(p.group)?L"Missing episode":L"Missing season";
                if (e.tv() && !coveredGroups.count(p.group) && m.total && int(seasons[p.group].size())==m.total &&
                    *seasons[p.group].begin()==1 && *seasons[p.group].rbegin()==m.total)
                    p.status=L"New season pack";
                if (e.tv() && !m.total && e.season) p.detail=L"E00 · season total unknown";
                auto alt=edition(e.edition);
                if (alt==L"remastered" || alt==L"restored" || alt==L"international cut" || alt==L"television cut")
                    p.alternate=true;
                if (p.block.empty()) p.block=destinationIssue(path);
            }
            if (p.alternate) p.detail+=L" · Confirm edition prefix";
            if (sources[p.identity]>1) p.detail+=L" · Duplicate sources: choose one · "+std::to_wstring(p.source.bytes)+L" bytes";
            if (!e.tv() && !edition(e.edition).empty() && verified.count(m.title.provider+L"/"+m.title.id+L"//-1/-1"))
                p.detail+=L" · Review existing theatrical file in place";
            out.rows.push_back(std::move(p));
        }
    }
    std::stable_sort(out.rows.begin(),out.rows.end(),[](const Proposal& a,const Proposal& b){
        return std::tie(a.group,a.episode,a.source.role,a.source.path)<std::tie(b.group,b.episode,b.source.role,b.source.path);
    });
    return out;
}
}
