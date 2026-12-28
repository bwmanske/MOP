#include "storage.h"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <roapi.h>

using namespace mop;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(std::to_string(__LINE__)+": "+#x); } while(false)

static void journal(const fs::path& root,const fs::path& secondVolume) {
    auto src=root/L"journal-in",plex=root/L"journal-plex",dst=root/L"journal-out";
    CHECK(fs::create_directory(src) && fs::create_directory(plex));
    auto movie=src/L"Coast (2020).mkv";
    std::ofstream(movie,std::ios::binary)<<std::string(800000,'f');
    fs::last_write_time(movie,fs::file_time_type::clock::now()-std::chrono::hours(1));
    auto s=defaults();
    s.values[L"data"]=(root/L"journal-db").wstring();
    s.values[L"Movie"]=dst.wstring();
    s.values[L"MovieGB"]=L"0";
    s.sources.push_back(rootDefaults(true));s.sources.front()[L"path"]=src.wstring();
    s.plex.push_back(rootDefaults(false));s.plex.front()[L"path"]=plex.wstring();
    PlexSnapshot snap;snap.complete=snap.movies=true;
    auto current=[&](Storage& db) {
        auto report=db.coverage(snap);
        CHECK(report.rows.size()==1 && report.rows.front().eligible);
        return report.rows.front();
    };
    auto backup=root/L"pending.sqlite";
    {
        Storage db(s);db.open();
        ScanControl scan;db.scan(s,ScanMode::Full,-1,scan);
        db.identify(s,[](const Lookup&){
            Matches found;Candidate c;c.provider=L"TMDB";c.id=L"10";c.title=L"Coast";c.year=L"2020";
            found.items.push_back(c);return found;
        });
        auto p=current(db);
        db.savePlans(snap,{p},false);
        bool refused=false;
        try {db.runTransfers(snap);} catch (const StorageError&) {refused=true;}
        CHECK(refused && !fs::exists(dst));
        s.values[L"dry"]=L"0";db.titleSettings(s);
        CHECK(!db.pendingTransfers());
        db.approveStaging(snap,{current(db)});
        CHECK(db.pendingTransfers());
        db.backup(backup);
        db.restore(backup);
        CHECK(!db.pendingTransfers());
        db.approveStaging(snap,{current(db)});
        CHECK(db.runTransfers({}).find(L"waiting")!=Text::npos && fs::exists(movie));
        CHECK(db.pendingTransfers());
    }
    size_t at=0,count=0;
    {
        Storage db(s);db.open();
        CHECK(db.pendingTransfers());
        CHECK(db.transferAt(at,count).source==movie.wstring() && count==2);
        auto stale=snap;
        stale.parts.push_back({(plex/L"Different.mkv").wstring(),L"Coast",L"10",{},L"1"});
        db.runTransfers(stale);
        CHECK(!db.pendingTransfers() && fs::exists(movie) && !fs::exists(dst));
        db.approveStaging(snap,{current(db)});
    }
    {
        auto dry=s;dry.values[L"dry"]=L"1";
        Storage db(dry);db.open();
        CHECK(db.transferAt(at,count).phase==L"Review" && !fs::exists(dst));
        db.titleSettings(s);
        CHECK(!db.pendingTransfers());
    }
    fs::path external;
    if (!secondVolume.empty()) {
        CHECK(secondVolume.is_absolute() && fs::is_directory(secondVolume));
        CHECK(stagingVolume(secondVolume)!=stagingVolume(movie));
        external=secondVolume/root.filename();
        CHECK(fs::create_directory(external));
        dst=external/L"out";s.values[L"Movie"]=dst.wstring();
        s.values[L"MovieGB"]=L"999999";
    }
    {
        Storage db(s);db.open();
        auto p=current(db);
        db.approveStaging(snap,{p});
        std::ofstream(movie,std::ios::app)<<"changed";
        db.runTransfers(snap);
        CHECK(!db.pendingTransfers() && fs::exists(movie) && !fs::exists(dst));
        CHECK(db.transferAt(at,count).phase==L"Review");
        fs::last_write_time(movie,fs::file_time_type::clock::now()-std::chrono::hours(1));
        ScanControl scan;
        db.scan(s,ScanMode::Full,-1,scan,time(nullptr)+3600);
        db.scan(s,ScanMode::Full,-1,scan,time(nullptr)+7200);
        db.identify(s,[](const Lookup&){
            Matches found;Candidate c;c.provider=L"TMDB";c.id=L"10";c.title=L"Coast";c.year=L"2020";
            found.items.push_back(c);return found;
        });
        db.approveStaging(snap,{current(db)});
        if (!external.empty()) {
            db.runTransfers(snap);
            auto t=db.transferAt(at,count);
            CHECK(t.phase==L"Waiting" && t.failures==0 && fs::exists(movie));
            s.values[L"MovieGB"]=L"0";db.titleSettings(s);
            db.runTransfers(snap,[&]{
                if (!fs::exists(dst)) return false;
                for (auto& part:fs::directory_iterator(dst))
                    if (part.path().extension()==L".part" && part.file_size()>0) return true;
                return false;
            });
            CHECK(db.transferAt(at,count).phase==L"Waiting" && fs::exists(movie));
        }
    }
    {
        Storage db(s);db.open();
        CHECK(db.pendingTransfers());
        db.runTransfers(snap);
        auto result=db.transferAt(at,count);
        CHECK(result.phase==L"Staged" && !fs::exists(movie));
        CHECK(result.source==movie.wstring() && result.root==src.wstring() && fs::file_size(result.target)==800007);
        CHECK(!db.pendingTransfers());
        CHECK(db.events(0,10,true).size()==1);
        if (!external.empty()) {
            CHECK(fs::path(result.target).parent_path()==dst && external.parent_path()==secondVolume);
            CHECK(fs::remove(result.target) && fs::remove(dst) && fs::remove(external));
        }
    }
}

int wmain(int argc,wchar_t** argv) try {
    CHECK(SUCCEEDED(RoInitialize(RO_INIT_MULTITHREADED)));
    auto root=fs::current_path()/(L"staging-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(root));
    CHECK(argc==1 || argc==3);
    bool links=argc==3 && Text(argv[1])!=L"--second-volume";
    if (!links) journal(root,argc==3?fs::path(argv[2]):fs::path{});
    auto src=root/L"input",dst=root/L"destination",plex=root/L"plex";
    fs::create_directory(src);fs::create_directory(plex);
    Settings s=defaults();
    s.values[L"data"]=(root/L"data").wstring();
    s.values[L"Movie"]=dst.wstring();
    s.sources.push_back(rootDefaults(true));s.sources.front()[L"path"]=src.wstring();
    s.plex.push_back(rootDefaults(false));s.plex.front()[L"path"]=plex.wstring();
    std::string content(700000,'a');
    auto make=[&](Text name) {
        auto path=src/(name+L".mkv");
        std::ofstream(path,std::ios::binary)<<content;
        FILETIME stamp{};WIN32_FILE_ATTRIBUTE_DATA data{};
        CHECK(GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data));
        stamp=data.ftLastWriteTime;
        Observation o{};o.size=content.size();o.oldEnough=true;
        o.modifiedTicks=(uint64_t(stamp.dwHighDateTime)<<32)|stamp.dwLowDateTime;
        CHECK(inspectFile(path,o,{},true,0,0,[](unsigned){return true;})==0);
        Transfer t;
        t.source=path.wstring();t.root=src.wstring();t.target=(dst/path.filename()).wstring();
        t.volume=stagingVolume(dst);t.physical=o.physical;t.digest=o.digest;
        t.size=o.size;t.modified=o.modifiedTicks;t.changed=o.changeTicks;
        return t;
    };
    auto save=[](const Transfer&){};
    if (links) {
        CHECK(fs::equivalent(argv[1],argv[2]) && fs::is_empty(argv[1]));
        s.values[L"dry"]=L"0";
        auto linked=make(L"Linked");
        fs::create_hard_link(linked.source,src/L"alias.mkv");
        transfer(linked,s,save);
        CHECK(linked.phase==L"Review" && !fs::exists(dst));
        auto redirected=make(L"Redirected");
        auto unsafe=s;
        unsafe.values[L"Movie"]=argv[2];
        redirected.target=(fs::path(argv[2])/L"Redirected.mkv").wstring();
        transfer(redirected,unsafe,save);
        CHECK(redirected.phase==L"Review" && fs::exists(redirected.source) && fs::is_empty(argv[1]));
        s.values[L"dry"]=L"1";
    }
    auto a=make(L"First");
    transfer(a,s,save);
    CHECK(!fs::exists(dst) && fs::exists(a.source));
    s.values[L"dry"]=L"0";
    auto high=s;high.values[L"MovieGB"]=L"999999";
    transfer(a,high,save,{},true);
    CHECK(a.phase==L"Waiting" && !a.failures && !fs::exists(dst));
    s.values[L"MovieGB"]=L"0";
    auto interrupted=[](Transfer& t) {
        return [&t]{
            std::error_code ec;
            return !t.temp.empty() && fs::exists(t.temp,ec) && fs::file_size(t.temp,ec)>0;
        };
    };
    transfer(a,s,save,interrupted(a),true);
    CHECK(a.phase==L"Waiting" && fs::exists(a.source) && fs::file_size(a.temp)<content.size());
    auto partial=fs::file_size(a.temp);
    auto dry=s;dry.values[L"dry"]=L"1";
    transfer(a,dry,save);
    CHECK(fs::file_size(a.temp)==partial);
    transfer(a,s,save);
    CHECK(a.phase==L"Staged" && !fs::exists(a.source) && fs::file_size(a.target)==content.size());
    auto b=make(L"Mismatch");
    transfer(b,s,save,interrupted(b),true);
    std::ofstream(b.temp,std::ios::binary)<<"corrupt";
    transfer(b,s,save,{},true);
    CHECK(b.phase==L"Staged" && b.failures==1 && !fs::exists(b.source));
    auto c=make(L"Unowned");
    transfer(c,s,save,interrupted(c),true);
    fs::rename(c.temp,root/L"original.part");
    std::ofstream(c.temp)<<"unowned";
    transfer(c,s,save);
    CHECK(c.phase==L"Review" && fs::exists(c.source) && fs::file_size(c.temp)==7);
    auto d=make(L"Occupied");
    std::ofstream(d.target)<<"keep";
    transfer(d,s,save);
    CHECK(d.phase==L"Review" && fs::exists(d.source) && fs::file_size(d.target)==4);
    auto e=make(L"Locked");
    HANDLE h=CreateFileW(e.source.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
    CHECK(h!=INVALID_HANDLE_VALUE);
    transfer(e,s,save);
    CloseHandle(h);
    CHECK(e.phase==L"Review" && e.failures==4 && fs::exists(e.source));
    auto f=make(L"Replaced");
    std::ofstream(f.source)<<"changed";
    transfer(f,s,save);
    CHECK(f.phase==L"Review" && !fs::exists(f.target));
    auto g=make(L"Publish");
    transfer(g,s,save,[&]{return fs::exists(g.target);},true);
    CHECK(g.phase==L"Waiting" && fs::exists(g.source) && fs::exists(g.target));
    transfer(g,s,save);
    CHECK(g.phase==L"Staged" && !fs::exists(g.source));
    auto j=make(L"Volume");
    j.volume+=L"other";
    transfer(j,s,save);
    CHECK(j.phase==L"Review" && fs::exists(j.source));
    auto replaced=make(L"Final");
    transfer(replaced,s,save,[&]{return fs::exists(replaced.target);},true);
    fs::rename(replaced.target,root/L"published.mkv");
    std::ofstream(replaced.target,std::ios::binary)<<content;
    transfer(replaced,s,save);
    CHECK(replaced.phase==L"Review" && fs::exists(replaced.source));
    auto crashed=make(L"Renamed");
    transfer(crashed,s,save,[&]{return fs::exists(crashed.target);});
    CHECK(crashed.phase==L"Waiting" && !fs::exists(crashed.source));
    transfer(crashed,s,save,{},false,true);
    CHECK(crashed.phase==L"Staged");
    auto outside=make(L"Escape");
    outside.target=(dst/L".."/L"escape.mkv").wstring();
    transfer(outside,s,save);
    CHECK(outside.phase==L"Review" && !fs::exists(root/L"escape.mkv"));
    auto k=make(L"Excluded");
    auto excluded=s;excluded.sources.front()[L"exclude"]=L"Excluded.mkv";
    transfer(k,excluded,save);
    CHECK(k.phase==L"Review" && fs::exists(k.source));
    CHECK(root.parent_path()==fs::current_path() && root.filename().wstring().find(L"staging-")==0);
    fs::remove_all(root);
    RoUninitialize();
    std::cout<<"Staging checks passed\n";
} catch (const StorageError& e) {std::wcerr<<e.message;return 1;}
catch (const std::exception& e) {std::cerr<<e.what();return 1;}
