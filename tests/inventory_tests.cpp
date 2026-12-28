#include "storage.h"
#include <winsqlite/winsqlite3.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <chrono>
#include <future>
using namespace mop;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("Check failed on line "+std::to_string(__LINE__)); } while(false)

static int query(const fs::path& file,const char* sql) {
    sqlite3* raw=nullptr;
    CHECK(sqlite3_open(file.u8string().c_str(),&raw)==SQLITE_OK);
    int value=0;
    CHECK(sqlite3_exec(raw,sql,[](void* p,int,char** fields,char**){
        *static_cast<int*>(p)=std::stoi(fields[0]); return 0;
    },&value,nullptr)==SQLITE_OK);
    CHECK(sqlite3_close(raw)==SQLITE_OK);
    return value;
}
static ScanSummary summary(Storage& db,const Text& role) {
    for (auto& item:db.summaries()) if (item.role==role) return item;
    throw std::runtime_error("No scan summary");
}
int main() try {
    auto dir=fs::current_path()/(L"inventory-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(dir));
    auto src=dir/L"Incoming", plex=dir/L"Library", data=dir/L"Data", dbFile=data/L"MOP.sqlite";
    CHECK(fs::create_directory(src));
    auto film=src/L"Café.mkv";
    std::ofstream(film)<<"sample";
    fs::last_write_time(film,fs::file_time_type::clock::now()-std::chrono::minutes(15));
    auto modified=fs::last_write_time(film);
    Settings s=defaults();
    CHECK(s.on(L"dry"));
    s.values[L"data"]=data.wstring();
    s.values[L"scans"]=L"2";
    s.sources.push_back(rootDefaults(true));
    s.plex.push_back(rootDefaults(false));
    s.sources[0][L"path"]=src.wstring();
    s.plex[0][L"path"]=plex.wstring();
    s.sources[0][L"minutes"]=L"60";
    s.plex[0][L"minutes"]=L"1440";
    auto root=scanRoots(s).front();
    auto now=time(nullptr);
    Decision decision{L"unique",L"Reviewed",L"TMDB",L"4",L"Approved"};
    {
        Storage db(s);
        db.open();
        db.remember(decision);
    }
    auto fifteenth=[&] { query(dbFile,"DROP TABLE dialogue_exceptions;DROP TABLE preview_context;PRAGMA user_version=15;"); };
    fifteenth();
    query(dbFile,"INSERT INTO staging_plans(plan_key,identity,source,destination,choice) VALUES "
        "('old','TMDB/1//-1/-1','movie','target','Planned'),"
        "('edition','TMDB/1/colorized/-1/-1','alternate','other','Planned');"
        "INSERT INTO encode_previews(plan_key,position,flags,summary) VALUES "
        "('old',1,5,'obsolete'),('edition',2,0,'obsolete');");
    {
        Storage prior(s);prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
        auto jobs=prior.previews().jobs;
        CHECK(jobs.size()==2 && jobs.front().options.silent && jobs.front().options.anime);
        CHECK(!jobs.back().options.silent && jobs.front().summary.empty());
        prior.changePreview(QueueAction::Remove,L"old");
    }
    query(dbFile,"DELETE FROM staging_plans;DELETE FROM encode_previews;");
    auto fourteenth=[&] { fifteenth();query(dbFile,"DROP TABLE encode_previews;DROP TABLE preview_state;PRAGMA user_version=14;"); };
    fourteenth();
    {
        Storage prior(s);prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
        CHECK(prior.previews().jobs.empty());
    }
    auto thirteenth=[&] { fourteenth();query(dbFile,"DROP TABLE visual_rates;PRAGMA user_version=13;"); };
    thirteenth();
    {
        Storage prior(s);prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
    }
    auto twelfth=[&] { thirteenth();query(dbFile,"DROP TABLE episode_numbers;DROP TABLE analysis_issues;PRAGMA user_version=12;"); };
    twelfth();
    {
        Storage prior(s);prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
    }
    auto eleventh=[&] { twelfth();query(dbFile,"DROP TABLE staging_integrity;DROP TABLE transfer_folders;PRAGMA user_version=11;"); };
    eleventh();
    {
        Storage prior(s);prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
    }
    auto tenth=[&] { eleventh();query(dbFile,"DROP TABLE transfer_items;DROP TABLE transfers;PRAGMA user_version=10;"); };
    tenth();
    {
        Storage prior(s);prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
    }
    auto ninth=[&] { tenth();query(dbFile,"DROP TABLE staging_plans;DROP TABLE season_totals;DELETE FROM provider_health WHERE tv=2;PRAGMA user_version=9;"); };
    ninth();
    {
        Storage prior(s);prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
    }
    ninth();
    query(dbFile,"DROP TABLE quality;CREATE TABLE quality(digest TEXT PRIMARY KEY REFERENCES visual_cache(digest) ON DELETE CASCADE,\n"
                 "            width INTEGER,height INTEGER,detail INTEGER,noise INTEGER,blocks INTEGER,frames INTEGER,\n"
                 "            audio INTEGER,english INTEGER,forced INTEGER,unknown INTEGER);PRAGMA user_version=8;");
    {
        Storage prior(s);
        prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
    }
    auto seventh=[&] { ninth(); query(dbFile,"DROP TABLE quality;PRAGMA user_version=7;"); };
    seventh();
    {
        Storage prior(s);
        prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
    }
    auto sixth=[&] { seventh(); query(dbFile,"DROP TABLE visual_check;DROP TABLE visual_pending;PRAGMA user_version=6;"); };
    sixth();
    {
        Storage prior(s);
        prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
    }
    auto fifth=[&] { sixth(); query(dbFile,"DROP TABLE visual_match;DROP TABLE visual_cache;PRAGMA user_version=5;"); };
    fifth();
    {
        Storage prior(s);
        prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
    }
    auto fourth=[&] {
        fifth();
        query(dbFile,"DROP TABLE title_context;DROP INDEX title_lookup;PRAGMA user_version=4;");
    };
    fourth();
    {
        Storage prior(s);
        prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
    }
    auto previous=[&] {
        fourth();
        query(dbFile,"DROP TABLE candidates;DROP TABLE title_cache;DROP TABLE title_work;"
                     "DROP TABLE provider_health;PRAGMA user_version=3;");
    };
    previous();
    {
        Storage prior(s);
        prior.open();
        CHECK(prior.decisions().at(0)==decision && query(dbFile,"PRAGMA user_version")==16);
    }
    previous();
    // Upgrade a previous scan database with a real decision still present.
    query(dbFile,"DROP TABLE scan_history;DROP TABLE scan_details;DROP TABLE scan_progress;DROP TABLE file_state;"
                 "DROP INDEX digest_lookup;PRAGMA user_version=2;");
    {
        Storage prior(s);
        prior.open();
        CHECK(prior.decisions().at(0)==decision);
        CHECK(query(dbFile,"PRAGMA user_version")==16);
    }
    // Recreate the exact version 1 structure, including the existing decision.
    previous();
    query(dbFile,"DROP TABLE scan_history;DROP TABLE scan_details;DROP TABLE scan_progress;DROP TABLE file_state;DROP INDEX digest_lookup;"
                 "DROP TABLE sightings;DROP TABLE checkpoints;DROP TABLE scans;"
                 "DROP INDEX revision_file;PRAGMA user_version=1;");
    {
        Storage db(s);
        db.open();
        CHECK(db.decisions().at(0)==decision);
        CHECK(db.scanDue(s,now));
        ScanControl first;
        db.scan(s,ScanMode::Due,-1,first,now);
        CHECK(first.completed==2 && first.examined==1);
        CHECK(summary(db,L"Source").added==1 && summary(db,L"Plex").status==L"Offline");
        CHECK(!db.scanDue(s,now+240) && db.scanDue(s,now+310));
        CHECK(db.inventory(root,0,5).at(0).oldEnough);
        CHECK(!fs::exists(plex) && fs::last_write_time(film)==modified);
        CHECK(fs::create_directory(plex));
        ScanControl retry;
        db.scan(s,ScanMode::Due,-1,retry,now+310);
        CHECK(retry.total==1 && summary(db,L"Plex").status==L"Complete");
        CHECK(!db.scanDue(s,now+600));
    }
    CHECK(query(dbFile,"PRAGMA user_version")==16);
    {
        Storage db(s);
        db.open();
        auto later=now+4*3600;
        ScanControl missed;
        db.scan(s,ScanMode::Due,-1,missed,later);
        CHECK(missed.total==1 && missed.completed==1 && !db.scanDue(s,later));
        CHECK(summary(db,L"Source").added==0 && summary(db,L"Source").modified==0);
        std::ofstream(film,std::ios::app)<<" changed";
        ScanControl changed;
        db.scan(s,ScanMode::Incremental,0,changed,later);
        CHECK(summary(db,L"Source").modified==1 && summary(db,L"Source").deferred==1);
        CHECK(db.inventory(root,0,2).at(0).size==14);
        fs::rename(src,dir/L"Disconnected");
        ScanControl offline;
        db.scan(s,ScanMode::Full,0,offline,later);
        CHECK(summary(db,L"Source").status==L"Offline" && db.inventory(root,0,1)[0].available);
        fs::rename(dir/L"Disconnected",src);
        s.values[L"exclude"]=L"*.mkv";
        ScanControl excluded;
        db.scan(s,ScanMode::Full,0,excluded,later);
        CHECK(db.inventory(root,0,1)[0].available && excluded.examined==0);
        s.values[L"exclude"]=L"";
        fs::rename(film,src/L"Renamed.mkv");
        ScanControl full;
        db.scan(s,ScanMode::Full,0,full,later);
        CHECK(summary(db,L"Source").missing==0 && db.inventory(root,0,5).size()==1);
        CHECK(db.scanReview(root,L"Paths",0,10,L"Café").size()==1);
        CHECK(db.scanReview(root,L"History",0,10).size()>=4);
        CHECK(db.decisions().at(0)==decision);
        db.exportSummary(dir/L"summary.csv");
        CHECK(fs::file_size(dir/L"summary.csv")>100);
        ScanControl pause;
        pause.pause=true;
        db.scan(s,ScanMode::Incremental,0,pause,later);
        CHECK(summary(db,L"Source").status==L"Paused");
    }
    CHECK(query(dbFile,"SELECT count(*) FROM revisions")==2);
    CHECK(query(dbFile,"SELECT count(*) FROM files")==1);
    {
        Storage db(s);
        db.open();
        CHECK(!db.scanDue(s,now+6*3600));
        ScanControl resume;
        db.scan(s,ScanMode::Resume,0,resume);
        CHECK(resume.completed==1 && summary(db,L"Source").status==L"Complete");
        for (int i=0;i<320;++i) {
            auto sub=src/std::to_wstring(i);
            fs::create_directory(sub);
            std::ofstream(sub/L"episode.mkv")<<i;
        }
        ScanControl interrupted;
        auto worker=std::async(std::launch::async,[&]{
            db.scan(s,ScanMode::Incremental,0,interrupted);
        });
        while (interrupted.examined<100 && worker.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)
            std::this_thread::yield();
        interrupted.interrupt=true;
        worker.get();
        CHECK(summary(db,L"Source").status==L"Running");
    }
    CHECK(query(dbFile,"SELECT count(*) FROM checkpoints")>0);
    {
        Storage db(s);
        db.open();
        CHECK(db.scanDue(s,now+2));
        ScanControl restart;
        db.scan(s,ScanMode::Due,-1,restart,now+2);
        CHECK(restart.examined>0 && restart.examined<321);
        CHECK(restart.credited>0 && restart.credited+restart.processed==321);
        CHECK(summary(db,L"Source").examined==321 && summary(db,L"Source").added==320);
        CHECK(db.inventory(root,0,500).size()==321 && db.decisions()[0]==decision);
        CHECK(!db.scanDue(s,now+10));
    }
    CHECK(query(dbFile,"SELECT count(*) FROM checkpoints")==0);
    query(dbFile,"UPDATE roots SET volume='synthetic-other-volume' WHERE role='Source'");
    {
        Storage db(s);
        db.open();
        ScanControl remapped;
        db.scan(s,ScanMode::Incremental,0,remapped);
        CHECK(summary(db,L"Source").status==L"Location changed" && remapped.examined==0);
        CHECK(db.inventory(root,0,500).size()==321);
        CHECK(db.decisions().at(0)==decision);
    }
    CHECK(dir.parent_path()==fs::current_path() && dir.filename().wstring().find(L"inventory-")==0);
    fs::remove_all(dir);
    std::cout<<"Inventory and restart checks passed\n";
    return 0;
} catch (const StorageError& error) {
    std::wcerr<<error.message<<L"\n";return 1;
} catch (const std::exception& error) {
    std::cerr<<error.what()<<"\n";return 1;
}
