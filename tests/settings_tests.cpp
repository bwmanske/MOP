#include "settings.h"
#include <iostream>
#include <fstream>

using namespace mop;
#define CHECK(expr) do { if (!(expr)) { std::cerr<<"Failed line "<<__LINE__<<"\n"; return 1; } } while(false)
template<class F> bool rejects(F f) {
    try { f(); return false; } catch (const std::exception&) { return true; }
}
int main() {
    auto dir=fs::current_path()/(L"settings-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(dir));
    auto local=dir/L"MOP.settings";
    auto fallback=dir/L"user";
    CHECK(configPath(dir,fallback)==local);
    CHECK(configPath(dir/L"absent",fallback)==fallback/L"MOP.settings");
    Settings s=defaults();
    CHECK(s.on(L"dry") && !s.on(L"dark") && !s.on(L"hardware") && !s.on(L"router") && !s.on(L"tray"));
    CHECK(s.values.at(L"data")==appData().wstring());
    CHECK(s.values.at(L"stable")==L"10" && s.values.at(L"retry")==L"5" && s.values.at(L"jobs")==L"1");
    s.values.at(L"data")=(dir/L"Data").wstring();
    s.values.at(L"backup")=(dir/L"Data/Backups").wstring();
    s.values.at(L"dark")=L"1";
    s.values.at(L"exclude")=L"*.tmp;Café=雪";
    auto host=hostDefaults();
    host.at(L"host")=L"example.invalid";
    host.at(L"hours")=L"18-06";
    s.hosts.push_back(host);
    s.sources.push_back(rootDefaults(true));
    s.plex.push_back(rootDefaults(false));
    s.sources[0].at(L"path")=(dir/L"Incoming").wstring();
    s.plex[0].at(L"path")=LR"(\\example.invalid\Media\TV)";
    CHECK(validate(s).empty());
    CHECK(s.sources[0].at(L"monitor")==L"0");
    save(local,s,false);
    CHECK(load(local)==s);
    CHECK(rejects([&]{save(local,s,false);}));
    CHECK(!fs::exists(dir/L"Incoming") && !fs::exists(dir/L"Data"));
    auto invalid=s;
    invalid.hosts.push_back(host);
    CHECK(!validate(invalid).empty());
    invalid=s;
    invalid.hosts.front().at(L"hours")=L"12-24";
    CHECK(!validate(invalid).empty());
    invalid=s;
    invalid.values[L"TV"]=(dir/L"inCOMING/TV").wstring();
    CHECK(!validate(invalid).empty());
    CHECK(rejects([&]{save(local,invalid,true);}));
    CHECK(load(local)==s);
    for (auto item:Fields{{L"data",L"relative"},{L"TV",LR"(C:\aux.txt)"},{L"Movie",LR"(C:\x\..\y)"},
              {L"cpu",L"101"},{L"retry",L"-1"},{L"high",L"80"},{L"stable",L"1.2"},{L"router",L"1"},
              {L"accept",L"80"},{L"model",L"\nEND"},{L"unexpected",L"value"},{L"dry",L"yes"}}) {
        invalid=s;
        invalid.values[item.first]=item.second;
        CHECK(!validate(invalid).empty());
    }
    s.values.at(L"dry")=L"0";
    save(local,s,true);
    CHECK(load(local)==s);
    auto broken=dir/L"bad.settings";
    std::ofstream(broken,std::ios::binary)<<"not a configuration";
    CHECK(rejects([&]{load(broken);}));
    fs::resize_file(local,fs::file_size(local)-6);
    CHECK(rejects([&]{load(local);}));
    CHECK(instanceName(dir.wstring())==instanceName((dir/L".").wstring()));
    fs::remove(broken);
    fs::remove(local);
    CHECK(fs::remove(dir));
    std::cout<<"Settings checks passed\n";
}
