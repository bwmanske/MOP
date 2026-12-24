#include "compare.h"
#include <algorithm>
#include <tuple>

namespace mop {
bool Quality::operator==(const Quality& q) const {
    auto fields=[](const Quality& v) {
        return std::tie(v.width,v.height,v.detail,v.noise,v.blocks,v.frames,v.audio,v.englishSubs,v.forced,v.unknown,
                        v.bitrate,v.full,v.signs,v.audioCodec);
    };
    return fields(*this)==fields(q);
}

// Native pixels from a centered 128 x 96 crop. Separate sustained edges
// from high-frequency residuals in flat areas and 8-pixel boundary jumps.
void measurePicture(Quality& q,const std::string& gray) {
    if (gray.size()!=128*96) return;
    auto p=reinterpret_cast<const unsigned char*>(gray.data());
    int edges=0,noise=0,flat=0,grid=0,off=0,n=0,m=0,contrast=0;
    for (int y=1;y<95;++y) for (int x=1;x<127;++x) {
        int i=y*128+x;
        auto jump=[&](int k,int pos) {
            int d=std::abs(p[i]-p[i-k]);
            if (pos%8==0) { grid+=d; ++n; } else { off+=d; ++m; }
            if (d>=16 && d<=180 && std::abs(p[i+k]-p[i-k])>=d*3/4) edges+=d;
        };
        jump(1,x); jump(128,y);
        int dx=std::abs(p[i+1]-p[i-1]),dy=std::abs(p[i+128]-p[i-128]);
        contrast+=dx+dy;
        if (dx+dy<14) {
            noise+=std::abs(4*p[i]-p[i+1]-p[i-1]-p[i+128]-p[i-128]);
            ++flat;
        }
    }
    if (contrast<126*94*3) return;
    q.detail+=edges*100/(126*94*2);
    q.noise+=flat?noise*25/flat:0;
    q.blocks+=std::max(0,grid*100/n-off*100/m);
    ++q.frames;
}

Text qualityEvidence(const Copy& c) {
    auto& q=c.quality;
    if (!q.frames) return L"Insufficient picture samples";
    auto value=[&](int n){return std::to_wstring(n/q.frames);};
    return L"Detail "+value(q.detail)+L" · noise "+value(q.noise)+L" · blocking "+value(q.blocks)+
        L" · "+std::to_wstring(q.frames)+L" samples";
}
Text recommendation(const Comparison& p) {
    if (p.blocked || p.pending || p.reordered || p.gap || p.choice==L"Distinct" || !copyConflict(p.a,p.b).empty())
        return L"Review differences first. No quality ranking.";
    if (p.a.digest==p.b.digest) return L"Identical bytes. No quality upgrade.";
    if (!p.confirmed || p.a.held || p.b.held)
        return L"Check the edition and alignment before comparing quality.";
    auto a=p.a.quality,b=p.b.quality;
    if (a.frames<3 || b.frames<3) return L"Insufficient picture evidence. Analyze afresh or review manually.";
    for (auto q:{&a,&b}) {
        q->detail/=q->frames; q->noise/=q->frames; q->blocks/=q->frames;
    }
    if (a.unknown || b.unknown || !a.audio || !b.audio)
        return L"Review missing, unlabelled or non-English tracks and subtitle requirements.";
    auto better=[](const Quality& x,const Quality& y) {
        return x.detail>y.detail*1.15+15 && x.noise<=y.noise+60 && x.blocks<=y.blocks+60;
    };
    bool largerA=a.height>b.height && a.width>=b.width;
    bool largerB=b.height>a.height && b.width>=a.width;
    auto suspect=[](const Quality& x,const Quality& y) {
        return x.detail<y.detail*0.8 || x.detail<35;
    };
    if ((largerA && suspect(a,b)) || (largerB && suspect(b,a)))
        return L"Possible upscale or softer source. Inspect the larger copy at native resolution.";
    int picture=better(a,b)?1:better(b,a)?-1:0;
    int audio=a.audio>b.audio?1:b.audio>a.audio?-1:0;
    // The fallback audio tier groups different channel layouts together.
    if (!audio && a.audio>=200 && a.bitrate>0 && b.bitrate>0 &&
        !a.audioCodec.empty() && a.audioCodec==b.audioCodec)
        audio=a.bitrate>b.bitrate?1:b.bitrate>a.bitrate?-1:0;
    if (picture && audio && picture!=audio) return L"Picture and soundtrack favor different copies. Review both.";
    if (!picture && !audio) return L"No clear upgrade. Compare detail, noise and compression manually.";
    if (!picture && (std::abs(a.detail-b.detail)>40 || std::abs(a.blocks-b.blocks)>60 ||
                     std::abs(a.noise-b.noise)>60 || a.height!=b.height))
        return L"Soundtrack differs. Verify picture trade-offs before choosing.";
    bool first=(picture?picture:audio)>0;
    auto& pick=first?a:b;
    auto& other=first?b:a;
    // A signs-only track cannot establish coverage of an unclassified track.
    if ((pick.signs && !pick.full && other.englishSubs>other.signs) ||
        pick.forced<other.forced || pick.englishSubs<other.englishSubs ||
        pick.full<other.full || pick.signs<other.signs)
        return L"Potential subtitle loss. Check required English and forced tracks.";
    Text reason=picture?L"stronger picture detail without a large noise or blocking penalty":L"preferred English soundtrack";
    if (picture && audio) reason+=L" and preferred English audio";
    Text result=first?L"Consider A":L"Consider B";
    return result+((first?p.b:p.a).role==L"Plex"?L" as a potential Plex upgrade":L"")+L" — "+reason+L".";
}
}
