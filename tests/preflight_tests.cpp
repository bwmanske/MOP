#include "storage.h"
#include "preflight.h"
#include <iostream>
#include <fstream>
using namespace mop;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("Failure at line "+std::to_string(__LINE__)); } while (false)
namespace {
const Text profile=LR"({"PresetList":[{"Folder":true,"ChildrenArray":[{
    "PresetName":"Test-720","FileFormat":"av_mp4","VideoEncoder":"x264","VideoLevel":"4.1",
    "VideoQualityType":1,"VideoAvgBitrate":2000,"PictureWidth":1280,"PictureHeight":720,
    "PictureAllowUpscaling":false,"PictureCropMode":2,"SubtitleBurnBehavior":"none",
    "SubtitleBurnBDSub":false,"SubtitleBurnDVDSub":false,"SubtitleForeignAudioSearch":false,
    "AudioList":[{"AudioEncoder":"av_aac"}]}]}]})";
void profiles() {
    auto s=defaults();
    Clip clip;clip.duration=120000;clip.quality.height=480;
    auto validate=[&](Text json) {
        EncodePreview p;p.preset=L"Test-720";p.encode=p.limit720=true;p.sound.index=1;
        checkProfile(json,clip,s,p);
        return p;
    };
    auto ok=validate(profile);
    CHECK(ok.review.empty() && ok.estimate==30000000 && ok.checks.find(L"passed")!=Text::npos);
    for (auto [a,b]:std::map<Text,Text>{{L"av_mp4",L"av_mkv"},{L"x264",L"x265"},{L"4.1",L"5.1"},
        {L"Test-720",L"Missing"},{L"1280",L"1920"},{L"none",L"foreign"},{L"av_aac",L"copy"},
        {L"SubtitleBurnDVDSub\":false",L"SubtitleBurnDVDSub\":true"},
        {L"PictureAllowUpscaling\":false",L"PictureAllowUpscaling\":true"}}) {
        Text bad=profile;
        bad.replace(bad.find(a),a.size(),b);
        CHECK(!validate(bad).review.empty());
    }
    CHECK(!validate(L"{}").review.empty() && !validate(L"invalid").review.empty());
    CHECK(validate(LR"({"PresetList":[{"PresetName":"Test-720"},{"PresetName":"Test-720"}]})").review.find(L"Duplicate")!=Text::npos);
    s.values[L"dry"]=L"0";
    CHECK(validate(profile).checks.empty() && readProfiles(s).empty());
}
void compatibility() {
    auto s=defaults();
    s.values[L"Encode"]=(fs::current_path()/L"PreviewOnly").wstring();
    Proposal p;p.seriesName=L"Island";p.releaseYear=L"2010";
    p.source.path=(fs::current_path()/L"Island.mp4").wstring();
    auto clip=streamDetails(
        "stream|index=0|codec_type=video|codec_name=h264|level=41|pix_fmt=yuv420p|width=1280|height=720\n"
        "stream|index=1|codec_type=audio|codec_name=aac|channels=2|tag:language=eng|duration=88\n"
        "format|format_name=mov,mp4|tag:major_brand=isom|duration=90\n",100000);
    auto preview=planEncode(p,clip,s,{},false);
    CHECK(!preview.encode && preview.operation.find(L"Pass through")==0);
    Timing timing;
    validatePreview(p,clip,s,{},timing,preview,{});
    CHECK(preview.review.find(L"lengths differ")!=Text::npos);
    clip.sound[0].codec=L"pcm_s16le";
    CHECK(planEncode(p,clip,s,{},false).encode);
    clip.sound[0].codec=L"aac";clip.pixels=L"yuv420p10le";
    CHECK(planEncode(p,clip,s,{},false).encode);
    clip.pixels=L"yuv420p";clip.level=51;
    CHECK(planEncode(p,clip,s,{},false).encode);
}
void times() {
    Clip clip;clip.duration=6000;clip.start=1;
    std::string frames;
    for (int i=0;i<60;++i) {
        int luma=(i>=4 && i<12) || (i>=46 && i<54)?16:i==25?18:i==26?14:120;
        frames+="frame:"+std::to_string(i)+" pts_time:"+std::to_string(i/10.0)+"\nlavfi.signalstats.YAVG="+std::to_string(luma)+"\n";
    }
    auto t=analyzeTiming(frames,"2,1.900,0.400\n2,4.200,1.000\n",clip);
    CHECK(t.complete && t.fades.size()==3 && t.cues[2].front().start==900);
    Proposal p;p.parts=2;p.interval=1;
    EncodePreview first,second;
    checkTimeline(p,clip,t,first);
    CHECK(first.startMs==700 && first.endMs==2600);
    p.interval=2;
    checkTimeline(p,clip,t,second);
    CHECK(second.startMs==2600 && second.endMs==5100);
    checkCues(t.cues[2],clip.duration,second);
    CHECK(second.review.empty());
    for (auto cue:std::vector<Cue>{{2300,2800},{4900,5500},{5400,5600},{-1,2},{4200,4200},{3000,6100}}) {
        auto copy=second;
        checkCues({cue},clip.duration,copy);
        CHECK(!copy.review.empty());
    }
    checkCues({},clip.duration,second);
    CHECK(!second.review.empty());
    p.parts=p.interval=1;
    EncodePreview single;
    checkTimeline(p,clip,t,single);
    CHECK(single.review.find(L"Unexpected")!=Text::npos);
    t.fades.erase(t.fades.begin()+1);
    single={};checkTimeline(p,clip,t,single);
    CHECK(single.startMs==700 && single.endMs==5100 && single.review.find(L"cold")!=Text::npos);
    CHECK(!analyzeTiming("frame:0 pts_time:0\nlavfi.signalstats.YAVG=12\n","",clip).complete);
}
void space() {
    EncodePreview a,b;a.estimate=400;b.estimate=600;
    checkCapacity({&a,&b},1100,100);
    CHECK(a.review.empty() && b.review.empty());
    checkCapacity({&a,&b},1099,100);
    CHECK(!a.review.empty() && !b.review.empty());
    a.review.clear();a.estimate=~0ULL;
    checkCapacity({&a,&b},~0ULL,0);
    CHECK(!a.review.empty());
}
void generated() {
    wchar_t path[1024]{};
    if (!GetEnvironmentVariableW(L"MOP_PHASE10_FFMPEG",path,1024)) return;
    auto s=defaults();s.values[L"FFmpeg"]=path;
    CHECK(GetEnvironmentVariableW(L"MOP_SYNTHETIC_PROBE",path,1024));
    s.values[L"FFprobe"]=path;
    auto root=fs::current_path()/(L"timing-"+std::to_wstring(GetTickCount64()));
    auto src=root/L"In";
    CHECK(fs::create_directory(root) && fs::create_directory(src));
    auto file=src/L"Island (2020).mkv";
    fs::copy_file(fs::current_path()/L"synthetic.mkv",file);
    fs::last_write_time(file,fs::file_time_type::clock::now()-std::chrono::hours(2));
    auto sidecar=src/L"Island (2020).eng.srt";
    std::ofstream(sidecar)<<"1\n00:00:20,000 --> 00:00:21,000\nTest\n\n";
    auto originalTime=fs::last_write_time(sidecar);
    auto json=root/L"presets.json";
    std::ofstream out(json,std::ios::binary);
    for (auto c:profile) out.put(char(c));
    out.close();
    s.values[L"presetFile"]=json.wstring();s.values[L"720p"]=L"Test-720";
    s.values[L"data"]=(root/L"db").wstring();s.values[L"Encode"]=(root/L"Out").wstring();
    s.values[L"Movie"]=(root/L"Stage").wstring();
    s.sources.push_back(rootDefaults(true));s.sources.front()[L"path"]=src.wstring();
    s.plex.push_back(rootDefaults(false));s.plex.front()[L"path"]=(root/L"Plex").wstring();
    fs::create_directory(root/L"Plex");
    {
        Storage db(s);db.open();ScanControl scan;db.scan(s,ScanMode::Full,-1,scan);
        db.identify(s,[](const Lookup&) {
            Matches r;Candidate c;c.title=L"Island";c.year=L"2020";c.provider=L"TMDB";c.id=L"3";
            r.items.push_back(c);return r;
        });
        PlexSnapshot server;server.complete=server.movies=true;
        auto row=db.coverage(server).rows.at(0);
        db.savePlans(server,{row},false);
        db.preflight();
        auto job=db.previews().jobs.at(0);
        CHECK(!db.pendingTransfers() && db.events(0,1,true).at(0).action==L"Encoding preflight");
        CHECK(job.summary.find(L"Export checks passed")!=Text::npos && job.summary.find(L"MiB queued")!=Text::npos);
        auto clip=probeVideo(row.source,s,{});
        auto frames=readLuma(row.source,s,{});
        auto packets=readCues(row.source,s,sidecar.wstring(),{});
        auto timing=analyzeTiming(frames,packets,clip);
        CHECK(timing.complete && timing.fades.size()==3 && timing.cues[0].size()==1);
        row.parts=row.interval=2;
        PreviewOptions opt;opt.foreign=true;
        auto plan=planEncode(row,clip,s,opt,false);
        validatePreview(row,clip,s,readProfiles(s),timing,plan,{});
        CHECK(std::abs(plan.startMs-17500)<150 && std::abs(plan.endMs-32500)<150);
        CHECK(plan.checks.find(L"1 cue within bounds")!=Text::npos);
        CHECK(fs::last_write_time(sidecar)==originalTime);
        CHECK(readProfiles(s)==profile);
        CHECK(readLuma(row.source,s,[]{return true;}).empty());
        CHECK(currentVideo(row.source) && !fs::exists(root/L"Out") && !fs::exists(root/L"Stage"));
        s.values[L"dry"]=L"0";
        CHECK(readLuma(row.source,s,{}).empty() && readCues(row.source,s,sidecar.wstring(),{}).empty());
    }
    CHECK(root.parent_path()==fs::current_path() && root.filename().wstring().find(L"timing-")==0);
    fs::remove_all(root);
}
}
int main() try {
    profiles();compatibility();times();space();generated();
    return 0;
} catch (const StorageError& e) {std::wcerr<<e.message;return 1;}
catch (const std::exception& e) {std::cerr<<e.what();return 1;}
