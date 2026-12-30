#include "storage.h"
#include <algorithm>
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
                } else {
                    if (!GetDlgItem(h,1001)) continue;
                    SendMessageW(h,WM_NULL,0,0);
                }
                return h;
            }
            Sleep(20);
        }
        throw std::runtime_error("Missing window");
    }
    void wait() {
        CHECK(WaitForSingleObject(pi.hProcess,4000)==WAIT_OBJECT_0);
        DWORD code=1;
        CHECK(GetExitCodeProcess(pi.hProcess,&code));
        if (code) throw std::runtime_error("App exit "+std::to_string(code));
    }
    ~Child() {
        if (WaitForSingleObject(pi.hProcess,0)==WAIT_TIMEOUT) TerminateProcess(pi.hProcess,1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
};
HWND stableControl(HWND h,int id) {
    // System notifications may rebuild the entire page during an automation
    // step. Wait for the same visible handle across two UI dispatches.
    HWND previous=nullptr;
    for (int attempt=0;attempt<100;++attempt) {
        SendMessageW(h,WM_NULL,0,0);
        HWND current=GetDlgItem(h,id);
        if (current && current==previous && IsWindowVisible(current)) return current;
        previous=current;
        Sleep(15);
    }
    throw std::runtime_error("Missing control "+std::to_string(id));
}

void click(HWND h,int id) {
    auto button=stableControl(h,id);
    DWORD_PTR result{};
    CHECK(IsWindowEnabled(button));
    // The fixture starts without activation. Deliver the button notification
    // directly so focus changes cannot cancel a synthetic mouse press.
    if (!SendMessageTimeoutW(h,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),LPARAM(button),SMTO_BLOCK,2500,&result)) {
        auto pop=GetLastActivePopup(h);
        wchar_t msg[512]{};
        GetDlgItemTextW(pop,65535,msg,512);
        std::wcerr<<msg<<L"\n";
        throw std::runtime_error("Command timeout for control "+std::to_string(id));
    }
}
Text controlText(HWND window,int id) {
    wchar_t value[1024]{};
    SendDlgItemMessageW(window,id,WM_GETTEXT,1024,LPARAM(value));
    return value;
}

