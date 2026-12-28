#include "storage.h"
#include <fstream>
#include <iostream>
using namespace mop;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("Failure at line "+std::to_string(__LINE__)); } while (false)

namespace {
void plans(const fs::path& root) {
    auto s=defaults();
    s.values[L"Encode"]=(root/L"outputs").wstring();
    for (auto key:{L"720p",L"720p-Subs",L"1080p",L"1080p-Subs"}) s.values[key]=Text(L"Profile-")+key;
    Proposal p;
    p.seriesName=L"River: Light";p.releaseYear=L"2018";p.source.path=(root/L"film.mkv").wstring();
    auto clip=streamDetails(
        "stream|index=0|codec_type=video|codec_name=hevc|width=3840|height=2160|level=150\n"
        "stream|index=1|codec_type=audio|codec_name=aac|channels=2|tag:language=eng\n"
        "stream|index=2|codec_type=audio|codec_name=ac3|channels=6|bit_rate=192000|tag:language=eng\n"
        "stream|index=3|codec_type=audio|codec_name=ac3|channels=6|bit_rate=640000|tag:language=eng\n"
        "stream|index=4|codec_type=audio|channels=6|tag:language=eng|tag:title=Commentary\n"
        "stream|index=5|codec_type=subtitle|codec_name=subrip|tag:language=eng|tag:title=Full Dialogue\n"
        "format|format_name=matroska,webm|duration=120.0\n",10000);
    PreviewOptions opt;
    bool group=false;
    auto plan=[&]{return planEncode(p,clip,s,opt,group);};
    auto a=plan();
    CHECK(a.audio.find(L"#3 ")==0 && a.subtitles==L"None" && a.preset==L"Profile-1080p");
    clip.sound[1].layout=L"6.0";clip.sound[2].layout=L"6.0";
    CHECK(plan().audio.find(L"#1 ")==0);
    clip.sound[1].layout=L"5.1(side)";clip.sound[2].layout=L"5.1";
    CHECK(plan().audio.find(L"#3 ")==0);
    clip.burnInHint=true;
    CHECK(plan().review.find(L"burned-in")!=Text::npos);
    clip.burnInHint=false;
    CHECK(a.output==(root/L"outputs/Movie/River- Light (2018).mp4").make_preferred().wstring());
    CHECK(a.operation.find(L"fit 1080p")!=Text::npos && !fs::exists(root/L"outputs"));
    p.editionName=L"Colorized";
    CHECK(plan().output==a.output && plan().metadata.find(L"Colorized")!=Text::npos);
    group=true;
    CHECK(plan().output==(root/L"outputs/Movie/River- Light (2018)/Other/Colorized - River- Light (2018).mp4").make_preferred().wstring());
    p.editionName.clear();
    CHECK(plan().output==(root/L"outputs/Movie/River- Light (2018)/River- Light (2018).mp4").make_preferred().wstring());
    group=false;
    auto sub=clip.captions.front();
    sub.index=6;sub.full=false;sub.forced=true;clip.captions.push_back(sub);
    CHECK(plan().subtitles.find(L"#6 ")==0 && plan().preset==L"Profile-1080p-Subs");
    opt.anime=true;
    sub.index=7;sub.signs=true;sub.forced=false;clip.captions.push_back(sub);
    CHECK(plan().subtitles.find(L"signs/songs (default)")!=Text::npos && plan().subtitles.find(L"#5 ")==0);
    clip.sound.resize(2);
    clip.sound[0].language=L"jpn";clip.sound[1].language=L"fra";opt.original=L"jpn";
    sub.index=8;sub.full=true;clip.captions.push_back(sub);
    CHECK(plan().audio.find(L"#1 ")==0 && plan().subtitles.find(L"dialogue signs/songs (default)")!=Text::npos);
    opt.anime=false;
    clip.captions.back().sdh=true;
    CHECK(plan().subtitles.find(L"#8 ")==Text::npos);
    clip.captions.erase(clip.captions.begin());
    CHECK(plan().subtitles.find(L"SDH (default)")!=Text::npos);
    clip.captions.pop_back();
    CHECK(plan().subtitles.find(L"missing")!=Text::npos);
    std::ofstream(root/L"film.eng.srt")<<"sample";
    CHECK(plan().review.find(L"full English")!=Text::npos && plan().subtitles.find(L"film.eng.srt")!=Text::npos);
    clip.captions.push_back(sub);
    CHECK(plan().subtitles.find(L"External")==Text::npos);
    clip.sound.clear();clip.captions.clear();
    CHECK(plan().review.find(L"silent")!=Text::npos);
    opt.silent=true;opt.cartoon=true;
    CHECK(plan().preset==L"Profile-720p" && plan().review.find(L"silent")==Text::npos);
    clip.quality.width=640;clip.quality.height=480;
    CHECK(plan().operation.find(L"preserve 640")!=Text::npos);
    clip.codec=L"h264";clip.level=41;
    CHECK(plan().operation.find(L"Remux")==0);
    p.source.path=(root/L"film.mp4").wstring();
    clip.container=L"mp4";
    CHECK(plan().operation.find(L"Pass through")==0);
    p.source.path=(root/L"film.mkv").wstring();
    clip.container=L"mkv";
    sub.full=false;sub.signs=false;sub.sdh=false;sub.forced=true;sub.preferred=true;
    clip.captions.push_back(sub);opt.silent=false;
    clip.sound.push_back({1,2,128000,L"eng",L"aac",L"stereo"});
    CHECK(plan().operation.find(L"Pass through")==0);
    clip.captions.front().preferred=false;
    CHECK(plan().operation.find(L"Remux")==0);
    clip.captions.clear();
    p.parts=3;p.interval=2;p.number=L"S00e02";p.seasonFolder=L"Specials";
    p.episodeName=L"High Tide";p.airYear=L"2021";
    CHECK(plan().output==(root/L"outputs/TV/River- Light (2018)/Specials/S00e02-High Tide.mp4").make_preferred().wstring());
    CHECK(plan().timeline.find(L"Fade 2 to 3")==0 && plan().metadata.find(L"2021")!=Text::npos);
    p.parts=1;
    CHECK(plan().timeline.find(L"cold opening")!=Text::npos);
    CHECK(!fs::exists(root/L"outputs"));
    auto output=fs::path(plan().output);
    fs::create_directories(output.parent_path());
    std::ofstream(output)<<"unchanged";
    CHECK(plan().review.find(L"exists")!=Text::npos && fs::file_size(output)==9);
    s.values[L"dry"]=L"0";
    CHECK(plan().output.empty());
}

void streamRegressions(const fs::path& root) {
    auto s=defaults();
    s.values[L"Encode"]=(root/L"preview-out").wstring();
    Proposal p;p.seriesName=L"Harbor";p.releaseYear=L"2010";
    p.source.path=(root/L"Harbor.mp4").wstring();
    PreviewOptions opt;
    auto check=[&](std::string tracks,std::string brand="isom") {
        auto clip=streamDetails("stream|index=0|codec_type=video|codec_name=h264|width=640|height=480|level=41\n"+
            tracks+"format|format_name=mov,mp4,m4a,3gp,3g2,mj2|tag:major_brand="+brand+"|duration=300\n",100000);
        return planEncode(p,clip,s,opt,false);
    };
    std::string normal="stream|index=1|codec_type=audio|codec_name=aac|channels=2|tag:language=eng\n";
    std::string dubbed="stream|index=1|codec_type=audio|codec_name=aac|channels=2|tag:language=jpn\n";
    for (auto title:{"English \\| Commentary","English \\| Audio Description","AD","Described video",
                     "Director \\\\\\| Comments","English \\|tag:language=fra\\| Commentary"}) {
        auto plan=check(normal+"stream|index=2|codec_type=audio|codec_name=ac3|channels=6|channel_layout=5.1|tag:language=eng|tag:title="+title+"\n");
        CHECK(plan.audio.find(L"#1 ")==0);
    }
    std::string sub="stream|index=2|codec_type=subtitle|codec_name=subrip|tag:language=eng|tag:title=";
    for (auto title:{"No Dialogue - Signs Only","Not Full Dialogue","Full Dialogue \\| Signs Only",
                     "SDH - Songs Only","Full Signs and Songs","Non-Dialogue","Full Dialogue Forced"}) {
        auto plan=check(dubbed+sub+title+"\n");
        CHECK(plan.subtitles.find(L"missing")!=Text::npos && plan.review.find(L"Conflicting")!=Text::npos);
    }
    CHECK(check(dubbed+sub+"Full Dialogue\n").subtitles.find(L"dialogue (default)")!=Text::npos);
    CHECK(check(dubbed+sub+"Signs Only\n").subtitles.find(L"missing")!=Text::npos);
    CHECK(recognizedLanguage(L"deu") && recognizedLanguage(L"es") && recognizedLanguage(L"jpn"));
    for (auto lang:{"xxx","zz","und","mul","zxx","1a","a",""}) {
        auto plan=check(normal+"stream|index=2|codec_type=audio|channels=6|tag:language="+lang+"\n");
        CHECK(plan.audio.find(L"#1 ")==0 && plan.review.find(L"Confirm audio language")!=Text::npos);
    }
    CHECK(check(normal+"stream|index=2|codec_type=subtitle|tag:language=xxx\n").review.find(L"subtitle language")!=Text::npos);
    opt.anime=true;opt.foreign=true;
    auto forced=normal+sub+"Forced\n";
    auto anime=check(forced);
    CHECK(anime.subtitles.find(L"#2 ")==0 && anime.subtitles.find(L"(default)")==Text::npos);
    CHECK(anime.review.find(L"Confirm forced")!=Text::npos && anime.review.find(L"Need English")==Text::npos);
    auto both=check(forced+"stream|index=3|codec_type=subtitle|tag:language=eng|tag:title=Signs and Songs\n");
    CHECK(both.subtitles.find(L"#2 ")==0 && both.subtitles.find(L"signs/songs (default)")!=Text::npos);
    CHECK(check(normal).subtitles.find(L"missing")!=Text::npos);
    opt.anime=false;
    CHECK(check(forced).subtitles.find(L"forced (default)")!=Text::npos);
    opt={};
    CHECK(check(normal).operation.find(L"Pass through")==0);
    for (auto brand:{"qt  ","3gp4","","unknown"})
        CHECK(check(normal,brand).operation.find(L"Remux")==0);
    p.source.path=(root/L"Harbor.mov").wstring();
    CHECK(check(normal).operation.find(L"Remux")==0 && check(normal,"qt  ").operation.find(L"Remux")==0);
    CHECK(!fs::exists(root/L"preview-out"));
}

// Include names, contents and modification times. Exclude the application database.
using MediaSnapshot=std::map<fs::path,std::pair<Text,fs::file_time_type>>;
MediaSnapshot snapshot(const fs::path& root) {
    MediaSnapshot files;
    for (auto name:{L"source",L"plex",L"stage",L"encode",L"quarantine"}) {
        auto folder=root/name;
        if (!fs::exists(folder)) continue;
        files[folder].second=fs::last_write_time(folder);
        for (auto& entry:fs::recursive_directory_iterator(folder)) {
            auto& item=files[entry.path()];
            item.second=entry.last_write_time();
            if (!entry.is_regular_file()) continue;
            Observation obs{};obs.size=entry.file_size();
            HANDLE file=CreateFileW(entry.path().c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
            CHECK(file!=INVALID_HANDLE_VALUE);
            auto status=checksum(file,[](unsigned){return true;},obs);
            CloseHandle(file);
            CHECK(status==ERROR_SUCCESS && obs.digest.size()==64);
            item.first=obs.digest;
        }
    }
    return files;
}

void queue(const fs::path& root) {
    auto s=defaults();
    auto src=root/L"source",plex=root/L"plex";
    fs::create_directory(src);fs::create_directory(plex);
    s.values[L"data"]=(root/L"db").wstring();
    s.values[L"Movie"]=(root/L"stage").wstring();
    s.values[L"Quarantine"]=(root/L"quarantine").wstring();
    fs::create_directory(root/L"quarantine");
    std::ofstream(root/L"quarantine/untouched.txt")<<"preserve";
    s.values[L"Encode"]=(root/L"encode").wstring();
    s.sources.push_back(rootDefaults(true));s.sources.front()[L"path"]=src.wstring();
    s.plex.push_back(rootDefaults(false));s.plex.front()[L"path"]=plex.wstring();
    wchar_t probe[1024]{};
    bool generated=GetEnvironmentVariableW(L"MOP_SYNTHETIC_PROBE",probe,1024)>0;
    if (generated) s.values[L"FFprobe"]=probe;
    for (auto name:{L"Bay (2020).mkv",L"Port (2020).mkv"}) {
        if (generated) fs::copy_file(fs::current_path()/L"synthetic.mkv",src/name);
        else std::ofstream(src/name)<<fs::path(name).string();
        fs::last_write_time(src/name,fs::file_time_type::clock::now()-std::chrono::hours(2));
    }
    auto original=snapshot(root);
    Text second;
    {
        Storage db(s);db.open();ScanControl scan;db.scan(s,ScanMode::Full,-1,scan);
        db.identify(s,[](const Lookup& q) {
            Matches r;Candidate c;c.title=q.evidence.title;c.year=L"2020";c.provider=L"TMDB";
            c.id=c.title==L"Bay"?L"1":L"2";r.items.push_back(c);return r;
        });
        PlexSnapshot server;server.complete=server.movies=true;
        auto rows=db.coverage(server).rows;
        CHECK(rows.size()==2 && rows[0].eligible && rows[1].eligible);
        db.savePlans(server,rows,false);
        second=rows[1].key();
        db.changePreview(QueueAction::Earlier,second);
        CHECK(db.previews().jobs.front().key==second);
        db.changePreview(QueueAction::Later,second);
        CHECK(db.previews().jobs.back().key==second);
        db.changePreview(QueueAction::First,second);
        PreviewOptions opt;opt.cartoon=true;opt.silent=true;
        db.changePreview(QueueAction::Options,second,opt);
        CHECK(db.previews().jobs.front().options.silent && !db.previews().jobs.back().options.silent);
        opt.original=L"xxx";
        bool invalid=false;
        try {db.changePreview(QueueAction::Options,second,opt);} catch (const StorageError&) {invalid=true;}
        CHECK(invalid);
        db.preflight();
        auto j=db.previews().jobs.front();
        if (generated) CHECK(!j.output.empty() && j.summary.find(L"Audio   #1 eng")!=Text::npos);
        CHECK(!j.summary.empty() && !fs::exists(root/L"stage") && !fs::exists(root/L"encode"));
        bool stopped=false;
        try {db.preflight([]{return true;});} catch (const StorageError&) {stopped=true;}
        CHECK(stopped && db.previews().jobs.front().summary==j.summary);
        CHECK(snapshot(root)==original && !db.pendingTransfers());
        bool simulated=false;
        for (auto& event:db.events(0,50,true)) if (event.action==L"Encoding preflight") {
            CHECK(event.result==L"Simulated");
            simulated=true;
        }
        CHECK(simulated);
    }
    {
        Storage reopened(s);reopened.open();
        auto saved=reopened.previews().jobs.front();
        CHECK(saved.options.silent && saved.options.cartoon && !saved.summary.empty());
        s.values[L"FFmpeg"]=(root/L"Tools/FFmpeg.exe").wstring();
        reopened.titleSettings(s);
        CHECK(reopened.previews().jobs.front().summary.empty());
        reopened.preflight();
        CHECK(!reopened.previews().jobs.front().summary.empty());
    }
    s.values[L"EncodeGB"]=L"15";
    Storage db(s);db.open();
    CHECK(db.previews().jobs.front().summary.empty());
    db.preflight();
    auto jobs=db.previews().jobs;
    CHECK(jobs.front().key==second && jobs.front().options.cartoon && !jobs.front().summary.empty());
    s.values[L"720p"]=L"New preset";
    db.titleSettings(s);
    CHECK(db.previews().jobs.front().summary.empty());
    db.changePreview(QueueAction::Remove,second);
    CHECK(db.previews().jobs.size()==1 && fs::exists(jobs.front().source));
    PlexSnapshot server;server.complete=server.movies=true;
    auto rows=db.coverage(server).rows;
    CHECK(rows.at(1).key()==second);
    db.savePlans(server,{rows[1]},false);
    CHECK(db.previews().jobs.back().options.silent);
    db.changePreview(QueueAction::Remove,second);
    CHECK(snapshot(root)==original);
    // A new scan revision of the same identified film inherits only the title exception.
    auto movie=fs::path(jobs.front().source);
    std::ofstream(movie,std::ios::app|std::ios::binary)<<"revision";
    fs::last_write_time(movie,fs::file_time_type::clock::now()-std::chrono::hours(1));
    auto updated=snapshot(root);
    ScanControl scan;db.scan(s,ScanMode::Full,-1,scan);
    ScanControl stable;db.scan(s,ScanMode::Full,-1,stable,time(nullptr)+1200);
    db.identify(s,[](const Lookup& q) {
        Matches r;Candidate c;c.title=q.evidence.title;c.year=L"2020";c.provider=L"TMDB";
        c.id=c.title==L"Bay"?L"1":L"2";r.items.push_back(c);return r;
    });
    auto revised=db.coverage(server).rows.at(1);
    CHECK(revised.key()!=second && revised.identity==rows[1].identity && revised.eligible);
    db.savePlans(server,{revised},false);
    CHECK(db.previews().jobs.back().options.silent && !db.previews().jobs.back().options.cartoon);
    db.changePreview(QueueAction::Options,revised.key(),{});
    db.changePreview(QueueAction::Remove,revised.key());
    db.savePlans(server,{revised},false);
    CHECK(!db.previews().jobs.back().options.silent);
    s.values[L"dry"]=L"0";db.titleSettings(s);
    bool rejected=false;
    try {db.preflight();} catch (const StorageError&) {rejected=true;}
    CHECK(rejected && !db.pendingTransfers() && !fs::exists(root/L"encode"));
    CHECK(snapshot(root)==updated);
}
}
int main() try {
    auto root=fs::current_path()/(L"preview-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(root));
    plans(root);streamRegressions(root);queue(root);
    CHECK(root.parent_path()==fs::current_path() && root.filename().wstring().find(L"preview-")==0);
    fs::remove_all(root);
    return 0;
} catch (const StorageError& e) {std::wcerr<<e.message;return 1;}
catch (const std::exception& e) {std::cerr<<e.what();return 1;}
