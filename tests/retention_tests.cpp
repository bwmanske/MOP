#include "sandbox_queue.h"
using namespace sandbox;
using namespace sandbox::retention;
namespace sandbox::retention {
struct MediaVerifier {
    static void verify(Lab& lab,Plan& plan,const fs::path& output,bool episode) {
        REQUIRE(plan.produced.empty() && plan.sources.size()==(episode?1u:2u));
        for (auto& source:plan.sources) REQUIRE(fingerprint(source.stage).stamp()==source.stamp);
        auto file=fingerprint(output);
        auto clip=probeVideo(file,lab.settings,{});
        REQUIRE(clip.videos==1 && clip.codec==L"h264" && clip.quality.width==320 && clip.quality.height==180 &&
            clip.sound.size()==1 && clip.sound.front().channels==2 && clip.sound.front().codec==L"aac" &&
            clip.captions.empty() && std::abs(clip.duration-1000)<100);
        lab.ff(L"-i "+arg(output)+L" -map 0:v -map 0:a -f null -");
        REQUIRE(decodedIssue(lab.decode(file,false),1000,0).empty() && stereoTone(lab,file,400,1));
        auto pixels=lab.grid(file);
        REQUIRE(pixels.size()==10*192);
        for (size_t i=0;i<pixels.size();++i)
            REQUIRE(std::abs(int(static_cast<unsigned char>(pixels[i]))-(i%192<64?235:128))<=4);
        REQUIRE(currentVideo(file));
        for (auto& source:plan.sources) REQUIRE(fingerprint(source.stage).stamp()==source.stamp);
        plan.produced.push_back({episode?L"E02":L"Film",output,file.digest});
        plan.certify();
    }
};
}
namespace {
Text writeSample(Queue& q,const fs::path& path,const std::string& data) {
    q.vault.folders(path,true);
    q.tree.destination(path);
    Handle file{CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
    DWORD n=0;
    REQUIRE(file.h!=INVALID_HANDLE_VALUE && WriteFile(file.h,data.data(),DWORD(data.size()),&n,nullptr) && n==data.size());
    CloseHandle(file.h);file.h=nullptr;
    return fingerprint(path).stamp();
}
Original sample(Queue& q,int id,Text type,Text drive,Text name) {
    auto original=q.root/L"Source"/drive/L"Incoming"/name;
    auto stage=q.root/type;
    if (type==L"TV") stage/=L"North Pier (2020)/Season 01";
    stage/=name;
    if (type==L"Unidentified") stage=original;
    return {id,type,drive,original,stage,writeSample(q,stage,"disposable input "+std::to_string(id))};
}
Original generate(Queue& q,Lab& lab,int id,Text type,Text drive,Text name,Text video,Text sound) {
    auto original=q.root/L"Source"/drive/L"Incoming"/name;
    auto stage=q.root/type;
    if (type==L"TV") stage/=L"North Pier (2020)/Season 01";
    stage/=name;
    q.vault.folders(stage,true);
    q.tree.destination(stage);
    lab.ff(L"-f lavfi -i "+quote(video)+L" -f lavfi -i "+quote(sound)+
        L" -c:v libx264 -preset ultrafast -pix_fmt yuv420p -ac 2 -c:a pcm_s16le "+arg(stage));
    return {id,type,drive,original,stage,fingerprint(stage).stamp()};
}
void episodes(Queue& q,Lab& lab) {
    auto& v=q.vault;
    auto tv=generate(q,lab,1,L"TV",L"C",L"S01e01e02e03.mkv",
        L"color=black:s=320x180:r=10:d=3,drawbox=c=white:t=fill:enable='between(t,1,1.99)'",
        L"aevalsrc=0.12*sin(2*PI*if(between(t\\,1\\,2)\\,400\\,800)*t):s=48000:d=3");
    auto output=q.root/L"Encode/TV/North Pier (2020)/Season 01/S01e02-Second.mp4";
    v.folders(output,true);q.tree.destination(output);
    lab.ff(L"-i "+arg(tv.stage)+L" -ss 1 -t 1 -c:v libx264 -preset ultrafast -c:a aac "+arg(output));
    Plan p;
    p.detail=L"North Pier (2020) Season 01";p.approved=true;
    p.sources={tv};p.required={L"E01",L"E02",L"E03"};
    p.edition=L"North Pier (2020) S01";
    MediaVerifier::verify(lab,p,output,true);
    p.disk={true,{{L"E01",L"Pier-1"},{L"E03",L"Pier-3"}}};
    REQUIRE(!v.enter(p));
    p.server=p.disk;p.server.complete=false;
    REQUIRE(!v.enter(p));
    p.server.complete=true;p.server.copies.erase(L"E03");
    REQUIRE(!v.enter(p));
    p.server.copies.emplace(L"E03",L"Other");
    REQUIRE(!v.enter(p));
    p.server=p.disk;p.server.copies.emplace(L"E03",L"Pier-3");
    REQUIRE(!v.enter(p));
    p.server=p.disk;
    auto incomplete=p;
    incomplete.disk.complete=false;
    REQUIRE(!v.enter(incomplete));
    incomplete=p;
    incomplete.produced.push_back(p.produced.front());
    REQUIRE(!v.enter(incomplete));
    p.produced.front().digest=L"stale";
    REQUIRE(!v.enter(p) && !v.held(1) && fingerprint(tv.stage).stamp()==tv.stamp);
    p.produced.front().digest=fingerprint(output).digest;
    q.mode(true);
    REQUIRE(!v.enter(p) && !fs::exists(q.root/L"Quarantine"));
    q.mode(false);
    REQUIRE(v.enter(p));
    auto e=v.list(1).at(0);
    REQUIRE(fs::path(e.path)==q.root/L"Quarantine/TV/Encoded Originals/C/North Pier (2020)/Season 01/S01e01e02e03.mkv");
    REQUIRE(e.policy==L"Protected" && e.evidence.find(L"Pier-3")!=Text::npos && e.origin!=e.stage);
    q.mode(true);
    REQUIRE(!v.restore(1,true) && v.held(1) && fingerprint(e.path).stamp()==tv.stamp);
    q.mode(false);
    REQUIRE(v.restore(1,true,true,false,true) && fingerprint(tv.stage).stamp()==tv.stamp);
    p.produced.clear();p.server.copies.emplace(L"E02",L"Pier-2");p.disk=p.server;
    REQUIRE(!v.enter(p));
    p.primary=p.reasons=Existing;p.approved=false;
    REQUIRE(!v.enter(p));
    p.approved=true;
    auto wrong=p;
    wrong.required.erase(L"E03");
    REQUIRE(!v.enter(wrong));
    wrong=p;wrong.required.insert(L"E04");
    wrong.server.copies.emplace(L"E04",L"Pier-4");wrong.disk=wrong.server;
    REQUIRE(!v.enter(wrong));
    REQUIRE(v.enter(p) && v.list(1).at(0).policy==L"Indefinite");
}
void contributors(Queue& q,Lab& lab,bool interrupt=false) {
    auto& v=q.vault;
    auto a=generate(q,lab,2,L"Movie",L"A",L"Film.mkv",L"color=white:s=320x180:r=10:d=1",L"sine=frequency=800:sample_rate=48000:duration=1");
    auto b=generate(q,lab,3,L"Movie",L"B",L"Donor.mkv",L"color=white:s=320x180:r=10:d=1",L"sine=frequency=400:sample_rate=48000:duration=1");
    auto output=q.root/L"Encode/Movie/Film (2020).mp4";
    v.folders(output,true);q.tree.destination(output);
    lab.ff(L"-i "+arg(a.stage)+L" -i "+arg(b.stage)+L" -map 0:v -map 1:a -c:v copy -c:a aac "+arg(output));
    Plan p;
    p.approved=true;p.detail=L"Approved matching editions";p.sources={a,b};
    p.required={L"Film"};p.edition=L"Film (2020) Theatrical";p.individual=true;
    p.produced={{L"Film",output,fingerprint(output).digest}};
    REQUIRE(!v.enter(p));
    p.produced.clear();
    MediaVerifier::verify(lab,p,output,false);
    auto wrong=p;wrong.edition=L"Extended";
    REQUIRE(!v.enter(wrong));
    wrong=p;wrong.sources.pop_back();
    REQUIRE(!v.enter(wrong));
    wrong=p;wrong.sources[1].id=9;
    REQUIRE(!v.enter(wrong));
    p.individual=false;
    REQUIRE(!v.enter(p));
    p.individual=true;
    p.sources[1].stamp=L"wrong";
    REQUIRE(!v.enter(p) && fs::exists(a.stage) && fs::exists(b.stage));
    p.sources[1]=b;
    if (interrupt) {
        v.interruptGroup=true;
        REQUIRE(!v.enter(p) && v.grouped(2) && v.grouped(3));
        REQUIRE(!fs::exists(a.stage) && fs::exists(b.stage) && !v.restore(2,true));
        return;
    }
    // Deny the second rename after the first succeeds. Roll back its sibling.
    {
        Handle lock{CreateFileW(b.stage.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr)};
        REQUIRE(lock.h!=INVALID_HANDLE_VALUE && !v.enter(p));
        REQUIRE(!v.held(2) && !v.held(3) && fingerprint(a.stage).stamp()==a.stamp);
    }
    REQUIRE(v.enter(p) && v.held(2) && v.held(3));
    REQUIRE(v.restore(2,true,true,false,true) && v.restore(3,true,true,false,true));
    REQUIRE(fingerprint(a.stage).stamp()==a.stamp && fingerprint(b.stage).stamp()==b.stamp);
}
void review(Queue& q) {
    auto& v=q.vault;
    auto a=sample(q,4,L"Movie",L"A",L"Review.mkv");
    auto b=sample(q,5,L"Unidentified",L"B",L"Unknown.mkv");
    auto occupied=q.root/L"Quarantine/Movie/Duplicates/A/Review.mkv";
    auto prior=writeSample(q,occupied,"prior file");
    Plan p;
    p.detail=L"Visual comparison";p.primary=Duplicate;p.reasons=Duplicate|Multiple;
    p.sources={a};p.confidence=97;p.approved=true;
    REQUIRE(!v.enter(p));p.individual=true;
    REQUIRE(v.enter(p) && fingerprint(occupied).stamp()==prior);
    auto e=v.list(4,L"Multiple",L"Review",L"20").at(0);
    REQUIRE(fs::path(e.path).filename()==L"Review (2).mkv" && e.policy==L"Indefinite");
    p.primary=p.reasons=Unplayable;p.detail=L"Decoder failure";p.sources={b};
    REQUIRE(v.enter(p) && fs::path(v.list(5).at(0).path)==q.root/L"Quarantine/Unidentified/B/Unknown.mkv");
    auto conflict=writeSample(q,a.original,"occupied");
    auto sidecar=q.root/L"Movie"/L"Review.en.srt";
    auto subtitle=writeSample(q,sidecar,"untouched companion");
    REQUIRE(!v.restore(4,false));
    REQUIRE(v.restoreBatch({1,4,5},true)==std::vector<int>({1,4}));
    REQUIRE(!fs::exists(q.root/L"Source/C"));
    REQUIRE(v.list(1).at(0).state==L"Offline" && v.list(4).at(0).state==L"Conflict");
    REQUIRE(fingerprint(a.original).stamp()==conflict && fingerprint(b.original).stamp()==b.stamp);
    REQUIRE(v.restore(4,true,true,true) && fingerprint(q.root/L"Alternative/Review.mkv").stamp()==a.stamp);
    REQUIRE(fingerprint(sidecar).stamp()==subtitle);
    auto changed=sample(q,7,L"Movie",L"A",L"Changed.mkv");
    p.sources={changed};
    p.sources[0].drive=L"..";
    REQUIRE(!v.enter(p));
    p.sources={changed};
    REQUIRE(v.enter(p));
    auto item=v.list(7).at(0);
    std::ofstream(fs::path(item.path),std::ios::binary|std::ios::app)<<"changed";
    REQUIRE(!v.restore(7,true) && v.held(7) && !fs::exists(changed.original));
}
}
int wmain(int argc,wchar_t**) try {
    REQUIRE(argc==1);
    auto dir=L"Retention-"+std::to_wstring(GetTickCount64());
    wchar_t hb[]=HB_EXE,ff[]=FF_EXE,probe[]=PROBE_EXE;
    wchar_t* args[]{nullptr,hb,ff,probe};
    Lab lab(args);
    Text interrupted=dir+L"-group";
    {
        Queue q(interrupted);
        q.mode(false);
        contributors(q,lab,true);
        q.mode(true);
    }
    {
        Queue q(interrupted);
        REQUIRE(q.dry && q.vault.grouped(2) && q.vault.grouped(3) && !fs::exists(q.stage/L"Film.mkv"));
    }
    {
        Queue q(interrupted);
        q.mode(false);
        REQUIRE(q.vault.list().empty() && fs::exists(q.stage/L"Film.mkv") && fs::exists(q.stage/L"Donor.mkv"));
    }
    {
        Queue q(dir+L"-conflict");
        q.mode(false);contributors(q,lab,true);
        writeSample(q,q.stage/L"Film.mkv","conflict");
    }
    {
        Queue q(dir+L"-conflict");
        REQUIRE(q.vault.grouped(2) && q.vault.grouped(3) && !q.vault.restore(3,true));
        REQUIRE(fs::file_size(q.stage/L"Film.mkv")==8);
    }
    {
        Queue q(dir);
        q.mode(false);
        episodes(q,lab);contributors(q,lab);review(q);
    }
    {
        Queue q(dir);
        auto& v=q.vault;
        REQUIRE(v.list().size()==2 && v.list(1).at(0).state==L"Offline");
        auto e=v.list(1).at(0);
        REQUIRE(!v.restore(1,true) && v.held(1));
        q.tree.reopen(q.root/L"Source");
        q.tree.ensure(q.root/L"Source"/L"C");
        REQUIRE(!fs::exists(fs::path(e.origin).parent_path()));
        REQUIRE(v.restore(1,true) && fingerprint(e.origin).stamp()==e.stamp);
        auto another=sample(q,6,L"Movie",L"C",L"Interrupted.mkv");
        Plan p;
        p.primary=p.reasons=Duplicate;p.approved=true;p.sources={another};p.detail=L"Exact match";
        REQUIRE(v.enter(p));
        e=v.list(6).at(0);
        // Simulate a crash after a restore rename, before the SQLite commit.
        e.target=e.origin;
        v.folders(e.target,true);
        v.record(e,L"Restoring");
        v.move(e.path,e.target,e.stamp);
    }
    {
        Queue q(dir);
        REQUIRE(q.vault.list().size()==1 && q.vault.held(7) && !q.vault.held(6));
        Store::Statement count(q.store.db,"SELECT count(*) FROM retention_history WHERE action='Restored'");
        REQUIRE(sqlite3_step(count.q)==SQLITE_ROW && sqlite3_column_int(count.q,0)>=6);
    }
    std::cout<<"Verified quarantine retention, dual inventory checks, rollback, conflicts and recovery\n";
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
