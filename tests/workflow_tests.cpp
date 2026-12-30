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
    struct Month { Money limit=0,spent=0,reserved=0;bool warned=false; };
    struct Reservation { int month;Money bound;Text filename; };
    mutable std::mutex mutex;
    std::map<int,Month> months;
    std::map<int,Reservation> pending;
    std::set<int> paused;
    int month=1;
    static Money cap(const Settings& s) {
        auto& value=s.values.at(L"budget");
        CHECK(!value.empty() && value.size()<=8 && value.find_first_not_of(L"0123456789")==Text::npos);
        auto dollars=std::stoll(value);
        CHECK(dollars>0);
        return dollars*1000000;
    }
    explicit Budget(const Settings& s) { months[month].limit=cap(s); }
    static Money available(const Month& m) {
        return std::max<Money>(0,m.limit-m.spent-m.reserved);
    }
    Money remaining() const {
        std::lock_guard<std::mutex> guard(mutex);
        return available(months.at(month));
    }
    bool reserve(const Settings& s,int id,const fs::path& file,bool uncertain,Money maximum) {
        std::lock_guard<std::mutex> guard(mutex);
        months.at(month).limit=cap(s);
        return reserveLocked(s,id,file,uncertain,maximum);
    }
private:
    bool reserveLocked(const Settings& s,int id,const fs::path& file,bool uncertain,Money maximum) {
        if (!s.on(L"router") || s.values.at(L"model").find_first_not_of(L" ")==Text::npos ||
            !uncertain || maximum<=0 || pending.count(id) || !videoName(file)) return false;
        auto name=file.filename().wstring();
        if (name.empty() || name.find_first_of(L":/\\\r\n")!=Text::npos) return false;
        auto& m=months[month];
        if (maximum>available(m)) {paused.insert(id);return false;}
        pending.emplace(id,Reservation{month,maximum,name});
        m.reserved+=maximum;
        paused.erase(id);
        return true;
    }
