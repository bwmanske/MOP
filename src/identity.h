#pragma once
#include "settings.h"
#include <functional>

namespace mop {
struct Evidence {
    Text filename,title,year,edition,episodeTitle;
    int season=-1;
    std::vector<int> episodes;
    bool ambiguous=false, seriesHint=false;
    bool tv() const { return season>=0 || seriesHint; }
    Text numbering() const;
};
struct Candidate {
    Text provider,id,title,year,synopsis,poster,alias,episodes;
    bool complete=false;
    int score=0;
    Text reason;
    bool conflict=false,rejected=false,historical=false;
    int seasonTotal=0;
};
struct Lookup {
    Evidence evidence;
    Text query,year,id;
    bool testConnection=false;
    Text key() const;
};
struct Matches {
    std::vector<Candidate> items;
    Text error;
};
struct TitleReview {
    long long file=0,revision=0;
    Text path,key,digest,status,reason,verified,provider,providerId,playbackIssue;
    bool evidenceChanged=false,inherited=false;
    Evidence evidence;
    std::vector<Candidate> items;
};
struct TitleSelection {
    long long file,revision;
    Text key,path;
    explicit TitleSelection(const TitleReview& row)
        :file(row.file),revision(row.revision),key(row.key),path(row.path) {}
    bool matches(const TitleReview& row) const {
        return file && file==row.file && revision==row.revision && key==row.key && path==row.path;
    }
};
enum class Choice { Confirm, Reject, Defer, Reconsider };
bool videoName(const fs::path&);
Evidence parseTitle(const fs::path&);
bool applyNumbering(Evidence&,const Text&);
Lookup requestFor(const Evidence&,const Text& search={});
void assess(TitleReview&,const Settings&);
using Provider=std::function<Matches(const Lookup&)>;
struct Response { unsigned status=0; Text body; unsigned retryAfter=0; };
using Request=std::function<Response(const Text& host,const Text& path,const Text& headers,const Text& body)>;
using Wait=std::function<bool(unsigned seconds)>;
Provider metadataProvider(Request,Text movieKey,Text tvKey,Wait);
Provider onlineProvider(Wait);
Text posterPath(const Candidate&);
std::vector<unsigned char> posterPixels(const Candidate&);
}
