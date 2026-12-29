#include "preflight.h"
#include <roapi.h>
#define _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <limits>

namespace mop {
namespace {
using namespace winrt::Windows::Data::Json;
using Bytes=unsigned long long;
constexpr Bytes MiB=1024*1024;
constexpr Bytes maximum=std::numeric_limits<Bytes>::max();
void note(EncodePreview& p,const Text& text) { p.checks+=L"\r\n"+text; }
Text clockText(long long ms) {
    return std::to_wstring(ms/1000)+L"."+std::to_wstring(1000+ms%1000).substr(1)+L" s";
}
bool number(const std::string& field,double& n) {
    std::istringstream in(field);
    in.imbue(std::locale::classic());
    return (in>>n) && (in>>std::ws).eof() && std::isfinite(n) && std::abs(n)<1000000;
}
void findPreset(const JsonArray& list,const Text& name,JsonObject& match,int& count,int depth=0) {
    if (depth>12) throw std::runtime_error("preset nesting");
    for (auto item:list) {
        auto obj=item.GetObject();
        if (obj.GetNamedBoolean(L"Folder",false))
            findPreset(obj.GetNamedArray(L"ChildrenArray"),name,match,count,depth+1);
        else if (obj.GetNamedString(L"PresetName",L"")==name) {match=obj;++count;}
    }
}
struct Apartment {
    HRESULT status=RoInitialize(RO_INIT_MULTITHREADED);
    ~Apartment() {if (SUCCEEDED(status)) RoUninitialize();}
};
}
Text readProfiles(const Settings& s) {
    auto path=fs::path(s.values.at(L"presetFile"));
    if (!s.on(L"dry") || !path.is_absolute() || _wcsicmp(path.extension().c_str(),L".json")) return {};
    auto attr=GetFileAttributesW(path.c_str());
    if (attr==INVALID_FILE_ATTRIBUTES || (attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))) return {};
    std::error_code ec;
    auto size=fs::file_size(path,ec);
    if (ec || !size || size>8*MiB) return {};
    std::ifstream input(path,std::ios::binary);
    std::string raw(size_t(size),0);
    if (!input.read(raw.data(),std::streamsize(size)) || input.peek()!=EOF) return {};
    if (raw.rfind("\xef\xbb\xbf",0)==0) raw.erase(0,3);
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,raw.data(),int(raw.size()),nullptr,0);
    if (!n || raw.find('\0')!=std::string::npos) return {};
    Text data(n,0);
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,raw.data(),int(raw.size()),data.data(),n);
    return data;
}

