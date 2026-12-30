#include "retention_fixtures.h"
#include "sandbox_cleanup.h"
using namespace sandbox::cleanup;
namespace {
const Text picture=L"color=white:s=320x180:r=10:d=1";
const Text tone=L"sine=frequency=400:sample_rate=48000:duration=1";

// The queue database and mode permit may change. Media trees may not.
auto mediaSnapshot(const Queue& q) {
    std::map<fs::path,Text> files;
    for (auto area:{L"Movie",L"TV",L"Encode",L"PlexFixture",L"Quarantine",L"Source",L"External",L"Alternative"}) {
        auto root=q.root/area;
        if (!fs::exists(root)) continue;
        files[root]=L"directory";
        for (auto& f:fs::recursive_directory_iterator(root))
            files[f.path()]=f.is_directory()?L"directory":fingerprint(f.path()).stamp();
    }
    return files;
}

void delivery(Queue& q,Lab& lab) {
    Plan p;
    p.approved=true;p.detail=L"North Pier split";p.edition=L"North Pier (2020) S01";
    p.required={L"E01",L"E02",L"E03"};
    p.mediaId=L"series-1/season-1";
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
        actual.push_back({r.key,p.edition,L"2",fingerprint(dest).stamp(),dest,20,p.mediaId});
    }
    REQUIRE(run()==Action::Hold && server.pending.size()==2);
    Server resolved=server;
    resolved.parts=actual;
    REQUIRE(!resolved.refresh(q.dry,false) && resolved.pending.empty() && resolved.requests.empty());
    Server partial=server;
    partial.parts={actual.front()};
    REQUIRE(partial.refresh(q.dry,false) && partial.requests.size()==1);
    q.mode(true);
    REQUIRE(!server.refresh(q.dry,false) && server.requests.empty());
    REQUIRE(server.refresh(q.dry,true) && server.requests.size()==1);
    q.mode(false);
    REQUIRE(run()==Action::Hold && server.refresh(q.dry,false) && server.requests.size()==2);
    REQUIRE(!server.refresh(q.dry,false) && !server.refresh(q.dry,true));
    server.parts={actual.front()};
    REQUIRE(run()==Action::Hold && q.vault.held(1));
    server.parts=actual;server.parts.back().generation=19;
    REQUIRE(!batch.observe(actual.back().key,19) && run()==Action::Review && q.vault.held(1));
    q.mode(true);
    REQUIRE(run()==Action::Review && q.vault.held(1));
    q.mode(false);
    server.parts=actual;server.parts.push_back(actual.front());
    REQUIRE(run()==Action::Review);
    server.parts=actual;server.complete=false;
    REQUIRE(run()==Action::Hold && !server.refresh(q.dry,false));
    server.complete=true;
    server.parts.front().mediaId=L"series-2/season-1";
    REQUIRE(run()==Action::Review && q.vault.held(1));
    server.parts=actual;
    auto skipped=p.disk;skipped.copies.clear();
    REQUIRE(batch.reconcile(server,skipped,p.server)==Action::Review);
    skipped.complete=false;
    REQUIRE(batch.reconcile(server,skipped,p.server)==Action::Hold);
    {
        Handle busy{CreateFileW(actual.front().path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr)};
        REQUIRE(busy.h!=INVALID_HANDLE_VALUE && run()==Action::Hold);
    }
    auto before=mediaSnapshot(q);
    q.mode(true);
    REQUIRE(run()==Action::Preview && q.vault.held(1) && fingerprint(entry.path).stamp()==entry.stamp);
    REQUIRE(server.pending.empty() && !server.refresh(q.dry,true));
    q.mode(false);
    REQUIRE(mediaSnapshot(q)==before);
    server.parts.back().generation=21;
    REQUIRE(batch.reconcile(server,skipped,p.server)==Action::Hold);
    REQUIRE(!batch.observe(actual.back().key,20));
    server.parts=actual;
    REQUIRE(run()==Action::Review && q.vault.held(1));
    server.parts.back().generation=21;
    server.parts.front().generation=22;
    {
        Handle busy{CreateFileW(actual.front().path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr)};
        server.parts.back().generation=23;
        REQUIRE(busy.h!=INVALID_HANDLE_VALUE && run()==Action::Hold);
    }
    server.parts.back().generation=21;
    REQUIRE(run()==Action::Review && q.vault.held(1));
    server.parts.back().generation=23;
    server.parts.front().version=L"conflicting-version";
    REQUIRE(run()==Action::Review);
    server.parts.front()=actual.front();
    REQUIRE(run()==Action::Review && q.vault.held(1));
    server.parts.front().generation=22;
    REQUIRE(run()==Action::Removed && !q.vault.held(1) && absent(entry.path));
    REQUIRE(!server.refresh(q.dry,false) && server.requests.size()==2);
    REQUIRE(run()==Action::Hold);
    for (auto& part:actual) REQUIRE(fingerprint(part.path).stamp()==part.version);
}

