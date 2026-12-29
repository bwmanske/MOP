#pragma once
#include "preflight.h"

namespace mop {
// Evidence from the completed file. These checks never authorize a move.
struct ExpectedCaption {
    bool preferred,forced;
    std::vector<Cue> cues;
    bool hearingImpaired=false;
};
using CaptionTiming=std::vector<std::vector<Cue>>;
struct OutputExpectation {
    Text container,language;
    int width=0,height=0,channels=0;
    long long durationMs=0;
    bool encoded=false;
    std::map<Text,Text> tags;
    std::vector<ExpectedCaption> captions;
};
// Decoded frame and content evidence for the fixed 10 fps test fixtures.
struct DecodedOutput {
    std::vector<Cue> frames;
    std::vector<double> luma,zeroCrossings;
};
Text decodedIssue(const DecodedOutput&,long long durationMs,int episode,bool brief=false);
Text outputIssue(const OutputExpectation&,const Clip&,const std::map<Text,Text>& tags,
                 const CaptionTiming& timing,bool decoded,bool streamsPreserved);
}