void checkProfile(const Text& json,const Clip& clip,const Settings& settings,EncodePreview& p) {
    if (!settings.on(L"dry") || !p.encode) return;
    if (json.empty()) {p.hold(L"Preset export unavailable. Select readable UTF-8 JSON in Settings.");return;}
    Apartment apartment;
    try {
        // Keep the factory local to this apartment. A preflight worker may exit
        // between requests, so a cached factory may outlive its apartment.
        winrt::check_hresult(apartment.status);
        IJsonObjectStatics factory{nullptr};
        winrt::hstring className{L"Windows.Data.Json.JsonObject"};
        winrt::check_hresult(RoGetActivationFactory(static_cast<HSTRING>(winrt::get_abi(className)),
            winrt::guid_of<IJsonObjectStatics>(),winrt::put_abi(factory)));
        auto root=factory.Parse(json);
        JsonObject obj{nullptr};
        int count=0;
        findPreset(root.GetNamedArray(L"PresetList"),p.preset,obj,count);
        if (count!=1) {p.hold(count?L"Duplicate preset name in export.":L"Selected preset absent from export.");return;}
        auto issues=p.review.size();
        auto encoder=obj.GetNamedString(L"VideoEncoder");
        bool hardware=encoder==L"qsv_h264" || encoder==L"nvenc_h264" || encoder==L"vce_h264";
        if (encoder!=L"x264" && !(hardware && settings.on(L"hardware")))
            p.hold(L"Require H.264 with an allowed encoder.");
        if (hardware) p.hold(L"Hardware encoder availability requires confirmation.");
        if (obj.GetNamedString(L"VideoLevel")!=L"4.1") p.hold(L"Preset must specify H.264 Level 4.1.");
        if (obj.GetNamedString(L"FileFormat")!=(p.mkv?L"av_mkv":L"av_mp4"))
            p.hold(L"Preset container differs from the planned wrapper.");
        int w=p.limit720?1280:1920,h=p.limit720?720:1080;
        if (obj.GetNamedNumber(L"PictureWidth")!=w || obj.GetNamedNumber(L"PictureHeight")!=h)
            p.hold(L"Preset dimensions differ from the selected resolution limit.");
        if (obj.GetNamedBoolean(L"PictureAllowUpscaling",true) || obj.GetNamedNumber(L"PictureForceWidth",0)!=0 ||
            obj.GetNamedNumber(L"PictureForceHeight",0)!=0)
            p.hold(L"Preset permits upscaling or forced dimensions.");
        if (clip.quality.height<=576 && (obj.GetNamedNumber(L"PictureCropMode",-1)!=2 ||
            obj.GetNamedBoolean(L"PictureAutoCrop",false)))
            p.hold(L"Confirm SD dimensions are preserved without cropping.");
        if (obj.GetNamedString(L"SubtitleBurnBehavior",L"unknown")!=L"none" ||
            obj.GetNamedBoolean(L"SubtitleBurnBDSub",true) || obj.GetNamedBoolean(L"SubtitleBurnDVDSub",true) ||
            obj.GetNamedBoolean(L"SubtitleForeignAudioSearch",false))
            p.hold(L"Subtitle burn-in is enabled or cannot be excluded. Disable burning and foreign audio search.");
        double audioRate=0;
        if (p.sound.index>=0) {
            auto audio=obj.GetNamedArray(L"AudioList");
            if (audio.Size()!=1) p.hold(L"Confirm exactly one normal audio output in the preset.");
            else {
                auto codec=audio.GetObjectAt(0).GetNamedString(L"AudioEncoder");
                audioRate=audio.GetObjectAt(0).GetNamedNumber(L"AudioBitrate",0);
                if (!(audioRate>0 && audioRate<100000)) audioRate=0;
                if (codec!=L"av_aac" && codec!=L"aac" && codec!=L"ac3" && codec!=L"eac3" &&
                    !(p.mkv && (codec==L"opus" || codec==L"flac16" || codec==L"flac24")))
                    p.hold(L"Check audio encoder or passthrough fallback for the selected stream.");
            }
        }
        if (obj.GetNamedNumber(L"VideoQualityType",-1)==1) {
            double kbps=obj.GetNamedNumber(L"VideoAvgBitrate",0);
            if (kbps>0 && kbps<=1000000)
                p.estimate=std::max(p.estimate,Bytes(std::ceil((kbps+audioRate)*clip.duration/8.0)));
            else p.hold(L"Check preset video bitrate.");
        }
        note(p,p.review.size()==issues?L"Preset   Export checks passed":L"Preset   Review export settings");
    } catch (...) {p.hold(L"Invalid or incomplete HandBrake preset JSON. Check the export version and fields.");}
}

