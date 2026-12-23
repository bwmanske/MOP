#include "storage.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace mop;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("Check failed at line "+std::to_string(__LINE__)); } while(false)
template<class F> bool rejected(F f) {
    try { f(); return false; } catch (const StorageError&) { return true; }
}
std::string bytes(const fs::path& file) {
    std::ifstream in(file,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),{}};
}

int main() try {
    auto dir=fs::current_path()/(L"storage-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(dir));
    Settings s=defaults();
    s.values.at(L"data")=(dir/L"Data").wstring();
    s.sources.push_back(rootDefaults(true));
    auto source=dir/L"Incoming";
    s.sources[0].at(L"path")=source.wstring();
    CHECK(fs::create_directory(source));
    auto example=source/L"example.mkv";
    std::ofstream(example)<<"unchanged";
    auto stamp=fs::last_write_time(example);
    auto manual=dir/L"Data/Backups/Manual.sqlite";
    auto exportFile=dir/L"review.mopdecisions";
    auto csv=dir/L"activity.csv";
    auto now=time(nullptr);
    Decision one{L"title-1",L"Café",L"TMDB",L"15",L"Accepted"};
    Decision two{L"title-1",L"New title",L"TMDB",L"18",L"Accepted"};
    fs::path database;
    {
        Storage db(s);
        db.open();
        database=db.database();
        CHECK(db.ready() && fs::exists(database));
        CHECK(db.maintain(now));
        CHECK(!db.maintain(now+86400));
        db.record(Outcome::Simulated,L"Preview",L"No changes",now);
        db.record(Outcome::Completed,L"Old",L"",now-30*86400-1);
        db.record(Outcome::Failed,L"Test",L"=formula,\"reason\"",now-30*86400);
        CHECK(db.purge(now)==1);
        CHECK(db.events(0,5,false).size()==2);
        CHECK(db.events(0,5,true).at(0).result==L"Simulated");
        db.exportCsv(csv,false);
        CHECK(bytes(csv).find("Preview")==std::string::npos);
        CHECK(bytes(csv).find("'=formula,\"\"reason\"\"")!=std::string::npos);
        CHECK(rejected([&]{db.exportCsv(csv,true);}));
        CHECK(rejected([&]{db.backup(source/L"forbidden.sqlite");}));
        db.remember(one);
        db.exportDecisions(exportFile);
        db.backup(manual);
        auto original=bytes(manual);
        Settings unavailable=s;
        unavailable.values.at(L"data")=(dir/L"OtherData").wstring();
        unavailable.values.at(L"backup")=(dir/L"Blocked").wstring();
        std::ofstream(dir/L"Blocked")<<"not a directory";
        Storage retry(unavailable);
        retry.open();
        bool blocked=false;
        try { retry.maintain(now); } catch (const std::exception&) { blocked=true; }
        CHECK(blocked && bytes(dir/L"Blocked")=="not a directory");
        fs::remove(dir/L"Blocked");
        CHECK(retry.maintain(now));
        CHECK(rejected([&]{db.backup(manual);}));
        db.remember(two);
        CHECK(db.importDecisions(exportFile,{})==0 && db.decisions().at(0)==two);
        CHECK(db.importDecisions(exportFile,[](const Decision&,const Decision&){return true;})==1);
        CHECK(db.decisions().at(0)==one);
        CHECK(!db.maintain(now));
        for (int i=1;i<10;++i) {
            db.record(Outcome::Completed,L"Manual backup",L"",now+i*86400);
            CHECK(db.maintain(now+i*86400));
        }
        CHECK(bytes(manual)==original);
        int count=0;
        for (auto& entry:fs::directory_iterator(db.backupFolder()))
            if (entry.path().filename().wstring().find(L"MOP-auto-")==0) ++count;
        CHECK(count==7);
        CHECK(rejected([&]{db.restore(exportFile);}));
        CHECK(db.ready() && db.decisions().at(0)==one);
        db.rebuild();
        CHECK(db.decisions().empty() && db.events(0,1,true).empty());
        CHECK(db.importDecisions(exportFile,{})==1);
        db.restore(manual);
        CHECK(db.decisions().at(0)==one && db.events(0,10,true).size()==1);
        CHECK(!db.maintain(now+9*86400));
        CHECK(db.maintain(now+10*86400));
    }
    {
        Storage reopened(s);
        reopened.open();
        CHECK(reopened.decisions().at(0)==one);
    }
    std::ofstream(database,std::ios::binary)<<"damaged database";
    {
        Storage broken(s);
        CHECK(rejected([&]{broken.open();}));
        CHECK(!broken.ready() && bytes(database)=="damaged database");
        CHECK(rejected([&]{broken.restore(csv);}));
        CHECK(bytes(database)=="damaged database");
        broken.restore(manual);
        CHECK(broken.decisions().at(0)==one);
    }
    bool preserved=false;
    for (auto& entry:fs::directory_iterator(database.parent_path()))
        if (entry.path().extension()==L".sqlite" && bytes(entry.path())=="damaged database") preserved=true;
    CHECK(preserved && bytes(example)=="unchanged" && fs::last_write_time(example)==stamp);
    CHECK(std::distance(fs::directory_iterator(source),fs::directory_iterator())==1);
    CHECK(dir.parent_path()==fs::current_path() && dir.filename().wstring().find(L"storage-")==0);
    fs::remove_all(dir);
    std::cout<<"Storage checks passed\n";
    return 0;
} catch (const StorageError& e) {
    std::wcerr<<e.message<<L"\n"; return 1;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<"\n"; return 1;
}
