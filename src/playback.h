#pragma once
#include "compare.h"
#include <optional>

namespace mop {
struct StreamInfo {
    int index=-1,channels=0;
    long long bitrate=0;
    Text language,codec,layout;
    bool excluded=false,forced=false,full=false,signs=false,sdh=false;
    bool preferred=false,original=false,ambiguous=false;
    long long durationMs=0;
    std::optional<long long> startMs;
    int sampleRate=0;
    // Preserve container flags separately from title-based classification.
    bool forcedDisposition=false,hearingImpairedDisposition=false;
};
struct Clip {
    long long duration=0;
    double start=0;
    std::optional<long long> videoStartMs;
    Text tracks;
    bool audio=false;
    Quality quality;
    int fpsMilli=0;
    Text codec,container,pixels;
    int level=0,videos=0;
    bool burnInHint=false;
    std::vector<StreamInfo> sound,captions;
};
constexpr int previewWidth=480,previewHeight=270,previewRate=24;
constexpr size_t pictureBytes=previewWidth*previewHeight*3;
struct Segment {
    std::string frames,pcm;
    long long timestamp=0;
};
struct Timeline {
    long long at[2]{},length[2]{},offset=0;
    bool linked=true;
    int audio=0;
    void seek(int side,long long ms);
    void align(long long shift);
    long long remaining() const;
};
bool currentVideo(const Copy&);
Text probeArguments(const Copy&);
Clip streamDetails(const std::string&,long long bytes);
Clip probeVideo(const Copy&,const Settings&,const Canceled&);
Segment decode(const Copy&,const Settings&,long long position,int milliseconds,bool audio,const Canceled&,const Clip* info=nullptr);
long long stepVideo(const Copy&,const Settings&,long long position,bool forward,const Canceled&,const Clip* info=nullptr);
bool openVideo(HWND,const Copy&,const Settings&,bool folder);
HWND preview(HWND owner,const Comparison&,const Settings&,std::function<bool(PairChoice)> choose,HWND previous=nullptr);
}