Timing analyzeTiming(const std::string& frames,const std::string& packets,const Clip& clip) {
    Timing t;
    std::istringstream rows(frames);
    std::string line,level;
    long long previous=-1;
    Fade fade{};
    bool inside=false;
    double minimum=256;
    bool malformed=false;
    while (std::getline(rows,line)) {
        auto pos=line.find("pts_time:");
        double time=0,luma=0;
        if (pos==std::string::npos || !number(line.substr(pos+9),time) ||
            !std::getline(rows,level) || level.rfind("lavfi.signalstats.YAVG=",0)!=0 ||
            !number(level.substr(level.find('=')+1),luma) || luma<0 || luma>255) {malformed=true;break;}
        auto at=std::llround(time*1000);
        if (at<=previous || at>clip.duration+250 || (previous<0 && at>250)) {malformed=true;break;}
        previous=at;
        if (luma<=22) {
            if (!inside) {fade={at,at,at};minimum=256;inside=true;}
            if (luma<minimum) {minimum=luma;fade.darkest=at;}
        } else if (inside) {
            fade.end=at;t.fades.push_back(fade);inside=false;
        }
    }
    t.complete=!malformed && previous>=0 && rows.eof() && std::abs(previous-clip.duration)<=250;
    if (inside && t.complete) {fade.end=clip.duration;t.fades.push_back(fade);}
    std::istringstream cues(packets);
    while (std::getline(cues,line)) {
        if (line.empty() || line=="\r") continue;
        std::istringstream row(line);
        std::string index,start,duration;
        double i=0,pts=0,length=0;
        if (!std::getline(row,index,',') || !number(index,i) || i<0 || i!=std::floor(i)) {
            t.cues.clear();break;
        }
        Cue cue{-1,-1};
        if (std::getline(row,start,',') && std::getline(row,duration,',') && number(start,pts) &&
            number(duration,length) && std::isfinite(clip.start) && std::abs(clip.start)<1000000) {
            cue.start=std::llround((pts-clip.start)*1000);
            cue.end=cue.start+std::llround(length*1000);
        }
        t.cues[int(i)].push_back(cue);
    }
    return t;
}

void checkTimeline(const Proposal& p,const Clip& clip,const Timing& t,EncodePreview& plan) {
    plan.endMs=clip.duration;
    if (!p.parts) return;
    if (!t.complete) {plan.hold(L"Incomplete frame timing. Check FFmpeg and review boundaries.");return;}
    note(plan,L"Black intervals   "+std::to_wstring(t.fades.size()));
    if (p.interval<1 || p.interval>p.parts || t.fades.size()!=size_t(p.parts+1)) {
        plan.hold(L"Unexpected number of fades. Review internal transitions.");return;
    }
    auto& first=t.fades[p.interval-1];
    auto& last=t.fades[p.interval];
    auto from=first.end-first.start>=500?first.end-500:first.darkest;
    auto to=last.end-last.start>=500?last.start+500:last.darkest;
    if (from<0 || to>clip.duration || from>=to || first.end>=last.start) {
        plan.hold(L"Invalid or overlapping cut interval.");return;
    }
    plan.startMs=from;plan.endMs=to;
    note(plan,L"Candidate cuts   "+clockText(from)+L" to "+clockText(to)+L" · duration "+clockText(to-from));
    if (p.parts==1) plan.hold(L"Check cold openings and scenes after credits before accepting cuts.");
}

void checkCues(const std::vector<Cue>& cues,long long duration,EncodePreview& p) {
    if (cues.empty()) {p.hold(L"No readable subtitle timestamps. Review synchronization.");return;}
    long long previous=-1;
    int included=0;
    for (auto& c:cues) {
        if (c.start<0 || c.end<=c.start || c.end>duration || c.start<previous) {
            p.hold(L"Missing, unordered or out-of-range subtitle timestamps.");return;
        }
        previous=c.start;
        if ((c.start<p.startMs && c.end>p.startMs) || (c.start<p.endMs && c.end>p.endMs)) {
            p.hold(L"Subtitle overlaps a proposed cut. Review timing.");return;
        }
        if (c.start>=p.startMs && c.end<=p.endMs) ++included;
    }
    if (!included) p.hold(L"No subtitle cues inside the planned interval.");
    else note(p,L"Subtitle timing   "+std::to_wstring(included)+(included==1?L" cue":L" cues")+L" within bounds. Confirm dialogue sync.");
}

