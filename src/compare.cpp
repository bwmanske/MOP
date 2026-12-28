#include "compare.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace mop {
Text Copy::stamp() const {
    return digest+L"/"+physical+L"/"+std::to_wstring(bytes)+L"/"+std::to_wstring(modified);
}
bool Copy::unchanged(const Copy& other) const {
    return changed==other.changed && file==other.file && revision==other.revision && stamp()==other.stamp() &&
        path==other.path && role==other.role && key==other.key && verified==other.verified &&
        provider==other.provider && providerId==other.providerId && inherited==other.inherited &&
        conflict==other.conflict && held==other.held && technical==other.technical && quality==other.quality && numberingOverride==other.numberingOverride;
}
Text Comparison::key() const {
    auto x=a.stamp(),y=b.stamp();
    return L"pair2/"+std::min(x,y)+L"|"+std::max(x,y);
}

int denseCount(long long milliseconds) {
    return int(std::clamp((milliseconds+2999)/3000,128LL,4096LL));
}

// The initial 32 positions retrieve candidates. Only a separate timeline
// check can qualify a visual result for the highest confidence band.
void checkContinuity(Comparison& p,const Text& a,const Text& b,long long ta,long long tb,const Settings& s) {
    int count=denseCount(ta);
    bool complete=ta>0 && ta==tb && ta<=count*3000LL && a.size()==size_t(count*denseSize) && b.size()==a.size();
    if (complete) for (int i=0;i<count;++i) {
        for (int k=0;k<denseSize;k+=16) {
            int error=0;
            for (int j=i*denseSize+k;j<i*denseSize+k+16;++j) error+=std::abs(a[j]-b[j]);
            if (error>16*6) {
                p.gap=p.blocked=true;
                p.evidence=L"Timeline differs near "+std::to_wstring((2*i+1)*ta/(2000*count))+L"s · "+p.evidence;
                complete=false;
                break;
            }
        }
        if (!complete) break;
    }
    p.confirmed=complete && !p.blocked && p.score>=99;
    const int high=std::stoi(s.values.at(L"high"));
    if (!p.confirmed) p.score=std::min(p.score,high-1);
    p.band=p.blocked?L"Review required":p.score>=high?L"High confidence":
        p.score>=std::stoi(s.values.at(L"probable"))?L"Probable duplicate":L"Possible duplicate";
}

Text copyConflict(const Copy& a,const Copy& b) {
    if (a.conflict || b.conflict) return L"Identification needs review";
    if (!a.verified.empty() && !b.verified.empty() &&
        (a.provider!=b.provider || a.providerId!=b.providerId || a.verified!=b.verified))
        return L"Conflicting identifications";
    auto x=parseTitle(a.path),y=parseTitle(b.path);
    if (!a.numberingOverride.empty()) applyNumbering(x,a.numberingOverride);
    if (!b.numberingOverride.empty()) applyNumbering(y,b.numberingOverride);
    if (x.ambiguous || y.ambiguous) return L"Ambiguous filename";
    if (x.edition!=y.edition) return L"Different edition labels";
    if (x.tv()!=y.tv() || x.season!=y.season || x.episodes!=y.episodes)
        return L"Different episode numbering or order";
    return {};
}

