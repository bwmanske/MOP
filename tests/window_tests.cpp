#include "settings.h"
#include <iostream>
#include <fstream>
#include <stdexcept>
using namespace mop;

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error("Check failed on line "+std::to_string(__LINE__)); } while(false)
struct Child {
    PROCESS_INFORMATION pi{};
    explicit Child(const fs::path& exe) {
        STARTUPINFOW si{sizeof(si)};
        si.dwFlags=STARTF_USESHOWWINDOW;
        si.wShowWindow=SW_SHOWNOACTIVATE;
        CHECK(CreateProcessW(exe.c_str(),nullptr,nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi));
    }
    HWND find(const wchar_t* cls) {
        for (int i=0;i<150;++i) {
            for (HWND h=nullptr;(h=FindWindowExW(nullptr,h,cls,nullptr));) {
                DWORD pid=0;
                GetWindowThreadProcessId(h,&pid);
                if (pid!=pi.dwProcessId || !IsWindowVisible(h)) continue;
                // ShowWindow can make the frame visible before WM_SIZE has
                // built its controls. Synchronize with the child UI thread.
                if (wcscmp(cls,L"MOP.Main")==0) {
                    CHECK(WaitForInputIdle(pi.hProcess,4000)==0);
                    SendMessageW(h,WM_NULL,0,0);
                    if (!GetDlgItem(h,107) || !GetDlgItem(h,320)) continue;
                } else if (!GetDlgItem(h,1001)) continue;
                return h;
            }
            Sleep(20);
        }
        throw std::runtime_error("Missing window");
    }
    void wait() {
        CHECK(WaitForSingleObject(pi.hProcess,4000)==WAIT_OBJECT_0);
        DWORD code=1;
        CHECK(GetExitCodeProcess(pi.hProcess,&code) && !code);
    }
    ~Child() {
        if (WaitForSingleObject(pi.hProcess,0)==WAIT_TIMEOUT) TerminateProcess(pi.hProcess,1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
};
void click(HWND h,int id) {
    if (!GetDlgItem(h,id)) throw std::runtime_error("Missing control "+std::to_string(id));

    DWORD_PTR result{};
    if (!SendMessageTimeoutW(GetDlgItem(h,id),BM_CLICK,0,0,SMTO_BLOCK,2500,&result)) {
        auto pop=GetLastActivePopup(h);
        wchar_t msg[512]{};
        GetDlgItemTextW(pop,65535,msg,512);
        std::wcerr<<msg<<L"\n";
        throw std::runtime_error("Command timeout");
    }
}
Text controlText(HWND window,int id) {
    wchar_t value[1024]{};
    SendDlgItemMessageW(window,id,WM_GETTEXT,1024,LPARAM(value));
    return value;
}

RECT controlBounds(HWND window,int id) {
    RECT r{};
    CHECK(GetWindowRect(GetDlgItem(window,id),&r));
    MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&r),2);
    return r;
}

void checkBanner(HWND h,bool dry) {
    RECT area{};
    GetClientRect(h,&area);
    auto banner=controlBounds(h,320), action=controlBounds(h,304);
    CHECK(banner.top==0 && banner.left==0 && banner.right==area.right);
    CHECK(action.top>=0 && action.bottom<=banner.bottom && action.right<=area.right);
    CHECK(controlText(h,320)==(dry?L"DRY RUN":L"LIVE MODE"));
    CHECK(controlText(h,304)==(dry?L"Review live mode":L"Switch to Dry Run"));
}

void scrollBothWays(HWND h,bool dry) {
    checkBanner(h,dry);
    auto start=controlBounds(h,304);
    auto body=controlBounds(h,201);
    SendMessageW(h,WM_VSCROLL,SB_BOTTOM,0);
    SendMessageW(h,WM_HSCROLL,SB_RIGHT,0);
    CHECK(GetScrollPos(h,SB_VERT)>0 && GetScrollPos(h,SB_HORZ)>0);
    CHECK(controlBounds(h,201).top<body.top && controlBounds(h,201).left<body.left);
    auto end=controlBounds(h,304);
    CHECK(EqualRect(&start,&end));
    checkBanner(h,dry);
    SendMessageW(h,WM_VSCROLL,SB_TOP,0);
    SendMessageW(h,WM_HSCROLL,SB_LEFT,0);
    checkBanner(h,dry);
}