void replacement(Queue& q,Lab& lab) {
    Plan p;
    p.detail=L"Approved combination";p.edition=L"Theatrical";p.approved=p.individual=true;
    p.required={L"Film"};
    p.mediaId=L"movie-1";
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
    server.parts={{L"Film",p.edition,L"1",old,path,5,p.mediaId}};
    REQUIRE(run()==Action::Review);
    auto& part=server.parts.front();
    part.version=fingerprint(path).stamp();part.edition=L"Extended";
    REQUIRE(run()==Action::Review);
    part.edition=p.edition;
    part.mediaId=L"movie-2";
    REQUIRE(run()==Action::Review);
    part.mediaId=p.mediaId;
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
    auto version=part.version;
    server.parts.push_back({L"Film",p.edition,L"1",old,backup,5,L"movie-2"});
    REQUIRE(run()==Action::Removed && absent(a.path) && absent(b.path));
    REQUIRE(fingerprint(backup).stamp()==old && fingerprint(path).stamp()==version);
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
    RemovalReview interrupted(q,{4,5});
    q.vault.record(q.vault.list(5).at(0),L"Removal pending");
    REQUIRE(!confirmAbsence(q,5,ScanState::Incomplete) && q.vault.list(5).at(0).state==L"Removal pending");
    REQUIRE(!confirmAbsence(q,5,ScanState::Complete) && q.vault.list(5).at(0).state==L"Retained");
    REQUIRE(interrupted.confirm(q,true,2,interrupted.bytes)==Action::Hold);
    auto before=mediaSnapshot(q);
    q.mode(true);
    RemovalReview preview(q,{4,5});
    REQUIRE(preview.confirm(q,true,2,preview.bytes)==Action::Hold);
    q.mode(false);
    REQUIRE(preview.confirm(q,true,2,preview.bytes)==Action::Hold);
    RemovalReview batch(q,{4,5});
    REQUIRE(mediaSnapshot(q)==before);
    REQUIRE(batch.confirm(q,false,2,batch.bytes)==Action::Hold);
    REQUIRE(batch.confirm(q,true,1,batch.bytes)==Action::Hold);
    REQUIRE(batch.confirm(q,true,2,batch.bytes+1)==Action::Hold);
    REQUIRE(q.vault.held(4) && q.vault.held(5));
    REQUIRE(batch.confirm(q,true,2,batch.bytes)==Action::Removed);
    REQUIRE(!q.vault.held(4) && !q.vault.held(5) && fs::exists(outside/L"External.mkv"));
}