RECT controlBounds(HWND window,int id) {
    RECT r{};
    CHECK(GetWindowRect(stableControl(window,id),&r));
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

void closePrompt(HWND dialog,int answer) {
    PostMessageW(dialog,WM_COMMAND,answer,0);
    for (int i=0;i<150 && IsWindow(dialog);++i) Sleep(20);
    CHECK(!IsWindow(dialog));
}

void selectFile(Child& app,HWND main,int command,const fs::path& path) {
    CHECK(path.is_absolute());
    PostMessageW(main,WM_COMMAND,command,0);
    for (int i=0;i<150;++i) {
        HWND dialog=GetLastActivePopup(main);
        DWORD pid=0;
        GetWindowThreadProcessId(dialog,&pid);
        if (pid==app.pi.dwProcessId && dialog!=main && IsWindowVisible(dialog)) {
            HWND fields[2]{};
            EnumChildWindows(dialog,[](HWND h,LPARAM p)->BOOL {
                wchar_t type[64]{};
                GetClassNameW(h,type,64);
                if (IsWindowVisible(h) && !wcscmp(type,L"Button") && GetDlgCtrlID(h)==IDOK)
                    reinterpret_cast<HWND*>(p)[1]=h;
                if (IsWindowVisible(h) && !wcscmp(type,L"Edit") &&
                    (GetDlgCtrlID(h)==1001 || GetDlgCtrlID(h)==1152 || GetDlgCtrlID(GetParent(h))==1148)) {
                    *reinterpret_cast<HWND*>(p)=h;
                }
                return TRUE;
            },LPARAM(fields));
            if (fields[0] && fields[1]) {
                CHECK(SendMessageW(fields[0],WM_SETTEXT,0,LPARAM(path.c_str())));
                PostMessageW(fields[1],BM_CLICK,0,0);
                for (int j=0;j<150 && IsWindow(dialog);++j) Sleep(20);
                CHECK(!IsWindow(dialog));
                return;
            }
        }
        Sleep(20);
    }
    throw std::runtime_error("Missing filename control");
}

void testActivityAndReview(const fs::path& exe,Settings settings) {
    auto dir=exe.parent_path();
    auto exported=dir/L"private-test-name.settings";
    auto choices=dir/L"long.mopdecisions";
    Decision saved{Text(300,L'K'),Text(600,L'A')+L" saved end",L"TVDB",L"1",L"Keep"};
    Decision incoming{saved.key,Text(600,L'B')+L" import end",L"TVDB",L"2",L"Replace"};
    {
        Storage db(settings);
        db.open();
        db.remember(incoming);
        db.exportDecisions(choices);
        db.remember(saved);
    }
    {
        Child app(exe);
        HWND h=app.find(L"MOP.Main");
        click(h,107);
        click(h,207);
        selectFile(app,h,303,exported);
        // Windows can briefly expose an empty path while checking the
        // destination. Wait for the atomic export before reading it.
        for (int i=0;i<150;++i) {
            try {
                if (load(exported)==settings) break;
            } catch (const std::exception&) {
                // The dialog's probe file can be locked while Windows replaces it.
            }
            Sleep(20);
        }
        CHECK(fs::exists(exported) && load(exported)==settings);
        selectFile(app,h,303,exported);
        auto error=app.find(L"#32770");
        CHECK(controlText(error,1001).find(L"already exists")!=Text::npos);
        closePrompt(error,IDNO);
        auto invalid=dir/L"unreadable.sqlite";
        std::ofstream(invalid)<<"private-test-name";
        selectFile(app,h,351,invalid);
        closePrompt(app.find(L"#32770"),IDYES);
        auto rejected=app.find(L"#32770");
        CHECK(controlText(rejected,1001).find(L"SQLite error")!=Text::npos);
        closePrompt(rejected,IDNO);
        CHECK(fs::remove(invalid));
        for (int answer:{IDNO,IDYES}) {
            selectFile(app,h,354,choices);
            auto confirm=app.find(L"#32770");
            CHECK(controlText(confirm,1001).find(L"Import the selected")!=Text::npos);
            closePrompt(confirm,IDYES);
            auto conflict=app.find(L"#32770");
            CHECK(controlText(conflict,1001)==saved.key);
            CHECK(controlText(conflict,1002).find(saved.title)!=Text::npos);
            CHECK(controlText(conflict,1003).find(incoming.title)!=Text::npos);
            for (int id:{1001,1002,1003}) {
                auto style=GetWindowLongPtrW(GetDlgItem(conflict,id),GWL_STYLE);
                CHECK((style&WS_VSCROLL) && (style&ES_READONLY) && (style&ES_MULTILINE));
            }
            closePrompt(conflict,answer);
        }
        PostMessageW(h,WM_CLOSE,0,0);
        app.wait();
    }
    Storage db(settings);
    db.open();
    CHECK(db.decisions().at(0)==incoming);
    bool success=false,failed=false,restoreFailed=false;
    for (auto& e:db.events(0,50,false)) {
        CHECK(e.detail.find(L"private-test-name")==Text::npos);
        if (e.action==L"Database restore" && e.result==L"Failed" &&
            e.detail.find(L"SQLite error")!=Text::npos) restoreFailed=true;
        if (e.action!=L"Settings export") continue;
        if (e.result==L"Completed") success=true;
        if (e.result==L"Failed" && e.detail.find(L"already exists")!=Text::npos) failed=true;
    }
    CHECK(success && failed && restoreFailed);
    fs::remove(exported);
    fs::remove(choices);
}

void testPreviewUi(const fs::path& exe) {
    auto dir=exe.parent_path(),config=dir/L"MOP.settings";
    auto prior=load(config);
    auto s=defaults();
    auto fixture=dir/L"Preview";
    auto src=fixture/L"In",plex=fixture/L"Library";
    CHECK(fs::create_directory(fixture) && fs::create_directory(src) && fs::create_directory(plex));
    auto file=src/L"Bay (2020).mkv";
    std::ofstream(file)<<"unchanged";
    fs::last_write_time(file,fs::file_time_type::clock::now()-std::chrono::hours(2));
    auto stamp=fs::last_write_time(file);
    s.values[L"data"]=(fixture/L"Data").wstring();
    s.values[L"Movie"]=(fixture/L"Stage").wstring();
    s.values[L"Encode"]=(fixture/L"Out").wstring();
    s.sources.push_back(rootDefaults(true));s.sources.front()[L"path"]=src.wstring();
    s.plex.push_back(rootDefaults(false));s.plex.front()[L"path"]=plex.wstring();
    save(config,s,true);
    {
        Storage db(s);db.open();ScanControl scan;db.scan(s,ScanMode::Full,-1,scan);
        db.identify(s,[](const Lookup&) {
            Matches r;Candidate c;c.title=L"Bay";c.year=L"2020";c.provider=L"TMDB";c.id=L"1";
            r.items.push_back(c);return r;
        });
        PlexSnapshot server;server.complete=server.movies=true;
        db.savePlans(server,db.coverage(server).rows,false);
    }
    {
        Child app(exe);
        auto h=app.find(L"MOP.Main");
        click(h,104);
        checkBanner(h,true);
        CHECK(controlText(h,764).find(file.wstring())!=Text::npos);
        click(h,759);
        click(h,750);
        for (int i=0;i<250 && !GetDlgItem(h,764);++i) Sleep(20);
        CHECK(controlText(h,764).find(L"FFprobe")!=Text::npos);
        click(h,751);
        CHECK(!GetDlgItem(h,750));
        PostMessageW(h,WM_CLOSE,0,0);
        app.wait();
    }
    {
        Storage db(s);db.open();
        auto queue=db.previews();
        CHECK(queue.paused && queue.jobs.front().options.cartoon && !db.pendingTransfers());
    }
    CHECK(fs::last_write_time(file)==stamp && fs::file_size(file)==9);
    CHECK(!fs::exists(fixture/L"Stage") && !fs::exists(fixture/L"Out"));
    save(config,prior,true);
    CHECK(fixture.parent_path()==dir && dir.parent_path()==fs::current_path() && dir.filename().wstring().find(L"ui-")==0);
    fs::remove_all(fixture);
}

void testScanUi(const fs::path& exe) {
    auto dir=exe.parent_path();
    auto config=dir/L"MOP.settings";
    auto original=load(config);
    auto s=original;
    // The test executable simulates a slow decoder without reading media.
    for (Text name:{L"FFprobe",L"FFmpeg"}) {
        auto tool=dir/(name+L".exe");
        CHECK(fs::copy_file(executable(),tool));
        s.values[name]=tool.wstring();
    }
    auto source=dir/L"TestScan";
    CHECK(fs::create_directory(source));
    s.sources.front()[L"path"]=source.wstring();
    s.values[L"temporary"]=L"";
    s.sources.front()[L"minutes"]=L"60";
    for (int i=1;i<5;++i) {
        s.sources.push_back(rootDefaults(true));
        s.sources.back()[L"path"]=(dir/(L"Extra"+std::to_wstring(i))).wstring();
    }
    auto film=source/L"Épisode.mkv";
    std::ofstream(film)<<"unchanged";
    fs::last_write_time(film,fs::file_time_type::clock::now()-std::chrono::hours(1));
    auto stamp=fs::last_write_time(film);
    save(config,s,true);
    // Exercise staging navigation separately from the timed scan scenario.
    {
        Child app(exe);
        auto h=app.find(L"MOP.Main");
        click(h,101);
        click(h,700);
        click(h,719);
        CHECK(!GetDlgItem(h,718) && !GetDlgItem(h,722));
        checkBanner(h,true);
        click(h,701);
        CHECK(GetDlgItem(h,702));
        click(h,104);
        checkBanner(h,true);
        CHECK(!GetDlgItem(h,750));
        PostMessageW(h,WM_CLOSE,0,0);
        app.wait();
    }
    Text coverageFailure;
    auto checkFile=[&](HWND h,const Text& expected) {
        for (int i=0;i<250;++i) {
            if (controlText(h,472)==expected) return;
            Sleep(20);
        }
        throw std::runtime_error("Missing inventory row");
    };
    {
        Child app(exe);
        auto h=app.find(L"MOP.Main");
        click(h,101);
        click(h,385);
        checkFile(h,film.filename().wstring());
        checkBanner(h,true);
        click(h,700);
        CHECK(GetDlgItem(h,703) && GetDlgItem(h,704));
        CHECK(PostMessageW(h,WM_COMMAND,704,0));
        auto refreshPrompt=app.find(L"#32770");
        CHECK(controlText(refreshPrompt,1001).find(L"contacts Plex even in Dry Run")!=Text::npos);
        closePrompt(refreshPrompt,IDNO);
        checkBanner(h,true);
        click(h,702);
        for (int i=0;i<250 && !GetDlgItem(h,731);++i) Sleep(20);
        CHECK(controlText(h,731)==film.wstring() && !GetDlgItem(h,711));
        CHECK(controlText(h,730).find(L"Local inventory only")!=Text::npos);
        click(h,717);
        CHECK(!GetDlgItem(h,731) && GetDlgItem(h,717));
        for (int i=0;i<6;++i) click(h,717);
        CHECK(controlText(h,731)==film.wstring());
        // All service variables were removed from the child environment.
        click(h,703);
        for (int i=0;i<250 && !GetDlgItem(h,730);++i) Sleep(20);
        coverageFailure=controlText(h,730);
        CHECK(coverageFailure.find(L"Check Plex credentials")==0);
        click(h,701);
        // Complete the two startup timers before exercising the review buttons.
        // Both can rebuild the page between a button notification and its assertion.
        SendMessageW(h,WM_TIMER,5,0);
        checkFile(h,film.filename().wstring());
        SendMessageW(h,WM_TIMER,3,0);
        click(h,102);
        stableControl(h,432);
        CHECK(controlText(h,432)==film.wstring());
        CHECK(GetDlgItem(h,490) && GetDlgItem(h,491) && GetDlgItem(h,492));
        CHECK(controlText(h,433).find(L"Pending")!=Text::npos);
        // The path control can appear before the status on a rebuilt page.
        auto waitForPending=[&] {
            for (int i=0;i<250;++i) {
                if (controlText(h,432)==film.wstring() &&
                    controlText(h,433).find(L"Pending")!=Text::npos) return;
                Sleep(20);
            }
            throw std::runtime_error("Pending title status did not appear");
        };
        click(h,443);
        stableControl(h,444);
        CHECK(controlText(h,444).find(L"(1)")!=Text::npos);
        click(h,444);
        waitForPending();
        click(h,445);
        stableControl(h,432);
        CHECK(!GetDlgItem(h,444));
        click(h,420);
        waitForPending();
        PostMessageW(h,WM_CLOSE,0,0);
        app.wait();
    }
    {
        Storage db(s); db.open();
        auto events=db.events(0,100,false);
        CHECK(std::any_of(events.begin(),events.end(),[&](const Event& e) {
            return e.result==L"Failed" && e.action==L"Library coverage" && e.detail==coverageFailure;
        }));
        CHECK(db.identify(s,[](const Lookup& request) {
            Candidate c;
            c.provider=L"TMDB"; c.title=request.query; c.id=L"12"; c.year=L"2007";
            c.synopsis=L"Synthetic description";
            return Matches{{c},{}};
        })==1);
    }
    auto another=source/L"Another.mp4";
    std::ofstream(another)<<"added";
    {
        Child app(exe);
        auto h=app.find(L"MOP.Main");
        click(h,101);
        click(h,385);
        checkFile(h,film.filename().wstring());
        SendMessageW(h,WM_TIMER,5,0);
        checkFile(h,film.filename().wstring());
        SendMessageW(h,WM_TIMER,3,0);
        click(h,101);
        checkFile(h,film.filename().wstring());
        click(h,380);
        checkFile(h,another.filename().wstring());
        CHECK(controlText(h,473)==film.filename().wstring());
        click(h,403);
        CHECK(controlText(h,472).find(L"examined")!=Text::npos && !controlText(h,473).empty());
        click(h,405);
        CHECK(SendDlgItemMessageW(h,407,WM_SETTEXT,0,LPARAM(L"Another")));
        click(h,406);
        CHECK(controlText(h,472).find(L"Another.mp4")!=Text::npos && !GetDlgItem(h,473));
        CHECK(SendDlgItemMessageW(h,407,WM_SETTEXT,0,LPARAM(L"éPISODE")));
        click(h,406);
        CHECK(controlText(h,472).find(L"Épisode.mkv")!=Text::npos && !GetDlgItem(h,473));
        click(h,400);
        CHECK(fs::remove(another));
        click(h,381);
        checkFile(h,another.filename().wstring());
        click(h,401);
        CHECK(controlText(h,472).find(L"Another.mp4")!=Text::npos);
        click(h,402);
        CHECK(!GetDlgItem(h,472));
        click(h,404);
        CHECK(controlText(h,472).find(L"Missing")!=Text::npos);
        click(h,384);
        auto counts=controlText(h,472);
        CHECK(counts.find(L"0 new")!=Text::npos && counts.find(L"0 modified")!=Text::npos);
        CHECK(counts.find(L"1 missing candidate ")!=Text::npos);
        CHECK(GetDlgItem(h,475) && GetDlgItem(h,387));
        click(h,387);
        CHECK(controlText(h,472)==L"Not scanned" && !GetDlgItem(h,473));
        click(h,386);
        CHECK(controlText(h,472)==counts);
        click(h,440);
        CHECK(controlText(h,434).find(L"Épisode")!=Text::npos);
        CHECK(controlText(h,436)==L"Synthetic description");
        click(h,427);
        CHECK(!GetDlgItem(h,434));
        click(h,421);
        for (int i=0;i<250 && !GetDlgItem(h,432);++i) Sleep(20);
        click(h,437);
        CHECK(controlText(h,434).find(L"Épisode")!=Text::npos);
        CHECK(controlText(h,435).find(L"Past rejection")!=Text::npos);
        click(h,427);
        click(h,428);
        CHECK(controlText(h,433).find(L"Deferred")!=Text::npos);
        auto copy=source/L"Copy.mkv";
        CHECK(fs::copy_file(film,copy));
        fs::last_write_time(copy,stamp);
        click(h,101);
        click(h,381);
        for (int i=0;i<250 && GetDlgItem(h,383);++i) Sleep(20);
        click(h,103);
        stableControl(h,484);
        CHECK(controlText(h,484).find(L"SHA-256")!=Text::npos);
        CHECK(GetDlgItem(h,493) && controlText(h,486).find(L"Identical bytes")!=Text::npos);
        click(h,450);
        Sleep(250);
        CHECK(GetDlgItem(h,452) && GetDlgItem(h,484));
        click(h,102);
        CHECK(GetDlgItem(h,432));
        click(h,101);
        CHECK(GetDlgItem(h,471) && GetDlgItem(h,385));
        click(h,103);
        CHECK(GetDlgItem(h,452) && GetDlgItem(h,484));
        click(h,456);
        CHECK(!GetDlgItem(h,484));
        click(h,453);
        CHECK(GetDlgItem(h,484) && GetDlgItem(h,460));
        click(h,460);
        click(h,453);
        CHECK(GetDlgItem(h,456) && fs::file_size(copy)==9);
        CHECK(GetDlgItem(h,452));
        click(h,452);
        for (int i=0;i<250 && !GetDlgItem(h,450);++i) Sleep(20);
        CHECK(GetDlgItem(h,450));
        CHECK(fs::remove(copy));
        PostMessageW(h,WM_CLOSE,0,0);
        app.wait();
    }
    CHECK(fs::last_write_time(film)==stamp && fs::file_size(film)==9);
    CHECK(!fs::exists(another) && fs::remove(film) && fs::remove(source));
    CHECK(fs::remove(dir/L"FFprobe.exe") && fs::remove(dir/L"FFmpeg.exe"));
    save(config,original,true);
}

void testBusyDryRun(const fs::path& exe) {
    auto root=exe.parent_path(),config=root/L"MOP.settings";
    auto src=root/L"In",plex=root/L"Plex",stage=root/L"Stage";
    CHECK(fs::create_directory(src) && fs::create_directory(plex));
    auto movie=src/L"Coast (2020).mkv";
    std::ofstream(movie)<<"fixture";
    auto stamp=fs::file_time_type::clock::now()-std::chrono::hours(1);
    fs::last_write_time(movie,stamp);
    stamp=fs::last_write_time(movie);
    auto s=defaults();
    s.values[L"dry"]=L"0";s.values[L"data"]=(root/L"Data").wstring();
    s.values[L"Movie"]=stage.wstring();
    s.sources.push_back(rootDefaults(true));s.sources.front()[L"path"]=src.wstring();
    s.plex.push_back(rootDefaults(false));s.plex.front()[L"path"]=plex.wstring();
    save(config,s,false);
    {
        Storage db(s);db.open();ScanControl scan;
        db.scan(s,ScanMode::Full,-1,scan);
        db.identify(s,[](const Lookup&){
            Matches result;Candidate c;c.provider=L"TMDB";c.id=L"10";c.title=L"Coast";c.year=L"2020";
            result.items.push_back(c);return result;
        });
        PlexSnapshot snap;snap.complete=snap.movies=true;
        db.approveStaging(snap,{db.coverage(snap).rows.at(0)});
        CHECK(db.pendingTransfers());
    }
    {
        Child app(exe);
        auto h=app.find(L"MOP.Main");
        checkBanner(h,false);
        SendMessageW(h,WM_TIMER,3,0);
        SendMessageW(h,WM_COMMAND,304,0);
        checkBanner(h,true);
        Sleep(650);
        PostMessageW(h,WM_COMMAND,304,0);
        auto question=app.find(L"#32770");
        CHECK(controlText(question,1001).find(L"Disable Dry Run")!=Text::npos);
        closePrompt(question,IDYES);
        checkBanner(h,false);
        click(h,101);
        click(h,700);
        CHECK(GetDlgItem(h,703) && !GetDlgItem(h,704));
        PostMessageW(h,WM_CLOSE,0,0);
        app.wait();
    }
    {
        Storage db(s);db.open();size_t at=0,count=0;
        CHECK(!db.pendingTransfers() && db.transferAt(at,count).phase==L"Review");
        CHECK(fs::last_write_time(movie)==stamp && fs::file_size(movie)==7 && !fs::exists(stage));
    }
    removeFixtureStorage(root);
    CHECK(fs::remove(movie) && fs::remove(src) && fs::remove(plex) && fs::remove(config));
}

int wmain(int argc,wchar_t** argv) try {
    if (argc>4 && Text(argv[1])==L"-v" && Text(argv[2])==L"error") {
        Sleep(10000);
        return 1;
    }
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
    testBusyDryRun(exe);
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
        click(h,205);
        CHECK(GetDlgItem(h,512) && GetDlgItem(h,513));
        auto exportPath=dir/L"Profiles.json";
        CHECK(SendDlgItemMessageW(h,512,WM_SETTEXT,0,LPARAM(exportPath.c_str())));
        click(h,201);click(h,205);
        CHECK(controlText(h,512)==exportPath.wstring());
        click(h,301);
        // Try to reuse the running Data Folder and portable settings folder.
        click(h,207);
        CHECK(SendDlgItemMessageW(h,500,WM_SETTEXT,0,LPARAM((dir.parent_path()/L"OtherData").c_str())));
        click(h,200);
        click(h,309);
        for (auto folder:{dir/L"Data",dir}) {
            CHECK(SendDlgItemMessageW(h,500,WM_SETTEXT,0,LPARAM(folder.c_str())));
            PostMessageW(h,WM_COMMAND,300,0);
            auto popup=first.find(L"#32770");
            CHECK(controlText(popup,1001).find(folder==dir?L"settings outside":L"before reusing")!=Text::npos);
            PostMessageW(popup,WM_COMMAND,IDNO,0);
            for (int i=0;i<100 && IsWindow(popup);++i) Sleep(20);
            CHECK(!IsWindow(popup) && readStartup(config)==s);
        }
        click(h,301);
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
        // Closing the modal prompt precedes publishing the updated settings.
        // Wait for that state transition, even if other UI messages arrive first.
        for (int i=0;i<150 && controlText(h,320)!=L"LIVE MODE";++i) Sleep(20);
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
    testActivityAndReview(exe,load(config));
    testScanUi(exe);
    testPreviewUi(exe);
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
    {
        Storage recovered(load(config));
        recovered.open();
        bool openFailed=false,rebuilt=false;
        for (auto& e:recovered.events(0,50,false)) {
            if (e.action==L"Database open" && e.result==L"Failed" &&
                e.detail.find(L"SQLite error")!=Text::npos) openFailed=true;
            if (e.action==L"Database rebuild" && e.result==L"Completed") rebuilt=true;
        }
        CHECK(openFailed && rebuilt);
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
} catch (const StorageError& e) {
    std::wcerr<<e.message<<L"\n"; return 1;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<"\n";
    return 1;
}
