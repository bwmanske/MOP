#include "scan.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace mop;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("Check failed at line "+std::to_string(__LINE__)); } while(false)

int wmain(int argc,wchar_t** argv) try {
    CHECK(argc==3);
    fs::path root=fs::path(argv[1]).parent_path();
    CHECK(root.parent_path()==fs::current_path() && fs::path(argv[2]).parent_path()==root);
    CHECK(fs::is_empty(argv[1]));
    auto dir=root/L"Scan-fixture";
    CHECK(fs::create_directory(dir));
    auto src=dir/L"Incoming", plex=dir/L"Library", quarantine=dir/L"Held";
    auto work=src/L"Temp Work";
    for (auto path:{work/L"Nested",src/L"Skip",src/L"Show/Extras",plex,quarantine})
        CHECK(fs::create_directories(path));
    auto movie=src/L"Show/Café.mkv";
    for (auto path:{movie,src/L"Recent.mp4",src/L"Skip/movie.mkv",src/L"Show/Extras/trailer.mp4",
                    src/L"X01.tmp",src/L"file.SRT",work/L"Nested/download.mkv",
                    plex/L"X01.tmp",plex/L"Y01.tmp",quarantine/L"Sample.mkv"})
        std::ofstream(path,std::ios::binary)<<"fixture";
    fs::last_write_time(movie,fs::file_time_type::clock::now()-std::chrono::minutes(12));
    auto stamp=fs::last_write_time(movie);
    Settings s=defaults();
    s.values[L"data"]=(dir/L"Data").wstring();
    s.values[L"temporary"]=work.wstring();
    s.values[L"Quarantine"]=quarantine.wstring();
    s.values[L"exclude"]=L" .srt; skip; Show/Extras; Y??.* ";
    for (auto path:{dir/L"Offline",src}) {
        auto f=rootDefaults(true);
        f[L"path"]=path.wstring();
        f[L"exclude"]=L"X*.tmp";
        s.sources.push_back(f);
    }
    s.plex.push_back(rootDefaults(false));
    s.plex.front()[L"path"]=plex.wstring();
    std::map<fs::path,bool> seen;
    auto results=discover(s,[&](const ScanResult& r,const Observation& file) {
        CHECK(file.size==7 && file.modifiedTicks>0);
        CHECK(seen.emplace(r.root/file.relative,file.oldEnough).second);
    });
    CHECK(results.size()==4 && results[0].state==ScanState::Unavailable && results[0].errors==1);
    CHECK(results[1].state==ScanState::Complete && results[1].observed==2 && results[1].excluded==5);
    CHECK(results[2].location==Location::Plex && results[2].observed==1);
    CHECK(results[3].location==Location::Quarantine && results[3].observed==1);
    CHECK(seen.size()==4 && seen.at(movie) && !seen.at(src/L"Recent.mp4"));
    CHECK(seen.count(plex/L"X01.tmp") && seen.count(quarantine/L"Sample.mkv"));
    CHECK(fs::last_write_time(movie)==stamp && !fs::exists(dir/L"Data") && !fs::exists(dir/L"Offline"));
    int count=0;
    auto stopped=discover(s,[&](auto&,auto&){++count;},[&]{return count>0;});
    CHECK(count==1 && stopped.back().state==ScanState::Canceled);
    // A configured root that is a junction must never be traversed.
    s.sources.resize(1);
    s.sources.front()[L"path"]=argv[2];
    auto links=discover(s,[](auto&,auto&){});
    CHECK(links.front().state==ScanState::Incomplete && links.front().skippedLinks==1);
    CHECK(dir.parent_path()==root && dir.filename()==L"Scan-fixture");
    fs::remove_all(dir);
    std::cout<<"Read-only discovery checks passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<"\n"; return 1;
}