void restart(const Text& name) {
    REQUIRE(!fs::exists(fs::current_path()/name));
    std::unique_ptr<RemovalReview> prior;
    {
        Queue q(name);q.mode(false);
        Plan p;
        p.approved=true;p.primary=p.reasons=Unplayable;p.detail=L"Interrupted removal";
        for (int id=1;id<=4;++id)
            p.sources.push_back(sample(q,id,L"Movie",L"A",std::to_wstring(id)+L".mkv"));
        REQUIRE(q.vault.enter(p));
        prior=std::make_unique<RemovalReview>(q,std::set<int>{1});
        for (auto& e:q.vault.list()) q.vault.record(e,L"Removal pending");
        auto gone=q.vault.list(2).at(0);
        auto pin=lockFile(gone.path,gone.stamp,true);
        REQUIRE(retire(q,pin,gone.path));
        auto changed=q.vault.list(3).at(0);
        q.vault.move(changed.path,q.root/L"Previous.mkv",changed.stamp);
        writeSample(q,changed.path,"changed file");
    }
    Queue q(name);
    REQUIRE(!q.dry && q.vault.list(1).at(0).state==L"Retained" && !q.vault.held(2));
    REQUIRE(prior->confirm(q,true,1,prior->bytes)==Action::Hold && q.vault.held(1));
    REQUIRE(q.vault.list(3).at(0).state==L"Removal pending" && fs::exists(q.vault.list(3).at(0).path));
    auto locked=q.vault.list(4).at(0);
    q.vault.record(locked,L"Removal pending");
    {
        Handle busy{CreateFileW(locked.path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr)};
        REQUIRE(busy.h!=INVALID_HANDLE_VALUE);
        recoverRemovals(q);
        REQUIRE(q.vault.list(4).at(0).state==L"Removal pending");
    }
    q.mode(true);recoverRemovals(q);
    REQUIRE(q.vault.list(4).at(0).state==L"Removal pending" && fs::exists(locked.path));
    q.mode(false);
    REQUIRE(q.vault.list(4).at(0).state==L"Retained");
    RemovalReview fresh(q,{1});
    REQUIRE(fresh.confirm(q,true,1,fresh.bytes)==Action::Removed);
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
    auto linked=s.downloads/L"Linked.par2",opaque=s.temporary/L"Nested"/L"x419.tmp";
    s.create(linked,L"Linked");s.create(opaque,L"Linked");
    REQUIRE(clean(linked)==Action::Hold && fs::exists(linked) && fs::exists(opaque));
    REQUIRE(clean(temp)==Action::Hold && clean(active)==Action::Hold && clean(young)==Action::Hold);
    REQUIRE(s.clean(stable,599,{})==Action::Hold);
    auto before=mediaSnapshot(q);
    q.mode(true);
    REQUIRE(clean(stable)==Action::Preview && fs::exists(stable));
    REQUIRE(clean(linked)==Action::Hold && mediaSnapshot(q)==before);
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
    auto elsewhere=s.downloads/L"Program.jpg",unrelated=s.moved/L"Poster.jpg";
    s.create(elsewhere,L"Program");s.create(unrelated,L"Program");
    auto revised=s.moved/L"Program.png";
    s.create(revised,L"Program");
    s.verify(lab,mkv,sub,{art,revised});
    auto original=fingerprint(revised);
    q.vault.move(revised,s.moved/L"Previous.png",original.stamp());
    writeSample(q,revised,"changed artwork");
    REQUIRE(clean(revised)==Action::Hold && fs::exists(revised));
    auto late=s.moved/L"Program-poster.png";
    s.create(late,L"Program");
    for (auto& path:{elsewhere,unrelated,late}) REQUIRE(clean(path)==Action::Review && fs::exists(path));
    before=mediaSnapshot(q);
    q.mode(true);
    REQUIRE(clean(art)==Action::Preview && clean(sub)==Action::Preview && clean(other)==Action::Review);
    REQUIRE(mediaSnapshot(q)==before);
    q.mode(false);
    REQUIRE(clean(art)==Action::Removed && clean(sub)==Action::Removed && clean(other)==Action::Review);
    auto empty=s.moved/L"Finished",full=s.moved/L"Nonempty";
    s.createLeaf(empty,L"Program");s.createLeaf(full,L"Program");
    {
        Handle marker{CreateFileW((full/L"keep.txt").c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
        REQUIRE(marker.h!=INVALID_HANDLE_VALUE);
    }
    REQUIRE(s.prune(full,L"Program")==Action::Hold && fs::exists(full/L"keep.txt"));
    REQUIRE(s.prune(s.moved,L"Program")==Action::Hold && s.prune(empty,L"Other")==Action::Hold);
    before=mediaSnapshot(q);
    q.mode(true);REQUIRE(s.prune(empty,L"Program")==Action::Preview && mediaSnapshot(q)==before);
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
    restart(name+L"-restart");
    std::cout<<"Verified simulated placement, Plex evidence, grouped refresh and isolated source cleanup\n";
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
