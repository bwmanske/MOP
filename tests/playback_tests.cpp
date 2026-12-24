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
    auto info=streamDetails(tracks,3000000);
    CHECK(info.audio && info.duration==35500 && info.quality.audio==203 && info.quality.forced==1);
    auto normal=tracks.substr(0,tracks.find("Commentary"))+"Main"+tracks.substr(tracks.find("Commentary")+10);
    CHECK(streamDetails(normal,3000000).quality.audio==310);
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
    auto viewer=preview(owner,pair,settings,[&](PairChoice p){saved=p==PairChoice::KeepB;return true;});
    CHECK(viewer);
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
    CHECK(pos(0)==10000 && pos(1)==10000);
    CHECK(caption(1016).find(L"kb/s")!=Text::npos && caption(1017).find(L"kb/s")!=Text::npos);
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
    click(1013);
    wait([&]{return !IsWindow(viewer);});
    CHECK(saved);
    auto solo=pair;solo.b={};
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
    scoring();timeline();
    if (argc==2 && Text(argv[1])==L"--generated") generated();
    std::cout<<"Playback and quality checks passed\n";
} catch(const StorageError& e){std::wcerr<<e.message;return 1;}
catch(const std::exception& e){std::cerr<<e.what();return 1;}
