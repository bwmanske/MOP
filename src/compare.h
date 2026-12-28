#pragma once
#include "identity.h"
#include "scan.h"
#include <atomic>

namespace mop {
struct Quality {
    int width=0,height=0,detail=0,noise=0,blocks=0,frames=0;
    int audio=0,englishSubs=0,forced=0,unknown=0;
    int bitrate=0,full=0,signs=0;
    Text audioCodec{};
    bool operator==(const Quality& other) const;
};
void measurePicture(Quality&,const std::string& gray);
struct Copy {
    long long file=0, revision=0, bytes=0;
    Text path, role, digest, physical, key, verified, provider, providerId;
    bool conflict=false,held=false,inherited=false;
    long long modified=0,changed=0;
    Text technical,root;
    Quality quality;
    Text numberingOverride{};
    Text stamp() const;
    bool unchanged(const Copy&) const;
};
struct Comparison {
    Copy a,b;
    Text band, evidence, choice;
    bool blocked=false;
    int score=0;
    bool reordered=false,runoff=false,confirmed=false,gap=false,pending=false;
    Text key() const;
};
enum class PairChoice { KeepA, KeepB, Distinct, Defer, Reset };
Text copyConflict(const Copy&,const Copy&);
Text recommendation(const Comparison&);
Text qualityEvidence(const Copy&);
struct Visual {
    long long milliseconds=0;
    Text technical,frames,dense{};
    Quality quality{};
    int fpsMilli=0;
};
struct Analysis {
    std::atomic<bool> pause{false},yielded{false};
    std::atomic<int> total{0},done{0},failed{0},incomplete{0},retried{0};
};
using Sampler=std::function<Visual(const Copy&,const Settings&,const Canceled&)>;
Visual sampleVideo(const Copy&,const Settings&,const Canceled&);
int denseCount(long long milliseconds);
void checkContinuity(Comparison&,const Text&,const Text&,long long,long long,const Settings&);
constexpr int denseSize=4*4*3;
using DenseReader=std::function<Text(const Text&)>;
std::vector<Comparison> visualPairs(const std::vector<Copy>&,const std::map<Text,Visual>&,
                                    const Settings&,const Canceled& stop={},const DenseReader& dense={});
constexpr int frameCount=32, planeSize=12*12, frameSize=3*planeSize;
}
