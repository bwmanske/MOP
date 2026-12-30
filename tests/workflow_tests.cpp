#include "storage.h"
#include "fixture_tree.h"
#include <algorithm>
#include <map>
#include <fstream>
#include <iostream>
#include <mutex>
#include <future>
#include <roapi.h>
using namespace mop;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("Workflow check failed at line "+std::to_string(__LINE__)); } while(false)

namespace {
// Isolated policy simulation. No API key, provider connection or media authority.
// Costs are integer microdollars. A submitted request owns its maximum cost
// until settlement, including across a simulated billing period boundary.
struct Budget {
    using Money=long long;
    struct Month { Money spent=0,reserved=0;bool warned=false; };
    struct Reservation { int month;Money bound;Text filename; };
    std::mutex mutex;
    std::map<int,Month> months;
    std::map<int,Reservation> pending;
    std::set<int> paused;
    Money limit;
    int month=1;
    explicit Budget(const Settings& s):limit(std::stoll(s.values.at(L"budget"))*1000000) {}
    Money remaining() const {
        auto& m=months.at(month);
        return limit-m.spent-m.reserved;
    }
    bool reserve(const Settings& s,int id,const fs::path& file,bool uncertain,Money maximum) {
        std::lock_guard<std::mutex> guard(mutex);
        if (!s.on(L"router") || s.values.at(L"model").find_first_not_of(L" ")==Text::npos ||
            !uncertain || maximum<=0 || pending.count(id) || !videoName(file)) return false;
        auto name=file.filename().wstring();
        if (name.empty() || name.find_first_of(L":/\\\r\n")!=Text::npos) return false;
        auto& m=months[month];
        if (maximum>remaining()) {paused.insert(id);return false;}
        pending.emplace(id,Reservation{month,maximum,name});
        m.reserved+=maximum;
        paused.erase(id);
        return true;
    }
    bool settle(int id,Money amount) {
        std::lock_guard<std::mutex> guard(mutex);
        auto ticket=pending.at(id);
        CHECK(amount>=0 && amount<=ticket.bound);
        auto& m=months.at(ticket.month);
        m.reserved-=ticket.bound;
        m.spent+=amount;
        pending.erase(id);
        if (m.warned || m.spent<limit/5*4) return false;
        m.warned=true;
        return true;
    }
    void reset(const Settings& s,const std::map<int,fs::path>& unresolved,Money maximum) {
        // The synthetic clock advances between submission batches.
        ++month;
        months[month];
        auto retry=paused;
        for (int id:retry) {
            if (!unresolved.count(id)) paused.erase(id);
            else reserve(s,id,unresolved.at(id),true,maximum);
        }
    }
};
void assistance(const fs::path& movie) {
    auto s=defaults(false);
    Budget budget(s);
    CHECK(!s.on(L"router") && budget.limit==5000000);
    CHECK(!budget.reserve(s,1,movie,true,1));
    s.values[L"router"]=L"1";
    CHECK(!validate(s).empty() && !budget.reserve(s,1,movie,true,1));
    s.values[L"model"]=L"fixture-model";
    CHECK(!budget.reserve(s,1,movie,false,1) && !budget.reserve(s,1,movie,true,0));
    TitleReview review;
    review.evidence=parseTitle(movie);
    assess(review,s);
    CHECK(review.status==L"Unidentified");
    CHECK(budget.reserve(s,1,movie,review.status==L"Unidentified",4000000));
    CHECK(budget.pending.at(1).filename==movie.filename().wstring());
    CHECK(budget.settle(1,4000000) && budget.remaining()==1000000);
    // A conflicting metadata result must not become an accepted suggestion.
    Candidate candidate;
    candidate.title=review.evidence.title;candidate.provider=L"TMDB";candidate.year=L"1990";
    review.items={candidate};assess(review,s);
    CHECK(review.status!=L"Accepted" && review.items.at(0).conflict);
    auto request=[&](int id){return budget.reserve(s,id,movie,true,1000000);};
    auto a=std::async(std::launch::async,request,2);
    auto b=std::async(std::launch::async,request,3);
    bool first=a.get(),second=b.get();
    CHECK(first!=second && budget.remaining()==0);
    CHECK(!budget.settle(first?2:3,1000000) && !request(4) && !request(5));
    CHECK(budget.months.at(1).spent==budget.limit);
    // One title was resolved manually while paused. Only #4 still needs help.
    budget.reset(s,{{4,movie}},900000);
    CHECK(budget.pending.size()==1 && budget.pending.count(4) && budget.paused.empty());
    CHECK(!budget.settle(4,100000) && budget.remaining()==4900000);
    CHECK(budget.reserve(s,6,movie,true,4900000) && !request(7));
    s.values[L"router"]=L"0";
    budget.reset(s,{{7,movie}},100000);
    CHECK(!budget.pending.count(7) && budget.paused.count(7));
    CHECK(budget.settle(6,4900000) && budget.remaining()==budget.limit);
    s.values[L"router"]=L"1";s.values[L"budget"]=L"1";
    Budget customLimit(s);
    CHECK(!customLimit.reserve(s,1,movie,true,1000001));
    CHECK(customLimit.reserve(s,2,movie,true,799999) && !customLimit.settle(2,799999));
    CHECK(customLimit.reserve(s,3,movie,true,1) && customLimit.settle(3,1));
    CHECK(customLimit.remaining()==200000);
}

// Exercise a real local notification and the normal incremental scan path.
// This harness owns the subscription. It never opens a share or a server.
struct Watch {
    HANDLE handle=INVALID_HANDLE_VALUE;
    explicit Watch(const Fields& source) {
        if (source.at(L"monitor")==L"1") {
            handle=FindFirstChangeNotificationW(source.at(L"path").c_str(),TRUE,
                FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_LAST_WRITE);
            CHECK(handle!=INVALID_HANDLE_VALUE);
        }
    }
    ~Watch(){if (handle!=INVALID_HANDLE_VALUE) FindCloseChangeNotification(handle);}
    void scan(Storage& db,const Settings& s,int index) {
        CHECK(handle!=INVALID_HANDLE_VALUE && WaitForSingleObject(handle,5000)==WAIT_OBJECT_0);
        CHECK(FindNextChangeNotification(handle));
        ScanControl progress;
        db.scan(s,ScanMode::Incremental,index,progress);
    }
};
void create(FixtureTree& tree,const fs::path& path,bool stable=true) {
    tree.destination(path);
    auto h=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    CHECK(h!=INVALID_HANDLE_VALUE);
    DWORD bytes=0;
    bool ok=WriteFile(h,"generated",9,&bytes,nullptr) && bytes==9;
    CloseHandle(h);
    CHECK(ok);
    if (stable) fs::last_write_time(path,fs::file_time_type::clock::now()-std::chrono::hours(1));
}
std::string read(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    CHECK(in.good());
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
void workflow(FixtureTree& tree,const fs::path& root) {
    auto src=root/L"Inbox",library=root/L"Library",stage=root/L"Stage",other=root/L"Other";
    auto temp=src/L"Temporary",movie=src/L"Harbor (2020).mkv";
    for (auto& dir:{src,library,other,temp}) tree.ensure(dir);
    auto s=defaults(false);
    s.values[L"data"]=(root/L"Data").wstring();
    s.values[L"Movie"]=stage.wstring();
    s.values[L"temporary"]=temp.wstring();
    s.values[L"exclude"]=L"Global*";
    for (auto& dir:{src,other}) {
        auto f=rootDefaults(true);f[L"path"]=dir.wstring();s.sources.push_back(f);
    }
    auto plex=rootDefaults(false);plex[L"path"]=library.wstring();s.plex.push_back(plex);
    s.sources[0][L"monitor"]=L"1";s.sources[0][L"exclude"]=L"Skip*";
    CHECK(s.on(L"dry") && validate(s).empty());
    auto roots=scanRoots(s);
    Watch enabled(s.sources[0]),disabled(s.sources[1]);
    CHECK(disabled.handle==INVALID_HANDLE_VALUE);
    PlexSnapshot snap;
    snap.complete=snap.movies=true;
    {
        Storage db(s);db.open();
        ScanControl control;db.scan(s,ScanMode::Full,-1,control);
        create(tree,other/L"Unwatched.mkv");
        create(tree,temp/L"Part.mkv");create(tree,src/L"Global.mkv");create(tree,src/L"Skip.mkv");
        create(tree,src/L"Growing.mkv",false);create(tree,movie);
        enabled.scan(db,s,0);
        CHECK(db.inventory(roots[1],0,10).empty());
        auto files=db.inventory(roots[0],0,10);
        CHECK(files.size()==2);
        for (auto& f:files) CHECK(f.oldEnough==(fs::path(f.path).filename()==movie.filename()));
        auto stamp=fs::last_write_time(movie);
        int lookups=0;
        db.identify(s,[&](const Lookup& request) {
            ++lookups;
            CHECK(request.evidence.filename==movie.filename().wstring());
            Matches result;Candidate c;c.provider=L"TMDB";c.id=L"17";c.title=L"Harbor";c.year=L"2020";
            result.items.push_back(c);return result;
        });
        CHECK(lookups==1);
        auto report=db.coverage(snap);
        auto it=std::find_if(report.rows.begin(),report.rows.end(),[](const Proposal& p){return p.eligible;});
        CHECK(it!=report.rows.end() && it->target==(stage/movie.filename()).wstring());
        auto plan=*it;
        int calls=0;
        auto offline=readPlex([&](const Text&){++calls;return Response{503,L"private fixture response",0};},
            {},false,[](unsigned){return true;});
        CHECK(!offline.complete && calls==4);
        db.recordProvider(2,true);db.recordProvider(2,false);
        CHECK(db.providerHealth(2).find(L"Failed · last OK")==0);
        bool refused=false;
        try {db.savePlans(offline,{plan},false);} catch(const StorageError&){refused=true;}
        CHECK(refused && db.previews().jobs.empty());
        db.record(Outcome::Failed,L"Fixture coverage",L"Service unavailable");
        db.savePlans(snap,{plan},false);
        CHECK(db.previews().jobs.size()==1 && !db.pendingTransfers());
        refused=false;
        try {db.approveStaging(snap,{plan});} catch(const StorageError&){refused=true;}
        CHECK(refused && !db.pendingTransfers());
        CHECK(read(movie)=="generated" && fs::last_write_time(movie)==stamp && !fs::exists(stage));
        assistance(movie);
        CHECK(!db.pendingTransfers() && !fs::exists(stage));
    }
    Storage db(s);db.open();
    CHECK(db.previews().jobs.size()==1 && !db.pendingTransfers());
    auto now=time(nullptr);
    db.record(Outcome::Failed,L"Expired failure",L"",now-30*86400-1);
    db.record(Outcome::Failed,L"Boundary failure",L"",now-30*86400);
    CHECK(db.purge(now)==1 && db.inventory(roots[0],0,10).size()==2);
    auto live=root/L"history.csv",dry=root/L"preview.csv";
    db.exportCsv(live,false);db.exportCsv(dry,true);
    auto history=read(live),preview=read(dry);
    CHECK(history.find("Boundary failure")!=std::string::npos && history.find("Expired failure")==std::string::npos);
    CHECK(history.find("Service unavailable")!=std::string::npos && history.find("private fixture response")==std::string::npos);
    CHECK(history.find("Simulated")==std::string::npos && preview.find("Simulated")!=std::string::npos);
    CHECK(preview.find("Fixture coverage")==std::string::npos && db.previews().jobs.size()==1);
    CHECK(db.providerHealth(2).find(L"Failed · last OK")==0);
    s.values[L"dry"]=L"0";db.titleSettings(s);
    CHECK(!db.pendingTransfers() && !fs::exists(stage) && read(movie)=="generated");
    s.values[L"dry"]=L"1";db.enterDryRun();
    s.sources[0][L"exclude"]=L"Skip*;Harbor*";
    create(tree,src/L"SkipAgain.mkv");
    enabled.scan(db,s,0);
    CHECK(db.inventory(roots[0],0,10).size()==2 && !fs::exists(stage));
    for (auto& file:db.inventory(roots[0],0,10))
        if (fs::path(file.path).filename()==movie.filename()) CHECK(file.available);
}
}
int wmain(int argc,wchar_t**) try {
    CHECK(argc==1 && fs::current_path()==fs::path(MOP_TEST_ROOT));
    CHECK(SUCCEEDED(RoInitialize(RO_INIT_MULTITHREADED)));
    FixtureTree tree(fs::current_path());
    auto root=fs::current_path()/(L"Workflow-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    tree.ensure(root);
    workflow(tree,root);
    RoUninitialize();
    std::cout<<"Local workflow and simulated allowance checks passed\n";
} catch(const StorageError& e){std::wcerr<<e.message;return 1;}
catch(const std::exception& e){std::cerr<<e.what();return 1;}