void removeFixtureStorage(const fs::path& dir) {
    CHECK(dir.parent_path()==fs::current_path() && dir.filename().wstring().find(L"ui-")==0);
    fs::remove_all(dir/L"Data");
}
void testConflict(const fs::path& exe,const fs::path& target,const fs::path& alias) {
    auto dir=exe.parent_path(), config=dir/L"MOP.settings";
    auto output=target.parent_path()/L"Ready";
    Settings s=defaults();
    s.values.at(L"dry")=L"0";
    s.values.at(L"data")=(dir/L"Data").wstring();
    s.values.at(L"TV")=target.wstring();
    s.values.at(L"Encode")=output.wstring();
    s.sources.push_back(rootDefaults(true));
    s.sources[0].at(L"path")=(dir/L"Incoming").wstring();
    save(config,s,false);
    {
        Child app(exe);
        auto h=app.find(L"MOP.Main");
        click(h,107);
        SetWindowPos(h,nullptr,0,0,1000,700,SWP_NOMOVE|SWP_NOZORDER);
        SendMessageW(h,WM_NULL,0,0);
        scrollBothWays(h,false);
        // Introduce the junction after launch without changing the config.
        CHECK(MoveFileW(alias.c_str(),output.c_str()));
        CHECK(!locationIssue(s).empty());
        auto pending=(dir/L"Pending").wstring();
        CHECK(SendDlgItemMessageW(h,500,WM_SETTEXT,0,LPARAM(pending.c_str())));
        SendMessageW(h,WM_VSCROLL,SB_BOTTOM,0);
        click(h,304);
        checkBanner(h,true);
        CHECK(controlText(h,500)==pending);
        s.values.at(L"dry")=L"1";
        CHECK(readStartup(config)==s);
        bool rejected=false;
        try { load(config); } catch (const std::exception&) { rejected=true; }
        CHECK(rejected);
        // Do not let the conflicting paths through the Live-mode gate.
        PostMessageW(h,WM_COMMAND,304,0);
        auto dialog=app.find(L"#32770");
        CHECK(controlText(dialog,1001).find(L"overlaps")!=Text::npos);
        PostMessageW(dialog,WM_COMMAND,IDNO,0);
        for (int i=0;i<100 && IsWindow(dialog);++i) Sleep(20);
        CHECK(!IsWindow(dialog));
        checkBanner(h,true);
        click(h,301);
        PostMessageW(h,WM_CLOSE,0,0);
        app.wait();
    }
    {
        Child reopened(exe);
        auto h=reopened.find(L"MOP.Main");
        SendMessageW(h,WM_NULL,0,0);
        checkBanner(h,true);
        CHECK(controlText(h,508)==output.wstring());
        auto corrected=(dir/L"Corrected").wstring();
        CHECK(SendDlgItemMessageW(h,508,WM_SETTEXT,0,LPARAM(corrected.c_str())));
        click(h,300);
        s.values.at(L"Encode")=corrected;
        CHECK(load(config)==s);
        PostMessageW(h,WM_CLOSE,0,0);
        reopened.wait();
    }
    CHECK(MoveFileW(output.c_str(),alias.c_str()));
    // A pre-existing conflict must open directly in editable Dry Run.
    s.values.at(L"Encode")=output.wstring();
    s.values.at(L"dry")=L"0";
    save(config,s,true);
    CHECK(MoveFileW(alias.c_str(),output.c_str()));
    {
        Child app(exe);
        auto h=app.find(L"MOP.Main");
        SendMessageW(h,WM_NULL,0,0);
        checkBanner(h,true);
        CHECK(readStartup(config).on(L"dry"));
        CHECK(controlText(h,508)==output.wstring());
        PostMessageW(h,WM_CLOSE,0,0);
        app.wait();
    }
    CHECK(MoveFileW(output.c_str(),alias.c_str()));
    // External edits prevent persistence, never session protection.
    save(config,s,true);
    {
        Child app(exe);
        auto h=app.find(L"MOP.Main");
        SendMessageW(h,WM_NULL,0,0);
        checkBanner(h,false);
        s.values.at(L"stable")=L"22";
        save(config,s,true);
        PostMessageW(h,WM_COMMAND,304,0);
        auto dialog=app.find(L"#32770");
        CHECK(controlText(dialog,1001).find(L"could not be saved")!=Text::npos);
        checkBanner(h,true);
        CHECK(load(config)==s);
        PostMessageW(dialog,WM_COMMAND,IDNO,0);
        for (int i=0;i<100 && IsWindow(dialog);++i) Sleep(20);
        CHECK(!IsWindow(dialog));
        PostMessageW(h,WM_CLOSE,0,0);
        app.wait();
    }
    fs::remove(config);
}

