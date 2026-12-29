#include "output_checks.h"
#include <cstdlib>

namespace mop {
Text outputIssue(const OutputExpectation& expected,const Clip& clip,const std::map<Text,Text>& tags,
                 const std::vector<Cue>& cues,bool decoded,bool streamsPreserved) {
    if (!decoded) return L"Full audio/video decode failed";
    if (!expected.encoded && !streamsPreserved) return L"Stream copy changed packet contents";
    if (clip.container!=expected.container || clip.videos!=1 || clip.codec!=L"h264" ||
        clip.pixels!=L"yuv420p" || clip.level<=0 || clip.level>41 || (expected.encoded && clip.level!=41))
        return L"Unexpected wrapper or video format";
    if (clip.quality.width!=expected.width || clip.quality.height!=expected.height)
        return L"Unexpected dimensions";
    if (expected.durationMs<=0 || std::abs(clip.duration-expected.durationMs)>250)
        return L"Unexpected edited duration";
    if (clip.sound.size()!=1) return L"Expected one soundtrack";
    const auto& audio=clip.sound.front();
    if (audio.excluded || audio.codec!=L"aac" || audio.channels!=expected.channels ||
        audio.language!=expected.language || !audio.preferred || audio.sampleRate<=0)
        return L"Unexpected soundtrack";
    if (!audio.startMs || !clip.videoStartMs || std::abs(*audio.startMs-*clip.videoStartMs)>100 ||
        (!audio.durationMs || std::abs(audio.durationMs-expected.durationMs)>250))
        return L"Check soundtrack timing";
    if (clip.captions.size()!=size_t(!expected.forcedEnglish.empty()) || cues.size()!=expected.forcedEnglish.size())
        return L"Unexpected subtitle count";
    if (!clip.captions.empty()) {
        const auto& sub=clip.captions.front();
        if (!sub.preferred || !sub.forced || sub.language!=L"eng" || sub.codec!=L"subrip")
            return L"Missing selectable default forced English track";
        for (size_t i=0;i<cues.size();++i) {
            if (cues[i].start<0 || cues[i].end<=cues[i].start || cues[i].end>clip.duration ||
                std::abs(cues[i].start-expected.forcedEnglish[i].start)>100 ||
                std::abs(cues[i].end-expected.forcedEnglish[i].end)>100)
                return L"Incorrect subtitle timing";
        }
    }
    for (auto& [name,value]:expected.tags) {
        auto it=tags.find(name);
        if (it==tags.end() || it->second!=value) return L"Metadata mismatch in "+name;
    }
    return {};
}
}
