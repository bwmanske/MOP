#pragma once
#include "encoding.h"

namespace mop {
struct Fade {
    long long start,end,darkest;
};
struct Cue {
    long long start,end;
};
struct Timing {
    std::vector<Fade> fades;
    std::map<int,std::vector<Cue>> cues;
    bool complete=false,discontinuity=false;
};
std::string readLuma(const Copy&,const Settings&,const Canceled&);
std::string readCues(const Copy&,const Settings&,const Text& external,const Canceled&);
Timing analyzeTiming(const std::string& frames,const std::string& packets,const Clip&);
void checkTimeline(const Proposal&,const Clip&,const Timing&,EncodePreview&);
void checkCues(const std::vector<Cue>&,long long duration,EncodePreview&);
void checkProfile(const Text& json,const Clip&,const Settings&,EncodePreview&);
Text readProfiles(const Settings&);
void validatePreview(const Proposal&,const Clip&,const Settings&,const Text& profiles,
                     Timing&,EncodePreview&,const Canceled&);
void checkCapacity(const std::vector<EncodePreview*>& plans,unsigned long long available,unsigned long long reserve);
void checkDestinations(std::map<Text,EncodePreview>&,const Settings&);
}