void validatePreview(const Proposal& p,const Clip& clip,const Settings& s,const Text& profiles,
                     Timing& timing,EncodePreview& plan,const Canceled& stop) {
    if (!s.on(L"dry") || plan.operation.empty() || (stop && stop())) return;
    checkTimeline(p,clip,timing,plan);
    if (plan.sound.index>=0 && (plan.sound.channels<=0 || plan.sound.codec.empty()))
        plan.hold(L"Unknown source audio format.");
    if (plan.sound.durationMs && std::abs(plan.sound.durationMs-clip.duration)>1000)
        plan.hold(L"Audio and video lengths differ by over one second. Check synchronization.");
    if (plan.encode) checkProfile(profiles,clip,s,plan);
    else note(plan,L"Streams   H.264 within target dimensions and level. Verify player compatibility.");
    if (plan.sound.index>=0)
        note(plan,L"Audio   "+plan.sound.codec+(plan.encode?L" · use preset audio settings":L" · supported copy candidate"));
    for (auto& track:plan.captions) {
        if (track.codec!=L"ass" && track.codec!=L"ssa" && track.codec!=L"subrip" &&
            track.codec!=L"hdmv_pgs_subtitle" && track.codec!=L"dvd_subtitle")
            plan.hold(L"Verify selectable subtitle conversion for "+track.codec+L".");
        note(plan,L"Subtitle stream #"+std::to_wstring(track.index));
        checkCues(timing.cues[track.index],clip.duration,plan);
    }
    if (!plan.external.empty()) {
        Clip external;
        auto data=readCues(p.source,s,plan.external,stop);
        auto cues=analyzeTiming({},data,external);
        note(plan,L"External subtitles");
        checkCues(cues.cues[0],clip.duration,plan);
    }
    // Reserve at least the input size per output. Average bitrate can increase
    // the estimate. Constant quality cannot predict the final byte count.
    auto base=std::max(plan.estimate,Bytes(std::max(0LL,p.source.bytes)));
    std::error_code ec;
    if (!plan.external.empty()) {
        auto extra=fs::file_size(plan.external,ec);
        if (ec || extra>maximum-base) {plan.hold(L"Cannot estimate external subtitle size.");base=maximum;}
        else base+=extra;
    }
    plan.estimate=base>maximum-base/10?maximum:base+base/10;
    note(plan,L"Planning estimate   "+std::to_wstring(plan.estimate/MiB+(plan.estimate%MiB!=0))+L" MiB · actual size may vary");
}

void checkCapacity(const std::vector<EncodePreview*>& plans,Bytes available,Bytes reserve) {
    Bytes total=0;
    for (auto p:plans) total=p->estimate>maximum-total?maximum:total+p->estimate;
    bool low=available<=reserve || total==maximum || total>available-reserve;
    for (auto p:plans) {
        note(*p,L"Volume   "+std::to_wstring(available/MiB)+L" MiB available · "+
            std::to_wstring(total/MiB+(total%MiB!=0))+L" MiB queued · "+std::to_wstring(reserve/MiB)+L" MiB reserve");
        if (low) p->hold(L"Insufficient space for the queue and configured reserve.");
    }
}
void checkDestinations(std::map<Text,EncodePreview>& plans,const Settings& settings) {
    if (!settings.on(L"dry")) return;
    struct Volume {Bytes available=maximum;std::vector<EncodePreview*> jobs;};
    std::map<Text,Volume> groups;
    for (auto& [key,p]:plans) {
        if (p.output.empty() || !destinationIssue(p.output).empty()) continue;
        auto parent=fs::path(p.output).parent_path();
        std::error_code ec;
        while (!fs::exists(parent,ec) && !ec && parent.has_relative_path()) parent=parent.parent_path();
        wchar_t root[MAX_PATH]{},volume[MAX_PATH]{};
        if (ec || !fs::is_directory(parent,ec) || !GetVolumePathNameW(parent.c_str(),root,MAX_PATH)) {
            p.hold(L"Cannot determine output volume.");continue;
        }
        auto available=fs::space(parent,ec).available;
        if (ec) {p.hold(L"Cannot determine available space.");continue;}
        auto& group=groups[GetVolumeNameForVolumeMountPointW(root,volume,MAX_PATH)?Text(volume):locationIdentity(root)];
        group.available=std::min(group.available,Bytes(available));
        group.jobs.push_back(&p);
    }
    auto reserve=std::stoull(settings.values.at(L"EncodeGB"))*1024*MiB;
    for (auto& [id,group]:groups) checkCapacity(group.jobs,group.available,reserve);
}
}
