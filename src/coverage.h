#pragma once
#include "compare.h"
#include <set>

namespace mop {
struct PlexPart {
    Text path,title,id,edition,section;
    int season=-1,episode=-1;
};
// Service payloads and exception strings cannot become display or activity text.
enum class PlexStatus {
    Credentials, Stopped, Authentication, Unavailable, Incomplete, Section, Page,
    Numbering, Series, Media, Parts, Path, NoLibraries, Connected, Checked, Local, Invalid
};
struct PlexSnapshot {
    bool complete=false;
    PlexStatus status=PlexStatus::Invalid;
    Text message() const;
    std::vector<PlexPart> parts;
    std::set<Text> sections;
    bool movies=false,shows=false;
};
using PlexGet=std::function<Response(const Text&)>;
PlexGet plexSession(PlexGet transport);
PlexGet plexConnection();
PlexSnapshot readPlex(const PlexGet&,const Canceled& stop={},bool test=false,const Wait& wait={});
bool refreshPlex(const PlexGet&,const PlexSnapshot&,bool dry,bool manual,const Canceled& cancel={});
struct MediaItem {
    Copy copy;
    Evidence evidence;
    Candidate title;
    int total=0;
};
struct Proposal {
    Copy source;
    Text group,identity,episode,status,detail,target,decision,block,proposed,draft,confidence,draftIssue;
    Text seriesName,releaseYear,editionName,episodeName,airYear,number,seasonFolder;
    int interval=0,parts=0;
    bool identified=false;
    bool alternate=false;
    bool eligible=false;
    Text key() const;
    bool matches(const Proposal&) const;
};
struct Coverage {
    std::vector<Proposal> rows;
    bool diskComplete=false,serverComplete=false,unrecognized=false;
    Text message;
};
Coverage reconcile(const std::vector<MediaItem>&,const std::vector<Comparison>&,
                   const PlexSnapshot&,bool diskComplete,const Settings&,const Canceled& stop={});
Text cleanMediaName(Text);
Text spelling(const Text&);
Text destinationIssue(const Text&);
}
