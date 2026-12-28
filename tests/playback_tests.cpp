#include "playback.h"
#include "storage.h"
#include <iostream>
#include <commctrl.h>
#include <stdexcept>
#include <fstream>
#include <chrono>
using namespace mop;
#define CHECK(e) do { if (!(e)) throw std::runtime_error("line "+std::to_string(__LINE__)); } while(false)
namespace {
void scoring() {
    std::string tracks="stream|codec_name=h264|codec_type=video|width=1920|height=1080\n"
        "stream|codec_name=aac|codec_type=audio|channels=2|bit_rate=192000|tag:language=eng\n"
        "stream|codec_name=ac3|codec_type=audio|channels=6|bit_rate=640000|tag:language=eng|tag:title=Commentary\n"
        "stream|codec_name=subrip|codec_type=subtitle|disposition:forced=1|tag:language=eng\n"
        "format|duration=35.500\n";
    auto rate=[](std::string value) {
        return streamDetails("stream|codec_type=video|width=720|height=480|avg_frame_rate="+
            value+"|codec_name=h264\nformat|duration=200\n",400000).fpsMilli;
    };
    CHECK(rate("24000/1001")==23976 && rate("25/1")==25000);
    CHECK(rate("2000000000/80000000")==25000);
    CHECK(!rate("N/A") && !rate("1/0") && !rate("0/0") && !rate("24/1/1") && !rate("25"));
    auto labels=streamDetails("stream|codec_type=video|codec_name=h264|tag:BPS=1900000\n"
        "stream|codec_type=audio|codec_name=aac|channels=2|tag:language=eng|tag:title=Main\n"
        "stream|codec_type=subtitle|codec_name=ass|tag:language=eng|tag:title=English [CC]\n"
        "format|duration=42\n",12000000);
    CHECK(labels.tracks.find(L"video 1900 kb/s")!=Text::npos && labels.tracks.find(L"total ")!=Text::npos);
    CHECK(labels.tracks.find(L"English [CC]")!=Text::npos && labels.tracks.find(L"Main")!=Text::npos);
    auto info=streamDetails(tracks,3000000);
    CHECK(info.tracks.find(L"video bitrate unknown")!=Text::npos);
    CHECK(info.audio && info.duration==35500 && info.quality.audio==200 && info.quality.bitrate==192000 && info.quality.forced==1);
    auto normal=tracks.substr(0,tracks.find("Commentary"))+"Main"+tracks.substr(tracks.find("Commentary")+10);
    CHECK(streamDetails(normal,3000000).quality.audio==300);
    Comparison p;
    p.a.digest=L"a"; p.b.digest=L"b";p.a.path=L"Test.mp4";p.b.path=L"Test.mkv";
    p.confirmed=true;p.b.role=L"Plex";
    p.a.quality={1920,1080,1300,50,60,5,320};
    p.b.quality={1280,720,750,50,60,5,320};
    auto message=[&]{return recommendation(p);};
    CHECK(message().find(L"Consider A as a potential Plex upgrade")==0);
    p.a.quality.detail=100; CHECK(message().find(L"upscale")!=Text::npos);
    p.a.quality.detail=1300;p.a.quality.noise=800;CHECK(message().find(L"Consider")==Text::npos);
    p.a.quality.noise=50;p.a.quality.blocks=950;CHECK(message().find(L"Consider")==Text::npos);
    p.a.quality=p.b.quality; p.b.quality.audio=220;
    CHECK(message().find(L"soundtrack")!=Text::npos);
    p.b.quality.forced=1; CHECK(message().find(L"subtitle loss")!=Text::npos);
    p.b.quality.forced=0; p.b.quality.unknown=1; CHECK(message().find(L"Consider")==Text::npos);
    p.b.quality.unknown=0;p.b.path=L"Colorized - Test.mkv";
    CHECK(message().find(L"No quality ranking")!=Text::npos);
    p.b.path=L"Test.mkv";p.blocked=true;CHECK(message().find(L"No quality ranking")!=Text::npos);
    p.blocked=false;p.confirmed=false;CHECK(message().find(L"Consider")==Text::npos);
    Quality q; measurePicture(q,std::string(128*96,'x')); CHECK(q.frames==0);
}
void trackAdvice() {
    auto make=[](std::string audio,std::string sub="Full Dialogue") {
        auto info=streamDetails("stream|codec_type=video|width=1920|height=1080|codec_name=h264\n"+
            audio+"\nstream|codec_type=subtitle|tag:language=eng|tag:title="+sub+
            "\nformat|duration=32.000\n",1000000);
        info.quality.frames=5;
        info.quality.detail=900;
        return info;
    };
    Comparison p;
    p.a.path=L"Test.mp4";p.b.path=L"Test.mkv";p.a.digest=L"a";p.b.digest=L"b";
    p.b.role=L"Plex";p.confirmed=true;
    std::string base="stream|codec_type=audio|codec_name=aac|tag:language=eng|channels=";
    auto stereo=base+"2",surround=base+"6";
    auto ranks=[&]{return recommendation(p).find(L"Consider")==0;};
    p.b.quality=make(stereo).quality;
    for (auto label:{"|tag:title=Director Comments","|disposition:clean_effects=1",
                     "|disposition:descriptions=1","|tag:title=Audio Description"}) {
        p.a.quality=make(surround+label).quality;
        CHECK(!p.a.quality.audio && !ranks());
        p.a.quality=make(surround+label+"\n"+stereo).quality;
        CHECK(p.a.quality.audio==200 && !ranks());
    }
    auto signs=make(surround,"Signs and Songs");
    CHECK(signs.tracks.find(L"signs/songs")!=Text::npos);
    p.a.quality=signs.quality;
    CHECK(recommendation(p).find(L"subtitle loss")!=Text::npos);
    p.b.quality=make(stereo,"English").quality;
    CHECK(!ranks());
    p.b.quality=make(stereo).quality;
    p.a.quality=make(surround,"Full Dialog Signs and Songs").quality;
    CHECK(ranks());
    p.b.quality=make(stereo,"Signs and Songs").quality;
    p.a.quality=make(surround).quality;
    CHECK(!ranks());
    p.b.quality=make(stereo).quality;
    p.a.quality=make(stereo).quality;
    CHECK(!ranks());
    p.a.quality=make(stereo+"|bit_rate=192000").quality;
    CHECK(!ranks());
    std::swap(p.a.quality,p.b.quality);CHECK(!ranks());
    p.a.quality=make(stereo+"|bit_rate=256000").quality;
    CHECK(ranks());
    p.a.quality.audioCodec=L"ac3";CHECK(!ranks());
    p.a.quality=make(base+"1|bit_rate=256000").quality;
    p.b.quality=make(base+"8|bit_rate=192000").quality;
    CHECK(!ranks());
    CHECK(streamDetails("stream|codec_type=video|duration=32\nformat|duration=42|start_time=10\n",1).duration==32000);
}
void timeline(){
    Timeline t;
    t.length[0]=12000;t.length[1]=9000;
    t.seek(0,4000); t.align(500); CHECK(t.at[1]==4500);
    t.seek(1,3500);CHECK(t.at[0]==3000);
    t.seek(0,11999);CHECK(t.at[1]==8999 && t.at[0]==8499);
    t.align(-500); t.seek(0,0); CHECK(t.at[0]==500 && !t.at[1]);
    t.linked=false;t.seek(1,7000);CHECK(t.at[0]==500 && t.remaining()==2000);
}
void previewCheck(const Comparison& pair,const Settings& settings) {
    bool saved=false;
    auto owner=CreateWindowW(L"STATIC",L"Test",WS_OVERLAPPED,0,0,640,480,nullptr,nullptr,nullptr,nullptr);
    CHECK(owner);
    bool obsolete=false;
    auto solo=pair;solo.b={};
    auto viewer=preview(owner,solo,settings,{});
    CHECK(viewer && !GetDlgItem(viewer,1015));
    auto previous=viewer;
    viewer=preview(owner,pair,settings,[&](PairChoice){obsolete=true;return true;},previous);
    CHECK(viewer && GetDlgItem(viewer,1015) && !IsWindowVisible(previous));
    ShowWindow(viewer,SW_HIDE);
    auto wait=[&](auto predicate) {
        auto until=GetTickCount64()+8000;
        while (!predicate() && GetTickCount64()<until) {
            MSG m{};
            while (PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
            Sleep(10);
        }
        CHECK(predicate());
    };
    auto caption=[&](int id) {
        wchar_t txt[1024]{};
        GetDlgItemTextW(viewer,id,txt,1024);
        return Text(txt);
    };
    auto click=[&](int id) { CHECK(GetDlgItem(viewer,id));SendDlgItemMessageW(viewer,id,BM_CLICK,0,0); };
    auto pos=[&](int i) {return SendDlgItemMessageW(viewer,1014+i,TBM_GETPOS,0,0);};
    wait([&]{return pos(0)>0;});
    previous=viewer;
    auto reversed=pair;
    std::swap(reversed.a,reversed.b);
    viewer=preview(owner,reversed,settings,[&](PairChoice p){saved=p==PairChoice::KeepB;return true;},previous);
    CHECK(viewer && !IsWindowVisible(previous));
    ShowWindow(viewer,SW_HIDE);
    wait([&]{return pos(0)>0;});
    CHECK(pos(0)==10000 && pos(1)==10000);
    CHECK(caption(1016).find(L"kb/s")!=Text::npos && caption(1017).find(L"kb/s")!=Text::npos);
    auto enabled=[&]{return IsWindowEnabled(GetDlgItem(viewer,1013));};
    SendDlgItemMessageW(viewer,1014,TBM_SETPOS,TRUE,100000);
    SendMessageW(viewer,WM_HSCROLL,TB_ENDTRACK,LPARAM(GetDlgItem(viewer,1014)));
    CHECK(!enabled());
    SendMessageW(viewer,WM_COMMAND,1013,0);
    CHECK(!saved);
    wait(enabled);
    CHECK(pos(0)>99000);
    HANDLE lock=CreateFileW(pair.a.path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
    CHECK(lock!=INVALID_HANDLE_VALUE);
    click(1008);
    click(1000);
    wait([&]{return caption(1000)==L"Play";});
    CloseHandle(lock);
    CHECK(!enabled());
    SendMessageW(viewer,WM_COMMAND,1013,0);
    CHECK(!saved);
    click(1007);
    wait(enabled);
    click(1005);
    CHECK(pos(1)>pos(0));
    click(1008);CHECK(pos(0)==50000 && pos(1)>50000);
    click(1003);CHECK(caption(1003)==L"Link");
    SendDlgItemMessageW(viewer,1015,TBM_SETPOS,TRUE,75000);
    SendMessageW(viewer,WM_HSCROLL,TB_ENDTRACK,LPARAM(GetDlgItem(viewer,1015)));
    click(1003);
    CHECK(pos(0)==50000 && pos(1)==75000);
    click(1006);CHECK(caption(1006)==L"Audio B");
    click(1006);CHECK(caption(1006)==L"Muted");
    click(1010);CHECK(pos(0)==pos(1));
    click(1002);
    wait([&]{return pos(0)>50000;});
    auto frame=pos(0);
    click(1000);
    wait([&]{return pos(0)>frame+4000;});
    CHECK(pos(0)==pos(1));
    click(1000);CHECK(caption(1000)==L"Play");
    wait(enabled);
    click(1013);
    wait([&]{return !IsWindow(viewer);});
    CHECK(saved && !obsolete);
    viewer=preview(owner,solo,settings,{});
    CHECK(viewer);ShowWindow(viewer,SW_HIDE);
    wait([&]{return pos(0)>0;});
    CHECK(!GetDlgItem(viewer,1015) && !GetDlgItem(viewer,1013));
    click(1009);CHECK(pos(0)==90000);
    PostMessageW(viewer,WM_CLOSE,0,0);
    wait([&]{return !IsWindow(viewer);});
    DestroyWindow(owner);
}
void generated() {
    auto root=fs::current_path()/(L"playback-"+std::to_wstring(GetTickCount64()));
    auto dir=root/L"test media";
    CHECK(fs::create_directories(dir));
    auto s=defaults(true);
    s.values[L"data"]=(root/L"db").wstring();
    s.sources.push_back(rootDefaults(true));s.sources.front()[L"path"]=dir.wstring();
    auto path=dir/L"Épisode & test.mp4";
    fs::copy_file(fs::current_path()/L"generated/First.mp4",path);
    fs::last_write_time(path,fs::file_time_type::clock::now()-std::chrono::hours(2));
    auto initial=fs::last_write_time(path);
    auto second=dir/L"Second.mkv";
    fs::copy_file(fs::current_path()/L"generated/Unrelated.mkv",second);
    fs::last_write_time(second,initial);
    {
        Storage db(s);db.open();ScanControl scan;db.scan(s,ScanMode::Full,-1,scan);
        auto row=db.title(db.nextTitle(0,false,{}),s);
        if (row.path!=path.wstring()) row=db.title(db.nextTitle(row.file,false,{}),s);
        auto c=db.playable(row);
        CHECK(currentVideo(c));
        auto configured=s;
        auto fake=root/L"test player.exe";
        CHECK(fs::copy_file(executable(),fake));
        configured.values[L"player"]=fake.wstring();
        auto eventName=L"Local\\MOP-"+root.filename().wstring();
        auto signal=CreateEventW(nullptr,TRUE,FALSE,eventName.c_str());
        CHECK(signal && openVideo(nullptr,c,configured,false));
        CHECK(WaitForSingleObject(signal,5000)==WAIT_OBJECT_0);
        CloseHandle(signal);
        configured.values[L"player"]=(root/L"missing player.exe").wstring();
        CHECK(!openVideo(nullptr,c,configured,false));
        auto info=probeVideo(c,s,{});
        CHECK(info.duration==32000 && !info.audio);
        auto single=decode(c,s,2000,0,false,{});
        CHECK(single.frames.size()==pictureBytes);
        auto next=stepVideo(c,s,2000,true,{});
        CHECK(next==2250 && stepVideo(c,s,next,false,{})==2000);
        auto offGrid=decode(c,s,3200,0,false,{});
        CHECK(offGrid.timestamp==3000 && offGrid.frames.size()==pictureBytes);
        CHECK(stepVideo(c,s,3200,true,{})==3250 && stepVideo(c,s,3200,false,{})==2750);
        CHECK(offGrid.frames!=decode(c,s,3250,0,false,{}).frames);
        auto last=decode(c,s,31999,0,false,{});
        CHECK(last.timestamp==31750 && last.frames.size()==pictureBytes);
        CHECK(decode(c,s,3200,1000,false,{}).frames.substr(0,pictureBytes)==offGrid.frames);
        CHECK(decode(c,s,31999,1,false,{}).frames==last.frames);
        auto chunk=decode(c,s,12000,1000,false,{});
        CHECK(chunk.frames.size()==24*pictureBytes && chunk.pcm.empty());
        CHECK(chunk.frames.substr(0,pictureBytes)!=single.frames);
        CHECK(decode(c,s,0,1000,true,[]{return true;}).frames.empty());
        auto quality=sampleVideo(c,s,{});
        CHECK(quality.quality.frames>=3 && quality.quality.width==192);
        Analysis progress;
        db.analyze(s,progress);
        auto pair=db.comparisons().at(0);
        CHECK(pair.a.quality.frames>=3 && pair.b.quality.frames>=3);
        previewCheck(pair,s);
        auto offset=dir/L"Shift.mkv";
        fs::copy_file(fs::current_path()/L"generated/Offset.mkv",offset);
        fs::last_write_time(offset,initial);
        auto variable=dir/L"Variable.mkv";
        fs::copy_file(fs::current_path()/L"generated/Variable.mkv",variable);
        fs::last_write_time(variable,initial);
        ScanControl rescan;db.scan(s,ScanMode::Full,-1,rescan);
        auto lookup=[&](const fs::path& file) {
            auto id=db.nextTitle(0,false,{});
            while (id && db.title(id,s).path!=file.wstring()) id=db.nextTitle(id,false,{});
            CHECK(id);
            return db.playable(db.title(id,s));
        };
        auto vfr=lookup(variable);
        CHECK(stepVideo(vfr,s,15750,true,{})==16000);
        CHECK(stepVideo(vfr,s,16250,true,{})==16500);
        CHECK(stepVideo(vfr,s,16250,false,{})==15750);
        auto held=decode(vfr,s,16250,0,false,{});
        CHECK(held.timestamp==16000 && held.frames.size()==pictureBytes);
        CHECK(decode(vfr,s,16250,1000,false,{}).frames.substr(0,pictureBytes)==held.frames);
        auto shifted=lookup(offset);
        auto meta=probeVideo(shifted,s,{});
        CHECK(meta.start==10 && meta.duration==32000);
        CHECK(stepVideo(shifted,s,12000,true,{})==12250);
        CHECK(stepVideo(shifted,s,12000,false,{})==11750);
        for (int at:{0,3200,12000,31999}) {
            auto a=decode(c,s,at,0,false,{}),b=decode(shifted,s,at,0,false,{});
            CHECK(!a.frames.empty() && a.frames==b.frames && a.timestamp==b.timestamp);
        }
        CHECK(fs::last_write_time(path)==initial && fs::last_write_time(second)==initial);
        std::ofstream(path,std::ios::app)<<"changed";
        CHECK(!currentVideo(c) && decode(c,s,0,0,false,{}).frames.empty());
    }
    CHECK(root.parent_path()==fs::current_path() && root.filename().wstring().find(L"playback-")==0);
    fs::remove_all(root);
}
}
int wmain(int argc,wchar_t** argv) try {
    if (argc==2 && executable().filename()==L"test player.exe") {
        auto root=executable().parent_path();
        if (fs::path(argv[1])!=root/L"test media/Épisode & test.mp4") return 2;
        auto name=L"Local\\MOP-"+root.filename().wstring();
        auto signal=OpenEventW(EVENT_MODIFY_STATE,FALSE,name.c_str());
        if (!signal) return 3;
        SetEvent(signal);CloseHandle(signal);
        return 0;
    }
    scoring();trackAdvice();timeline();
    if (argc==2 && Text(argv[1])==L"--generated") generated();
    std::cout<<"Playback and quality checks passed\n";
} catch(const StorageError& e){std::wcerr<<e.message;return 1;}
catch(const std::exception& e){std::cerr<<e.what();return 1;}