public:
    bool settle(int id,Money amount) {
        std::lock_guard<std::mutex> guard(mutex);
        auto ticket=pending.at(id);
        CHECK(amount>=0 && amount<=ticket.bound);
        auto& m=months.at(ticket.month);
        m.reserved-=ticket.bound;
        m.spent+=amount;
        pending.erase(id);
        if (m.warned || m.spent<m.limit/5*4) return false;
        m.warned=true;
        return true;
    }
    void reset(const Settings& s,const std::map<int,fs::path>& unresolved,Money maximum) {
        std::lock_guard<std::mutex> guard(mutex);
        auto limit=cap(s);
        months[++month].limit=limit;
        auto retry=paused;
        for (int id:retry) {
            if (!unresolved.count(id)) paused.erase(id);
            else reserveLocked(s,id,unresolved.at(id),true,maximum);
        }
    }
};
void assistance(const fs::path& movie) {
    auto s=defaults(false);
    Budget budget(s);
    CHECK(!s.on(L"router") && budget.remaining()==5000000);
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
    CHECK(budget.months.at(1).spent==5000000);
    // One title was resolved manually while paused. Only #4 still needs help.
    budget.reset(s,{{4,movie}},900000);
    CHECK(budget.pending.size()==1 && budget.pending.count(4) && budget.paused.empty());
    CHECK(!budget.settle(4,100000) && budget.remaining()==4900000);
    CHECK(budget.reserve(s,6,movie,true,4900000) && !request(7));
    s.values[L"router"]=L"0";
    budget.reset(s,{{7,movie}},100000);
    CHECK(!budget.pending.count(7) && budget.paused.count(7));
    CHECK(budget.settle(6,4900000) && budget.remaining()==5000000);
    s.values[L"router"]=L"1";s.values[L"budget"]=L"1";
    Budget customLimit(s);
    CHECK(customLimit.remaining()==1000000);
    CHECK(!customLimit.reserve(s,1,movie,true,1000001));
    CHECK(customLimit.reserve(s,2,movie,true,799999) && !customLimit.settle(2,799999));
    CHECK(customLimit.reserve(s,3,movie,true,1) && customLimit.settle(3,1));
    CHECK(customLimit.remaining()==200000);
    s.values[L"budget"]=L"5";
    Budget changed(s);
    CHECK(changed.reserve(s,1,movie,true,1000000) && !changed.settle(1,1000000));
    s.values[L"budget"]=L"1";
    CHECK(!changed.reserve(s,2,movie,true,1) && changed.remaining()==0);
    s.values[L"budget"]=L"5";
    CHECK(changed.reserve(s,3,movie,true,3000000) && changed.remaining()==1000000);
    s.values[L"budget"]=L"2";
    CHECK(!changed.reserve(s,4,movie,true,1) && changed.remaining()==0);
    CHECK(changed.months.at(1).spent==1000000 && changed.months.at(1).reserved==3000000);
    s.values[L"budget"]=L"1";
    changed.reset(s,{{4,movie}},2000000);
    CHECK(changed.paused.count(4) && !changed.pending.count(4) && changed.remaining()==1000000);
    CHECK(!changed.settle(3,500000) && changed.months.at(1).spent==1500000);
    CHECK(changed.remaining()==1000000);
    s.values[L"budget"]=L"3";
    changed.reset(s,{{4,movie}},2000000);
    CHECK(changed.pending.count(4) && changed.paused.empty() && changed.remaining()==1000000);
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
    void scan(Storage& db,const Settings& s,int index,int added,int modified,time_t now=std::time(nullptr)) {
        CHECK(handle!=INVALID_HANDLE_VALUE && WaitForSingleObject(handle,5000)==WAIT_OBJECT_0);
        CHECK(FindNextChangeNotification(handle));
        ScanControl progress;
        db.scan(s,ScanMode::Incremental,index,progress,now);
        CHECK(progress.completed==1);
        auto reports=db.summaries();
        auto row=std::find_if(reports.begin(),reports.end(),[&](const ScanSummary& r) {
            return r.role==L"Source" && r.path==s.sources.at(index).at(L"path");
        });
        CHECK(row!=reports.end() && row->status==L"Complete" && !row->errors && !row->missing);
        CHECK(row->added==added && row->modified==modified);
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
using Expected=std::map<Text,std::pair<long long,bool>>;
void inventory(Storage& db,const std::vector<ScanRoot>& roots,Expected expected) {
    CHECK(db.inventory(roots.at(1),0,10).empty());
    auto rows=db.inventory(roots.at(0),0,100);
    CHECK(rows.size()==expected.size());
    for (auto& f:rows) {
        auto it=expected.find(f.path);
        CHECK(it!=expected.end() && f.available && f.size==it->second.first && f.oldEnough==it->second.second);
        expected.erase(it);
    }
    CHECK(expected.empty());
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
    snap.complete=snap.movies=true;snap.status=PlexStatus::Checked;
    Expected expected{{L"Growing.mkv",{9,false}},{movie.filename().wstring(),{9,true}}};
    const std::string marker="synthetic-private-marker";
    const Text privateText(marker.begin(),marker.end());
    std::vector<Text> diagnostics;
    {
        Storage db(s);db.open();
        ScanControl control;db.scan(s,ScanMode::Full,-1,control);
        create(tree,other/L"Unwatched.mkv");
        create(tree,temp/L"Part.mkv");create(tree,src/L"Global.mkv");create(tree,src/L"Skip.mkv");
        create(tree,src/L"Growing.mkv",false);create(tree,movie);
        enabled.scan(db,s,0,2,0);
        inventory(db,roots,expected);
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
        db.recordProvider(2,true);
        auto failedCheck=[&](unsigned code,PlexStatus expectedStatus) {
            int calls=0;
            auto failed=readPlex([&](const Text&)->Response {
                ++calls;
                if (!code) throw std::runtime_error(marker);
                return {code,privateText,0};
            },{},false,[](unsigned){return true;});
            CHECK(!failed.complete && failed.status==expectedStatus && calls==(code==503?4:1));
            CHECK(failed.message().find(privateText)==Text::npos);
            db.recordProvider(2,failed.complete);
            auto display=db.coverage(failed);
            CHECK(!display.serverComplete && display.message.find(failed.message())==0);
            CHECK(display.message.find(privateText)==Text::npos);
            db.record(Outcome::Failed,L"Library coverage",display.message);
            diagnostics.push_back(display.message);
            return failed;
        };
        failedCheck(401,PlexStatus::Authentication);
        failedCheck(200,PlexStatus::Invalid);
        failedCheck(0,PlexStatus::Invalid);
        auto offline=failedCheck(503,PlexStatus::Unavailable);
        CHECK(db.providerHealth(2).find(L"Failed · last OK")==0);
        bool refused=false;
        try {db.savePlans(offline,{plan},false);} catch(const StorageError&){refused=true;}
        CHECK(refused && db.previews().jobs.empty());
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
    for (bool simulated:{false,true}) {
        for (auto& event:db.events(0,100,simulated)) {
            CHECK(event.action.find(privateText)==Text::npos && event.detail.find(privateText)==Text::npos);
            if (event.action==L"Library coverage") {
                CHECK(!simulated && event.result==L"Failed");
                auto it=std::find(diagnostics.begin(),diagnostics.end(),event.detail);
                CHECK(it!=diagnostics.end());
                diagnostics.erase(it);
            }
        }
    }
    CHECK(diagnostics.empty());
    auto live=root/L"history.csv",dry=root/L"preview.csv";
    db.exportCsv(live,false);db.exportCsv(dry,true);
    auto history=read(live),preview=read(dry);
    CHECK(history.find("Boundary failure")!=std::string::npos && history.find("Expired failure")==std::string::npos);
    CHECK(history.find(marker)==std::string::npos && preview.find(marker)==std::string::npos);
    for (auto text:{"Plex unavailable","Plex authentication paused","Invalid Plex response"})
        CHECK(history.find(text)!=std::string::npos);
    CHECK(history.find("Simulated")==std::string::npos && preview.find("Simulated")!=std::string::npos);
    CHECK(preview.find("Library coverage")==std::string::npos && db.previews().jobs.size()==1);
    CHECK(db.providerHealth(2).find(L"Failed · last OK")==0);
    s.values[L"dry"]=L"0";db.titleSettings(s);
    CHECK(!db.pendingTransfers() && !fs::exists(stage) && read(movie)=="generated");
    s.values[L"dry"]=L"1";db.enterDryRun();
    s.sources[0][L"exclude"]=L"Skip*;Harbor*";
    create(tree,src/L"SkipAgain.mkv");
    create(tree,src/L"Next.mkv");
    expected[L"Next.mkv"]={9,true};
    enabled.scan(db,s,0,1,0,now);
    inventory(db,roots,expected);

    // Simulate a writer finishing a download with a backdated timestamp.
    auto growing=src/L"Growing.mkv";
    { std::ofstream out(growing,std::ios::binary|std::ios::app);CHECK(out<<"-done"); }
    fs::last_write_time(growing,fs::file_time_type::clock::now()-std::chrono::hours(1));
    expected[L"Growing.mkv"]={14,false};
    enabled.scan(db,s,0,0,1,now+10);
    inventory(db,roots,expected);
    auto interval=std::stoll(s.values.at(L"stable"))*60;
    create(tree,src/L"Before.mkv");
    expected[L"Before.mkv"]={9,true};
    enabled.scan(db,s,0,1,0,now+10+interval-5);
    inventory(db,roots,expected);
    create(tree,src/L"After.mkv");
    expected[L"After.mkv"]={9,true};
    expected[L"Growing.mkv"]={14,true};
    enabled.scan(db,s,0,1,0,now+10+interval+10);
    inventory(db,roots,expected);
    CHECK(read(movie)=="generated" && read(growing)=="generated-done" && !fs::exists(stage));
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
