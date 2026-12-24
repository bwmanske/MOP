#include "identity.h"
#include <algorithm>
#include <regex>
#include <stdexcept>

namespace mop {
namespace {
Text clean(Text s) {
    for (auto& c:s) if (c==L'.' || c==L'_' || c==L'\t') c=L' ';
    auto p=s.find_first_not_of(L" -[]()");
    if (p==Text::npos) return {};
    s=s.substr(p,s.find_last_not_of(L" -[]()")-p+1);
    s.erase(std::unique(s.begin(),s.end(),[](auto a,auto b){return a==L' ' && b==L' ';}),s.end());
    return s;
}
bool same(const Text& a,const Text& b) {
    return !a.empty() && CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
}
bool episodeConflict(const Evidence& e,const Text& aired) {
    if (aired.empty()) return false;
    // The provider formats each episode as E<number> Title (year).
    // Compare names in order without assuming a particular filename separator.
    size_t start=0,from=0;
    for (int number:e.episodes) {
        auto prefix=L"E"+std::to_wstring(number)+L" ";
        if (aired.compare(start,prefix.size(),prefix)!=0) return true;
        start+=prefix.size();
        auto end=aired.find(L"   /   ",start);
        auto label=aired.substr(start,end-start);
        auto name=clean(label.substr(0,label.rfind(L" (")));
        if (!e.episodeTitle.empty()) {
            if (name.empty() || from>=e.episodeTitle.size()) return true;
            int pos=FindStringOrdinal(FIND_FROMSTART,e.episodeTitle.c_str()+from,-1,name.c_str(),-1,TRUE);
            if (pos<0) return true;
            from+=size_t(pos)+name.size();
        }
        if (end==Text::npos) return number!=e.episodes.back();
        start=end+7;
    }
    return true;
}
Text pad(int n) { return (n<10?L"0":L"")+std::to_wstring(n); }
Text titleYear(Text text,Text& year) {
    static const std::wregex date(LR"((?:^|[ (\[._-])((?:18|19|20)[0-9]{2})(?=$|[ )\]._-]))");
    std::wsmatch match;
    if (std::regex_search(text,match,date) && !clean(match.prefix()).empty()) {
        year=match[1];
        text=match.prefix();
    }
    return clean(text);
}
}
bool videoName(const fs::path& p) {
    auto ext=p.extension().wstring();
    for (auto s:{L".mp4",L".mkv",L".avi",L".m4v",L".mov",L".mpg",L".mpeg",L".ts",
                 L".m2ts",L".webm",L".wmv",L".vob",L".flv",L".divx",L".ogm",L".m4p"})
        if (same(ext,s)) return true;
    return false;
}
Text Evidence::numbering() const {
    if (!tv()) return {};
    Text out=L"S"+pad(season);
    for (auto e:episodes) out+=L"e"+pad(e);
    return out;
}
Evidence parseTitle(const fs::path& path) {
    Evidence e;
    e.filename=path.filename().wstring();
    Text name=path.stem().wstring();
    if (name.size()>512) { e.ambiguous=true; return e; }
    static const std::wregex quality(LR"([ ._\[-](?:[0-9]{3,4}p|4k|x26[45]|hevc|bluray|web[- .]?dl|hdtv|dvdrip)\b)",std::regex::icase);
    static const std::wregex token(LR"((?:^|[ ._\[-])(?:s([0-9]{1,4})[ ._-]*e|([0-9]{1,4})x)([0-9]{1,4})(?![0-9]))",std::regex::icase);
    static const std::wregex next(LR"(^[ ._-]*e([0-9]{1,4})(?![0-9]))",std::regex::icase);
    static const std::wregex edition(LR"(\b(director['’]?s cut|extended(?: edition| cut)?|theatrical(?: cut)?|colorized|remastered|restored|unrated|international cut|television cut)\b)",std::regex::icase);
    // Read edition labels before removing technical suffixes or extracting TV titles.
    for (auto& ch:name) if (ch==L'.' || ch==L'_') ch=L' ';
    std::wsmatch m;
    if (std::regex_search(name,m,edition)) {
        e.edition=m.str();
        name=m.prefix().str()+L" "+m.suffix().str();
        if (std::regex_search(name,edition)) e.ambiguous=true;
    }
    if (std::regex_search(name,m,quality)) name=m.prefix().str();
    if (std::regex_search(name,m,token)) {
        e.season=std::stoi(m[1].matched?m[1].str():m[2].str());
        e.episodes.push_back(std::stoi(m[3]));
        Text tail=m.suffix();
        name=m.prefix().str();
        while (std::regex_search(tail,m,next)) {
            int n=std::stoi(m[1]);
            if (n<=e.episodes.back()) e.ambiguous=true;
            e.episodes.push_back(n);
            tail=m.suffix().str();
        }
        static const std::wregex range(LR"(^\s*-\s*[0-9]{1,3}\b)");
        if (std::regex_search(tail,token) || std::regex_search(tail,range) || e.episodes.size()>20)
            e.ambiguous=true;
        e.episodeTitle=clean(tail);
        if (clean(name).empty()) {
            auto parent=path.parent_path();
            static const std::wregex folder(LR"(^(season[ ._-]*[0-9]+.*|specials|s[0-9]+)$)",std::regex::icase);
            if (std::regex_match(parent.filename().wstring(),folder)) parent=parent.parent_path();
            name=parent.filename().wstring();
        }
    }
    e.title=titleYear(name,e.year);
    return e;
}
Lookup requestFor(const Evidence& e,const Text& search) {
    Lookup r{e,e.title,e.year,{}};
    if (search.size()>240 || search.find_first_of(L"/\\:\r\n")!=Text::npos)
        throw std::invalid_argument("Enter a title, not a path");
    auto marker=search.find(L'#');
    if (marker==0 || (marker!=Text::npos && (same(search.substr(0,marker),L"tvdb") ||
                                              same(search.substr(0,marker),L"tmdb")))) {
        r.id=search.substr(marker+1);
        if (marker && same(search.substr(0,marker),L"tvdb") && !r.evidence.tv()) {
            r.evidence.season=0;
            r.evidence.ambiguous=true;
        } else if (marker && same(search.substr(0,marker),L"tmdb")) r.evidence.season=-1;
        if (r.id.empty() || r.id.size()>12 || r.id.find_first_not_of(L"0123456789")!=Text::npos || r.id.front()==L'0')
            throw std::invalid_argument("Invalid provider ID");
    } else if (!search.empty()) {
        r.year.clear();
        r.query=titleYear(search,r.year);
    }
    return r;
}
Text Lookup::key() const {
    return (evidence.tv()?L"tv/":L"movie/")+evidence.numbering()+L"/"+year+L"/"+id+L"/"+query;
}
void assess(TitleReview& row,const Settings& s) {
    const auto& e=row.evidence;
    const int accept=std::stoi(s.values.at(L"accept")), recommend=std::stoi(s.values.at(L"recommend")),
              offer=std::stoi(s.values.at(L"candidate"));
    for (auto& c:row.items) {
        bool exact=same(e.title,c.title),alias=same(e.title,c.alias);
        bool dated=!e.year.empty() && !c.year.empty();
        bool year=dated && e.year==c.year;
        bool numbered=e.tv() && c.complete;
        bool disagreement=numbered && episodeConflict(e,c.episodes);
        bool differentType=e.tv()!=(c.provider==L"TheTVDB");
        c.conflict=e.ambiguous || (dated && !year) || (e.tv() && !numbered) || disagreement || differentType;
        c.reason=exact?L"Title matches":alias?L"Alternate title matches":L"Title differs";
        c.reason+=year?L" · year matches":dated?L" · year conflicts":L" · year unavailable";
        if (e.tv()) c.reason+=numbered?L" · aired numbers verified":L" · aired numbers unresolved";
        if (e.ambiguous) c.reason+=L" · ambiguous numbering";
        if (disagreement) c.reason+=L" · episode title conflicts";
        if (differentType) c.reason+=L" · media type conflicts";
        // Evidence bands are provisional until the representative acceptance run.
        c.score=exact?75:alias?65:35;
        if (year) c.score+=20;
        if (numbered) c.score+=10;
        c.score=std::min(c.score,100);
        if (c.conflict) c.score=std::min(c.score,70);
    }
    std::stable_sort(row.items.begin(),row.items.end(),[](const auto& a,const auto& b){
        return a.rejected!=b.rejected?!a.rejected:a.score>b.score;
    });
    if (!row.verified.empty()) { row.status=L"User Verified"; return; }
    if (row.status==L"Deferred" || (row.status==L"Pending" && !row.reason.empty())) return;
    if (row.items.empty() || row.items.front().rejected) {
        if (row.status!=L"Pending") row.status=L"Unidentified";
        return;
    }
    auto& top=row.items.front();
    bool ambiguous=row.items.size()>1 && !row.items[1].rejected && row.items[1].score>=top.score-5;
    bool corroborated=!e.year.empty() && e.year==top.year && same(top.title,e.title);
    if (top.conflict || ambiguous || !row.reason.empty()) {
        row.status=L"Review required";
        if (ambiguous) row.reason=L"Multiple equally plausible matches";
    } else if (corroborated && top.score>=accept) row.status=L"Accepted";
    else if (top.score>=recommend) row.status=L"Recommended";
    else if (top.score>=offer) row.status=L"Candidates";
    else row.status=L"Unidentified";
}
}