int wmain(int argc,wchar_t** argv) try {
    CHECK(argc==2 || argc==4);
    auto dir=fs::current_path()/(L"ui-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(dir));
    auto exe=dir/L"MOP.exe";
    auto config=dir/L"MOP.settings";
    fs::copy_file(argv[1],exe);
    for (auto key:{L"TMDB_API_KEY",L"TVDB_API_KEY",L"PLEX_URL",L"PLEX_TOKEN",L"OPENROUTER_API_KEY"})
        SetEnvironmentVariableW(key,nullptr);
    if (argc==4) {
        testConflict(exe,argv[2],argv[3]);
        fs::remove(exe);
        removeFixtureStorage(dir);
        CHECK(fs::remove(dir));
        return 0;
    }
    Settings s=defaults();
    s.values.at(L"data")=dir.wstring()+L"\\Data";
    save(config,s,false);
    {
        Child first(exe);
        HWND h=first.find(L"MOP.Main");
        CHECK(fs::is_regular_file(dir/L"Data/MOP.sqlite"));
        Child second(exe);
        second.wait();
        CHECK(fs::is_regular_file(dir/L"Data/MOP.sqlite"));
        CHECK(GetClassLongPtrW(h,GCLP_HICON)!=0);
        click(h,107);
        CHECK(SendDlgItemMessageW(h,319,LB_GETCOUNT,0,0)==1);
        RECT original{};
        CHECK(GetWindowRect(GetDlgItem(h,500),&original));
        click(h,309); // Add a source
        CHECK(SendMessageW(GetDlgItem(h,500),WM_SETTEXT,0,LPARAM((dir/L"Synthetic").c_str())));
        click(h,201);
        click(h,200);
        wchar_t value[512]{};
        SendDlgItemMessageW(h,500,WM_GETTEXT,512,LPARAM(value));
        CHECK(Text(value)==(dir/L"Synthetic").wstring());
        CHECK(SendDlgItemMessageW(h,319,LB_GETCOUNT,0,0)==2);
        CHECK(SendDlgItemMessageW(h,319,LB_SETCURSEL,1,0)==1);
        SendMessageW(h,WM_COMMAND,MAKEWPARAM(319,LBN_SELCHANGE),LPARAM(GetDlgItem(h,319)));
        auto temporary=dir/L"Synthetic/Work";
        CHECK(SendDlgItemMessageW(h,500,WM_SETTEXT,0,LPARAM(temporary.c_str())));
        click(h,201);
        click(h,306);
        SetWindowPos(h,nullptr,0,0,1000,700,SWP_NOMOVE|SWP_NOZORDER);
        SendMessageW(h,WM_NULL,0,0);
        scrollBothWays(h,true);
        click(h,200);
        RECT resized{};
        CHECK(GetWindowRect(GetDlgItem(h,500),&resized));
        CHECK(resized.bottom-resized.top==original.bottom-original.top);
        for (int id=201;id<=208;++id) click(h,id);
        click(h,203);
        click(h,318);
        click(h,309);
        CHECK(SendDlgItemMessageW(h,500,WM_SETTEXT,0,LPARAM(L"example.invalid")));
        click(h,300);
        auto read=load(config);
        CHECK(read.values.at(L"temporary")==temporary.wstring());
        CHECK(read.hosts.size()==1 && read.hosts[0].at(L"host")==L"example.invalid");
        CHECK(read.on(L"dark") && read.sources.size()==1);
        CHECK(read.sources.at(0).at(L"path")== (dir/L"Synthetic").wstring());
        PostMessageW(h,WM_COMMAND,304,0);
        auto dialog=first.find(L"#32770");
        PostMessageW(dialog,WM_COMMAND,IDNO,0);
        for (int i=0;i<100 && IsWindow(dialog);++i) Sleep(20);
        CHECK(!IsWindow(dialog) && load(config).on(L"dry"));
        PostMessageW(h,WM_COMMAND,304,0);
        dialog=first.find(L"#32770");
        PostMessageW(dialog,WM_COMMAND,IDYES,0);
        for (int i=0;i<100 && IsWindow(dialog);++i) Sleep(20);
        SendMessageW(h,WM_NULL,0,0);
        CHECK(!load(config).on(L"dry"));
        PostMessageW(h,WM_CLOSE,0,0);
        first.wait();
    }
    {
        Child again(exe);
        auto h=again.find(L"MOP.Main");
        wchar_t label[100]{};
        SendMessageW(h,WM_NULL,0,0);
        SendDlgItemMessageW(h,304,WM_GETTEXT,100,LPARAM(label));
        CHECK(Text(label)==L"Switch to Dry Run");
        click(h,106);
        CHECK(GetDlgItem(h,357));
        click(h,356);
        click(h,355);
        click(h,107);
        click(h,207);
        CHECK(GetDlgItem(h,350) && GetDlgItem(h,351) && GetDlgItem(h,352));
        click(h,304);
        CHECK(load(config).on(L"dry") && load(config).on(L"dark"));
        PostMessageW(h,WM_CLOSE,0,0);
        again.wait();
    }
    CHECK(!fs::exists(dir/L"Synthetic") && fs::exists(dir/L"Data/MOP.sqlite"));
    // A failed integrity check offers recovery without writing the database.
    auto db=dir/L"Data/MOP.sqlite";
    std::ofstream(db,std::ios::binary)<<"corrupt";
    {
        Child broken(exe);
        auto h=broken.find(L"MOP.Main");
        CHECK(GetDlgItem(h,351) && GetDlgItem(h,352));
        PostMessageW(h,WM_COMMAND,352,0);
        auto question=broken.find(L"#32770");
        CHECK(controlText(question,1001).find(L"empty")!=Text::npos);
        PostMessageW(question,WM_COMMAND,IDNO,0);
        for (int i=0;i<100 && IsWindow(question);++i) Sleep(20);
        CHECK(!IsWindow(question) && fs::file_size(db)==7);
        PostMessageW(h,WM_COMMAND,352,0);
        question=broken.find(L"#32770");
        PostMessageW(question,WM_COMMAND,IDYES,0);
        for (int i=0;i<100 && IsWindow(question);++i) Sleep(20);
        auto offer=broken.find(L"#32770");
        CHECK(controlText(offer,1001).find(L"Import saved")!=Text::npos);
        PostMessageW(offer,WM_COMMAND,IDNO,0);
        for (int i=0;i<100 && IsWindow(offer);++i) Sleep(20);
        CHECK(fs::file_size(db)>7);
        PostMessageW(h,WM_CLOSE,0,0);
        broken.wait();
        CHECK(load(config).on(L"dry"));
    }
    std::ofstream(config,std::ios::binary)<<"invalid";
    {
        Child cancel(exe);
        HWND dialog=cancel.find(L"#32770");
        CHECK(GetDlgItem(dialog,1003));
        PostMessageW(dialog,WM_COMMAND,IDCANCEL,0);
        cancel.wait();
        CHECK(fs::file_size(config)==7);
    }
    {
        Child recovery(exe);
        auto dialog=recovery.find(L"#32770");
        PostMessageW(dialog,WM_COMMAND,1003,0);
        for (int i=0;i<100 && IsWindow(dialog);++i) Sleep(20);
        dialog=recovery.find(L"#32770");
        CHECK(GetDlgItem(dialog,IDYES));
        PostMessageW(dialog,WM_COMMAND,IDYES,0);
        HWND h=recovery.find(L"MOP.Main");
        CHECK(load(config).on(L"dry"));
        PostMessageW(h,WM_CLOSE,0,0);
        recovery.wait();
        CHECK(fs::file_size(dir/L"MOP.settings.bak")==7);
        fs::remove(dir/L"MOP.settings.bak");
    }
    fs::remove(exe);
    removeFixtureStorage(dir);
    fs::remove(config);
    CHECK(fs::remove(dir));
    std::cout<<"Window checks passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<"\n";
    return 1;
}
