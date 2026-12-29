#pragma once
#include "coverage.h"
#include "playback.h"

namespace mop {
bool recognizedLanguage(const Text&);
struct PreviewOptions {
    bool anime=false, cartoon=false, silent=false, foreign=false;
    Text original;
};
struct EncodePreview {
    Text output,operation,preset,audio,subtitles,timeline,metadata,review;
    Text checks,external;
    std::vector<StreamInfo> captions;
    StreamInfo sound;
    int defaultCaption=-1; // Embedded source index. External selections are separate.
    bool encode=false,limit720=false,mkv=false;
    bool intervalKnown=false,estimateIncomplete=false;
    long long startMs=0,endMs=0;
    unsigned long long estimate=0;
    void hold(const Text&);
};
EncodePreview planEncode(const Proposal&,const Clip&,const Settings&,const PreviewOptions&,bool grouped);
struct PreviewJob {
    Text key,source,stage,output,summary,review;
    PreviewOptions options;
};
struct PreviewQueue {
    bool paused=false;
    std::vector<PreviewJob> jobs;
};
enum class QueueAction { Pause, Resume, Earlier, Later, First, Remove, Options };
}
