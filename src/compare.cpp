#include "compare.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace mop {
Text Comparison::key() const {
    auto stamp=[](const Copy& c) {
        return c.key+L"/"+std::to_wstring(c.file)+L"/"+std::to_wstring(c.revision);
    };
    auto x=stamp(a),y=stamp(b);
    return L"pair/"+std::min(x,y)+L"|"+std::max(x,y);
}

Text copyConflict(const Copy& a,const Copy& b) {
    if (a.conflict || b.conflict) return L"Identification needs review";
    if (!a.verified.empty() && !b.verified.empty() &&
        (a.provider!=b.provider || a.providerId!=b.providerId || a.verified!=b.verified))
        return L"Conflicting identifications";
    auto x=parseTitle(a.path),y=parseTitle(b.path);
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
void match(const Sample& a,const Sample& b,const Settings& s,std::vector<Comparison>& out) {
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
    if (best<16 || !(mask&0xff00) || !(mask&0xff0000)) return;
    bool order=false;
    std::set<int> unique;
    Text gaps,examples;
    int mismatches=0;
    for (int i=0;i<frameCount;++i) {
        if (mask&(1u<<i)) {
            unique.insert(a.keys[i]);
            if (examples.empty() || i==15 || i==24)
                examples+=std::to_wstring((2*i+1)*a.v.milliseconds/64000)+L"s ";
        } else {
            ++mismatches;
            gaps+=std::to_wstring((2*i+1)*a.v.milliseconds/64000)+L"s ";
            if (a.keys[i]>=0) for (int j=0;j<frameCount;++j)
                if (b.keys[j]>=0 && std::abs(j-i-offset)>1 && difference(a.v,i,b.v,j)<=3) order=true;
        }
    }
    if (unique.size()<8) return; // Repeated intros, static scenes and logos.
    int score=100-(100*mismatches+31)/32-error/best;
    if (offset || delta>std::max(500LL,shorter/1000) || error>best) score=std::min(score,98);
    auto minimum=[&](const wchar_t* k){return std::stoi(s.values.at(k));};
    if (score<minimum(L"possible")) return;
    Comparison p;
    p.a=a.copy; p.b=b.copy;
    p.score=score; p.reordered=order;
    auto conflict=copyConflict(p.a,p.b);
    if (order) conflict+=L" Scene order may differ";
    p.blocked=!conflict.empty();
    p.band=p.blocked?L"Review required":score>=minimum(L"high")?L"High confidence":
           score>=minimum(L"probable")?L"Probable duplicate":L"Possible duplicate";
    p.evidence=std::to_wstring(score)+L"% · "+std::to_wstring(best)+L"/32 matched · runtime Δ "+
        std::to_wstring(delta)+L" ms · offset "+std::to_wstring(offset)+L" samples";
    p.evidence+=Text(L" · Opening ")+((mask&3)==3?L"matches":L"check")+
        L" · Ending "+((mask>>30)==3?L"matches":L"check")+L" · Examples A "+examples+
        L" · Unmatched A "+(gaps.empty()?L"none":gaps);
    out.push_back(std::move(p));
}
}

std::vector<Comparison> visualPairs(const std::vector<Copy>& copies,const std::map<Text,Visual>& cache,
                                    const Settings& s,const Canceled& stop) {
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
        auto title=c.verified.empty()?parsed.title:c.verified;
        if (!title.empty()) {
            auto& bucket=titles[title+L"/"+parsed.numbering()];
            if (bucket.size()<128) {
                for (auto index:bucket) votes[index]+=2;
                bucket.push_back(samples.size());
            }
        }
        for (auto [index,count]:votes) if (count>=2 && samples[index].copy.physical!=c.physical)
            match(samples[index],item,s,result);
        samples.push_back(item);
    }
    return result;
}
}
