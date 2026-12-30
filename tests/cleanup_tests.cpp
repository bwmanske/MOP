#include "retention_fixtures.h"
#include "sandbox_cleanup.h"
using namespace sandbox::cleanup;
namespace {
const Text picture=L"color=white:s=320x180:r=10:d=1";
const Text tone=L"sine=frequency=400:sample_rate=48000:duration=1";

void delivery(Queue& q,Lab& lab) {
    Plan p;
    p.approved=true;p.detail=L"North Pier split";p.edition=L"North Pier (2020) S01";
    p.required={L"E01",L"E02",L"E03"};
    p.sources={generate(q,lab,1,L"TV",L"A",L"S01e01e02e03.mkv",
        L"color=white:s=320x180:r=10:d=3",L"sine=frequency=400:sample_rate=48000:duration=3")};
    p.disk={true,{{L"E01",L"first-verified"}}};p.server=p.disk;
    for (int n=2;n<=3;++n) {
        auto key=L"E0"+std::to_wstring(n);
        auto path=q.root/L"Encode"/L"TV"/L"North Pier (2020)"/L"Season 01"/(L"S01"+key+L"-Fixture.mp4");
        q.vault.folders(path,true);q.tree.destination(path);
        lab.ff(L"-i "+arg(p.sources.front().stage)+L" -ss "+std::to_wstring(n-1)+
            L" -t 1 -c:v libx264 -preset ultrafast -c:a aac -metadata title="+key+L" "+arg(path));
        MediaVerifier::verify(lab,p,path,true,key);
        q.vault.folders(q.root/L"PlexFixture"/path.lexically_relative(q.root/L"Encode"),true);
    }
    Delivery batch(q,p);
    auto entry=q.vault.list(1).at(0);
    Server server;
    auto run=[&]{return batch.reconcile(server,p.disk,p.server);};
    REQUIRE(run()==Action::Hold && server.pending.empty());
    std::vector<Part> actual;
    for (auto& r:p.produced) {
        auto dest=batch.destination(r);
        q.vault.move(r.output,dest,fingerprint(r.output).stamp());
        REQUIRE(batch.observe(r.key,20));
        actual.push_back({r.key,p.edition,L"2",fingerprint(dest).stamp(),dest,20});
    }
    REQUIRE(run()==Action::Hold && server.pending.size()==1);
    q.mode(true);
    REQUIRE(!server.refresh(q.dry,false) && server.requests.empty());
    REQUIRE(server.refresh(q.dry,true) && server.requests.size()==1);
    q.mode(false);
    REQUIRE(run()==Action::Hold && server.refresh(q.dry,false) && server.requests.size()==2);
    REQUIRE(!server.refresh(q.dry,false) && !server.refresh(q.dry,true));
    server.parts={actual.front()};
    REQUIRE(run()==Action::Hold && q.vault.held(1));
    server.parts=actual;server.parts.back().generation=19;
    REQUIRE(run()==Action::Review);
    server.parts=actual;server.parts.push_back(actual.front());
    REQUIRE(run()==Action::Review);
    server.parts=actual;server.complete=false;
    REQUIRE(run()==Action::Hold && !server.refresh(q.dry,false));
    server.complete=true;
    auto skipped=p.disk;skipped.copies.clear();
    REQUIRE(batch.reconcile(server,skipped,p.server)==Action::Review);
    skipped.complete=false;
    REQUIRE(batch.reconcile(server,skipped,p.server)==Action::Hold);
    {
        Handle busy{CreateFileW(actual.front().path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr)};
        REQUIRE(busy.h!=INVALID_HANDLE_VALUE && run()==Action::Hold);
    }
    q.mode(true);
    REQUIRE(run()==Action::Preview && q.vault.held(1) && fingerprint(entry.path).stamp()==entry.stamp);
    q.mode(false);
    REQUIRE(run()==Action::Removed && !q.vault.held(1) && absent(entry.path));
    REQUIRE(run()==Action::Hold);
    for (auto& part:actual) REQUIRE(fingerprint(part.path).stamp()==part.version);
}

void replacement(Queue& q,Lab& lab) {
    Plan p;
    p.detail=L"Approved combination";p.edition=L"Theatrical";p.approved=p.individual=true;
    p.required={L"Film"};
    p.sources={generate(q,lab,2,L"Movie",L"A",L"Film.mkv",picture,L"sine=frequency=800:sample_rate=48000:duration=1"),
        generate(q,lab,3,L"Movie",L"B",L"Donor.mkv",picture,tone)};
    auto encoded=q.root/L"Encode"/L"Movie"/L"Film (2020).mp4";
    q.vault.folders(encoded,true);q.tree.destination(encoded);
    lab.ff(L"-i "+arg(p.sources[0].stage)+L" -i "+arg(p.sources[1].stage)+
        L" -map 0:v -map 1:a -c:v copy -c:a aac "+arg(encoded));
    MediaVerifier::verify(lab,p,encoded,false);
    auto path=q.root/L"PlexFixture"/L"Movie"/encoded.filename();
    auto old=writeSample(q,path,"previous version");
    Delivery batch(q,p);
    Server server;
    auto run=[&]{return batch.reconcile(server,{},{});};
    REQUIRE(!batch.observe(L"Film",5,old) && fingerprint(path).stamp()==old);
    REQUIRE(!batch.approveReplacement(L"Film",old,false));
    REQUIRE(batch.approveReplacement(L"Film",old,true));
    auto backup=path.parent_path()/L"Prior.mp4";
    // Simulated external operator preserves the previous version.
    q.vault.move(path,backup,old);
    q.vault.move(encoded,path,fingerprint(encoded).stamp());
    REQUIRE(!batch.observe(L"Film",5) && !batch.approveReplacement(L"Film",old,true));
    REQUIRE(batch.observe(L"Film",5,old));
    server.parts={{L"Film",p.edition,L"1",old,path,5}};
    REQUIRE(run()==Action::Review);
    auto& part=server.parts.front();
    part.version=fingerprint(path).stamp();part.edition=L"Extended";
    REQUIRE(run()==Action::Review);
    part.edition=p.edition;
    auto saved=path.parent_path()/L"Verified.mp4";
    q.vault.move(path,saved,part.version);
    REQUIRE(run()==Action::Hold);
    auto wrong=writeSample(q,path,"unrelated content");
    REQUIRE(run()==Action::Hold && q.vault.held(2) && q.vault.held(3));
    q.vault.move(path,path.parent_path()/L"Unrelated.mp4",wrong);
    q.vault.move(saved,path,part.version);
    auto a=q.vault.list(2).at(0),b=q.vault.list(3).at(0);
    {
        Handle busy{CreateFileW(b.path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr)};
        REQUIRE(busy.h!=INVALID_HANDLE_VALUE && run()==Action::Hold && fs::exists(a.path));
    }
    REQUIRE(run()==Action::Removed && absent(a.path) && absent(b.path));
    REQUIRE(fingerprint(backup).stamp()==old && fingerprint(path).stamp()==part.version);
    Plan dup;
    dup.approved=true;dup.primary=dup.reasons=Duplicate;dup.detail=L"Confirmed duplicate";
    dup.sources={sample(q,4,L"Movie",L"C",L"Duplicate.mkv")};
    Delivery kept(q,dup);
    REQUIRE(kept.reconcile(server,{},{})==Action::Hold && q.vault.held(4));
    Store::Statement count(q.store.db,"SELECT count(*) FROM retention_history WHERE action='Removed after Plex verification'");
    REQUIRE(sqlite3_step(count.q)==SQLITE_ROW && sqlite3_column_int(count.q,0)==3);
}

void manualReview(Queue& q) {
    Plan p;
    p.approved=true;p.primary=p.reasons=Unplayable;p.detail=L"Fixture decode failure";
    p.sources={sample(q,5,L"Movie",L"A",L"Broken.mkv"),sample(q,6,L"Movie",L"B",L"External.mkv")};
    REQUIRE(q.vault.enter(p));
    auto e=q.vault.list(6).at(0);
    REQUIRE(!confirmAbsence(q,6,ScanState::Complete));
    auto outside=q.root/L"External";
    q.tree.ensure(outside);
    q.vault.move(e.path,outside/L"External.mkv",e.stamp);
    REQUIRE(!confirmAbsence(q,6,ScanState::Incomplete) && !confirmAbsence(q,6,ScanState::Unavailable));
    REQUIRE(q.vault.held(6) && confirmAbsence(q,6,ScanState::Complete) && !q.vault.held(6));
    q.mode(true);
    RemovalReview preview(q,{4,5});
    REQUIRE(preview.confirm(q,true,2,preview.bytes)==Action::Hold);
    q.mode(false);
    REQUIRE(preview.confirm(q,true,2,preview.bytes)==Action::Hold);
    RemovalReview batch(q,{4,5});
    REQUIRE(batch.confirm(q,false,2,batch.bytes)==Action::Hold);
    REQUIRE(batch.confirm(q,true,1,batch.bytes)==Action::Hold);
    REQUIRE(batch.confirm(q,true,2,batch.bytes+1)==Action::Hold);
    REQUIRE(q.vault.held(4) && q.vault.held(5));
    REQUIRE(batch.confirm(q,true,2,batch.bytes)==Action::Removed);
    REQUIRE(!q.vault.held(4) && !q.vault.held(5) && fs::exists(outside/L"External.mkv"));
}

void sources(Queue& q,Lab& lab) {
    Sources s(q);
    auto stable=s.downloads/L"Done.PAR2",active=s.downloads/L"Active.nzb",young=s.downloads/L"Young.par";
    s.create(stable,L"Done");s.create(active,L"Active");s.create(young,L"Young");
    s.create(s.downloads/L"Young.mkv",L"Young",100);
    auto clean=[&](const fs::path& path){return s.clean(path,600,{});};
    REQUIRE(clean(stable)==Action::Hold); // Temporary subtree unavailable.
    auto temp=s.temporary/L"Nested"/L"Active.part";
    s.create(temp,L"Active");
    REQUIRE(clean(temp)==Action::Hold && clean(active)==Action::Hold && clean(young)==Action::Hold);
    REQUIRE(s.clean(stable,599,{})==Action::Hold);
    q.mode(true);
    REQUIRE(clean(stable)==Action::Preview && fs::exists(stable));
    q.mode(false);
    REQUIRE(clean(stable)==Action::Removed && absent(stable)); // PAR failure does not block cleanup.
    REQUIRE(s.clean(young,700,{})==Action::Removed);
    auto moved=s.moved/L"Active.NZB";
    s.create(moved,L"Active");REQUIRE(clean(moved)==Action::Removed);
    for (auto name:{L"Excluded/Keep.par",L"LocalSkip/Keep.par",L"Protected.par2"}) {
        auto path=(s.moved/name).make_preferred();
        s.create(path,L"Keep");REQUIRE(clean(path)==Action::Hold && fs::exists(path));
    }
    auto changed=s.moved/L"Changed.par";
    s.create(changed,L"Changed");
    std::ofstream(changed,std::ios::app)<<"new";
    REQUIRE(clean(changed)==Action::Hold && fs::exists(changed));
    for (auto name:{L"Notes.nfo",L"Notes.sfv",L"Notes.diz",L"Sample.mkv",L"Unused.srt",L"Other.txt"}) {
        auto path=s.moved/name;
        s.create(path,L"Review");
        REQUIRE(clean(path)==Action::Review);
        auto approval=s.approve(path,true);
        q.mode(true);
        REQUIRE(s.clean(path,600,approval)==Action::Review && s.approve(path).revision.empty());
        q.mode(false);
        REQUIRE(s.clean(path,600,approval)==Action::Review);
        if (videoName(path)) REQUIRE(s.clean(path,600,s.approve(path))==Action::Review);
        REQUIRE(s.clean(path,600,s.approve(path,videoName(path)))==Action::Removed);
    }
    auto sub=s.moved/L"Program.en.srt",art=s.moved/L"Program.jpg",other=s.moved/L"Program.fr.srt";
    s.create(sub,L"Program",0,"1\n00:00:00,200 --> 00:00:00,700\nHello\n\n");
    s.create(art,L"Program");s.create(other,L"Program");
    REQUIRE(clean(sub)==Action::Review && clean(art)==Action::Review);
    auto mkv=q.root/L"Encode"/L"Movie"/L"Program.mkv";
    q.vault.folders(mkv,true);q.tree.destination(mkv);
    lab.ff(L"-f lavfi -i "+quote(picture)+L" -f lavfi -i "+quote(tone)+L" -i "+arg(sub)+
        L" -map 0:v -map 1:a -map 2:s -c:v libx264 -preset ultrafast -c:a aac -ac 2 -c:s srt "+arg(mkv));
    s.verify(lab,mkv,sub);
    REQUIRE(clean(art)==Action::Removed && clean(sub)==Action::Removed && clean(other)==Action::Review);
    auto empty=s.moved/L"Finished",full=s.moved/L"Nonempty";
    s.createLeaf(empty,L"Program");s.createLeaf(full,L"Program");
    {
        Handle marker{CreateFileW((full/L"keep.txt").c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
        REQUIRE(marker.h!=INVALID_HANDLE_VALUE);
    }
    REQUIRE(s.prune(full,L"Program")==Action::Hold && fs::exists(full/L"keep.txt"));
    REQUIRE(s.prune(s.moved,L"Program")==Action::Hold && s.prune(empty,L"Other")==Action::Hold);
    q.mode(true);REQUIRE(s.prune(empty,L"Program")==Action::Preview);
    q.mode(false);REQUIRE(s.prune(empty,L"Program")==Action::Removed);
    REQUIRE(fs::exists(s.moved) && fs::exists(s.downloads) && fs::exists(temp));
}
}
int wmain(int argc,wchar_t**) try {
    REQUIRE(argc==1);
    wchar_t hb[]=HB_EXE,ff[]=FF_EXE,probe[]=PROBE_EXE;
    wchar_t* tools[]{nullptr,hb,ff,probe};
    Lab lab(tools);
    auto name=L"Cleanup-"+lab.root.filename().wstring().substr(11,36);
    REQUIRE(!fs::exists(fs::current_path()/name));
    Queue q(name);
    REQUIRE(q.dry);
    q.mode(false);
    delivery(q,lab);replacement(q,lab);manualReview(q);sources(q,lab);
    std::cout<<"Verified simulated placement, Plex evidence, grouped refresh and isolated source cleanup\n";
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
