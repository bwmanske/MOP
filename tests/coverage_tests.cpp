#include "storage.h"
#include <iostream>
#include <fstream>
#include <roapi.h>
using namespace mop;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("Failure at line "+std::to_string(__LINE__)); } while (false)
namespace {
void services() {
    int calls=0,refresh=0;
    PlexGet fake=[&](const Text& url)->Response {
        ++calls;
        if (url==L"/library/sections") return {200,LR"({"MediaContainer":{"size":2,"Directory":[{"type":"show","key":"2"},{"type":"movie","key":"1"}]}})"};
        if (url.find(L"/refresh")!=Text::npos) {++refresh;return {200,{}};}
        if (url.find(L"type=2")!=Text::npos) return {200,LR"({"MediaContainer":{"totalSize":1,"size":1,"Metadata":[{"ratingKey":"12","Guid":[{"id":"tvdb://88"}]}]}})"};
        if (url.find(L"type=4")!=Text::npos) return {200,LR"({"MediaContainer":{"totalSize":1,"size":1,"Metadata":[{"grandparentTitle":"Pier","grandparentRatingKey":"12","parentIndex":1,"index":3,"Media":[{"Part":[{"file":"three.mkv"}]}]}]}})"};
        if (url.find(L"Start=1")!=Text::npos) return {200,LR"({"MediaContainer":{"offset":1,"totalSize":2,"size":1,"Metadata":[{"title":"Test","Media":[{"Part":[{"file":"B.mp4"}]}]}]}})"};
        return {200,LR"({"MediaContainer":{"offset":0,"totalSize":2,"size":1,"Metadata":[{"title":"Film","Guid":[{"id":"tmdb://7"}],"Media":[{"Part":[{"file":"A.mp4"}]}]}]}})"};
    };
    std::vector<unsigned> delays;
    Wait immediate=[&](unsigned delay){delays.push_back(delay);return true;};
    int attempts=0;
    PlexGet unavailable=[&](auto&){++attempts;return Response{503,{},0};};
    CHECK(!readPlex(unavailable,{},false,immediate).complete && attempts==4);
    CHECK(delays==std::vector<unsigned>({1,2,4}));
    attempts=0;delays.clear();
    auto retry=readPlex([&](auto& path){return ++attempts==1?Response{429,{},7}:fake(path);},{},true,immediate);
    CHECK(retry.complete && attempts==2 && delays==std::vector<unsigned>{7});
    attempts=0;
    CHECK(!readPlex(unavailable,{},false,[](unsigned){return false;}).complete && attempts==1);
    int denied=0;
    auto blocked=plexSession([&](auto&){++denied;return Response{403,{}};});
    CHECK(!readPlex(blocked).complete && !readPlex(blocked).complete && denied==1);
    CHECK(readPlex(plexSession(fake),{},true).complete);
    calls=0;
    auto s=readPlex(fake);
    CHECK(!refreshPlex(blocked,s,true,true) && denied==1);
    attempts=0;CHECK(!refreshPlex(unavailable,s,true,true) && attempts==1);
    CHECK(s.complete && calls==5 && s.parts.size()==3 && s.parts[0].id==L"88" && s.parts[0].episode==3);
    CHECK(s.parts[1].id==L"7");
    CHECK(!refreshPlex(fake,s,true,false) && !refresh);
    CHECK(refreshPlex(fake,s,true,true) && refresh==2);
    CHECK(!refreshPlex(fake,s,false,true) && refresh==2);
    CHECK(refreshPlex(fake,s,false,false) && refresh==4);
    CHECK(!refreshPlex(fake,s,false,false,[]{return true;}) && refresh==4);
    CHECK(!readPlex(fake,[]{return true;}).complete);
    CHECK(!readPlex([](auto&){return Response{401,{}};}).complete);
    auto bad=readPlex([&](auto& url){return url.find(L"Start=1")==Text::npos?fake(url):Response{200,L"{}"};});
    CHECK(!bad.complete && bad.parts.empty() && !refreshPlex(fake,bad,false,true));
}
MediaItem video(Text path,Text role) {
    MediaItem m;
    m.copy.path=path;m.copy.role=role;
    m.evidence=parseTitle(path);
    auto& c=m.title;
    c.title=m.evidence.title;c.year=L"2020";c.complete=true;
    c.provider=m.evidence.tv()?L"TheTVDB":L"TMDB";c.id=m.evidence.tv()?L"88":L"7";
    c.episodes=L"E1 Arrival (2020)   /   E2 The Beacon (2020)   /   E3 Home (2020)";
    m.total=3;return m;
}
Proposal find(const Coverage& c,Text episode={},Text role=L"Source") {
    for (auto& p:c.rows) if (p.source.role==role && p.episode.find(episode)==0) return p;
    throw std::runtime_error("Missing coverage row");
}
void grouping(const fs::path& root) {
    auto s=defaults();
    s.values[L"TV"]=(root/L"tv").wstring();s.values[L"Movie"]=(root/L"movies").wstring();
    auto pack=video(L"Pier (2020) S01E01E02E03.mkv",L"Source");
    auto one=video(L"Pier (2020) S01E01.mp4",L"Plex"),three=video(L"Pier (2020) S01E03.mp4",L"Plex");
    PlexSnapshot server;
    server.complete=server.movies=server.shows=true;
    server.parts={{one.copy.path,L"Pier",L"88",{},L"2",1,1},{three.copy.path,L"Pier",L"88",{},L"2",1,3}};
    auto check=[&]{return reconcile({pack,one,three},{},server,true,s);};
    auto report=check();
    CHECK(find(report,L"E01").status==L"Existing in Plex" && !find(report,L"E03").eligible);
    auto middle=find(report,L"E02");
    CHECK(middle.eligible && middle.status==L"Missing episode" && middle.block.empty());
    CHECK(middle.target==(root/L"tv"/L"Pier (2020) S01 E03"/L"S01E01E02E03-Arrival $ The Beacon $ Home.mkv").wstring());
    CHECK(!find(reconcile({pack},{},{},false,s)).eligible);
    server.parts[0].episode=2;CHECK(!find(check(),L"E02").eligible);
    CHECK(find(check(),L"E03").status==L"Existing in Plex");
    auto differentSeason=pack;differentSeason.evidence.season=2;
    CHECK(find(reconcile({differentSeason,one,three},{},server,true,s)).eligible);
    CHECK(reconcile({pack,one},{},server,true,s,[]{return true;}).rows.empty());
    server.parts.clear();CHECK(check().unrecognized && !find(check()).eligible);
    CHECK(find(reconcile({pack},{},server,true,s)).status==L"New season pack");
    pack.total=100;CHECK(find(reconcile({pack},{},server,true,s)).target.find(L"S01E001")!=Text::npos);
    pack.total=0;CHECK(find(reconcile({pack},{},server,true,s)).target.find(L" E00")!=Text::npos);
    auto special=video(L"Pier (2020) S00E01.mkv",L"Source");
    CHECK(find(reconcile({special},{},server,true,s)).target.find(L"Season 00")!=Text::npos);
    auto film=video(L"Colorized - Café (2020).mkv",L"Source"),original=video(L"Café (2020).mp4",L"Plex");
    auto source=video((root/L"Source"/L"Café (2020).mkv").wstring(),L"Source");
    auto disk=video((root/L"Library"/L"Café (2020).mp4").wstring(),L"Plex");
    auto mapped=(root/L"LIBRARY"/L"Café (2020).mp4").generic_wstring();
    server.parts={{mapped,L"Café",L"7",{},L"1"}};
    CHECK(find(reconcile({source,disk},{},server,true,s)).status==L"Existing in Plex");
    server.parts.front().path=(root/L"Elsewhere"/L"Café (2020).mp4").wstring();
    auto mismatch=reconcile({source,disk},{},server,true,s);
    CHECK(mismatch.unrecognized && !find(mismatch).eligible);
    CHECK(!find(reconcile({source,disk},{},server,false,s)).eligible);
    server.parts={{original.copy.path,L"Café",L"7",{},L"1"}};
    CHECK(find(reconcile({film,original},{},server,true,s)).eligible);
    film.evidence.edition.clear();
    CHECK(!find(reconcile({film,original},{},server,true,s)).eligible);
    film.copy.file=5;original.copy.file=6;
    Comparison pair;pair.a=film.copy;pair.b=original.copy;pair.confirmed=true;
    pair.a.path=L"Café (2020).mkv";
    pair.a.digest=L"A";pair.b.digest=L"B";
    pair.a.quality={1920,1080,1300,50,60,5,320};
    pair.b.quality={1280,720,750,50,60,5,320};
    auto upgrade=find(reconcile({film,original},{pair},server,true,s));
    CHECK(upgrade.status.find(L"Potential upgrade")==0 && !upgrade.eligible);
    server.parts.front().id=L"88";server.parts.front().title=L"Alternate language";
    auto localized=film;localized.title.id=L"88";localized.title.title=L"Local release";
    CHECK(!find(reconcile({localized,original},{},server,true,s)).eligible);
    server.parts.front().title=L"Café";
    CHECK(find(reconcile({film},{},server,true,s)).eligible);
    server.parts.front().id.clear();
    CHECK(find(reconcile({film,original},{},server,true,s)).status.find(L"Conflict")==0);
    CHECK(find(reconcile({film},{},server,true,s),{},L"Server").status.find(L"Server only")==0);
    CHECK(spelling(L"Café")==L"Cafe" && spelling(L"Cafe\u0301")==L"Cafe");
    CHECK(!destinationIssue((root/L"NUL.mkv").wstring()).empty());
}
void seasonWorkflow(const fs::path& root) {
    auto src=root/L"episodes",plex=root/L"library",stage=root/L"staging";
    fs::create_directory(src);fs::create_directory(plex);
    auto pack=src/L"Pier (2020) S01E01E02E03.mkv";
    auto other=src/L"Pier (2020) S01E02.mp4";
    auto one=plex/L"Pier (2020) S01E01.mp4",three=plex/L"Pier (2020) S01E03.mp4";
    for (auto& file:{pack,other,one,three}) {
        std::ofstream(file)<<file.filename().string();
        fs::last_write_time(file,fs::file_time_type::clock::now()-std::chrono::hours(2));
    }
    auto s=defaults();
    s.values[L"data"]=(root/L"season-db").wstring();s.values[L"TV"]=stage.wstring();
    s.sources.push_back(rootDefaults(true));s.plex.push_back(rootDefaults(false));
    s.sources.front()[L"path"]=src.wstring();s.plex.front()[L"path"]=plex.wstring();
    PlexSnapshot snap;
    snap.complete=snap.shows=true;
    snap.parts={{one.wstring(),L"Pier",L"88",{},L"1",1,1},{three.wstring(),L"Pier",L"88",{},L"1",1,3}};
    {
        Storage db(s);db.open();ScanControl scan;db.scan(s,ScanMode::Full,-1,scan);
        db.identify(s,[](const Lookup& q) {
            Matches result;
            auto c=video(q.evidence.filename,L"Source").title;
            if (q.evidence.episodes.size()==1) {
                auto number=q.evidence.episodes.front();
                c.episodes=number==1?L"E1 Arrival (2020)":number==2?L"E2 The Beacon (2020)":L"E3 Home (2020)";
            }
            c.seasonTotal=3;
            result.items.push_back(c);
            return result;
        });
        auto report=db.coverage(snap);
        auto missing=find(report,L"E02");
        CHECK(missing.eligible && !find(report,L"E01").eligible && !find(report,L"E03").eligible);
        CHECK(missing.detail.find(L"Duplicate")!=Text::npos && missing.source.path==pack.wstring());
        db.planDraft(&missing,false);
    }
    Storage db(s,[](const Copy&,const Settings&,const Canceled&){return Text{};});db.open();
    auto rows=db.coverage(snap);
    auto missing=find(rows,L"E02");
    CHECK(missing.draft==missing.target && missing.draft.find(L"S01 E03")!=Text::npos);
    std::vector<Proposal> both;
    for (auto& row:rows.rows) if (row.eligible) both.push_back(row);
    CHECK(both.size()==2);
    bool rejected=false;
    try {db.savePlans(snap,both,false);} catch (const StorageError&) {rejected=true;}
    CHECK(rejected && db.events(0,10,true).empty());
    db.savePlans(snap,{missing},false);
    CHECK(db.previews().jobs.size()==1 && db.previews().jobs.front().key==missing.key());
    CHECK(missing.number==L"S01e02" && missing.interval==2 && missing.parts==3);
    CHECK(missing.airYear==L"2020" && missing.episodeName==L"The Beacon");
    CHECK(db.events(0,10,true).size()==1 && find(db.coverage(snap),L"E02").decision==L"Planned");
    CHECK(fs::exists(pack) && !fs::exists(stage));
    snap.parts[0].episode=2;
    auto changed=find(db.coverage(snap),L"E02");
    CHECK(!changed.eligible && changed.decision==L"Needs review");
    snap.parts[0].episode=1;
    bool blocked=false;
    try {db.approveStaging(snap,{missing});} catch (const StorageError&) {blocked=true;}
    CHECK(blocked && !db.pendingTransfers() && !fs::exists(stage));
    s.values[L"dry"]=L"0";
    db.titleSettings(s);
    CHECK(!db.pendingTransfers());
    db.approveStaging(snap,{missing});
    CHECK(db.pendingTransfers() && fs::exists(pack));
    db.suspendTransfers();
    CHECK(!db.pendingTransfers() && fs::exists(pack));
    db.approveStaging(snap,{missing});
    CHECK(db.runTransfers(snap).find(L"Staged 1")!=Text::npos);
    CHECK(fs::exists(missing.target) && !fs::exists(pack) && fs::exists(other));
    CHECK(!db.pendingTransfers() && db.events(0,10,true).size()==1);
}
void persist(const fs::path& root) {
    auto src=root/L"in",plex=root/L"plex",dest=root/L"movie";
    fs::create_directory(src);fs::create_directory(plex);
    auto file=src/L"Coast (2020).mkv";
    std::ofstream(file)<<"synthetic";
    fs::last_write_time(file,fs::file_time_type::clock::now()-std::chrono::hours(1));
    auto settings=defaults();
    settings.values[L"data"]=(root/L"db").wstring();
    settings.values[L"Movie"]=dest.wstring();
    settings.sources.push_back(rootDefaults(true));settings.plex.push_back(rootDefaults(false));
    settings.sources.front()[L"path"]=src.wstring();settings.plex.front()[L"path"]=plex.wstring();
    PlexSnapshot server;server.complete=server.movies=server.shows=true;server.sections.insert(L"1");
    {
        Storage db(settings);db.open();ScanControl scan;
        db.scan(settings,ScanMode::Full,-1,scan);
        db.identify(settings,[](const Lookup&){
            Matches found;Candidate c;c.provider=L"TMDB";c.id=L"10";c.title=L"Coast";c.year=L"2020";
            found.items.push_back(c);return found;
        });
        for (auto path:{db.database().parent_path(),db.backupFolder()}) {
            auto next=settings;
            next.values[L"data"]=(root/L"newdata").wstring();
            next.sources.push_back(rootDefaults(true));next.sources.back()[L"path"]=path.wstring();
            CHECK(validate(next).empty() && !db.safeScope(next));
            bool refused=false;
            try {db.titleSettings(next);} catch (const StorageError&) {refused=true;}
            CHECK(refused);
        }
        int polls=0;
        bool canceled=false;
        try {db.coverage(server,[&]{return ++polls==3;});} catch (const StorageError&) {canceled=true;}
        CHECK(canceled && polls==3);
        auto proposal=find(db.coverage(server));
        CHECK(proposal.eligible && proposal.target==(dest/file.filename()).wstring());
        auto reject=[&](PlexSnapshot snap,Proposal row) {
            try { db.savePlans(snap,{row},false); } catch (const StorageError&) {return true;}
            return false;
        };
        CHECK(reject({},proposal));
        auto invalid=proposal;invalid.target=(src/L"unsafe.mkv").wstring();CHECK(reject(server,invalid));
        settings.values[L"dry"]=L"0";db.titleSettings(settings);CHECK(reject(server,proposal));
        settings.values[L"dry"]=L"1";db.titleSettings(settings);
        db.planDraft(&proposal,false);
        CHECK(find(db.coverage(server)).draft==proposal.target);
        db.savePlans(server,{proposal},false);
        CHECK(find(db.coverage(server)).draft.empty());
        CHECK(!fs::exists(dest) && fs::file_size(file)==9);
        CHECK(!db.events(0,10,true).empty());
        CHECK(db.preflight().find(L"1 simulated")!=Text::npos);
        CHECK(db.previews().jobs.front().review.find(L"FFprobe")!=Text::npos);
        db.changePreview(QueueAction::Pause);
        db.recordProvider(2,true);
    }
    Storage db(settings);db.open();
    CHECK(db.previews().paused && db.previews().jobs.size()==1);
    bool paused=false;
    try {db.preflight();} catch (const StorageError&) {paused=true;}
    CHECK(paused);
    db.changePreview(QueueAction::Resume);
    auto p=find(db.coverage(server));
    CHECK(p.decision==L"Planned" && db.providerHealth(2).find(L"OK")==0);
    db.savePlans({}, {p},true);
    CHECK(db.previews().jobs.empty());
    CHECK(find(db.coverage(server)).decision==L"Deferred");
    db.savePlans({}, {p},true,true);
    CHECK(find(db.coverage(server)).decision==L"Rejected");
    fs::create_directory(dest);
    std::ofstream(dest/file.filename())<<"occupied";
    auto collision=find(db.coverage(server));
    CHECK(!collision.block.empty());
    collision.target=(dest/L"Edited (2020).mkv").wstring();
    db.savePlans(server,{collision},false);
    p=find(db.coverage(server));
    CHECK(p.target==collision.target && p.decision==L"Planned" && p.block.empty());
    db.planDraft(&p,false);
    std::ofstream(p.target)<<"collision";
    auto blocked=find(db.coverage(server));
    CHECK(blocked.decision==L"Needs review" && blocked.draft.empty() && !blocked.block.empty());
    fs::remove(p.target);
    auto draft=p;
    draft.target=(dest/L"Taken.mkv").wstring();
    db.planDraft(&draft,false);
    std::ofstream(draft.target)<<"second collision";
    blocked=find(db.coverage(server));
    CHECK(blocked.draft.empty() && blocked.decision==L"Needs review");
    db.planDraft(&p,false);
    std::ofstream(file,std::ios::app)<<"changed";
    db.preflight();
    CHECK(db.previews().jobs.front().review.find(L"changed")!=Text::npos);
    auto altered=find(db.coverage(server));
    CHECK(!altered.eligible && altered.decision==L"Needs review" && altered.draft.empty());
    bool stale=false;
    try {db.savePlans(server,{p},false);} catch (const StorageError&) {stale=true;}
    CHECK(stale && fs::file_size(dest/file.filename())==8);
}
}
int main() try {
    CHECK(SUCCEEDED(RoInitialize(RO_INIT_MULTITHREADED)));
    auto root=fs::current_path()/(L"coverage-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(root));
    services();grouping(root);persist(root);seasonWorkflow(root);
    CHECK(root.parent_path()==fs::current_path() && root.filename().wstring().find(L"coverage-")==0);
    fs::remove_all(root);
    RoUninitialize();
    std::cout<<"Coverage and Dry Run checks passed\n";
} catch (const StorageError& e) {std::wcerr<<e.message;return 1;}
catch (const std::exception& e) {std::cerr<<e.what();return 1;}
