#include "storage.h"
#include <chrono>
#include <fstream>
#include <future>
#include <winsqlite/winsqlite3.h>
#include <iostream>
#include <stdexcept>
using namespace mop;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("Failed line "+std::to_string(__LINE__)); } while(false)

namespace {
void fixture(const fs::path& path,const char* payload) {
    std::ofstream(path,std::ios::binary)<<payload;
    fs::last_write_time(path,fs::file_time_type::clock::now()-std::chrono::hours(2));
}
Visual fixtureFrames(unsigned seed) {
    Visual v{32000,L"Synthetic",{}};
    for (int i=0;i<frameCount;++i) {
        wchar_t cells[16];
        for (auto& cell:cells) {
            seed=1664525*seed+1013904223;
            cell=wchar_t(256+(seed>>24));
        }
        for (int k=0;k<planeSize;++k) v.frames.push_back(cells[k/36*4+k%12/3]);
        v.frames.append(2*planeSize,wchar_t(384));
    }
    v.dense.assign(denseCount(v.milliseconds)*denseSize,384);
    return v;
}
void scores() {
    Copy a,b;
    a.path=L"One.mp4"; b.path=L"Mislabeled.mkv";
    a.digest=a.physical=L"a"; b.digest=b.physical=L"b";
    auto original=fixtureFrames(5), distinct=fixtureFrames(9);
    auto compare=[&](Visual v) {
        return visualPairs({a,b},{{a.digest,original},{b.digest,v}},defaults());
    };
    CHECK(compare(original).at(0).band==L"High confidence");
    auto dark=original;
    for (int i:{1,6,12,18,26,29}) dark.frames.replace(i*frameSize,frameSize,frameSize,wchar_t(256));
    auto dim=compare(dark);
    CHECK(dim.size()==1 && dim[0].band==L"Possible duplicate" && !dim[0].confirmed);
    CHECK(dim[0].evidence.find(L"6 low-detail")!=Text::npos);
    CHECK(recommendation(dim[0]).find(L"Consider")==Text::npos);
    dark.frames.replace(0,8*frameSize,8*frameSize,wchar_t(256));
    CHECK(compare(dark).empty());
    auto sparse=original; sparse.dense.clear();
    CHECK(compare(sparse).at(0).score<99);
    auto interrupted=original;
    interrupted.dense.replace(20*denseSize,denseSize,denseSize,wchar_t(256));
    CHECK(compare(interrupted).at(0).blocked && compare(interrupted).at(0).score<99);
    CHECK(compare(distinct).empty());
    auto color=original;
    for (int i=0;i<frameCount;++i)
        color.frames.replace(i*frameSize+planeSize,planeSize,planeSize,wchar_t(414));
    CHECK(compare(color).empty());
    auto intro=distinct;
    intro.frames.replace(0,8*frameSize,original.frames,0,8*frameSize);
    CHECK(compare(intro).empty());
    auto edit=original;
    edit.frames.replace(0,frameSize,distinct.frames,0,frameSize);
    CHECK(compare(edit).at(0).band==L"Probable duplicate");
    edit.frames.replace(0,3*frameSize,distinct.frames,0,3*frameSize);
    CHECK(compare(edit).at(0).band==L"Possible duplicate");
    auto stricter=defaults();
    stricter.values[L"possible"]=L"94";
    CHECK(visualPairs({a,b},{{a.digest,original},{b.digest,edit}},stricter).empty());
    auto longer=original;
    longer.milliseconds+=1500;
    CHECK(compare(longer).at(0).band==L"Probable duplicate");
    auto shifted=original;
    shifted.frames=distinct.frames.substr(0,frameSize)+original.frames.substr(0,31*frameSize);
    CHECK(compare(shifted).at(0).evidence.find(L"offset 1 samples")!=Text::npos);
    auto order=original;
    std::swap_ranges(order.frames.begin()+7*frameSize,order.frames.begin()+8*frameSize,
                     order.frames.begin()+20*frameSize);
    CHECK(compare(order).at(0).blocked);
    b.path=L"Colorized - One.mkv";
    CHECK(compare(original).at(0).blocked);
    b.path=L"Series S01e02.mkv"; a.path=L"Series S01e01.mkv";
    CHECK(compare(original).at(0).blocked);
    original.frames.assign(frameCount*frameSize,256);
    CHECK(compare(original).empty());
}
void frameRates() {
    Copy a,b;
    a.path=L"Documentary.mp4"; b.path=L"Documentary.mkv";
    a.digest=a.physical=L"a"; b.digest=b.physical=L"b";
    auto film=fixtureFrames(17),pal=film,other=fixtureFrames(91);
    film.fpsMilli=23976; film.milliseconds=1001000;
    pal.fpsMilli=25000; pal.milliseconds=960000;
    // Simulate different cuts at the sparse sample positions.
    for (int i=0;i<frameCount;i+=4)
        pal.frames.replace(i*frameSize,frameSize,other.frames,i*frameSize,frameSize);
    for (auto v:{&film,&pal}) {
        int count=denseCount(v->milliseconds);
        v->dense.clear();
        for (int i=0;i<count;i++) {
            int scene=i*160/count;
            v->dense.append(16,wchar_t(256+scene));
            v->dense.append(32,wchar_t(384));
        }
    }
    auto compare=[&](Visual v,bool reverse=false,Settings settings=defaults()) {
        return visualPairs(reverse?std::vector<Copy>{b,a}:std::vector<Copy>{a,b},
                           {{a.digest,film},{b.digest,v}},settings);
    };
    auto pair=compare(pal).at(0);
    CHECK(pair.band==L"Possible duplicate" && pair.score<=94 && !pair.confirmed);
    CHECK(pair.evidence.find(L"23.976 vs 25.000")!=Text::npos);
    CHECK(compare(pal,true).at(0).score==pair.score);
    CHECK(recommendation(pair).find(L"Consider")==Text::npos);
    auto strict=defaults();strict.values[L"possible"]=L"95";
    CHECK(compare(pal,false,strict).empty());
    auto wrong=pal;wrong.fpsMilli=0; CHECK(compare(wrong).empty());
    wrong.fpsMilli=24000; CHECK(compare(wrong).empty());
    wrong=pal;wrong.milliseconds+=5000;CHECK(compare(wrong).empty());
    wrong=pal;wrong.dense.clear();CHECK(compare(wrong).empty());
    wrong=pal;wrong.dense.replace(100*denseSize,20*denseSize,20*denseSize,wchar_t(500));
    CHECK(compare(wrong).empty());
    wrong=pal;wrong.frames=other.frames;CHECK(compare(wrong).empty());
    wrong=pal;std::swap_ranges(wrong.frames.begin()+5*frameSize,wrong.frames.begin()+6*frameSize,
                               wrong.frames.begin()+21*frameSize);
    CHECK(compare(wrong).empty());
    b.path=L"Colorized - Documentary.mkv";
    CHECK(compare(pal).at(0).blocked);
}
void visual(const fs::path& root,bool external) {
    auto dir=root/L"clips";
    CHECK(fs::create_directories(dir));
    auto s=defaults(external);
    s.values[L"data"]=(root/L"visual-db").wstring();
    s.sources.push_back(rootDefaults(true));
    s.sources.front()[L"path"]=dir.wstring();
    for (auto name:{L"First.mp4",L"Unrelated.mkv",L"Negative.mp4"}) {
        if (external) {
            CHECK(fs::copy_file(fs::current_path()/L"generated"/name,dir/name));
            fs::last_write_time(dir/name,fs::file_time_type::clock::now()-std::chrono::hours(2));
        } else fixture(dir/name,fs::path(name).string().c_str());
    }
    int calls=0;
    Sampler sample=[&](const Copy& c,const Settings& settings,const Canceled& cancel) {
        ++calls;
        if (external) return sampleVideo(c,settings,cancel);
        auto v=fixtureFrames(c.path.find(L"Negative")!=Text::npos?7:5);
        v.quality.audioCodec=L"aac";v.quality.bitrate=192000;v.quality.full=2;v.quality.signs=1;
        return v;
    };
    {
        Storage db(s); db.open();ScanControl scan;
        db.scan(s,ScanMode::Full,-1,scan);
        CHECK(db.comparisons().empty());
        Analysis partial;
        db.analyze(s,partial,false,[&](const Copy& c,const Settings& settings,const Canceled& cancel) {
            if (calls==1) { partial.pause=true; return Visual{}; }
            return sample(c,settings,cancel);
        });
        CHECK(partial.done==1 && partial.failed==0);
    }
    {
        Storage db(s); db.open();
        Analysis resumed;
        db.analyze(s,resumed,false,sample);
        CHECK(calls==3 && resumed.failed==0 && resumed.done==3);
        auto pairs=db.comparisons();
        CHECK(pairs.size()==1 && !pairs.front().blocked && pairs.front().score>=85);
        CHECK(db.summaries().at(0).visual==1 && db.summaries().at(0).recoverable==0);
        CHECK(pairs.front().a.path.find(L"Negative")==Text::npos && pairs.front().b.path.find(L"Negative")==Text::npos);
        std::wcout<<pairs.front().band<<L" "<<pairs.front().score<<L"% / 1 positive, 2 negatives\n";
        db.reviewPair(pairs.front(),PairChoice::Distinct);
        db.backup(root/L"visual.sqlite");
        Analysis cached;
        db.analyze(s,cached,false,sample);
        CHECK(calls==3 && db.comparisons().empty() && db.comparisons(true).size()==1);
        Analysis refresh;
        db.analyze(s,refresh,true,sample);
        CHECK(calls==6 && db.comparisons().empty());
        db.restore(root/L"visual.sqlite");
        CHECK(db.comparisons(true).size()==1);
        Analysis failed;
        db.analyze(s,failed,true,[](const Copy&,const Settings&,const Canceled&){return Visual{};});
        CHECK(failed.failed==3 && db.comparisons().empty() && db.comparisons(true).empty());
        auto held=db.nextTitle(0,false,L"Playback issues");
        CHECK(held && !db.title(held,s).playbackIssue.empty());
        CHECK(db.playable(db.title(held,s)).conflict);
        Analysis retry;
        db.analyze(s,retry,false,sample);
        CHECK(calls==9 && db.comparisons(true).size()==1);
        CHECK(!db.nextTitle(0,false,L"Playback issues"));
    }
    if (!external) {
        auto path=fs::path(s.values.at(L"data"))/L"MOP.sqlite";
        sqlite3* handle=nullptr;
        CHECK(sqlite3_open(path.u8string().c_str(),&handle)==SQLITE_OK);
        CHECK(sqlite3_exec(handle,"UPDATE visual_cache SET algorithm=3",nullptr,nullptr,nullptr)==SQLITE_OK);
        CHECK(sqlite3_close(handle)==SQLITE_OK);
        Storage db(s);db.open();
        CHECK(db.comparisons(true).at(0).a.quality.bitrate==0);
        Analysis update;db.analyze(s,update,false,sample);
        auto pair=db.comparisons(true).at(0);
        CHECK(calls==12 && pair.choice==L"Distinct");
        auto q=pair.a.quality;
        CHECK(q.audioCodec==L"aac" && q.bitrate==192000 && q.full==2 && q.signs==1);
        Analysis transient;
        db.analyze(s,transient,true,[&](const Copy& c,const Settings& cfg,const Canceled& stop) {
            auto v=sample(c,cfg,stop);
            if (calls%2==1) v.dense.clear();
            return v;
        });
        CHECK(transient.retried==3 && !transient.incomplete && calls==18);
        Analysis broken;
        db.analyze(s,broken,true,[&](const Copy& c,const Settings& cfg,const Canceled& stop) {
            auto v=sample(c,cfg,stop); v.dense.clear(); return v;
        });
        CHECK(db.nextTitle(0,false,L"Playback issues"));
        CHECK(broken.incomplete==3 && calls==24 && !db.comparisons(true).at(0).confirmed);
        Analysis recover;
        db.analyze(s,recover,false,sample);
        CHECK(!recover.incomplete && calls==27 && db.comparisons(true).at(0).confirmed);
    }
}
void corrections(const fs::path& root) {
    auto dir=root/L"groups";
    CHECK(fs::create_directory(dir));
    auto s=defaults();
    s.values[L"data"]=(root/L"groups-db").wstring();
    s.sources.push_back(rootDefaults(true));
    s.sources.front()[L"path"]=dir.wstring();
    Storage db(s); db.open();
    auto scan=[&](int offset=0) {
        ScanControl c;
        db.scan(s,ScanMode::Full,-1,c,time(nullptr)+offset);
    };
    fixture(dir/L"Earlier.mp4","other"); scan();
    fixture(dir/L"A.mp4","equal"); scan();
    fixture(dir/L"B.mp4","equal"); scan();
    auto old=db.comparisons().at(0);
    db.identify(s,[](const Lookup&) {
        Candidate c; c.provider=L"TMDB"; c.id=L"55"; c.title=L"Film"; c.complete=true;
        return Matches{{c},{}};
    },old.a.file);
    db.decide(db.title(old.a.file,s),Choice::Confirm,0);
    auto stale=[&](Comparison pair) {
        bool rejected=false;
        try { db.reviewPair(pair,PairChoice::KeepB); } catch(const StorageError&) { rejected=true; }
        CHECK(rejected);
    };
    stale(old);
    auto current=db.comparisons().at(0);
    CHECK(current.b.inherited);
    auto technical=current; technical.b.technical=L"obsolete"; stale(technical);
    auto revision=current; ++revision.a.revision; stale(revision);
    auto provider=current; provider.b.providerId=L"0"; stale(provider);
    db.reviewPair(current,PairChoice::Distinct);
    db.exportDecisions(root/L"saved-pairs.sqlite");
    db.rebuild();
    db.importDecisions(root/L"saved-pairs.sqlite",{});
    s.values[L"exclude"]=L"Earlier.mp4";
    scan();
    CHECK(db.comparisons().empty());
    auto restored=db.comparisons(true).at(0);
    CHECK(restored.choice==L"Distinct" && restored.a.file!=old.a.file);
    db.reviewPair(restored,PairChoice::Reset);
    fs::rename(dir/L"B.mp4",dir/L"Program S01e03.mp4");
    s.values[L"exclude"]=L"A.mp4";
    scan(); scan(720);
    auto episode=db.title(restored.a.path==current.b.path?restored.a.file:restored.b.file,s);
    CHECK(episode.file && episode.evidence.tv() && !episode.inherited && episode.verified.empty());

    for (auto name:{L"One.mp4",L"Two.mp4",L"Three.mp4"}) fixture(dir/name,"triple");
    scan(900);
    auto pairs=db.comparisons();
    CHECK(pairs.size()==2);
    for (auto& pair:pairs) db.reviewPair(pair,PairChoice::KeepB);
    auto remaining=db.comparisons();
    CHECK(remaining.size()==1 && remaining.front().runoff);
    CHECK(db.summaries().at(0).duplicates==2);
    db.reviewPair(remaining.front(),PairChoice::KeepA);
    CHECK(db.comparisons().empty() && db.summaries().at(0).duplicates==2);
    bool cycle=false;
    for (auto& previous:db.comparisons(true)) if (previous.key()==pairs[0].key()) {
        try { db.reviewPair(previous,PairChoice::KeepA); } catch (const StorageError&) { cycle=true; }
    }
    CHECK(cycle);
    auto kept=remaining.front().a;
    auto reversed=remaining.front();
    std::swap(reversed.a,reversed.b);
    CHECK(reversed.key()==remaining.front().key() && reversed.b.stamp()==kept.stamp());
}

void migrate(const fs::path& root) {
    auto dir=root/L"legacy";
    CHECK(fs::create_directory(dir));
    auto s=defaults();
    s.values[L"data"]=(root/L"legacy-db").wstring();
    s.sources.push_back(rootDefaults(true));
    s.sources.front()[L"path"]=dir.wstring();
    fixture(dir/L"One.mp4","pair"); fixture(dir/L"Two.mp4","pair");
    fs::path path;
    Text preferred;
    {
        Storage db(s); db.open(); path=db.database();
        ScanControl scan;
        db.scan(s,ScanMode::Full,-1,scan);
        auto pair=db.comparisons().at(0);
        preferred=pair.b.stamp();
        auto old=[](const Copy& c){return c.key+L"/"+std::to_wstring(c.file)+L"/"+std::to_wstring(c.revision);};
        auto a=old(pair.a),b=old(pair.b);
        db.remember({L"pair/"+std::min(a,b)+L"|"+std::max(a,b),L"Exact duplicate",{}, {},L"Prefer B"});
    }
    sqlite3* handle=nullptr;
    CHECK(sqlite3_open(path.u8string().c_str(),&handle)==SQLITE_OK);
    CHECK(sqlite3_exec(handle,"DROP TABLE dialogue_exceptions;DROP TABLE preview_context;DROP TABLE encode_previews;DROP TABLE preview_state;DROP TABLE visual_rates;DROP TABLE episode_numbers;DROP TABLE analysis_issues;DROP TABLE staging_integrity;DROP TABLE transfer_folders;DROP TABLE transfer_items;DROP TABLE transfers;DROP TABLE staging_plans;DROP TABLE season_totals;DROP TABLE quality;DROP TABLE visual_check;DROP TABLE visual_pending;PRAGMA user_version=6;",
                       nullptr,nullptr,nullptr)==SQLITE_OK);
    CHECK(sqlite3_close(handle)==SQLITE_OK);
    Storage db(s); db.open();
    auto migrated=db.comparisons(true).at(0);
    CHECK(migrated.choice==L"Prefer B" && migrated.b.stamp()==preferred);
    db.exportDecisions(root/L"legacy-export.sqlite");
    db.rebuild();
    db.importDecisions(root/L"legacy-export.sqlite",{});
    s.values[L"exclude"]=fs::path(migrated.a.path).filename().wstring();
    ScanControl first; db.scan(s,ScanMode::Full,-1,first);
    s.values[L"exclude"]=L"";
    ScanControl second; db.scan(s,ScanMode::Full,-1,second);
    auto reversed=db.comparisons(true).at(0);
    CHECK(reversed.choice==L"Prefer A" && reversed.a.stamp()==preferred);
}

void concurrent(const fs::path& root) {
    auto dir=root/L"background";
    CHECK(fs::create_directory(dir));
    auto s=defaults();
    s.values[L"data"]=(root/L"background-db").wstring();
    s.sources.push_back(rootDefaults(true));
    s.sources.front()[L"path"]=dir.wstring();
    for (auto name:{L"First.mp4",L"Second.mp4"}) fixture(dir/name,"twins");
    fixture(dir/L"Third.mp4","different");
    int calls=0;
    {
        Storage db(s); db.open(); ScanControl scan;
        db.scan(s,ScanMode::Full,-1,scan);
        Analysis initial;
        db.analyze(s,initial,false,[](auto&,auto&,auto&){return fixtureFrames(13);});
        CHECK(db.comparisons().size()==2);
        Analysis paused;
        std::promise<void> decoding;
        auto started=decoding.get_future();
        auto worker=std::async(std::launch::async,[&]{
            db.analyze(s,paused,true,[&](const Copy&,const Settings&,const Canceled& stop){
                if (++calls==2) {
                    decoding.set_value();
                    for (int i=0;i<500 && !stop();++i) Sleep(10);
                }
                return fixtureFrames(13);
            });
        });
        CHECK(started.wait_for(std::chrono::seconds(5))==std::future_status::ready);
        CHECK(!db.summaries().empty() && db.nextTitle(0,false,{}));
        auto pair=db.comparisons().at(0);
        CHECK(!pair.score);
        auto pending=db.comparisons().at(1);
        CHECK(pending.pending && pending.blocked);
        db.reviewPair(pair,PairChoice::KeepB);
        CHECK(db.comparisons(true).at(0).choice==L"Prefer B");
        CHECK(worker.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready);
        paused.pause=true;
        worker.get();
        CHECK(paused.done==2);
    }
    {
        Storage db(s); db.open(); Analysis resume;
        calls=0;
        db.analyze(s,resume,false,[&](auto&,auto&,auto&){++calls;return fixtureFrames(13);});
        CHECK(calls==1);
        auto visual=db.comparisons().at(0);
        CHECK(visual.score>0);
        db.reviewPair(visual,PairChoice::Distinct);
        auto empty=s; empty.sources.clear();
        db.titleSettings(empty); Analysis absent;
        db.analyze(empty,absent);
        db.titleSettings(s);
        CHECK(db.comparisons(true).size()==2);
    }
}
void exact(const fs::path& root) {
    auto dir=root/L"input";
    CHECK(fs::create_directories(dir));
    auto s=defaults();
    s.values[L"data"]=(root/L"db").wstring();
    s.sources.push_back(rootDefaults(true));
    s.sources.front()[L"path"]=dir.wstring();
    auto film=dir/L"Harbor (2020).mp4",other=dir/L"Other name.mkv";
    fixture(film,"independent synthetic copy");
    auto scan=[&](Storage& db,int offset=0) {
        ScanControl control;
        db.scan(s,ScanMode::Full,-1,control,time(nullptr)+offset);
    };
    Comparison old;
    {
        Storage db(s); db.open(); scan(db);
        CHECK(db.comparisons().empty());
        auto id=db.nextTitle(0,false,{});
        db.identify(s,[](const Lookup&){
            Candidate film; film.title=L"Harbor"; film.year=L"2020";
            film.provider=L"TMDB"; film.id=L"91"; film.complete=true;
            return Matches{{film},{}};
        });
        db.decide(db.title(id,s),Choice::Confirm,0);
        fixture(other,"independent synthetic copy");
        fixture(dir/L"Harbor (2020).mkv","different bytes");
        scan(db);
        auto pairs=db.comparisons();
        CHECK(pairs.size()==1 && !pairs.front().blocked);
        old=pairs.front();
        CHECK(db.summaries().at(0).duplicates==1 && db.summaries().at(0).recoverable==old.b.bytes);
        CHECK(old.a.file==id && old.b.file!=id && old.a.digest==old.b.digest);
        CHECK(db.title(old.b.file,s).verified==L"Harbor" && db.title(old.b.file,s).inherited);
        CHECK(!db.title(old.a.file,s).inherited);
        db.reviewPair(old,PairChoice::KeepB);
        CHECK(db.comparisons().empty());
        CHECK(db.comparisons(true).front().choice==L"Prefer B");
        bool stale=false;
        try { db.reviewPair(old,PairChoice::Distinct); } catch(const StorageError&) {stale=true;}
        CHECK(stale);
    }
    {
        Storage db(s); db.open(); scan(db);
        auto saved=db.comparisons(true).at(0);
        db.reviewPair(saved,PairChoice::Distinct);
        CHECK(db.title(old.b.file,s).verified.empty());
        CHECK(db.title(old.a.file,s).verified==L"Harbor");
        CHECK(db.summaries().at(0).duplicates==0);
        CHECK(!db.title(old.b.file,s).inherited);
        scan(db);
        CHECK(db.comparisons().empty() && db.comparisons(true).at(0).choice==L"Distinct");
        db.reviewPair(db.comparisons(true).at(0),PairChoice::Reset);
        CHECK(db.title(old.b.file,s).verified==L"Harbor");
        auto movie=dir/L"Colorized - Harbor (2020).mkv";
        fixture(movie,"independent synthetic copy");
        scan(db);
        CHECK(db.comparisons().size()==2);
        auto conflict=db.comparisons().back();
        CHECK(conflict.blocked && db.title(conflict.b.file,s).verified.empty());
        bool blocked=false;
        try { db.reviewPair(conflict,PairChoice::KeepA); } catch(const StorageError&) {blocked=true;}
        CHECK(blocked);
        db.reviewPair(old,PairChoice::Distinct);
        fixture(other,"now another revision");
        scan(db,1);scan(db,720);
        CHECK(db.comparisons(true).empty() && db.comparisons().size()==1);
        CHECK(db.title(old.b.file,s).verified.empty());
        CHECK(fs::file_size(film)==uintmax_t(old.a.bytes) && fs::exists(movie));
        auto empty=s; empty.sources.clear();
        db.titleSettings(empty);
        CHECK(db.comparisons().empty());
    }
}
}
int main(int argc,char** argv) try {
    auto root=fs::current_path()/(L"compare-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(root));
    exact(root);
    scores();
    frameRates();
    corrections(root);
    concurrent(root);
    migrate(root);
    visual(root,argc==2 && std::string(argv[1])=="--generated");
    CHECK(root.parent_path()==fs::current_path() && root.filename().wstring().find(L"compare-")==0);
    fs::remove_all(root);
    std::cout<<"Comparison checks passed\n";
} catch(const StorageError& e){std::wcerr<<e.message;return 1;}
catch(const std::exception& e){std::cerr<<e.what();return 1;}