namespace {
// A low-detail frame (black, fades, flat cards) carries no positive vote.
int fingerprint(const Visual& v,int n) {
    auto p=v.frames.data()+n*frameSize;
    int cells[16]{},sum=0;
    for (int k=0;k<planeSize;++k) {
        int y=p[k]-256;
        cells[k/36*4+k%12/3]+=y;
        sum+=y;
    }
    int hash=0,variation=0;
    for (int c:cells) {
        hash=hash*2+(c*16>sum);
        variation+=std::abs(c*16-sum);
    }
    return variation<planeSize*16*10?-1:hash;
}
int difference(const Visual& a,int i,const Visual& b,int j) {
    // Require chroma agreement too. Colorized footage can retain the
    // luminance of a different edition almost exactly.
    int worst=0;
    for (int plane=0;plane<frameSize;plane+=planeSize) {
        int total=0;
        for (int k=plane;k<plane+planeSize;++k)
            total+=std::abs(a.frames[i*frameSize+k]-b.frames[j*frameSize+k]);
        worst=std::max(worst,(total+planeSize/2)/planeSize);
    }
    return worst;
}
using Keys=std::array<int,frameCount>;
struct Sample {
    const Copy& copy;
    const Visual& v;
    Keys keys{};
};
// A speed change can preserve almost all frames while shifting scene cuts
// relative to the sample grid. Only recover candidates for individual review.
int speedMatch(const Sample& first,const Sample& second,const DenseReader& dense) {
    auto& a=first.v.milliseconds<=second.v.milliseconds?first:second;
    auto& b=(&a==&first)?second:first;
    auto ta=a.v.milliseconds,tb=b.v.milliseconds;
    int fa=a.v.fpsMilli,fb=b.v.fpsMilli;
    if (ta<60000 || tb>86400000 || fb<1000 || fa>240000 || fa<=fb ||
        (tb-ta)*100<ta || (tb-ta)*10>ta) return 0;
    // Durations are in ms and rates in thousandths of a frame per second.
    if (std::abs(ta*fa-tb*fb)>ta*fa/1000) return 0;

    unsigned mask=0;
    std::set<int> patternsA,patternsB;
    int aligned=0;
    for (int i=0;i<frameCount;i++) {
        if (a.keys[i]<0 || b.keys[i]<0) continue;
        int error=difference(a.v,i,b.v,i);
        if (error>9) {
            // A strong match elsewhere can indicate a reordered edit.
            for (int j=0;j<frameCount;j++) {
                if (std::abs(j-i)<=1) continue;
                if ((b.keys[j]>=0 && difference(a.v,i,b.v,j)<=3) ||
                    (a.keys[j]>=0 && difference(b.v,i,a.v,j)<=3)) return 0;
            }
        }
        if (error>16) continue;
        ++aligned;
        mask|=1u<<(i/8);
        patternsA.insert(a.keys[i]); patternsB.insert(b.keys[i]);
    }
    if (aligned<16 || mask!=15 || patternsA.size()<8 || patternsB.size()<8) return 0;

    auto x=dense?dense(a.copy.digest):a.v.dense;
    auto y=dense?dense(b.copy.digest):b.v.dense;
    int n=denseCount(ta),m=denseCount(tb);
    if (x.size()!=size_t(n*denseSize) || y.size()!=size_t(m*denseSize)) return 0;

    int hits=0,run=0;
    for (int quarter=0;quarter<4;quarter++) {
        int start=n*quarter/4,end=n*(quarter+1)/4;
        int local=0;
        std::set<Text> scenes;
        for (int i=start;i<end;i++) {
            int center=(2*i+1)*m/(2*n);
            bool found=false;
            for (int j=std::max(0,center-1);j<=std::min(m-1,center+1);j++) {
                int worst=0;
                for (int plane=0;plane<denseSize;plane+=16) {
                    int error=0;
                    for (int k=plane;k<plane+16;k++)
                        error+=std::abs(x[i*denseSize+k]-y[j*denseSize+k]);
                    worst=std::max(worst,error);
                }
                if (worst<=16*16) { found=true; break; }
            }
            if (found) {
                ++local;
                run=0;
                scenes.insert(x.substr(i*denseSize,16));
            } else if (++run>6) return 0;
        }
        if (scenes.size()<8 || local*4<(end-start)*3) return 0;
        hits+=local;
    }
    int score=100*hits/n;
    return score>=85?std::min(score,94):0;
}
Text fps(int milli) {
    return std::to_wstring(milli/1000)+L"."+std::to_wstring(1000+milli%1000).substr(1);
}
void match(const Sample& a,const Sample& b,const Settings& s,std::vector<Comparison>& out,const DenseReader& dense) {
    auto shorter=std::min(a.v.milliseconds,b.v.milliseconds);
    auto delta=std::abs(a.v.milliseconds-b.v.milliseconds);
    if (shorter<=0 || delta>shorter/4) return;
    int best=0,offset=0,error=0;
    unsigned mask=0;
    for (int shift=-4;shift<=4;++shift) {
        int count=0,sum=0;
        unsigned hits=0;
        for (int i=0;i<frameCount;++i) {
            int j=i+shift;
            if (j<0 || j>=frameCount || a.keys[i]<0 || b.keys[j]<0) continue;
            int d=difference(a.v,i,b.v,j);
            if (d>9) continue;
            ++count; sum+=d; hits|=1u<<i;
        }
        if (count>best || (count==best && sum<error)) {
            mask=hits; offset=shift; best=count; error=sum;
        }
    }
    int speed=speedMatch(a,b,dense);
    if (speed) {
        Comparison p;
        p.a=a.copy; p.b=b.copy;
        p.blocked=!copyConflict(p.a,p.b).empty();
        p.score=speed;
        p.evidence=L"Speed-adjusted "+fps(a.v.fpsMilli)+L" vs "+fps(b.v.fpsMilli)+
            L" fps · runtime Δ "+std::to_wstring(delta)+L" ms · check edits and timing";
        checkContinuity(p,{},{},a.v.milliseconds,b.v.milliseconds,s);
        if (p.score>=std::stoi(s.values.at(L"possible"))) out.push_back(std::move(p));
        return;
    }
    if (best<16 || !(mask&0xff00) || !(mask&0xff0000)) return;
    bool order=false;
    std::set<int> unique;
    Text gaps,examples;
    int mismatches=0,flat=0;
    for (int i=0;i<frameCount;++i) {
        if (mask&(1u<<i)) {
            unique.insert(a.keys[i]);
            if (examples.empty() || i==15 || i==24)
                examples+=std::to_wstring((2*i+1)*a.v.milliseconds/64000)+L"s ";
        } else {
            ++mismatches;
            int aligned=i+offset;
            if (aligned>=0 && aligned<frameCount && (a.keys[i]<0 || b.keys[aligned]<0)) ++flat;
            gaps+=std::to_wstring((2*i+1)*a.v.milliseconds/64000)+L"s ";
            if (a.keys[i]>=0) for (int j=0;j<frameCount;++j)
                if (b.keys[j]>=0 && std::abs(j-i-offset)>1 && difference(a.v,i,b.v,j)<=3) order=true;
        }
    }
    if (unique.size()<8) return; // Repeated intros, static scenes and logos.
    int score=100-(100*mismatches+31)/32-error/best;
    // Low-detail positions are inconclusive. Recover review candidates only
    // when varied, aligned scenes span the program. Never confer proof.
    if (flat && !offset && !order && (mask&0xff) && (mask&0xff000000) &&
        delta<=std::max(500LL,shorter/1000)) {
        int usable=frameCount-flat;
        int adjusted=100*best/usable-error/best;
        score=std::max(score,std::min(94,adjusted));
    }
    if (offset || delta>std::max(500LL,shorter/1000) || error>best) score=std::min(score,98);
    auto minimum=[&](const wchar_t* k){return std::stoi(s.values.at(k));};
    if (score<minimum(L"possible")) return;
    Comparison p;
    p.a=a.copy; p.b=b.copy;
    p.score=score; p.reordered=order;
    auto conflict=copyConflict(p.a,p.b);
    if (order) conflict+=L" Scene order may differ";
    p.blocked=!conflict.empty();
    p.evidence=std::to_wstring(best)+L"/32 matched · runtime Δ "+
        std::to_wstring(delta)+L" ms · offset "+std::to_wstring(offset)+L" samples";
    if (flat) p.evidence+=L" · "+std::to_wstring(flat)+L" low-detail positions";
    p.evidence+=Text(L" · Opening ")+((mask&3)==3?L"matches":L"check")+
        L" · Ending "+((mask>>30)==3?L"matches":L"check")+L" · Examples A "+examples+
        L" · Unmatched A "+(gaps.empty()?L"none":gaps);
    checkContinuity(p,dense?dense(p.a.digest):a.v.dense,dense?dense(p.b.digest):b.v.dense,a.v.milliseconds,b.v.milliseconds,s);
    if (p.score>=minimum(L"possible")) out.push_back(std::move(p));
}
}

