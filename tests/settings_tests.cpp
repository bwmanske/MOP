#include "settings.h"
#include <iostream>
#include <fstream>

using namespace mop;
#define CHECK(expr) do { if (!(expr)) { std::cerr<<"Failed line "<<__LINE__<<"\n"; return 1; } } while(false)
template<class F> bool rejects(F f) {
    try { f(); return false; } catch (const std::exception&) { return true; }
}
int wmain(int argc,wchar_t** argv) {
    if (argc==3) {
        fs::path folder=argv[1], alias=argv[2];
        CHECK(fs::equivalent(folder,alias));
        Settings s=defaults();
        s.values.at(L"data")=(folder.parent_path()/L"Data").wstring();
        s.values.at(L"TV")=folder.wstring();
        s.values.at(L"Encode")=alias.wstring();
        CHECK(!validate(s).empty());
        s.values.at(L"Encode").clear();
        CHECK(rejects([&]{save(alias/L"MOP.settings",s,false);}));
        s.values.at(L"Encode")=(alias/L"NotCreated/Output").wstring();
        CHECK(!validate(s).empty());
        CHECK(instanceName(folder.wstring())==instanceName(alias.wstring()));
        CHECK(instanceName((alias/L"Missing").wstring())==instanceName((folder/L"Missing").wstring()));
        return 0;
    }
    auto dir=fs::current_path()/(L"settings-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(dir));
    CHECK(toolStatus(L"")==L"No path set");
    CHECK(toolStatus(executable().wstring())==L"Available");
    CHECK(toolStatus(executable().wstring(),L"FFprobe")==L"Check filename");
    CHECK(toolStatus((dir/L"missing.exe").wstring())==L"Missing or invalid");
    auto fake=dir/L"fake.exe";
    std::ofstream(fake)<<"Synthetic test";
    CHECK(toolStatus(fake.wstring())==L"Missing or invalid");
    fs::remove(fake);
    auto local=dir/L"MOP.settings";
    auto fallback=dir/L"user";
    auto watch=FindFirstChangeNotificationW(dir.c_str(),TRUE,FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_DIR_NAME);
    CHECK(watch!=INVALID_HANDLE_VALUE);
    CHECK(configPath(dir,fallback)==local);
    CHECK(WaitForSingleObject(watch,100)==WAIT_TIMEOUT);
    CHECK(FindCloseChangeNotification(watch));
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
    auto overlap=defaults();
    overlap.values[L"data"]=(dir.parent_path()/L"OtherData").wstring();
    overlap.sources.push_back(rootDefaults(true));
    overlap.sources.front()[L"path"]=dir.wstring();
    CHECK(validate(overlap).empty());
    CHECK(rejects([&]{save(local,overlap,false);}));
    CHECK(!fs::exists(local));
    save(local,s,false);
    CHECK(rejects([&]{recover(local,overlap);}));
    CHECK(!fs::exists(dir/L"MOP.settings.bak"));
    CHECK(load(local)==s);
    CHECK(rejects([&]{save(local,s,false);}));
    CHECK(!fs::exists(dir/L"Incoming") && !fs::exists(dir/L"Data"));
    // A v1 file has no dedicated temporary folder. Upgrade it in memory.
    Text old(size_t(fs::file_size(local)/2),0);
    std::ifstream(local,std::ios::binary).read(reinterpret_cast<char*>(old.data()),old.size()*2);
    old.replace(old.find(L"MOP 3"),5,L"MOP 2");
    old.erase(old.find(L"presetFile=\n"),12);
    std::ofstream(local,std::ios::binary).write(reinterpret_cast<const char*>(old.data()),old.size()*2);
    CHECK(load(local)==s);
    old.replace(old.find(L"MOP 2"),5,L"MOP 1");
    old.erase(old.find(L"temporary=\n"),11);
    std::ofstream(local,std::ios::binary).write(reinterpret_cast<const char*>(old.data()),old.size()*2);
    CHECK(load(local)==s);
    s.values.at(L"presetFile")=(dir/L"profiles.json").wstring();
    s.values.at(L"temporary")=(dir/L"Incoming/Work").wstring();
    CHECK(validate(s).empty());
    save(local,s,true);
    CHECK(load(local)==s);
    for (auto conflict : {dir/L"Incoming",dir/L"Data",dir}) {
        auto bad=s;
        bad.values.at(L"temporary")=conflict.wstring();
        CHECK(!validate(bad).empty());
    }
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
    auto length=fs::file_size(local);
    recover(local,s);
    CHECK(load(local).on(L"dry"));
    auto backup=dir/L"MOP.settings.bak";
    CHECK(fs::file_size(backup)==length && rejects([&]{load(backup);}));
    fs::remove(backup);
    fs::remove(broken);
    fs::remove(local);
    CHECK(fs::remove(dir));
    std::cout<<"Settings checks passed\n";
}
