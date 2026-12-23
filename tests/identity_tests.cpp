#include "storage.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <roapi.h>
#include <stdexcept>
using namespace mop;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("Failed line "+std::to_string(__LINE__)); } while(false)
namespace {
void parsing() {
    auto movie=parseTitle(L"Directors Cut - Café (2020).1080p.mkv");
    CHECK(movie.title==L"Café" && movie.year==L"2020" && movie.edition==L"Directors Cut");
    auto tv=parseTitle(L"Bridge (2015)/Season 01/S01e01-e02-First $ Second.mp4");
    CHECK(tv.title==L"Bridge" && tv.year==L"2015" && tv.numbering()==L"S01e01e02");
    CHECK(tv.filename==L"S01e01-e02-First $ Second.mp4");
    TitleReview multi; multi.evidence=tv;
    Candidate series; series.provider=L"TheTVDB"; series.title=L"Bridge"; series.year=L"2015"; series.complete=true;
    series.episodes=L"E1 First (2016)   /   E2 Second (2017)";
    multi.items={series}; assess(multi,defaults()); CHECK(multi.status==L"Accepted");
    multi.evidence.episodeTitle=L"Other $ Second";
    assess(multi,defaults()); CHECK(multi.status==L"Review required");
    CHECK(parseTitle(L"Show.S00E01E02E03.mkv").numbering()==L"S00e01e02e03");
    CHECK(parseTitle(L"Show.S2021E105.mkv").numbering()==L"S2021e105");
    CHECK(parseTitle(L"Show.1x03.mkv").numbering()==L"S01e03");
    CHECK(parseTitle(L"Show.S01e01-e01.mkv").ambiguous);
    CHECK(!videoName(L"track.srt"));
    CHECK(requestFor(movie,L"#42").id==L"42");
    CHECK(requestFor(movie,L"tvdb#56").evidence.tv());
    CHECK(!requestFor(tv,L"tmdb#12").evidence.tv());
    bool invalid=false;
    try { requestFor(movie,L"private/folder"); } catch (const std::invalid_argument&) { invalid=true; }
    CHECK(invalid);
    auto s=defaults();
    TitleReview row; row.evidence=movie;
    Candidate c; c.title=movie.title; c.year=movie.year;
    row.items={c}; assess(row,s); CHECK(row.status==L"Accepted");
    s.values[L"accept"]=L"99"; assess(row,s); CHECK(row.status==L"Recommended");
    row.items.push_back(c); assess(row,s); CHECK(row.status==L"Review required");
    row.items.resize(1); row.reason.clear(); row.items[0].year=L"1990";
    assess(row,s); CHECK(row.status==L"Review required");
    row.items[0].year.clear(); assess(row,s); CHECK(row.status==L"Candidates");
    row.items[0].title=L"Unrelated"; assess(row,s); CHECK(row.status==L"Unidentified");
}
void providers() {
    Candidate art; art.provider=L"TMDB"; art.poster=L"/movie.jpg";
    CHECK(posterPath(art)==L"/t/p/w185/movie.jpg");
    art.provider=L"TheTVDB"; art.poster=L"https://artworks.thetvdb.com/posters/series.jpg";
    CHECK(posterPath(art)==L"/posters/series.jpg");
    art.poster=L"https://artworks.thetvdb.com.invalid/private";
    CHECK(posterPath(art).empty());
    auto wait=[](unsigned){return true;};
    int calls=0;
    auto provider=metadataProvider([&](Text host,Text path,Text headers,Text body)->Response {
        ++calls;
        if (host==L"api.themoviedb.org") {
            CHECK(path.find(L"Caf%C3%A9")!=Text::npos && path.find(L"private")==Text::npos);
            CHECK(path.find(L"year=2020")!=Text::npos);
            return {200,LR"({"results":[{"id":4,"title":"Café","release_date":"2020-04-01","overview":"Film"}]})"};
        }
        CHECK(host==L"api4.thetvdb.com");
        if (path==L"/v4/login") {
            CHECK(!body.empty());
            return {200,LR"({"data":{"token":"fixture"}})"};
        }
        CHECK(headers.find(L"Bearer fixture")!=Text::npos && body.empty());
        if (path.find(L"/v4/search")==0)
            return {200,LR"({"data":[{"tvdb_id":"88","name":"Pont","translations":{"eng":"Bridge"},"year":"2015"}]})"};
        if (path.find(L"/v4/series/88/episodes/official?page=0&season=0&episodeNumber=")==0) {
            if (path.back()==L'1')
                return {200,LR"({"data":{"episodes":[{"seasonNumber":0,"number":1,"name":"First","aired":"2016"}]}})"};
            return {200,LR"({"data":{"episodes":[{"seasonNumber":0,"number":2,"name":"Next","aired":"2017"}]}})"};
        }
        return {500,{}};
    },L"fixture",L"fixture",wait);
    auto m=provider(requestFor(parseTitle(L"private/Café (2020).mp4")));
    CHECK(m.error.empty() && m.items.size()==1 && m.items[0].year==L"2020");
    auto tv=provider(requestFor(parseTitle(L"Pont.S00e01e02.mkv")));
    CHECK(tv.error.empty() && tv.items.size()==1 && tv.items[0].complete);
    CHECK(tv.items[0].title==L"Bridge" && tv.items[0].episodes.find(L"Next")!=Text::npos && calls==5);
    auto lookup=metadataProvider([](Text host,Text path,Text,Text)->Response {
        if (path==L"/v4/login") return {200,LR"({"data":{"token":"fixture"}})"};
        if (path==L"/v4/series/77") return {200,LR"({"data":{"id":77,"name":"Pont","firstAired":"2015-06-01"}})"};
        if (path==L"/v4/series/77/translations/eng")
            return {200,LR"({"data":{"name":"Bridge","overview":"Series translation"}})"};
        if (path.find(L"/3/movie/56?")==0 && host==L"api.themoviedb.org")
            return {200,LR"({"id":56,"title":"Another","release_date":"2000-06-08"})"};
        return {404,{}};
    },L"fixture",L"fixture",wait);
    auto direct=lookup(requestFor(parseTitle(L"Unknown.mkv"),L"tvdb#77"));
    CHECK(direct.error.empty() && direct.items.at(0).title==L"Bridge" && direct.items.at(0).year==L"2015");
    auto corrected=lookup(requestFor(parseTitle(L"Unknown.S01e01.mkv"),L"tmdb#56"));
    CHECK(corrected.items.at(0).title==L"Another" && corrected.items.at(0).year==L"2000");
    auto q=requestFor(parseTitle(L"Café (2020).mp4"));
    calls=0;
    auto denied=metadataProvider([&](Text,Text,Text,Text)->Response{++calls;return {401,L"do not log"};},
                                 L"fixture",{},wait);
    CHECK(!denied(q).error.empty() && !denied(q).error.empty() && calls==1);
    std::vector<unsigned> delays;
    auto offline=metadataProvider([](Text,Text,Text,Text)->Response{return {429,{},2};},L"fixture",{},
        [&](unsigned n){if(n) delays.push_back(n);return true;});
    CHECK(!offline(q).error.empty() && delays==std::vector<unsigned>({2,2,4}));
}
void seriesReview() {
    auto dir=fs::current_path()/(L"series-"+std::to_wstring(GetTickCount64()));
    auto media=dir/L"series";
    CHECK(fs::create_directories(media));
    auto s=defaults(); s.values[L"data"]=(dir/L"db").wstring();
    s.sources.push_back(rootDefaults(true)); s.sources.front()[L"path"]=media.wstring();
    for (int i=1;i<=4;++i) {
        auto path=media/(L"Series (2022) S01e0"+std::to_wstring(i)+L".mkv");
        std::ofstream(path)<<i;
        fs::last_write_time(path,fs::file_time_type::clock::now()-std::chrono::hours(2));
    }
    {
        Storage db(s); db.open(); ScanControl c;
        db.scan(s,ScanMode::Full,-1,c);
        CHECK(db.identify(s,[](const Lookup& q) {
            Candidate tv; tv.provider=L"TheTVDB"; tv.id=L"77"; tv.title=L"Series"; tv.year=L"2022";
            tv.complete=q.evidence.episodes.at(0)!=4;
            return Matches{{tv},{}};
        })==4);
        long long first=db.nextTitle(0,false,L"Accepted");
        CHECK(first);
        db.decide(db.title(first,s),Choice::Confirm,0);
        auto source=db.title(first,s);
        auto matches=db.seriesMatches(source);
        CHECK(matches.size()==2);
        db.decide(matches.back(),Choice::Defer);
        bool stopped=false;
        try { db.applySeries(source,matches); } catch(const StorageError&) {stopped=true;}
        CHECK(stopped && db.decisions().size()==1);
        matches=db.seriesMatches(source);
        CHECK(matches.size()==1);
        db.applySeries(source,matches);
        CHECK(db.decisions().size()==2 && db.nextTitle(0,true,L"Review required"));
        CHECK(db.title(matches.front().file,s).verified==L"Series");
        CHECK(db.identify(s,[](const Lookup&){return Matches{};})==0);
    }
    CHECK(dir.parent_path()==fs::current_path() && dir.filename().wstring().find(L"series-")==0);
    fs::remove_all(dir);
}
void workflow() {
    auto base=fs::current_path()/(L"identity-"+std::to_wstring(GetTickCount64()));
    auto src=base/L"media";
    CHECK(fs::create_directories(src));
    auto s=defaults();
    s.values[L"data"]=(base/L"data").wstring();
    s.sources.push_back(rootDefaults(true));
    s.sources.front()[L"path"]=src.wstring();
    auto make=[&](Text name){
        std::ofstream(src/name)<<"example";
        fs::last_write_time(src/name,fs::file_time_type::clock::now()-std::chrono::hours(1));
    };
    make(L"Harbor (2020).mkv");make(L"Harbor (2020).mp4");make(L"ignored.srt");
    std::ofstream(src/L"recent.mp4")<<"waiting";
    long long id=0;
    int calls=0;
    Provider fake=[&](const Lookup& q) {
        ++calls; Candidate a,b;
        a.title=L"Harbor"; a.year=L"2020"; a.id=L"1"; a.provider=L"TMDB";
        b=a; b.id=L"2"; b.title=L"Corrected";
        return q.id.empty()?Matches{{a,b},{}}:Matches{{b},{}};
    };
    {
        Storage db(s);db.open();ScanControl control;
        db.scan(s,ScanMode::Full,-1,control);
        id=db.nextTitle(0,false,L"Pending"); CHECK(id);
        CHECK(db.summaries().front().pending==2);
        auto changed=s; changed.values[L"exclude"]=L"*.mkv";
        db.titleSettings(changed);
        CHECK(!db.nextTitle(0,false,L"") && !db.title(id,changed).file);
        db.titleSettings(s);
        CHECK(db.identify(s,fake)==2 && calls==1);
        CHECK(db.summaries().front().pending==0);
        CHECK(db.providerHealth(false).find(L"OK")==0);
        auto row=db.title(id,s); CHECK(row.status==L"Accepted" && row.items.size()==2);
        db.decide(row,Choice::Reject,0);
        CHECK(db.title(id,s).items.back().rejected);
        db.identify(s,fake,id);
        row=db.title(id,s); CHECK(row.items.back().rejected);
        db.decide(row,Choice::Reconsider,1);
        CHECK(!db.title(id,s).items.front().rejected);
        db.decide(db.title(id,s),Choice::Defer);
        CHECK(db.nextTitle(0,false,L"Deferred")==id);
        db.identify(s,fake,id,L"#2");
        db.decide(db.title(id,s),Choice::Confirm,0);
        CHECK(db.title(id,s).verified==L"Corrected");
        db.identify(s,fake,id);
        CHECK(db.title(id,s).verified==L"Corrected");
        db.exportDecisions(base/L"saved.sqlite");
        db.backup(base/L"snapshot.sqlite");
        fs::rename(row.path,src/L"Renamed.mkv");
        ScanControl c;db.scan(s,ScanMode::Full,-1,c);
        CHECK(db.decisions().size()==2);
    }
    {
        Storage db(s);db.open();
        ScanControl c;db.scan(s,ScanMode::Full,-1,c,time(nullptr)+720);
        CHECK(db.title(id,s).status==L"User Verified");
        db.restore(base/L"snapshot.sqlite");
        CHECK(db.title(id,s).verified==L"Corrected");
        db.rebuild(); CHECK(db.importDecisions(base/L"saved.sqlite",{})==2);
        ScanControl again;db.scan(s,ScanMode::Full,-1,again);
        CHECK(db.nextTitle(0,false,L"User Verified")!=0);
    }
    CHECK(base.parent_path()==fs::current_path() && base.filename().wstring().find(L"identity-")==0);
    fs::remove_all(base);
}
}
int main() try {
    CHECK(SUCCEEDED(RoInitialize(RO_INIT_MULTITHREADED)));
    parsing(); providers(); workflow(); seriesReview();
    RoUninitialize();
    std::cout<<"Identification checks passed\n";
} catch(const StorageError& e){std::wcerr<<e.message;return 1;}
catch(const std::exception& e){std::cerr<<e.what();return 1;}