std::vector<Comparison> visualPairs(const std::vector<Copy>& copies,const std::map<Text,Visual>& cache,
                                    const Settings& s,const Canceled& stop,const DenseReader& dense) {
    std::vector<Comparison> result;
    std::vector<Sample> samples;
    std::map<int,std::vector<size_t>> buckets;
    std::map<Text,std::vector<size_t>> titles;
    std::set<Text> seen;
    for (auto& c:copies) {
        if (stop && stop()) break;
        auto it=cache.find(c.digest);
        if (it==cache.end() || it->second.frames.size()!=frameCount*frameSize || !seen.insert(c.digest).second) continue;
        Sample item{c,it->second};
        std::set<int> hashes;
        for (int i=0;i<frameCount;++i) {
            auto key=item.keys[i]=fingerprint(item.v,i);
            if (key>=0 && i>=4 && i<28) hashes.insert(key);
        }
        if (hashes.size()<6) continue;
        std::map<size_t,int> votes;
        for (auto key:hashes) {
            auto& bucket=buckets[key];
            if (bucket.size()<256) {
                for (auto index:bucket) ++votes[index];
                bucket.push_back(samples.size());
            }
        }
        auto parsed=parseTitle(c.path);
        if (!c.numberingOverride.empty()) applyNumbering(parsed,c.numberingOverride);
        auto title=c.verified.empty()?parsed.title:c.verified;
        if (!title.empty()) {
            auto& bucket=titles[title+L"/"+parsed.numbering()];
            if (bucket.size()<128) {
                for (auto index:bucket) votes[index]+=2;
                bucket.push_back(samples.size());
            }
        }
        for (auto [index,count]:votes) if (count>=2 && samples[index].copy.physical!=c.physical)
            match(samples[index],item,s,result,dense);
        samples.push_back(item);
    }
    return result;
}
}
