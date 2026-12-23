#include "storage.h"
#include <winsqlite/winsqlite3.h>
#include <future>
#include <thread>
#include <chrono>
#include <iostream>
#include <fstream>
#include <stdexcept>

using namespace mop;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("Check failed on line "+std::to_string(__LINE__)); } while(false)

namespace {
int number(const fs::path& file,const char* sql) {
    sqlite3* handle=nullptr;
    CHECK(sqlite3_open_v2(file.u8string().c_str(),&handle,SQLITE_OPEN_READONLY,nullptr)==SQLITE_OK);
    int value=0;
    CHECK(sqlite3_exec(handle,sql,[](void* p,int,char** fields,char**){
        *static_cast<int*>(p)=std::stoi(fields[0]); return 0;
    },&value,nullptr)==SQLITE_OK);
    CHECK(sqlite3_close(handle)==SQLITE_OK);
    return value;
}
Settings fixture(const fs::path& dir,const fs::path& source) {
    Settings s=defaults();
    s.values[L"data"]=dir.wstring();
    s.sources.push_back(rootDefaults(true));
    s.sources[0][L"path"]=source.wstring();
    return s;
}

void resourceChecks() {
    Settings s=defaults();
    s.values[L"hours"]=L"22-06";
    s.values[L"peak"]=L"1";
    s.values[L"bandwidth"]=L"4";
    auto host=hostDefaults();
    host[L"host"]=L"server";
    host[L"limit"]=L"2";
    host[L"hours"]=L"08-18";
    host[L"peak"]=L"1";
    s.hosts.push_back(host);
    ScanLimits limits(s);
    CHECK(limits.reserve(L"SERVER",1000000,7,0)==0);
    CHECK(limits.reserve(L"OTHER",1000000,7,0)==250);
    CHECK(limits.reserve(L"SERVER",1000000,7,0)==500);
    CHECK(limits.reserve(L"SERVER",1000000,8,5000)==0);
    CHECK(limits.reserve(L"SERVER",1000000,8,5000)==1000);
    CHECK(limits.reserve(L"OTHER",1000000,23,8000)==0);
    CHECK(limits.reserve(L"OTHER",1000000,23,8000)==1000);
    CHECK(limits.reserve(L"",1000000,23,8000)==0);
    CHECK(CpuPacer::delay(20,100)==0 && CpuPacer::delay(20,50)==20 && CpuPacer::delay(20,25)==60);
    s.values[L"bandwidth"]=L"1";
    s.values[L"hours"]=L"";
    ScanLimits paced(s);
    auto begin=GetTickCount64();
    CHECK(paced.admit(L"OTHER",150000,{}));
    CHECK(paced.admit(L"OTHER",150000,{}));
    CHECK(GetTickCount64()-begin>=130);
    CHECK(!paced.admit(L"OTHER",100,[]{return true;}));
    ScanControl c;
    CHECK(c.progress(1).find(L"Estimating")!=Text::npos);
    c.expected=100;c.credited=30;c.processed=20;c.examined=20;c.previousSeconds=10;
    auto text=c.progress(5);
    CHECK(text.find(L"50 saved")!=Text::npos && text.find(L"15 s")!=Text::npos);
    CHECK(text.find(L"~50 left")!=Text::npos && text.find(L"~12 s")!=Text::npos);
}

void interruptedMount(const fs::path& dir,const fs::path& target,const fs::path& alias) {
    auto media=target/L"media";
    CHECK(fs::create_directory(media));
    for (int i=0;i<400;++i) std::ofstream(media/std::to_wstring(i))<<"one";
    auto s=fixture(dir/L"mountdb",alias/L"media");
    auto root=scanRoots(s).front();
    size_t saved;
    {
        Storage db(s);db.open();
        ScanControl c;
        auto worker=std::async(std::launch::async,[&]{db.scan(s,ScanMode::Incremental,0,c);});
        while (c.examined<125 && worker.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)
            std::this_thread::yield();
        c.interrupt=true;
        worker.get();
        saved=db.inventory(root,0,500).size();
        CHECK(saved>=125 && saved<400);
    }
    auto held=dir.parent_path()/L"Ready";
    CHECK(MoveFileW(alias.c_str(),held.c_str()));
    CHECK(fs::create_directories(alias/L"media"));
    std::ofstream(alias/L"media/new.mp4")<<"other";
    {
        Storage db(s);db.open();
        ScanControl c;
        db.scan(s,ScanMode::Due,-1,c);
        auto sum=db.summaries().at(0);
        CHECK(c.examined==0 && sum.status==L"Location changed" && sum.missing==0);
        CHECK(db.inventory(root,0,500).size()==saved && db.scanReview(root,L"Error",0,5).size()==1);
    }
    CHECK(fs::remove(alias/L"media/new.mp4") && fs::remove(alias/L"media") && fs::remove(alias));
    CHECK(MoveFileW(held.c_str(),alias.c_str()));
    CHECK(media.parent_path()==target && media.filename()==L"media");
    fs::remove_all(media);
}

void skippedLinks(const fs::path& dir,const fs::path& alias) {
    auto source=dir/L"Links",link=source/L"sub";
    fs::create_directories(link);
    std::ofstream(link/L"protected.mkv")<<"stay";
    std::ofstream(source/L"outside.mkv")<<"outside";
    auto s=fixture(dir/L"linkdb",source);
    auto root=scanRoots(s).front();
    Storage db(s);db.open();
    ScanControl a,b;
    db.scan(s,ScanMode::Full,0,a);
    fs::rename(link,dir/L"previous");
    fs::rename(source/L"outside.mkv",dir/L"outside.mkv");
    CHECK(MoveFileW(alias.c_str(),link.c_str()));
    db.scan(s,ScanMode::Incremental,0,b);
    CHECK(MoveFileW(link.c_str(),alias.c_str()));
    auto summary=db.summaries().at(0);
    CHECK(summary.status==L"Complete" && summary.errors==0 && summary.missing==1);
    CHECK(!db.scanDue(s,time(nullptr)+3600));
    CHECK(db.scanReview(root,L"Missing",0,10).at(0).find(L"outside.mkv")!=Text::npos);
    CHECK(db.scanReview(root,L"Skipped",0,10).size()==1);
    for (auto& row:db.inventory(root,0,10)) if (row.path.find(L"protected")!=Text::npos) CHECK(row.available);
}

void acrossRoots(const fs::path& dir) {
    auto a=dir/L"First", b=dir/L"Second";
    CHECK(fs::create_directory(a) && fs::create_directory(b));
    auto s=fixture(dir/L"Moves",a);
    s.sources.push_back(rootDefaults(true));
    s.sources.back()[L"path"]=b.wstring();
    s.values[L"scans"]=L"2";
    auto film=a/L"file.mkv";
    std::ofstream(film)<<"confirmed";
    auto old=fs::file_time_type::clock::now()-std::chrono::hours(1);
    fs::last_write_time(film,old);
    Storage db(s);db.open();
    ScanControl start,end;
    db.scan(s,ScanMode::Incremental,-1,start);
    auto id=number(db.database(),"SELECT id FROM files");
    Decision saved{std::to_wstring(id),L"Original",L"TMDB",L"1",L"Confirmed"};
    db.remember(saved);
    fs::rename(film,b/L"new.mkv");
    db.scan(s,ScanMode::Full,-1,end);
    CHECK(db.inventory(scanRoots(s).front(),0,10).empty());
    CHECK(db.inventory(scanRoots(s).back(),0,10).size()==1);
    CHECK(number(db.database(),"SELECT count(*) FROM files")==1);
    CHECK(number(db.database(),"SELECT id FROM files")==id && db.decisions().at(0)==saved);
    CHECK(db.scanReview(scanRoots(s).back(),L"Paths",0,20,L"file.mkv").size()==1);
    for (auto& summary:db.summaries()) CHECK(!summary.missing && !summary.added);
}

void separatePasses(const fs::path& dir) {
    // Destination first, destination first with replacement, combined with
    // replacement, source first, reviewed destination, repeat, scheduled.
    for (int scenario=0;scenario<7;++scenario) {
        auto base=dir/std::to_wstring(scenario),a=base/L"source",b=base/L"target";
        CHECK(fs::create_directories(a) && fs::create_directory(b));
        auto s=fixture(base/L"db",a);
        s.sources.push_back(rootDefaults(true));
        s.sources.back()[L"path"]=b.wstring();
        auto roots=scanRoots(s);
        auto original=a/L"Été.mkv",dest=b/L"New.mkv";
        std::ofstream(original)<<"original";
        auto scan=[&](int index) {
            Storage db(s); db.open();
            ScanControl c;
            db.scan(s,ScanMode::Full,index,c);
        };
        scan(-1);
        fs::rename(original,dest);
        if (scenario==1 || scenario==2) std::ofstream(original)<<"replacement";
        if (scenario==6) {
            s.sources[0][L"minutes"]=L"3";
            s.sources[1][L"minutes"]=L"2";
            auto now=time(nullptr);
            for (int offset:{130,190}) {
                Storage scheduled(s); scheduled.open();
                ScanControl due;
                scheduled.scan(s,ScanMode::Due,-1,due,now+offset);
                CHECK(due.total==1);
            }
        } else if (scenario==3) scan(0);
        else if (scenario!=2) {
            scan(1);
            if (scenario==4) {
                Storage db(s); db.open();
                db.remember({L"2",L"Independent",L"TMDB",L"2",L"Confirmed"});
            }
            if (scenario==5) scan(1);
        }
        if (scenario!=6) scan(scenario==3?1:scenario==2?-1:0);
        Storage db(s); db.open();
        if (scenario==4) {
            CHECK(db.decisions().size()==1 && db.decisions().front().key==L"2");
            CHECK(number(db.database(),"SELECT id FROM files WHERE path='New.mkv'")==2);
            CHECK(!db.scanReview(roots.back(),L"Review",0,10).empty());
            continue;
        }
        auto verify=[&] {
            CHECK(number(db.database(),"SELECT id FROM files WHERE path='New.mkv'")==1);
            CHECK(number(db.database(),"SELECT count(*) FROM path_history WHERE file=1")==2);
            auto paths=db.scanReview(roots.back(),L"Paths",0,10,L"été");
            CHECK(paths.size()==1 && paths.front().find(L"Été.mkv")!=Text::npos);
            CHECK(db.scanReview(roots.back(),L"Paths",0,10,L"ÉTÉ").size()==1);
            CHECK(db.scanReview(roots.back(),L"Paths",0,10,L"ete.mkv").empty());
            CHECK(paths.front().find(L"   20")!=Text::npos && paths.front().find(L":",12)!=Text::npos);
            auto history=db.scanReview(roots.back(),L"History",0,1).at(0);
            CHECK(history.at(4)==L'-' && history.at(7)==L'-' && history.at(13)==L':');
            for (auto& sum:db.summaries()) {
                CHECK(sum.missing==0);
                if (sum.path==b.wstring()) CHECK(sum.added==0);
            }
            auto files=db.inventory(roots.front(),0,10);
            if (scenario==1 || scenario==2) {
                CHECK(files.size()==1 && files.front().available);
                CHECK(number(db.database(),"SELECT count(*) FROM files WHERE available=1 AND id<>1")==1);
            } else CHECK(files.empty());
        };
        verify();
        ScanControl c;
        db.scan(s,ScanMode::Full,-1,c);
        verify();
    }
}

void ambiguousDestinations(const fs::path& dir) {
    auto folder=dir/L"Ambiguous";
    CHECK(fs::create_directory(folder));
    auto source=folder/L"original.mkv";
    std::ofstream(source)<<"preserve";
    auto s=fixture(dir/L"AmbiguousDB",folder);
    Storage db(s); db.open();
    ScanControl first,second;
    db.scan(s,ScanMode::Full,0,first);
    auto oldId=number(db.database(),"SELECT id FROM files");
    fs::rename(source,folder/L"first.mkv");
    fs::create_hard_link(folder/L"first.mkv",folder/L"second.mkv");
    db.scan(s,ScanMode::Full,0,second);
    auto root=scanRoots(s).front();
    CHECK(db.inventory(root,0,10).size()==3);
    CHECK(db.scanReview(root,L"Review",0,10).size()==2);
    CHECK(number(db.database(),"SELECT id FROM files WHERE available=0")==oldId);
    CHECK(db.summaries().front().missing==1);
}

void tracking(const fs::path& dir) {
    auto src=dir/L"Incoming";
    fs::create_directory(src);
    auto s=fixture(dir/L"FileDB",src);
    auto root=scanRoots(s).front();
    auto f=src/L"movie.mkv";
    auto old=fs::file_time_type::clock::now()-std::chrono::hours(2);
    auto write=[&](const char* contents) {
        std::ofstream(f,std::ios::binary)<<contents;
        fs::last_write_time(f,old);
    };
    auto now=time(nullptr);
    Storage db(s);db.open();
    auto scan=[&](int seconds,ScanMode mode=ScanMode::Full) {
        ScanControl c; db.scan(s,mode,0,c,now+seconds);
        return db.summaries().front();
    };
    auto id=[&] { return number(db.database(),"SELECT file FROM sightings"); };
    write("abcd");
    CHECK(scan(0).added==1);
    int first=id();
    CHECK(number(db.database(),"SELECT length(digest) FROM revisions")==64);
    fs::rename(f,dir/L"separate.mkv");
    write("wxyz");
    CHECK(scan(1,ScanMode::Incremental).added==1 && id()!=first);
    CHECK(!db.inventory(root,0,1)[0].oldEnough);
    CHECK(scan(602).deferred==0);
    int second=id();
    write("1234");
    CHECK(scan(603).added==1 && id()!=second);
    int third=id();
    write("longer");
    CHECK(scan(604).deferred==1);
    CHECK(scan(1203).deferred==1 && scan(1205).deferred==0);
    fs::rename(f,src/L"Renamed.mkv");
    auto moved=scan(1206);
    CHECK(moved.added==0 && moved.missing==0 && id()==third);
    CHECK(db.scanReview(root,L"Paths",0,10,L"Renamed").size()==1);
    CHECK(db.scanReview(root,L"History",0,50).size()>=8);
    CHECK(db.scanReview(root,L"Details",0,50).size()>=3);
    fs::rename(src/L"Renamed.mkv",dir/L"gone");
    write("longer");
    auto ambiguous=scan(1207);
    CHECK(ambiguous.missing==1 && ambiguous.added==1);
    CHECK(!db.scanReview(root,L"Review",0,10).empty());
    CHECK(db.inventory(root,0,10).size()==2);
}
}
int wmain(int argc,wchar_t** argv) try {
    CHECK(argc==3);
    fs::path target=argv[1],alias=argv[2];
    CHECK(target.parent_path()==alias.parent_path() && target.parent_path().parent_path()==fs::current_path());
    auto dir=target.parent_path()/L"tracking";
    CHECK(fs::create_directory(dir));
    resourceChecks();
    interruptedMount(dir,target,alias);
    skippedLinks(dir,alias);
    tracking(dir);
    acrossRoots(dir);
    separatePasses(dir);
    ambiguousDestinations(dir);
    CHECK(dir.parent_path()==target.parent_path() && dir.filename()==L"tracking");
    fs::remove_all(dir);
    std::cout<<"Scan review checks passed\n";return 0;
} catch (const StorageError& e) {
    std::wcerr<<e.message<<L"\n";return 1;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<"\n";return 1;
}
