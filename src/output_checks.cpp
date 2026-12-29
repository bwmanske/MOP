#include "output_checks.h"
#include <cstdlib>
#include <cmath>

namespace mop {
Text decodedIssue(const DecodedOutput& data,long long durationMs,int episode,bool brief) {
    // Each fixture checked here is CFR at 10 frames/s. Container duration
    // can include trailing audio, so validate each decoded video interval.
    if (durationMs<=0 || durationMs%100 || data.frames.size()!=size_t(durationMs/100))
        return L"Incorrect decoded frame count";
    const auto origin=data.frames.front().start;
    if (std::abs(origin)>100) return L"Unexpected video start";
    for (size_t i=0;i<data.frames.size();++i) {
        const auto& frame=data.frames[i];
        auto expected=origin+static_cast<long long>(i)*100;
        if (std::abs(frame.start-expected)>3 || std::abs(frame.end-expected-100)>3)
            return L"Gap or unexpected duration in decoded video";
    }
    if (!episode) return {};
    if ((episode<1 || episode>3) || data.luma.size()!=data.frames.size())
        return L"Missing episode picture evidence";
    for (size_t i=0;i<data.luma.size();++i) {
        const bool black=brief?(i<2 || i+1==data.luma.size()):(i<5 || i+5>=data.luma.size());
        double target=black?16:(episode==1?126:episode==2?235:210);
        if (brief && black) target=i==0?16:20;
        // Two ordered scene markers inside the retained story interval.
        if (i>=35 && i<40) target=81;
        if (i>=45 && i<50) target=41;
        if (!std::isfinite(data.luma[i]) || std::abs(data.luma[i]-target)>5)
            return black?L"Incorrect black boundary":L"Wrong episode picture";
    }
    // Five central seconds of 400, 800 or 1200 Hz audio, two crossings per cycle.
    if (data.zeroCrossings.size()!=5) return L"Missing episode audio evidence";
    for (auto count:data.zeroCrossings)
        if (!std::isfinite(count) || std::abs(count-800*episode)>20) return L"Wrong episode audio";
    return {};
}
Text outputIssue(const OutputExpectation& expected,const Clip& clip,const std::map<Text,Text>& tags,
                 const CaptionTiming& timing,bool decoded,bool streamsPreserved) {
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
    if (clip.captions.size()!=expected.captions.size() || timing.size()!=expected.captions.size())
        return L"Unexpected subtitle count";
    for (size_t track=0;track<clip.captions.size();++track) {
        const auto& sub=clip.captions[track];
        const auto& want=expected.captions[track];
        const auto& cues=timing[track];
        if (sub.preferred!=want.preferred || sub.forcedDisposition!=want.forced ||
            sub.hearingImpairedDisposition!=want.hearingImpaired || sub.language!=L"eng" || sub.codec!=L"subrip")
            return L"Unexpected subtitle format, language or disposition";
        if (cues.empty() || cues.size()!=want.cues.size()) return L"Unexpected subtitle cue count";
        for (size_t i=0;i<cues.size();++i) {
            if (cues[i].start<0 || cues[i].end<=cues[i].start || cues[i].end>clip.duration ||
                std::abs(cues[i].start-want.cues[i].start)>100 ||
                std::abs(cues[i].end-want.cues[i].end)>100)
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
