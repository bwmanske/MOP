#include "storage.h"
#ifdef MOP_SANDBOX
#include "sandbox_queue.h"
#endif
#include "playback.h"
#include <future>
#include <windowsx.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <roapi.h>
#include <algorithm>

using namespace mop;
namespace {
#ifdef MOP_SANDBOX
constexpr wchar_t title[]=L"MOP — Isolated encoding sandbox";
constexpr wchar_t windowClass[]=L"MOP.Sandbox";
#else
constexpr wchar_t title[]=L"MOP — Media Organizer for Plex";
constexpr wchar_t windowClass[]=L"MOP.Main";
#endif
constexpr wchar_t runKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr UINT trayMessage=WM_APP+1;
const UINT taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
enum Command {
    Overview=100, Library, Review, Compare, Encoding, Quarantine, Activity, Preferences,
    Locations=200, Appearance, Scanning, Limits, Playback, Encoder, Services, Recovery, Startup,
    Apply=300, Revert, Import, Export, Dry, Light, Dark, Sources, Plex, Add, Remove,
    Previous, Next, Autostart, Detect, ShowWindowItem, Quit, Global, Hosts, RootList, ModeBanner,
    BackupDb=350, RestoreDb, RebuildDb, WriteDecisions, ReadDecisions,
    Actual, Simulated, Csv, Clean, Older, Newer, Maintenance,
    StartScan=380, FullScan, ResumeScan, PauseScan, PrevRoot, NextRoot, PrevFiles, NextFiles, SummaryCsv, Scheduled,
    FilesView=400,MissingView,ErrorsView,HistoryView,DetailsView,PathsView,FindPath,SearchTerm,
    Identify=420, LookupTitle, PrevTitle, NextTitle, PrevMatch, NextMatch, ConfirmTitle,
    RejectTitle, DeferTitle, FilterTitle, StopTitles, SearchTitle, TitlePath, TitleStatus,
    MatchName, MatchReason, Synopsis, ShowRejected, SeriesTitles, Poster, TitleSummary, TestMovie, TestTv,
    SelectVideo, RefreshGroup, ClearGroup, Rescore,
    Analyze=450, Reanalyze, PauseVisual, ShowPairs, PrevPair, NextPair,
    KeepFirst, KeepSecond, DistinctPair, DeferPair, ResetPair,
    PreviewFile=490,ExternalFile,RevealFile,PlayPair,
    CoverageView=700,BackLibrary,LocalReview,CheckPlex,RefreshPlex,TestPlex,
    PrevCoverage,NextCoverage,PrevEntry,NextEntry,ReviewItem,PickPlan,DeferPlan,SavePlan,ClearPlan,RejectPlan,FindCoverage,FilterCoverage,
    ResumeTransfers,TransferView,PriorTransfer,NextTransfer,SuspendTransfers,RecoverTransfer,
    Preflight=750,PausePreviews,PreviousPreview,NextPreview,FirstPreview,EarlierPreview,LaterPreview,
    RemovePreview,AnimePreview,CartoonPreview,SilentPreview,ForeignPreview,SaveLanguage,LanguageCode,PreviewDetails,
    FirstField=500
};
const wchar_t* nav[]={L"Overview",L"Library",L"Review",L"Compare",L"Encoding",L"Quarantine",L"Activity",L"Settings"};
const wchar_t* icons[]={L"\uE80F",L"\uE8F1",L"\uE9D5",L"\uE7C4",L"\uE714",L"\uE72E",L"\uE81C",L"\uE713"};
const wchar_t* tabs[]={L"Locations",L"Appearance",L"Scanning",L"Limits",L"Playback",L"Encoding",L"Services",L"Recovery",L"Startup"};
enum Font { Body, Bold, Heading, Symbol };
enum Color { Canvas, Surface, Ink, Muted, Accent, Tint, Edge, Rail, RailInk, Active, White, Amber, Warning };
struct Label { RECT rect; Text text; Font font; Color color; };
struct Box { RECT rect; Color color; };
struct Binding { Text* value; bool toggle; int edit; bool file; };

Text caption(HWND control) {
    Text result(GetWindowTextLengthW(control)+1,0);
    result.resize(size_t(SendMessageW(control,WM_GETTEXT,result.size(),LPARAM(result.data()))));
    return result;
}
Text startupValue() {
    wchar_t value[32768]{};
    DWORD size=sizeof(value);
    auto result=RegGetValueW(HKEY_CURRENT_USER,runKey,L"MOP",RRF_RT_REG_SZ,nullptr,value,&size);
    if (result==ERROR_FILE_NOT_FOUND) return {};
    return result==ERROR_SUCCESS?value:L"?";
}
Text startupCommand() { return L"\""+executable().wstring()+L"\""; }
bool changeStartup() {
    auto old=startupValue();
    if (old.empty()) {
        auto cmd=startupCommand();
        return RegSetKeyValueW(HKEY_CURRENT_USER,runKey,L"MOP",REG_SZ,cmd.c_str(),
                               DWORD((cmd.size()+1)*sizeof(wchar_t)))==ERROR_SUCCESS;
    }
    return old==startupCommand() && RegDeleteKeyValueW(HKEY_CURRENT_USER,runKey,L"MOP")==ERROR_SUCCESS;
}
Text browse(HWND owner,bool file,bool json=false) {
    IFileOpenDialog* dlg=nullptr;
    Text path;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dlg)))) {
        DWORD flags=0;
        dlg->GetOptions(&flags);
        dlg->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_DONTADDTORECENT|(file?FOS_FILEMUSTEXIST:FOS_PICKFOLDERS));
        COMDLG_FILTERSPEC filter{json?L"HandBrake presets":L"Applications",json?L"*.json":L"*.exe"};
        if (file) dlg->SetFileTypes(1,&filter);
        IShellItem* item=nullptr;
        if (SUCCEEDED(dlg->Show(owner)) && SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR name=nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&name))) {
                path=name;
                CoTaskMemFree(name);
            }
            item->Release();
        }
        dlg->Release();
    }
    return path;
}

HICON appIcon() {
    return LoadIconW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101));
}

struct Window {
    HWND hwnd{};
    Settings saved, draft, disk;
    bool hadConfig=false;
    fs::path config;
    int page=Overview, tab=Locations, w=0, h=0;
    bool source=true, building=false, inTray=false;
    size_t index=0, hostIndex=0;
    bool hostView=false, temporary=false;
    size_t checkIndex=0;
    size_t toolIndex=0;
    double scale=1;
    int xOffset=0, yOffset=0;
    HWND banner{}, modeButton{};
    void scroll(int bar,int value) {
        int& offset=bar==SB_HORZ?xOffset:yOffset;
        SetScrollPos(hwnd,bar,value,TRUE);
        int dest=GetScrollPos(hwnd,bar);
        if (dest==offset) return;
        int dx=bar==SB_HORZ?offset-dest:0, dy=bar==SB_VERT?offset-dest:0;
        offset=dest;
        for (auto c:controls) {
            if (c==banner || c==modeButton) continue;
            RECT r{};
            GetWindowRect(c,&r);
            MapWindowPoints(nullptr,hwnd,reinterpret_cast<POINT*>(&r),2);
            SetWindowPos(c,nullptr,r.left+dx,r.top+dy,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
        }
        RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    }
    void reveal(HWND c) {
        if (!c || c==modeButton || building || !IsChild(hwnd,c)) return;
        RECT r{},area{};
        GetClientRect(hwnd,&area);
        GetWindowRect(c,&r);
        MapWindowPoints(nullptr,hwnd,reinterpret_cast<POINT*>(&r),2);
        if (r.left<0 || r.right>area.right)
            scroll(SB_HORZ,xOffset+(r.left<0?r.left:r.right-area.right));
        int top=px(50);
        if (r.top<top || r.bottom>area.bottom)
            scroll(SB_VERT,yOffset+(r.top<top?r.top-top:r.bottom-area.bottom));
    }
    HFONT fonts[4]{};
    COLORREF colors[13]{};
    HBRUSH surface{};
    std::vector<Label> labels;
    std::vector<Box> boxes;
    std::vector<HWND> controls;
    std::map<int,Binding> bindings;
    Text notice;
    size_t noticeIndex=0;
    NOTIFYICONDATAW tray{};

#ifdef MOP_SANDBOX
#include "sandbox_page.inl"
#endif
    ~Window() {
        for (auto font:fonts) DeleteObject(font);
        DeleteObject(surface);
    }
    int px(int n) const { return int(n*scale+0.5); }
    RECT rect(int x,int y,int width,int height) const {
        return {px(x),px(y),px(x+width),px(y+height)};
    }
    void palette() {
        HIGHCONTRASTW hc{sizeof(hc)};
        bool contrast=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0) && (hc.dwFlags&HCF_HIGHCONTRASTON);
        BOOL dark=draft.on(L"dark") && !contrast;
        if (hwnd) DwmSetWindowAttribute(hwnd,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
        const unsigned light[]={0xf4f7fb,0xffffff,0x172033,0x50647c,0x1556a0,0xe3efff,0xcbd7e5,
                                0x172536,0xd7e3f2,0x224779,0xffffff,0xfff2db,0x874100};
        const unsigned night[]={0x101722,0x18202b,0xf1f5fa,0xb5c4d6,0x9ccbff,0x213c5a,0x465970,
                                0x111b29,0xd7e3f2,0x224779,0x101722,0x49321b,0xffce85};
        const int system[]={COLOR_WINDOW,COLOR_WINDOW,COLOR_WINDOWTEXT,COLOR_WINDOWTEXT,COLOR_HIGHLIGHT,
            COLOR_WINDOW,COLOR_WINDOWTEXT,COLOR_WINDOW,COLOR_WINDOWTEXT,COLOR_HIGHLIGHT,
            COLOR_HIGHLIGHTTEXT,COLOR_WINDOW,COLOR_WINDOWTEXT};
        for (int i=0;i<13;++i) {
            auto c=(dark?night:light)[i];
            colors[i]=contrast?GetSysColor(system[i]):RGB(c>>16,c>>8,c);
        }
        DeleteObject(surface);
        surface=CreateSolidBrush(colors[Surface]);
    }
    void box(int x,int y,int width,int height,Color c=Surface) {
        boxes.push_back({rect(x,y,width,height),c});
    }
    void label(int x,int y,int width,Text text,Font font=Body,Color color=Ink,int height=28) {
        labels.push_back({rect(x,y,width,height),std::move(text),font,color});
    }
    void fill(HDC dc,RECT r,Color c) {
        SetDCBrushColor(dc,colors[c]);
        FillRect(dc,&r,HBRUSH(GetStockObject(DC_BRUSH)));
    }
    void draw(HDC dc,RECT r,const Text& text,Font font,Color color,UINT align=DT_LEFT) {
        auto old=SelectObject(dc,fonts[font]);
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,colors[color]);
        DrawTextW(dc,text.c_str(),-1,&r,align|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
        SelectObject(dc,old);
    }
    void paint() {
        PAINTSTRUCT ps{};
        HDC dc=BeginPaint(hwnd,&ps);
        fill(dc,ps.rcPaint,Canvas);
        SetViewportOrgEx(dc,-xOffset,-yOffset,nullptr);
        for (auto& b:boxes) fill(dc,b.rect,b.color);
        for (auto& l:labels) draw(dc,l.rect,l.text,l.font,l.color);
        if (showPoster && !busy() && !pixels.empty()) {
            BITMAPINFO bitmap{};
            bitmap.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
            bitmap.bmiHeader.biWidth=120;
            bitmap.bmiHeader.biHeight=-180;
            bitmap.bmiHeader.biPlanes=1;
            bitmap.bmiHeader.biBitCount=32;
            StretchDIBits(dc,px(218),px(311),px(106),px(159),0,0,120,180,pixels.data(),&bitmap,DIB_RGB_COLORS,SRCCOPY);
        }
        EndPaint(hwnd,&ps);
    }
    // The mode banner and action are siblings above the scrollable controls.
    // Size both against the real viewport, never the expanded content canvas.
    void createHeader(int width) {
        bool dry=saved.on(L"dry");
        auto text=dry?L"DRY RUN":L"LIVE MODE";
        banner=CreateWindowExW(0,L"STATIC",text,WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS|SS_OWNERDRAW|SS_NOTIFY,
            0,0,width,px(50),hwnd,HMENU(INT_PTR(ModeBanner)),nullptr,nullptr);
        controls.push_back(banner);
#ifdef MOP_SANDBOX
        modeButton=child(700,dry?L"Enable sandbox":L"Enter Dry Run",0,8,178,34);
#else
        modeButton=child(Dry,dry?L"Review live mode":L"Switch to Dry Run",0,8,178,34);
#endif
        SetWindowPos(banner,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        SetWindowPos(modeButton,HWND_TOP,width-px(194),px(8),px(178),px(34),SWP_NOACTIVATE);
    }
    void paintHeader(DRAWITEMSTRUCT& d) {
        bool dry=saved.on(L"dry");
        Color fg=dry?Ink:Warning;
        auto width=d.rcItem.right;
        fill(d.hDC,d.rcItem,dry?Tint:Amber);
        int x=16;
        if (width>=px(650)) {
            fill(d.hDC,rect(0,0,174,50),Rail);
            draw(d.hDC,rect(20,4,148,42),L"MOP",Heading,RailInk);
            x=198;
        }
#ifdef MOP_SANDBOX
        draw(d.hDC,rect(x,10,138,28),dry?L"DRY RUN":L"SANDBOX",Bold,fg);
        draw(d.hDC,rect(x+142,10,std::max(0,int(width/scale)-x-350),28),
            dry?L"Media protected":L"Generated media only. Shutdown simulated.",Body,fg);
#else
        draw(d.hDC,rect(x,10,138,28),dry?L"✓   DRY RUN":L"⚠   LIVE MODE",Bold,fg);
        RECT detail{px(x+144),px(10),width-px(212),px(38)};
        if (detail.right-detail.left>px(110))
            draw(d.hDC,detail,dry?L"Media stays unchanged. Settings can be saved.":
                 L"Live mode   ·   Approved moves may resume.",Body,fg);
#endif
    }
    void buttonPaint(DRAWITEMSTRUCT& d) {
        if (d.CtlID==ModeBanner) { paintHeader(d); return; }
        int id=int(d.CtlID);
        bool side=id>=Overview && id<=Preferences;
        bool selected=(id==scanView) || (id==Actual && !simulations) || (id==Simulated && simulations) || id==tab || id==page || (id==Light && !draft.on(L"dark")) ||
            (id==Dark && draft.on(L"dark")) || (id==Global && !hostView) || (id==Hosts && hostView);
        bool primary=id==Apply || selected;
        Color back=side?(selected?Active:Rail):(primary?Accent:Surface);
        Color fg=side?RailInk:(primary?White:Ink);
        if (side && selected && colors[Active]==GetSysColor(COLOR_HIGHLIGHT)) fg=White;
        if (d.itemState&ODS_SELECTED) { back=Tint; fg=Ink; }
        RECT r=d.rcItem;
        fill(d.hDC,r,back);
        Text text=caption(d.hwndItem);
        if (side) {
            r.left+=px(17);
            draw(d.hDC,r,icons[id-Overview],Symbol,fg);
            r.left+=px(30);
        } else if (!primary) {
            SetDCBrushColor(d.hDC,colors[Edge]);
            FrameRect(d.hDC,&r,HBRUSH(GetStockObject(DC_BRUSH)));
        }
        if (bindings.count(id) && bindings.at(id).toggle)
            text=(*bindings.at(id).value==L"1"?L"✓  ":L"○  ")+text;
        draw(d.hDC,r,text,primary?Bold:Body,fg,side?DT_LEFT:DT_CENTER);
        if (d.itemState&ODS_FOCUS) {
            r=d.rcItem;
            InflateRect(&r,-3,-3);
            DrawFocusRect(d.hDC,&r);
        }
    }
    HWND child(int id,Text name,int x,int y,int width,int height,bool edit=false) {
        auto r=rect(x,y,width,height);
        HWND c=CreateWindowExW(edit?WS_EX_CLIENTEDGE:0,edit?L"EDIT":L"BUTTON",name.c_str(),
            WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS|WS_TABSTOP|(edit?ES_AUTOHSCROLL:BS_OWNERDRAW),
            r.left,r.top,r.right-r.left,r.bottom-r.top,hwnd,HMENU(INT_PTR(id)),nullptr,nullptr);
        controls.push_back(c);
        SendMessageW(c,WM_SETFONT,WPARAM(fonts[Body]),FALSE);
        if (edit) {
            SendMessageW(c,EM_SETLIMITTEXT,32766,0);
            SendMessageW(c,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(px(6),px(6)));
        }
        return c;
    }
    void field(Text name,Text& value,int y,int x=220,int width=0,int picker=0) {
        if (!width) width=w-x-48;
        int id=FirstField+int(bindings.size());
        label(x,y,width,name,Bold);
        bindings[id]={&value,false,0,false};
        child(id,value,x,y+29,width-(picker?94:0),27,true);
        if (picker) {
            bindings[id+1]={nullptr,false,id,picker==2};
            child(id+1,L"Browse…",x+width-86,y+27,86,31);
        }
    }
    void toggle(Text name,Text& value,int x,int y,int width) {
        int id=FirstField+int(bindings.size());
        bindings[id]={&value,true,0,false};
        child(id,name,x,y,width,35);
    }
    std::unique_ptr<Storage> storage;
    std::future<Text> task;
    bool simulations=false, deferred=false;
    int eventOffset=0;
    Text storageStatus;
    bool busy() const { return task.valid(); }
    bool available() const { return !busy() && storage && storage->ready(); }

    void openStorage() {
        if (deferred || !locationIssue(saved).empty()) {
            storageStatus=L"Storage paused. Review locations and restart.";
            return;
        }
        storage=std::make_unique<Storage>(saved);
        try {
            storage->open();
            storageStatus=L"Database verified";
            flushActivity();
        } catch (const StorageError& e) {
            storageStatus=e.message;
        } catch (...) {
            storageStatus=L"Cannot access storage. Check the local Data Folder and permissions.";
        }
        if (!storage->ready()) {
            logEvent(Outcome::Failed,L"Database open",storageStatus);
            page=Preferences;
            tab=Recovery;
            notice=L"Database offline. Check paths, restore or rebuild.";
        }
    }

    fs::path storageFile(int id) {
        bool reading=id==RestoreDb || id==ReadDecisions;
        bool choices=id==ReadDecisions || id==WriteDecisions;
        const wchar_t* filter=choices?L"MOP decisions\0*.mopdecisions\0":
            (id==Csv || id==SummaryCsv)?L"CSV\0*.csv\0":L"MOP database backup\0*.sqlite\0";
        const wchar_t* ext=choices?L"mopdecisions":(id==Csv || id==SummaryCsv)?L"csv":L"sqlite";
        wchar_t path[32768]{};
        OPENFILENAMEW dlg{sizeof(dlg)};
        dlg.hwndOwner=hwnd;
        dlg.lpstrFilter=filter;
        dlg.lpstrFile=path;
        dlg.nMaxFile=32768;
        dlg.lpstrDefExt=ext;
        if (id==RestoreDb || id==BackupDb) dlg.lpstrInitialDir=storage->backupFolder().c_str();
        dlg.Flags=OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_PATHMUSTEXIST|OFN_NOTESTFILECREATE|
            (reading?OFN_FILEMUSTEXIST:0);
        if (!(reading?GetOpenFileNameW(&dlg):GetSaveFileNameW(&dlg))) {
            if (CommDlgExtendedError()) throw StorageError{L"Windows could not open the file selection dialog."};
            return {};
        }
        if (_wcsicmp(fs::path(path).extension().c_str(),(Text(L".")+ext).c_str())!=0)
            throw StorageError{Text(L"Choose a file with extension .")+ext};
        return path;
    }

    void activity() {
        label(202,66,320,L"Activity",Heading,Ink,44);
        child(Actual,L"Actual",202,129,108,36);
        child(Simulated,L"Dry Run",318,129,110,36);
        child(Csv,L"Export CSV",w-394,129,130,36);
        child(Clean,L"Clean older than 30 days",w-254,129,226,36);
        box(202,186,w-230,h-315);
        label(218,200,172,L"Local time",Bold);
        label(402,200,102,L"Result",Bold);
        label(516,200,197,L"Action",Bold);
        label(720,200,w-775,L"Details",Bold);
        box(218,240,w-265,1,Edge);
        int count=0;
        if (available()) {
            try {
                auto events=storage->events(eventOffset,8,simulations);
                for (auto& e:events) {
                    if (count==7) break;
                    int y=254+count++*42;
                    label(218,y,180,e.time);
                    label(402,y,110,e.result,Bold,e.result==L"Failed"?Warning:Accent);
                    label(516,y,196,e.action);
                    label(720,y,w-775,e.detail,Body,Muted);
                }
                if (events.size()>7) child(Older,L"Older",w-128,h-109,100,34);
                if (eventOffset) child(Newer,L"Newer",w-238,h-109,100,34);
            } catch (...) { label(218,302,w-280,L"Activity unavailable. Check database integrity.",Bold,Warning); }
        }
        if (!count) label(218,260,w-270,available()?
            (simulations?L"No simulated operations.":L"No recorded operations."):storageStatus,Body,Muted);
        label(202,h-109,w-470,notice.empty()?L"Only activity older than 30 days is eligible for cleanup.":notice,Body,Muted);
    }

    static Text operation(int id) {
        switch (id) {
        case CheckPlex: case TestPlex: case LocalReview: return L"Library coverage";
        case RefreshPlex: return L"Plex refresh";
        case ResumeTransfers: case SavePlan: case DeferPlan: return L"Staging review";
        case Identify: case LookupTitle: return L"Title identification";
        case Rescore: return L"Title confidence update";
        case Preflight: return L"Encoding preflight";
        case Analyze: case Reanalyze: return L"Visual comparison";
        case BackupDb: return L"Manual backup";
        case RestoreDb: return L"Database restore";
        case RebuildDb: return L"Database rebuild";
        case WriteDecisions: return L"Decision export";
        case ReadDecisions: return L"Decision import";
        case Clean: return L"Activity cleanup";
        case SummaryCsv: return L"Scan summary export";
        case StartScan: case FullScan: case Scheduled: case ResumeScan: return L"Inventory scan";
        case Csv: return L"Activity CSV export";
        case Maintenance: return L"Daily maintenance";
        case Import: return L"Settings import";
        case Export: return L"Settings export";
        case Dry: return L"Dry Run activation";
        case Autostart: return L"Windows startup change";
        case Recovery: return L"Settings recovery";
        default: return L"Settings save";
        }
    }
    void failure(int id,const Text& detail) {
        logEvent(Outcome::Failed,operation(id),detail);
        warn(detail);
    }
    struct PendingEvent { Outcome result; Text action,detail; time_t when; };
    std::vector<PendingEvent> pending;
    bool closeAfterTask=false;
    void logEvent(Outcome result,const Text& action,const Text& detail={},time_t when=std::time(nullptr)) {
        pending.push_back({result,action,detail,when});
        flushActivity();
    }
    void flushActivity() {
        if (!available() || pending.empty()) return;
        size_t written=0;
        try {
            for (const auto& e:pending) {
                storage->record(e.result,e.action,e.detail,e.when);
                ++written;
            }
        } catch (...) { storageStatus=L"Activity write failed. Entries pending in memory."; }
        pending.erase(pending.begin(),pending.begin()+written);
    }

    void runStorage(int id,fs::path path={}) {
        if (busy()) return;
        auto db=storage.get();
        bool preview=simulations;
        task=std::async(std::launch::async,[db,path,id,preview,settings=saved]() -> Text {
            switch (id) {
            case Rescore: db->titleSettings(settings); return L"Title confidence updated";
            case BackupDb: db->backup(path); return L"Manual backup verified";
            case RestoreDb: db->restore(path); return L"Database restored";
            case RebuildDb: db->rebuild(); return L"Empty database created";
            case WriteDecisions: db->exportDecisions(path); return L"Decisions exported";
            case SummaryCsv: db->exportSummary(path); return L"Scan summary exported";
            case Csv: db->exportCsv(path,preview); return L"Activity exported";
            default: return db->maintain()?L"Automatic backup verified":L"";
            }
        });
        running=id;
        storageStatus=L"Database operation in progress";
        SetTimer(hwnd,4,200,nullptr);
    }
    int running=0;
    void pollStorage() {
        if (!busy() || task.wait_for(std::chrono::seconds(0))!=std::future_status::ready ||
            !IsWindowEnabled(hwnd)) return;
        KillTimer(hwnd,4);
        if (analyzing && analyzing->yielded && !analyzing->pause) queuedScan=Scheduled;
        analyzing.reset();
        bool wasScan=bool(scanning);
        scanning.reset();
        bool success=false;
        try {
            auto message=task.get();
            storageStatus=message.empty()?L"Database verified":message;
            if (((running>=LocalReview && running<=SavePlan) || running==RejectPlan || running==ResumeTransfers) && running!=TestPlex) {
                selectedPlans.clear();
                filterRows();
                for (auto& row:report.rows) if (!row.draft.empty()) {
                    auto draftRow=row;draftRow.target=row.draft;selectedPlans[row.key()]=std::move(draftRow);
                }
            } else if (running!=TestPlex && running!=Maintenance) { report={};coverageRows.clear();selectedPlans.clear();cursor=0; }
            if (running!=Maintenance && running!=Preflight && !wasScan && running!=SavePlan && running!=ResumeTransfers && running!=DeferPlan && running!=RejectPlan) {
                logEvent(running==CheckPlex && !report.serverComplete?Outcome::Failed:Outcome::Completed,
                         operation(running),message);
                notice=message;
            }
            success=true;
        } catch (const StorageError& e) { storageStatus=e.message; }
        catch (const fs::filesystem_error& e) {
            storageStatus=L"Filesystem error "+std::to_wstring(e.code().value())+L". Check permissions and free space.";
        }
        catch (...) { storageStatus=L"Storage failed. Check folder access and free space."; }
        flushActivity();
        if (!success) {
            logEvent(Outcome::Failed,operation(running),storageStatus);
            notice=storageStatus;
            if (running==LocalReview || running==CheckPlex || running==SavePlan || running==ResumeTransfers) {
                report={};report.message=storageStatus;coverageRows.clear();selectedPlans.clear();
            }
            if (running!=Maintenance && running!=ResumeTransfers && running!=Scheduled && !((running==LocalReview || running==CheckPlex) && stopTitles))
                warn(storageStatus);
        }
        bool rebuilt=running==RebuildDb && success;
        if (running==ResumeTransfers || running==SavePlan) {
            nextTransferCheck=GetTickCount64()+60000ULL*std::stoull(saved.values.at(L"retry"));
            notice=storageStatus;
        }
        running=0;
        revokePendingMoves();
        if (withdrawOnStop) {
            withdrawOnStop=false;
            try {storage->suspendTransfers();storageStatus=L"Pending moves require fresh approval";}
            catch (...) {warn(L"Could not withdraw approvals. Switch to Dry Run before resuming.");}
        }
        if (switchingDry) {switchingDry=false;enableDryRun();}
        if (!closeAfterTask && queuedScan) {
            int id=queuedScan;
            queuedScan=0;
            resumeAnalysis=true;
            startScan(id);
            if (scanning) return;
            resumeAnalysis=false;
        }
        if (wasScan && resumeAnalysis && !closeAfterTask) {
            resumeAnalysis=false;
            if (success) { compareAction(Analyze); return; }
        }
        if (rebuilt && ask(L"Import saved title corrections and identification decisions now? Conflicts require your approval."))
            storageAction(ReadDecisions);
        refresh();
        if (closeAfterTask) {
            closeAfterTask=false;
            PostMessageW(hwnd,WM_CLOSE,0,0);
        }
    }
    void maintenance() {
        if (!available() || !IsWindowEnabled(hwnd)) return;
        if (!locationIssue(saved).empty() || !outsideMedia(saved,storage->database()) ||
            !outsideMedia(saved,storage->backupFolder())) return;
        try { runStorage(Maintenance); }
        catch (...) {
            storageStatus=L"Could not start daily maintenance.";
            logEvent(Outcome::Failed,operation(Maintenance),storageStatus);
        }
    }
    void storageAction(int id) {
        try {
            if (id==Actual || id==Simulated) { simulations=id==Simulated; eventOffset=0; return; }
            if (id==Older || id==Newer) { eventOffset=std::max(0,eventOffset+(id==Older?7:-7)); return; }
            if (busy()) { warn(L"Wait for the current database operation to finish."); return; }
            if (!storage || (!available() && id!=RestoreDb && id!=RebuildDb)) {
                warn(L"Database unavailable. Review Settings and restart or use Recovery.");
                return;
            }
            if (!(saved==draft)) { warn(L"Save or discard pending settings before managing the database."); return; }
            if (!locationIssue(saved).empty() || !outsideMedia(saved,storage->database()) ||
                !outsideMedia(saved,storage->backupFolder())) {
                warn(L"Resolve the folder conflict and restart before managing storage.");
                return;
            }
            if (id==Clean) {
                if (ask(L"Remove activity entries older than 30 days from both views? This only affects the activity log.")) {
                    notice=std::to_wstring(storage->purge())+L" old entries removed";
                    eventOffset=0;
                    logEvent(Outcome::Completed,operation(id),notice);
                }
                return;
            }
            if (id==RebuildDb) {
                if (ask(L"Preserve the current database and create an empty one? Settings stay intact. You can import saved decisions. Configured schedules may then run."))
                    runStorage(id);
                return;
            }
            auto path=storageFile(id);
            if (path.empty()) return;
            if (!outsideMedia(saved,path)) throw StorageError{L"Choose a location outside media folders."};
            if (id==RestoreDb && !ask(L"Restore the selected backup after verifying it? The current database will be preserved as a separate file.")) return;
            if (id==ReadDecisions) {
                if (!ask(L"Import the selected decisions? Each conflict will be presented separately.")) return;
                int n=storage->importDecisions(path,[&](const Decision& old,const Decision& next) {
                    return reviewConflict(old,next);
                });
                notice=std::to_wstring(n)+L" decisions imported";
                logEvent(Outcome::Completed,L"Decision import",notice);
            } else runStorage(id,path);
        } catch (const StorageError& e) {
            failure(id,e.message);
        } catch (const fs::filesystem_error& e) {
            failure(id,L"Filesystem error "+std::to_wstring(e.code().value())+L". Check folder access.");
        } catch (...) { failure(id,L"Cannot complete the database request. Check access and available space."); }
    }

    std::shared_ptr<ScanControl> scanning;
    ULONGLONG scanStarted=0;
    int selectedRoot=-1,inventoryOffset=0;
    int scanView=FilesView;
    Text pathSearch;
    Text progress() const {
        return scanning?scanning->progress((GetTickCount64()-scanStarted)/1000):storageStatus;
    }
    void startScan(int id) {
        bool automatic=id==Scheduled;
        if (analyzing && !automatic) {
            queuedScan=id;
            analyzing->pause=true;
            return;
        }
        if (!available()) {
            if (!automatic) warn(L"Wait for storage to become available.");
            return;
        }
        try {
            if (automatic && !storage->scanDue(saved)) return;
            if (scanRoots(saved).empty()) { warn(L"Add a folder in Settings first."); return; }
            if (fs::path(saved.values.at(L"data"))/L"MOP.sqlite"!=storage->database()) {
                if (!automatic) warn(L"Restart to use the new Data Folder before scanning.");
                return;
            }
            auto control=std::make_shared<ScanControl>();
            auto mode=automatic?ScanMode::Due:id==ResumeScan?ScanMode::Resume:
                      id==FullScan?ScanMode::Full:ScanMode::Incremental;
            int scope=automatic || page==Overview?-1:selectedRoot;
            task=std::async(std::launch::async,[db=storage.get(),settings=saved,control,mode,scope]() -> Text {
                db->scan(settings,mode,scope,*control);
                if (control->total==0) return L"No eligible folders. Resume paused scans separately.";
                if (control->pause) return L"Scan paused. Progress saved.";
                if (control->interrupt) return L"Scan interrupted. Progress saved.";
                return L"Scan finished. Select a folder for details.";
            });
            if (!automatic && page==Overview) { page=Library; selectedRoot=-1; }
            scanning=control;
            scanStarted=GetTickCount64();
            inventoryOffset=0;
            running=id;
            SetTimer(hwnd,4,200,nullptr);
            refresh();
        } catch (...) {
            if (!automatic) warn(L"Unable to start scanning. Check the saved locations.");
            storageStatus=L"Could not start scan.";
        }
    }

    TitleReview reviewed;
    std::map<long long,TitleSelection> selectedVideos;
    Text searchTitle;
    int matchIndex=0,filterIndex=0;
    bool rejectedView=false;
    std::atomic<bool> stopTitles{false};
    Provider provider;
    bool showPoster=false;
    Text posterKey;
    std::vector<unsigned char> pixels;
    const wchar_t* titleFilter() const {
        static const wchar_t* filters[]={L"",L"Pending",L"Unidentified",L"Review required",
            L"Recommended",L"Candidates",L"Deferred",L"User Verified",L"Accepted",L"Playback issues"};
        return filters[filterIndex];
    }
    void resetTitle(long long id) {
        reviewed={}; reviewed.file=id;
        searchTitle.clear(); matchIndex=0; rejectedView=false;
    }
    bool pairHistory=false;
    size_t pairIndex=0;
    Comparison shown;
    std::shared_ptr<Analysis> analyzing;
    ULONGLONG analysisStarted=0;
    int queuedScan=0;
    bool resumeAnalysis=false;
    Text analysisProgress() const {
        if (!analyzing) return storageStatus;
        auto done=analyzing->done.load(),total=analyzing->total.load();
        auto elapsed=(GetTickCount64()-analysisStarted)/1000;
        Text result=analyzing->pause?L"Pausing":L"Analyzing";
        result+=L" · "+std::to_wstring(done)+L" complete · "+std::to_wstring(total-done)+
            L" left · "+std::to_wstring(elapsed)+L" s elapsed";
        if (elapsed && done) result+=L" · "+std::to_wstring(done*60LL/elapsed)+L"/min · ~"+
            std::to_wstring(elapsed*(total-done)/done)+L" s remaining";
        return result+L" · "+std::to_wstring(analyzing->failed.load())+L" skipped";
    }
    bool canReview() const { return available() || (analyzing && storage && storage->ready()); }
    HWND viewer{};
    void mediaAction(int id) {
        if (!canReview()) return;
        try {
            Comparison pair;
            if (id==PlayPair) pair=shown;
            else pair.a=storage->playable(reviewed);
            if (id==ExternalFile || id==RevealFile) {
                if (!openVideo(hwnd,pair.a,saved,id==RevealFile))
                    warn(L"Unable to open this item. Check the player setting and rescan if the file changed.");
                return;
            }
            std::function<bool(PairChoice)> choose;
            if (pair.b.file && !pair.blocked && !pair.pending)
                choose=[this,pair](PairChoice choice) {
                    if (!canReview()) return false;
                    storage->reviewPair(pair,choice);
                    report={};coverageRows.clear();selectedPlans.clear();
                    notice=L"Preference saved. No files changed.";
                    refresh();
                    return true;
                };
            viewer=preview(hwnd,pair,saved,std::move(choose),viewer);
            if (!viewer) warn(L"Cannot open the playback window.");
        } catch (const StorageError& e) { warn(e.message); }
        catch (...) { warn(L"Cannot open the selected video."); }
    }
    void comparePage() {
        const int x=202,width=w-232,span=(width-16)/2;
        auto read=[&](int id,int left,int y,int size,const Text& text) {
            auto field=child(id,text,left,y,size,29,true);
            SendMessageW(field,EM_SETREADONLY,TRUE,0);
        };
        label(x,62,310,L"Compare copies",Heading,Ink,43);
        if (!canReview()) {
            read(489,x,132,width,analysisProgress());
            return;
        }
        if (analyzing) {
            read(489,x+222,70,width-392,analysisProgress());
            child(PauseVisual,L"Pause analysis",w-192,68,162,36);
        } else {
            child(Analyze,L"Analyze / resume",w-405,68,186,36);
            child(Reanalyze,L"Analyze afresh",w-206,68,176,36);
        }
        child(ShowPairs,pairHistory?L"Show pending":L"Show decisions",x,122,170,35);
        child(PrevPair,L"Previous",w-273,122,114,35);
        child(NextPair,L"Next",w-144,122,114,35);
        try {
            size_t count=0;
            shown=storage->comparisonAt(pairHistory,pairIndex,count);
            if (!count) {
                box(x,183,width,175);
                label(x+18,205,width-36,pairHistory?L"No saved decisions for current pairs":L"No comparisons awaiting review",Bold);
                label(x+18,250,width-36,L"Scan stable videos in Library for exact matches. Analyze adds visual evidence using FFprobe and FFmpeg.");
                label(x+18,294,width-36,storageStatus,Body,Muted);
                return;
            }
            label(x+187,126,width-445,std::to_wstring(pairIndex+1)+L" of "+std::to_wstring(count)+
                L"   ·   "+shown.band+L"   "+shown.choice,Bold);
            auto pane=[&](const Copy& c,int pos,int id,Text letter) {
                box(pos,178,span,265);
                label(pos+15,191,span-30,letter+L"   /   "+c.role+L"   ·   "+std::to_wstring(c.bytes)+L" bytes",Bold);
                label(pos+15,232,span-30,fs::path(c.path).filename().wstring(),Bold);
                read(id,pos+15,274,span-30,c.path);
                label(pos+15,316,span-30,c.verified.empty()?L"No verified title":c.verified,Body,Muted);
                read(id+1,pos+15,356,span-30,c.technical.empty()?L"Technical details unavailable":c.technical);
                label(pos+15,398,span-30,L"SHA-256   "+c.digest.substr(0,20)+L"…",Body,Muted);
            };
            pane(shown.a,x,480,L"A"); pane(shown.b,x+span+16,482,L"B");
            auto split=shown.evidence.find(L" · Opening");
            read(484,x,456,width,shown.evidence.substr(0,split));
            if (split!=Text::npos) read(485,x,494,width,shown.evidence.substr(split+3));
            child(PlayPair,L"Compare video",w-177,545,147,36);
            if (shown.pending) {
                label(x,545,width-158,L"Fresh analysis incomplete. Resume to update these samples before deciding.",Bold);
                return;
            }
            if (!shown.blocked) {
                child(KeepFirst,L"Prefer A",x,545,119,36);
                child(KeepSecond,L"Prefer B",x+130,545,119,36);
            }
            child(DistinctPair,L"Mark distinct",x+260,545,145,36);
            child(DeferPair,L"Defer",x+416,545,105,36);
            if (pairHistory) child(ResetPair,L"Reopen",x+532,545,130,36);
            read(486,x,597,width,recommendation(shown));
            read(487,x,628,width,L"A   "+qualityEvidence(shown.a)+L"     /     B   "+qualityEvidence(shown.b));
        } catch (const StorageError& e) { label(x,185,width,e.message); }
    }
    void compareAction(int id) {
        if (id==PauseVisual && analyzing) { analyzing->pause=true; return; }
        if (!canReview()) return;
        try {
            if (id==Analyze || id==Reanalyze) {
                if (busy()) return;
                for (auto name:{L"FFmpeg",L"FFprobe"})
                    if (toolStatus(saved.values.at(name),name)!=L"Available") {
                        warn(L"Check the FFmpeg and FFprobe paths in Settings before visual analysis."); return;
                    }
                auto progress=std::make_shared<Analysis>();
                task=std::async(std::launch::async,[db=storage.get(),s=saved,progress,id] {
                    db->analyze(s,*progress,id==Reanalyze);
                    return Text(progress->pause?L"Paused. ":L"Analysis finished. ")+
                        std::to_wstring(progress->done.load())+L" checked · "+
                        std::to_wstring(progress->failed.load())+L" skipped or unreadable · "+
                        std::to_wstring(progress->retried.load())+L" timelines retried · "+
                        std::to_wstring(progress->incomplete.load())+L" incomplete";
                });
                analyzing=progress; analysisStarted=GetTickCount64();
                running=id;
                SetTimer(hwnd,4,200,nullptr);
            } else if (id==ShowPairs) { pairHistory=!pairHistory; pairIndex=0; }
            else if (id==PrevPair) { if (pairIndex) --pairIndex; }
            else if (id==NextPair) ++pairIndex;
            else if (shown.a.file) {
                auto choice=id==KeepFirst?PairChoice::KeepA:id==KeepSecond?PairChoice::KeepB:
                    id==DistinctPair?PairChoice::Distinct:id==DeferPair?PairChoice::Defer:PairChoice::Reset;
                storage->reviewPair(shown,choice);
                report={};coverageRows.clear();selectedPlans.clear();
                notice=L"Comparison decision saved";
            }
        } catch (const StorageError& e) { warn(e.message); }
        catch (...) { warn(L"Could not start comparison. Check saved settings."); }
        refresh();
    }

    void titlePage() {
        label(202,62,320,L"Identify titles",Heading,Ink,43);
        if (!canReview()) {
            label(206,153,w-255,storageStatus,Bold);
            if (running==Identify) child(StopTitles,L"Stop lookups",206,207,160,36);
            return;
        }
        try {
            const int left=202,width=w-232;
            child(FilterTitle,filterIndex?L"Filter   /   "+Text(titleFilter()):L"Filter   /   All",w-666,68,202,35);
            child(PrevTitle,L"Previous file",w-455,68,118,35);
            child(NextTitle,L"Next file",w-328,68,110,35);
            child(Identify,L"Identify pending",w-209,68,179,35);
            label(left,109,width,storage->titleCounts(),Bold,Muted);
            if (reviewed.file) reviewed=storage->title(reviewed.file,saved);
            if (filterIndex && reviewed.file &&
                storage->nextTitle(reviewed.file-1,false,titleFilter())!=reviewed.file) resetTitle(0);
            if (!reviewed.file) {
                resetTitle(storage->nextTitle(0,false,titleFilter()));
                if (reviewed.file) reviewed=storage->title(reviewed.file,saved);
            }
            if (!selectedVideos.empty()) {
                child(RefreshGroup,L"Refresh selected ("+std::to_wstring(selectedVideos.size())+L")",w-406,557,213,34);
                child(ClearGroup,L"Clear selection",w-182,557,152,34);
            }
            if (!reviewed.file) {
                box(left,154,width,124);
                label(224,171,width-40,filterIndex?L"No titles in this filter":L"No stable videos to review",Bold);
                label(224,209,width-40,filterIndex?L"Change the filter to see other titles.":
                      L"Scan a Source or Plex folder in Library after files have stopped changing.");
                return;
            }
            auto read=[&](int id,const Text& text,int x,int y,int span) {
                auto field=child(id,text,x,y,span,29,true);
                SendMessageW(field,EM_SETREADONLY,TRUE,0);
            };
            auto& e=reviewed.evidence;
            read(TitlePath,reviewed.path,left,146,width);
            auto description=reviewed.status+L"   ·   "+(reviewed.verified.empty()?e.title:reviewed.verified)+
                L"   "+e.year+L"   "+e.numbering()+L"   "+e.edition;
            if (e.tv() && e.episodes.empty()) description+=L"   ·   Confirm series and aired numbering";
            if (e.episodes.size()>1) description+=L"   ·   Check episode count and review before splitting";
            if (!reviewed.verified.empty()) description+=L"   "+reviewed.provider+L" #"+reviewed.providerId;
            if (reviewed.inherited) description=L"Exact copy   ·   "+description;
            if (reviewed.evidenceChanged) description=L"Review required   ·   Evidence changed   ·   "+description;
            if (!reviewed.playbackIssue.empty()) description=reviewed.playbackIssue+L"   ·   "+description;
            read(TitleStatus,description,left,184,width);
            label(left,218,width,e.tv()?L"TheTVDB   /   Search series and optional year, or enter #series ID":
                                          L"TMDB   /   Search movie and optional year, or enter #movie ID",Bold);
            auto field=child(SearchTitle,searchTitle,left,247,width-278,32,true);
            SendMessageW(field,EM_SETCUEBANNER,TRUE,LPARAM(e.tv()?L"Search series or type =S06E13 to correct numbering":L"Leave blank to refresh the parsed title"));
            child(LookupTitle,L"Search",w-296,246,106,34);
            child(ShowRejected,rejectedView?L"Suggestions":L"Rejected",w-180,246,150,34);
            box(left,294,width,248);
            if (matchIndex<0 || matchIndex>=int(reviewed.items.size()) ||
                reviewed.items[matchIndex].rejected!=rejectedView) {
                matchIndex=0;
                while (matchIndex<int(reviewed.items.size()) && reviewed.items[matchIndex].rejected!=rejectedView)
                    ++matchIndex;
            }
            if (matchIndex<int(reviewed.items.size())) {
                auto& c=reviewed.items[matchIndex];
                auto summary=c.provider+L" #"+c.id+L"   ·   "+c.title+L"   "+c.year;
                if (reviewed.verified.empty() && !c.historical) summary+=L"   ·   "+std::to_wstring(c.score)+L"%";
                bool art=!posterPath(c).empty();
                int inset=art?124:0;
                showPoster=art && posterKey==c.poster && !pixels.empty();
                if (art && !showPoster) child(Poster,L"Load poster",218,320,108,93);
                read(MatchName,summary,218+inset,307,width-306-inset);
                child(PrevMatch,L"Previous",w-295,305,116,33);
                child(NextMatch,L"Next",w-170,305,120,33);
                read(MatchReason,c.reason+L"   "+reviewed.reason,218+inset,346,width-35-inset);
                auto notes=c.episodes+(c.episodes.empty()?L"":L"\r\n")+c.synopsis;
                auto area=CreateWindowExW(0,L"EDIT",notes.c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_MULTILINE|
                    ES_READONLY|ES_AUTOVSCROLL|WS_VSCROLL,px(218+inset),px(387),px(width-34-inset),px(92),
                    hwnd,HMENU(INT_PTR(Synopsis)),nullptr,nullptr);
                controls.push_back(area);
                SendMessageW(area,WM_SETFONT,WPARAM(fonts[Body]),FALSE);
                if (!rejectedView) child(ConfirmTitle,L"Confirm title",218,491,146,35);
                child(RejectTitle,rejectedView?L"Reconsider":L"Reject",378,491,134,35);
                if (reviewed.provider==L"TheTVDB" && !reviewed.evidenceChanged)
                    child(SeriesTitles,L"Review series",528,491,152,35);
            } else {
                label(222,323,width-44,rejectedView?L"No rejected matches for this file revision":
                    reviewed.reason.empty()?L"No suggestions yet":reviewed.reason,Bold);
                label(222,370,width-44,L"Search by title or provider ID, or identify pending videos together.",Body,Muted);
            }
            if (reviewed.verified.empty()) child(DeferTitle,L"Defer",left,557,118,34);
            child(SelectVideo,selectedVideos.count(reviewed.file)?L"Deselect file":L"Select file",332,557,142,34);
            label(left,595,width,notice.empty()?storageStatus:notice,Body,Muted);
            child(PreviewFile,L"Preview",left,618,120,33);
            child(ExternalFile,L"Open player",left+130,618,140,33);
            child(RevealFile,L"Show in folder",left+280,618,155,33);
            label(left+449,620,width-450,L"Provider lookups send title, year and episode numbers.",Body,Muted);
        } catch (...) { label(205,151,w-252,L"Cannot read titles. Check the inventory and scan again.",Bold,Warning); }
    }
    void titleAction(int id) {
        if (id==StopTitles) {
            if (running==SavePlan || running==ResumeTransfers) withdrawOnStop=true;
            stopTitles=true;return;
        }
        if (!canReview()) return;
        try {
            if (id==TitleSummary) { page=Review; filterIndex=0; resetTitle(0); }
            else if (id==SelectVideo && reviewed.file) {
                if (!selectedVideos.erase(reviewed.file)) selectedVideos.emplace(reviewed.file,TitleSelection(reviewed));
            }
            else if (id==ClearGroup) selectedVideos.clear();
            else if (id==FilterTitle) { filterIndex=(filterIndex+1)%10; resetTitle(0); }
            else if (id==PrevTitle || id==NextTitle) {
                auto next=storage->nextTitle(reviewed.file,id==PrevTitle,titleFilter());
                resetTitle(next?next:storage->nextTitle(0,id==PrevTitle,titleFilter()));
            } else if (id==ShowRejected) { rejectedView=!rejectedView; matchIndex=0; }
            else if (id==PrevMatch || id==NextMatch) {
                int n=int(reviewed.items.size());
                for (int i=0;i<n;++i) {
                    matchIndex=(matchIndex+(id==PrevMatch?n-1:1))%n;
                    if (reviewed.items[matchIndex].rejected==rejectedView) break;
                }
            } else if (id==LookupTitle && reviewed.evidence.tv() && searchTitle.rfind(L"=",0)==0) {
                if (analyzing) { warn(L"Pause analysis before correcting episode numbers."); return; }
                auto next=reviewed.evidence;
                if (!applyNumbering(next,searchTitle.substr(1))) {
                    warn(L"Use =S06E13 or =S04E05E06 for aired episode numbers."); return;
                }
                if (!ask(L"Save "+next.numbering()+L" for "+reviewed.evidence.filename+
                         L"? This resets lookup results. The file stays unchanged.")) return;
                storage->correctNumbering(reviewed,searchTitle.substr(1));
                resetTitle(reviewed.file);
                report={}; coverageRows.clear(); selectedPlans.clear(); selectedVideos.clear();
                notice=L"Numbering saved. Search again to confirm the series.";
            } else if (id==Identify || id==LookupTitle || id==TestMovie || id==TestTv || id==Poster || id==RefreshGroup) {
                if (analyzing) { warn(L"Pause analysis before starting a provider request."); return; }
                if (fs::path(saved.values.at(L"data"))/L"MOP.sqlite"!=storage->database() ||
                    !locationIssue(saved).empty()) { warn(L"Check saved locations and restart first."); return; }
                auto target=id==LookupTitle?reviewed.file:0;
                std::vector<TitleSelection> group;
                if (id==RefreshGroup) {
                    for (auto& pair:selectedVideos) group.push_back(pair.second);
                    if (group.empty()) return;
                }
                auto artwork=id==Poster?reviewed.items.at(matchIndex):Candidate{};
                auto term=target?searchTitle:Text{};
                stopTitles=false;
                if (!provider) provider=onlineProvider([this](unsigned seconds) {
                    auto until=GetTickCount64()+1000ull*seconds;
                    while (!stopTitles && GetTickCount64()<until) Sleep(100);
                    return !stopTitles;
                });
                if (id!=Poster) { matchIndex=0; rejectedView=false; }
                task=std::async(std::launch::async,[this,settings=saved,target,term,id,artwork,group=std::move(group)]() -> Text {
                    if (FAILED(RoInitialize(RO_INIT_MULTITHREADED))) throw StorageError{L"Cannot start metadata services."};
                    struct Apartment { ~Apartment(){RoUninitialize();} } apartment;
                    if (id==Poster) {
                        pixels=posterPixels(artwork);
                        posterKey=artwork.poster;
                        return pixels.empty()?L"Poster unavailable":L"Poster loaded";
                    }
                    if (id==TestMovie || id==TestTv) {
                        Lookup test; test.testConnection=true;
                        if (id==TestTv) test.evidence.season=0;
                        auto result=provider(test);
                        storage->recordProvider(test.evidence.tv(),result.error.empty());
                        if (!result.error.empty()) throw StorageError{result.error};
                        return id==TestTv?L"TheTVDB connected":L"TMDB connected";
                    }
                    auto stop=[this]{return stopTitles.load();};
                    int n=id==RefreshGroup?storage->identifySelected(settings,provider,group,stop):
                                           storage->identify(settings,provider,target,term,stop);
                    return Text(stopTitles?L"Stopped after ":L"Checked ")+std::to_wstring(n)+L" videos. See Review for results.";
                });
                running=Identify;
                storageStatus=L"Looking up titles. Unfinished items stay pending.";
                SetTimer(hwnd,4,200,nullptr);
            } else if (id==SeriesTitles) {
                auto matches=storage->seriesMatches(reviewed);
                if (matches.empty()) { warn(L"No other unverified episodes have consistent matching evidence."); return; }
                std::vector<TitleReview> chosen;
                for (auto& row:matches)
                    if (ask(L"Apply "+reviewed.verified+L" to "+row.evidence.filename+L" ("+row.evidence.numbering()+L")?"))
                        chosen.push_back(row);
                if (!chosen.empty()) {storage->applySeries(reviewed,chosen);report={};coverageRows.clear();selectedPlans.clear();}
                notice=std::to_wstring(chosen.size())+L" episode decisions saved";
            } else if (id==ConfirmTitle || id==RejectTitle || id==DeferTitle) {
                if (id==ConfirmTitle && !ask(L"Confirm "+reviewed.items.at(matchIndex).title+
                    L" for "+reviewed.evidence.filename+L"? This replaces any previous verified title.")) return;
                storage->decide(reviewed,id==ConfirmTitle?Choice::Confirm:id==DeferTitle?Choice::Defer:
                                rejectedView?Choice::Reconsider:Choice::Reject,matchIndex);
                report={};coverageRows.clear();selectedPlans.clear();
                notice=L"Review decision saved";
                matchIndex=0; rejectedView=false;
            }
            refresh();
        } catch (const StorageError& e) { warn(e.message); }
        catch (...) { warn(L"Unable to finish title review. Check the inventory."); }
    }

    bool coveragePage=false,transferPage=false;
    size_t previewIndex=0;
    Text previewKey;
    void encodingPage() {
        label(202,65,w-590,L"Encoding   /   Dry Run queue",Heading,Ink,42);
        if (!saved.on(L"dry")) {
            label(202,145,w-245,L"Switch to Dry Run to review simulations. Live encoding is unavailable.",Bold);
            return;
        }
        if (!available()) {
            label(202,145,w-245,storageStatus,Bold);
            if (running==Preflight) child(StopTitles,L"Stop preflight",202,195,161,34);
            return;
        }
        try {
            auto queue=storage->previews();
            auto count=queue.jobs.size();
            if (!count) {
                label(202,145,w-245,L"Save a Dry Run staging selection in Library → Coverage to add a preview.",Bold);
                return;
            }
            child(PausePreviews,queue.paused?L"Resume queue":L"Pause queue",w-352,70,151,35);
            if (!queue.paused) child(Preflight,L"Run preflight",w-185,70,151,35);
            label(202,117,w-238,queue.paused?L"Paused   ·   Saved simulations only":
                L"Local previews only   ·   Uses saved Plex coverage   ·   No media changes",Body,Muted);
            previewIndex=std::min(previewIndex,count-1);
            auto& j=queue.jobs[previewIndex];
            previewKey=j.key;
            child(PreviousPreview,L"Previous",202,159,110,34);
            child(NextPreview,L"Next",322,159,90,34);
            label(428,161,w-465,std::to_wstring(previewIndex+1)+L" of "+std::to_wstring(count)+
                (j.summary.empty()?L"   ·   Awaiting preflight":j.review.empty()?L"   ·   Simulated":L"   ·   Review required"),Bold);
            Text notes=L"Source   "+j.source+L"\r\nStaging   "+j.stage;
            if (!j.summary.empty()) notes+=L"\r\nOutput   "+j.output+L"\r\n\r\n"+j.summary+
                (j.review.empty()?Text{}:L"\r\n\r\nReview\r\n"+j.review);
            auto area=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",notes.c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|
                ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL|WS_VSCROLL,px(202),px(208),px(w-237),px(227),
                hwnd,HMENU(INT_PTR(PreviewDetails)),nullptr,nullptr);
            controls.push_back(area);
            SendMessageW(area,WM_SETFONT,WPARAM(fonts[Body]),FALSE);
            auto& opt=j.options;
            child(AnimePreview,opt.anime?L"Anime on":L"Anime off",202,449,122,35);
            child(CartoonPreview,opt.cartoon?L"Short on":L"Short off",335,449,118,35);
            child(SilentPreview,opt.silent?L"No dialogue":L"Dialogue",464,449,145,35);
            child(ForeignPreview,opt.foreign?L"Translations required":L"Check translations",620,449,216,35);
            label(202,499,285,L"Original audio code (e.g. jpn)",Body);
            child(LanguageCode,opt.original,483,496,77,33,true);
            child(SaveLanguage,L"Save language",574,496,161,34);
            child(FirstPreview,L"Move to top",202,548,142,35);
            child(EarlierPreview,L"Earlier",355,548,108,35);
            child(LaterPreview,L"Later",474,548,108,35);
            child(RemovePreview,L"Remove preview",594,548,180,35);
            label(202,601,w-239,L"Saved snapshot   ·   Repeat preflight after file or preset changes. Short uses the 720p preset.",Body,Muted);
        } catch (...) {label(202,145,w-245,L"Cannot read previews. Check database access.",Bold,Warning);}
    }
    void previewAction(int id) {
        if (!available() || !saved.on(L"dry") || page!=Encoding) return;
        auto queue=storage->previews();
        if (previewIndex>=queue.jobs.size() || queue.jobs[previewIndex].key!=previewKey) {refresh();return;}
        auto opt=queue.jobs[previewIndex].options;
        if (id==Preflight) {
            stopTitles=false;
            running=id;
            storageStatus=L"Checking presets, streams, cut points, subtitles and space…";
            task=std::async(std::launch::async,[this]{return storage->preflight([this]{return stopTitles.load();});});
            SetTimer(hwnd,4,200,nullptr);
        } else if (id==PausePreviews)
            storage->changePreview(queue.paused?QueueAction::Resume:QueueAction::Pause);
        else if (id==PreviousPreview) {if (previewIndex) --previewIndex;}
        else if (id==NextPreview) ++previewIndex;
        else if (id==RemovePreview) {
            if (!ask(L"Remove this simulation? The staging selection and media will remain unchanged.")) return;
            storage->changePreview(QueueAction::Remove,previewKey);
        } else if (id>=FirstPreview && id<=LaterPreview) {
            storage->changePreview(id==FirstPreview?QueueAction::First:id==EarlierPreview?
                QueueAction::Earlier:QueueAction::Later,previewKey);
            if (id==FirstPreview) previewIndex=0;
            if (id==EarlierPreview && previewIndex) --previewIndex;
            if (id==LaterPreview) ++previewIndex;
        } else {
            if (id==AnimePreview) opt.anime=!opt.anime;
            if (id==CartoonPreview) opt.cartoon=!opt.cartoon;
            if (id==SilentPreview) {
                if (!opt.silent && !ask(L"Confirm this movie edition or episode is silent or has no dialogue? MOP will remember this across scans.")) return;
                opt.silent=!opt.silent;
            }
            if (id==ForeignPreview) opt.foreign=!opt.foreign;
            if (id==SaveLanguage) opt.original=caption(GetDlgItem(hwnd,LanguageCode));
            storage->changePreview(QueueAction::Options,previewKey,opt);
        }
        refresh();
    }

    size_t transferIndex=0;
    void showTransfers() {
        label(202,65,w-420,L"Library   /   Staging",Heading,Ink,42);
        child(BackLibrary,L"Back to coverage",w-218,70,186,34);
        if (!available()) {
            label(202,138,w-240,storageStatus,Bold);
            if (running==ResumeTransfers || running==SavePlan) child(StopTitles,L"Stop staging",202,195,155,34);
            return;
        }
        try {
            size_t count=0;
            auto item=storage->transferAt(transferIndex,count);
            if (!count) {label(202,148,w-240,L"No live staging approvals yet.",Bold);return;}
            child(PriorTransfer,L"Previous",202,131,122,34);
            child(NextTransfer,L"Next",336,131,104,34);
            label(460,135,w-500,std::to_wstring(transferIndex+1)+L" of "+std::to_wstring(count)+
                L"   ·   "+item.phase+L"   ·   "+item.reason,Bold);
            auto path=[&](int id,int y,const Text& fieldName,const Text& value) {
                label(202,y,w-236,fieldName,Bold);
                auto field=child(id,value,202,y+31,w-235,31,true);
                SendMessageW(field,EM_SETREADONLY,TRUE,0);
            };
            path(736,191,L"Original source",item.source);
            path(737,277,L"Staging destination",item.target);
            label(202,366,w-236,std::to_wstring(item.size)+L" bytes   ·   Failed attempts "+
                std::to_wstring(item.failures)+L" of 4",Bold);
            label(202,406,w-236,L"Waiting moves retry in Live mode. Verify a published file here or reselect the source in Coverage.",Body,Muted);
            if (!saved.on(L"dry") && storage->pendingTransfers()) {
                child(ResumeTransfers,L"Recheck and resume",202,460,218,38);
                child(SuspendTransfers,L"Withdraw pending approvals",437,460,252,38);
            }
            if (!saved.on(L"dry") && item.phase==L"Review" && !item.owner.empty())
                child(RecoverTransfer,L"Verify published file…",702,460,222,38);
            label(202,531,w-236,storageStatus,Body,Muted);
        } catch (...) {label(202,145,w-240,L"Cannot read the staging journal. Check database access.",Bold);}
    }
    Coverage report;
    bool switchingDry=false,withdrawOnStop=false;
    ULONGLONG nextTransferCheck=0;
    void retryTransfers() {
        if (!available() || saved.on(L"dry") || closeAfterTask || GetTickCount64()<nextTransferCheck) return;
        try {
            if (revokePendingMoves() && storage->pendingTransfers()) coverageAction(ResumeTransfers);
        } catch (...) { notice=L"Check staging queue and database access"; }
    }
    std::atomic<bool> suppressAutoRefresh{false};
    Text coverageSearch;
    int coverageFilter=0;
    std::vector<Proposal> coverageRows;
    void filterRows() {
        coverageRows.clear();
        for (auto& row:report.rows) {
            if (coverageFilter==1 && (!row.eligible || !row.decision.empty())) continue;
            if (coverageFilter==2 && row.decision!=L"Deferred") continue;
            if (coverageFilter==3 && row.decision!=L"Rejected") continue;
            if (coverageFilter==4 && row.decision!=L"Planned") continue;
            if (coverageFilter==5 && row.detail.find(L"Duplicate")==Text::npos) continue;
            if (coverageFilter==6 && row.status.find(L"upgrade")==Text::npos) continue;
            coverageRows.push_back(row);
        }
        cursor=0;
    }
    size_t cursor=0;
    std::map<Text,Proposal> selectedPlans;
    void showCoverage() {
        if (transferPage) {showTransfers();return;}
        child(TransferView,L"Staging history",w-400,70,169,34);
        label(202,65,w-620,L"Library   /   Coverage",Heading,Ink,42);
        child(BackLibrary,L"Back to inventory",w-218,70,186,34);
        if (!available()) {
            label(202,138,w-240,storageStatus,Bold);
            if (running==CheckPlex || running==LocalReview || running==SavePlan || running==ResumeTransfers) child(StopTitles,L"Stop",202,195,110,34);
            return;
        }
        child(LocalReview,L"Local review",202,118,151,34);
        child(CheckPlex,L"Check Plex",364,118,140,34);
        if (saved.on(L"dry")) child(RefreshPlex,L"Refresh Plex…",515,118,163,34);
        child(735,coverageSearch,689,119,w-835,31,true);
        child(FindCoverage,L"Find next",w-135,118,105,34);
        auto read=[&](int id,int y,const Text& text) {
            auto c=child(id,text,202,y,w-235,29,true);
            SendMessageW(c,EM_SETREADONLY,TRUE,0);
        };
        read(730,163,report.message.empty()?L"Check Plex to compare server records with scanned drives. Local review stays offline.":report.message);
        static const wchar_t* filters[]={L"All rows",L"Pending plans",L"Deferred",L"Rejected",L"Planned",L"Duplicates",L"Upgrades"};
        child(FilterCoverage,L"Filter: "+Text(filters[coverageFilter]),w-248,544,214,38);
        if (coverageRows.empty()) {
            label(202,217,w-235,report.rows.empty()?L"Scan Source and Plex folders and identify titles before planning.":L"No items in this filter.",Bold);
            return;
        }
        cursor=std::min(cursor,coverageRows.size()-1);
        auto& p=coverageRows[cursor];
        size_t begin=cursor,end=cursor+1;
        while (begin && coverageRows[begin-1].group==p.group) --begin;
        while (end<coverageRows.size() && coverageRows[end].group==p.group) ++end;
        child(PrevCoverage,L"Previous group",202,205,150,33);
        child(NextCoverage,L"Next group",363,205,139,33);
        label(519,207,w-550,p.group,Bold);
        child(PrevEntry,L"Previous",202,248,114,33);
        child(NextEntry,L"Next",326,248,99,33);
        label(440,250,w-472,std::to_wstring(cursor-begin+1)+L" of "+std::to_wstring(end-begin)+
            L"   ·   "+p.source.role+L"   ·   "+p.episode,Bold);
        read(731,291,p.source.path);
        read(732,329,p.status+L"   "+p.decision+L"   "+p.confidence+L"   "+p.detail+p.draftIssue);
        label(202,367,w-235,p.block.empty()?saved.on(L"dry")?L"Staging preview   ·   No files will move":L"Live staging   ·   Approval moves the original":p.block,
              Bold,p.block.empty()?Muted:Warning);
        bool allowed=p.eligible && !p.target.empty();
        auto picked=selectedPlans.find(p.key());
        Text target=picked==selectedPlans.end()?p.target:picked->second.target;
        read(733,400,target);
        if (allowed) {
            label(202,443,147,L"File name",Bold);
            child(734,fs::path(target).filename().wstring(),354,439,w-387,31,true);
            child(PickPlan,picked==selectedPlans.end()?L"Select item":L"Remove selection",202,488,171,36);
        }
        if (p.source.role==L"Source") child(DeferPlan,L"Defer item",385,488,133,36);
        if (p.source.role==L"Source") child(RejectPlan,L"Reject item",692,488,140,36);
        if (p.source.file) child(ReviewItem,L"Review title",532,488,145,36);
        if (!selectedPlans.empty()) {
            child(SavePlan,Text(saved.on(L"dry")?L"Save simulation (":L"Review moves (")+std::to_wstring(selectedPlans.size())+L")",202,544,225,38);
            child(ClearPlan,L"Clear selection",442,544,171,38);
        }
        label(202,601,w-236,saved.on(L"dry")?L"Selections can span groups. Saving rechecks Plex and records a simulation only.":
            L"Select files for live staging. Simulations never authorize moves.",Body,Muted);
    }
    void coverageAction(int id) {
        if (id==BackLibrary) {
            if (transferPage) transferPage=false; else coveragePage=false;
            refresh();return;
        }
        if (!available()) return;
        if (id==CoverageView) { coveragePage=true;refresh();return; }
        if (fs::path(saved.values.at(L"data"))/L"MOP.sqlite"!=storage->database()) {
            warn(L"Restart to use the new Data Folder first.");return;
        }
        if (id==TransferView || id==NextTransfer || id==PriorTransfer) {
            transferPage=true;
            if (id==TransferView) transferIndex=0;
            if (id==NextTransfer) ++transferIndex;
            if (id==PriorTransfer && transferIndex) --transferIndex;
            refresh();return;
        }
        if (id==RefreshPlex && !saved.on(L"dry")) return;
        if (id==SuspendTransfers) {
            if (ask(L"Withdraw all pending staging approvals? Originals and partial files will stay in place.")) {
                storage->suspendTransfers();refresh();
            }
            return;
        }
        if (!saved.on(L"dry") && !revokePendingMoves()) return;
        long long recovery=0;
        if (id==RecoverTransfer) {
            if (saved.on(L"dry")) return;
            size_t count=0;
            auto item=storage->transferAt(transferIndex,count);
            if (item.phase!=L"Review" || item.owner.empty()) return;
            if (!fs::is_regular_file(item.target)) {warn(L"No published file found. Select the source again in Coverage.");return;}
            Text question=L"Verify the published staging file? If the unchanged original still exists, "
                L"this approves its removal only after both files and current coverage are verified.\n\n"+
                item.source+L"\n→ "+item.target;
            if (MessageBoxW(hwnd,question.c_str(),L"Recover staging move",MB_ICONWARNING|MB_YESNO|MB_DEFBUTTON2)!=IDYES) return;
            recovery=item.id;
            id=ResumeTransfers;
        }
        if (!recovery && id==ResumeTransfers && (saved.on(L"dry") || !storage->pendingTransfers())) return;
        if (id==ClearPlan) { storage->planDraft(nullptr,true);selectedPlans.clear();refresh();return; }
        if (id==FilterCoverage) {
            coverageFilter=(coverageFilter+1)%7;
            filterRows();refresh();return;
        }
        if (id==FindCoverage) {
            coverageSearch=caption(GetDlgItem(hwnd,735));
            if (coverageSearch.empty()) {warn(L"Enter a title, status, confidence, path, size or Deferred.");return;}
            for (size_t i=1;i<=coverageRows.size();++i) {
                size_t match=(cursor+i)%coverageRows.size();
                auto& row=coverageRows[match];
                auto text=row.group+L" "+row.status+L" "+row.episode+L" "+row.source.path+L" "+
                    row.decision+L" "+row.detail+L" "+row.confidence;
                if (FindStringOrdinal(FIND_FROMSTART,text.c_str(),-1,coverageSearch.c_str(),-1,TRUE)>=0) {
                    cursor=match;refresh();return;
                }
            }
            warn(L"No matching coverage row.");return;
        }
        std::vector<Proposal> choices;
        if ((id>=PrevCoverage && id<=DeferPlan) || id==RejectPlan) {
            if (cursor>=coverageRows.size()) return;
            auto p=coverageRows[cursor];
            if (id==PrevCoverage) {
                while (cursor && coverageRows[cursor-1].group==p.group) --cursor;
                if (cursor) --cursor;
                while (cursor && coverageRows[cursor-1].group==coverageRows[cursor].group) --cursor;
            } else if (id==NextCoverage) {
                while (cursor<coverageRows.size() && coverageRows[cursor].group==p.group) ++cursor;
                if (cursor==coverageRows.size()) cursor=0;
            } else if (id==PrevEntry && cursor) --cursor;
            else if (id==NextEntry && cursor+1<coverageRows.size()) ++cursor;
            else if (id==ReviewItem) { page=Review;filterIndex=0;resetTitle(p.source.file); }
            else if (id==PickPlan && p.eligible && !p.target.empty()) {
                if (selectedPlans.count(p.key())) {
                    storage->planDraft(&p,true);
                    selectedPlans.erase(p.key());
                } else {
                    auto name=caption(GetDlgItem(hwnd,734));
                    if (fs::path(name).filename()!=name || name.empty()) {warn(L"Enter a file name only.");return;}
                    if (p.alternate && !ask(L"Use the alternative edition prefix for this movie?")) {
                        auto separator=name.find(L" - ");
                        if (separator!=Text::npos) name.erase(0,separator+3);
                    }
                    auto root=fs::path(saved.values.at(parseTitle(p.source.path).tv()?L"TV":L"Movie"));
                    auto relative=(fs::path(p.target).parent_path()/name).lexically_relative(root).wstring();
                    auto plain=spelling(relative);
                    if (plain!=relative && ask(L"Use this spelling?\n"+plain+L"\n\nChoose No to keep:\n"+relative))
                        relative=plain;
                    p.target=(root/relative).wstring();
                    auto issue=destinationIssue(p.target);
                    if (!issue.empty()) {warn(issue);return;}
                    if (!p.block.empty() && p.target==p.proposed) {warn(p.block);return;}
                    storage->planDraft(&p,false);
                    selectedPlans.emplace(p.key(),p);
                }
            } else if (id==DeferPlan || id==RejectPlan) choices.push_back(p);
            if (id!=DeferPlan && id!=RejectPlan) {refresh();return;}
        }
        if (id==SavePlan) {
            if (selectedPlans.empty()) return;
            std::map<Text,Text> moves;
            for (auto& entry:selectedPlans) {
                auto& p=entry.second;
                choices.push_back(p);
                moves[p.source.path]+=p.episode+L"\n"+p.target+L"\n";
            }
            if (saved.on(L"dry")) {
                if (!ask(L"Recheck Plex and save "+std::to_wstring(choices.size())+L" simulated staging selections for the encoding preview queue? No media will change.")) return;
            } else {
                for (auto& [path,targets]:moves) {
                    auto message=L"Approve moving this original after rechecking Plex?\n\n"+path+
                        L"\n\nSelected items and staging destinations\n"+targets+
                        L"\nThe original leaves its source folder. Interrupted moves may resume automatically. No encoding or Plex replacement.";
                    if (MessageBoxW(hwnd,message.c_str(),L"Live staging approval",MB_ICONWARNING|MB_YESNO|MB_DEFBUTTON2)!=IDYES) return;
                }
            }
        }
        if (id==RefreshPlex && !ask(L"Request a scan of the Plex movie and TV libraries now? This contacts Plex even in Dry Run.")) return;
        stopTitles=false;
        running=id;
        suppressAutoRefresh=saved.on(L"dry");
        storageStatus=(id==ResumeTransfers || (id==SavePlan && !saved.on(L"dry")))?
            L"Rechecking Plex and staging approved originals…":L"Checking library records…";
        task=std::async(std::launch::async,[this,id,recovery,settings=saved,dry=saved.on(L"dry"),choices=std::move(choices)] {
            if (FAILED(RoInitialize(RO_INIT_MULTITHREADED))) throw StorageError{L"Cannot start Plex services."};
            struct Apartment { ~Apartment(){RoUninitialize();} } apartment;
            PlexSnapshot snapshot;
            if (id==LocalReview || id==DeferPlan || id==RejectPlan) snapshot.message=L"Local inventory only";
            else {
                auto get=plexConnection();
                snapshot=readPlex(get,[this]{return stopTitles.load();},id==TestPlex || id==RefreshPlex);
                if (stopTitles) throw StorageError{L"Coverage stopped."};
                storage->recordProvider(2,snapshot.complete);
                if (id==TestPlex) {
                    if (!snapshot.complete) throw StorageError{snapshot.message};
                    return snapshot.message;
                }
                if (id==RefreshPlex) {
                    if (!refreshPlex(get,snapshot,dry,true)) {
                        storage->recordProvider(2,false);
                        throw StorageError{L"Plex refresh unavailable"};
                    }
                    report={};report.message=L"Refresh requested. Check Plex again after the library scan.";
                    return report.message;
                }
            }
            bool staging=!dry && (id==SavePlan || id==ResumeTransfers);
            Text summary;
            if (staging) {
                storage->titleSettings(settings);
                if (stopTitles) throw StorageError{L"Staging interrupted"};
                if (id==SavePlan) storage->approveStaging(snapshot,choices);
                summary=storage->runTransfers(snapshot,[this]{return stopTitles.load();},recovery,
                    [this,id,recovery](const Text& source){
                        if (stopTitles || (id!=SavePlan && !recovery)) return false;
                        Text question=L"No audio stream was detected. Confirm this is intentionally silent and remember "
                            L"the exception for this exact content?\n\n"+source;
                        return MessageBoxW(hwnd,question.c_str(),L"Silent video review",MB_ICONWARNING|MB_YESNO|MB_DEFBUTTON2)==IDYES;
                    });
            } else if (!choices.empty()) {
                if (stopTitles) throw StorageError{L"Review stopped"};
                storage->titleSettings(settings);
                storage->savePlans(snapshot,choices,id==DeferPlan || id==RejectPlan,id==RejectPlan);
            }
            auto result=storage->coverage(snapshot,[this]{return stopTitles.load();});
            if (id==CheckPlex && !dry && result.unrecognized && result.diskComplete && !stopTitles && !suppressAutoRefresh) {
                bool sent=refreshPlex(plexConnection(),snapshot,dry,false,[this]{return suppressAutoRefresh || stopTitles;});
                if (!sent && !suppressAutoRefresh && !stopTitles) {
                    storage->recordProvider(2,false);
                    storage->record(Outcome::Failed,L"Plex refresh",L"Refresh unavailable");
                }
                result.message+=sent?L" · Grouped refresh requested":L" · Refresh unavailable";
            }
            if (stopTitles && (id==LocalReview || id==CheckPlex)) throw StorageError{L"Coverage stopped."};
            if (staging) result.message=summary;
            else if (id==SavePlan) result.message+=L" · Simulation saved";
            if (id==DeferPlan || id==RejectPlan) result.message+=L" · Review decision saved";
            report=std::move(result);
            return report.message;
        });
        SetTimer(hwnd,4,200,nullptr);
        refresh();
    }
    void library() {
        if (coveragePage) { showCoverage(); return; }
        child(CoverageView,L"Coverage",w-366,70,143,36);
        auto locations=scanRoots(saved);
        if (selectedRoot>=int(locations.size())) selectedRoot=-1;
        label(202,63,w-410,L"Library",Heading,Ink,44);
        child(SummaryCsv,L"Export summary…",w-211,70,182,36);
        auto readOnly=[&](int id,const Text& text,int x,int y,int width) {
            auto edit=child(id,text,x,y,width,29,true);
            SendMessageW(edit,EM_SETREADONLY,TRUE,0);
        };
        Text scope=L"All configured folders";
        if (selectedRoot>=0) scope=locations[selectedRoot].role()+L"   /   "+locations[selectedRoot].path;
        readOnly(470,scope,202,124,w-448);
        child(PrevRoot,L"Previous",w-237,122,100,34);
        child(NextRoot,L"Next",w-129,122,100,34);
        if (scanning) child(PauseScan,scanning->pause?L"Pausing…":L"Pause scan",202,171,152,36);
        else {
            child(StartScan,L"Start scan",202,171,136,36);
            child(FullScan,L"Full rescan",350,171,136,36);
            child(ResumeScan,L"Resume paused",498,171,168,36);
        }
        readOnly(471,progress(),202,223,w-231);
        box(202,268,w-231,317);
        if (!canReview()) {
            label(218,290,w-267,scanning?L"Saving progress. Files remain unchanged.":storageStatus,Bold);
            return;
        }
        try {
            auto summaries=storage->summaries();
            if (selectedRoot<0) {
                label(218,282,w-268,L"Latest results by folder   ·   Select Next to inspect the inventory",Bold);
                if (inventoryOffset>=int(locations.size())) inventoryOffset=0;
                int y=315;
                for (int i=inventoryOffset;i<std::min(inventoryOffset+4,int(locations.size()));++i) {
                    auto& root=locations[i];
                    Text state=L"Not scanned";
                    for (auto& s:summaries) if (root.path==s.path && root.role()==s.role)
                        state=s.status+L"   ·   "+std::to_wstring(s.examined)+L" examined   ·   "+
                            std::to_wstring(s.added)+L" new   ·   "+std::to_wstring(s.modified)+L" modified   ·   "+
                            std::to_wstring(s.missing)+(s.missing==1?L" missing candidate":L" missing candidates")+
                            L"   ·   "+std::to_wstring(s.errors)+(s.errors==1?L" error":L" errors")+
                            (s.pending?L"   ·   "+std::to_wstring(s.pending)+L" pending":L"")+
                            (s.unidentified?L"   ·   "+std::to_wstring(s.unidentified)+L" unidentified":L"")+
                            copySummary(s);
                    label(218,y,w-268,root.role()+L"   /   "+root.path,Bold);
                    readOnly(472+i-inventoryOffset,state,218,y+27,w-268);
                    y+=66;
                }
                if (inventoryOffset) child(PrevFiles,L"Previous folders",202,601,144,34);
                if (inventoryOffset+4<int(locations.size())) child(NextFiles,L"More folders",357,601,134,34);
                if (locations.empty()) label(218,328,w-270,L"Add Source or Plex folders in Settings first.");
            } else {
                auto& root=locations[selectedRoot];
                Text stats=L"No scan recorded";
                for (auto& s:summaries) if (root.path==s.path && root.role()==s.role)
                    stats=s.status+L"   ·   "+std::to_wstring(s.examined)+L" examined   ·   "+
                        std::to_wstring(s.added)+L" new   ·   "+std::to_wstring(s.modified)+L" changed   ·   "+
                        std::to_wstring(s.missing)+L" missing candidates   ·   "+std::to_wstring(s.errors)+L" errors   ·   "+
                        std::to_wstring(s.deferred)+L" waiting   ·   "+std::to_wstring(s.elapsed)+L" s"+copySummary(s);
                readOnly(478,stats,218,279,w-268);
                const wchar_t* names[]={L"Files",L"Missing",L"Errors",L"History",L"Details",L"Paths"};
                int width=(w-273)/6;
                for (int i=0;i<6;++i) child(FilesView+i,names[i],218+i*width,318,width-5,30);
                if (scanView!=FilesView) {
                    bool paths=scanView==PathsView;
                    if (paths) {
                        child(SearchTerm,pathSearch,218,357,w-405,29,true);
                        child(FindPath,L"Find path",w-177,356,117,31);
                    }
                    int pageSize=paths?5:6;
                    auto lines=storage->scanReview(root,scanView==ErrorsView?L"Error":names[scanView-FilesView],
                                                   inventoryOffset,pageSize+1,pathSearch);
                    int top=paths?396:357;
                    if (lines.empty()) label(218,top,w-272,L"No matching entries.");
                    for (int i=0;i<int(lines.size()) && i<pageSize;++i)
                        readOnly(472+i,lines[i],218,top+i*37,w-268);
                    if (inventoryOffset) child(PrevFiles,L"Previous",202,601,144,34);
                    if (int(lines.size())>pageSize) child(NextFiles,L"Next",357,601,134,34);
                    return;
                }
                auto rows=storage->inventory(root,inventoryOffset,7);
                for (int i=0;i<int(rows.size()) && i<6;++i) {
                    auto& file=rows[i];
                    int y=357+37*i;
                    label(218,y,156,!file.available?L"Check location":file.oldEnough?L"Recorded":L"Waiting");
                    readOnly(472+i,file.path,383,y,w-437);
                }
                if (inventoryOffset) child(PrevFiles,L"Previous files",202,601,144,34);
                if (rows.size()>6) child(NextFiles,L"Next files",357,601,134,34);
            }
            child(TitleSummary,L"Identify titles",w-191,601,161,34);
        } catch (...) { label(218,310,w-268,L"Cannot load inventory. Check database integrity.",Bold,Warning); }
    }
    Text copySummary(const ScanSummary& s) const {
        if (s.status!=L"Complete" || s.role==L"Quarantine") return {};
        return L"   ·   "+std::to_wstring(s.duplicates)+L" exact extra copies   ·   "+
            std::to_wstring(s.recoverable)+L" potential bytes   ·   "+std::to_wstring(s.visual)+L" visual pairs";
    }
    void scanCommand(int id) {
        int count=int(scanRoots(saved).size());
        if (id==PauseScan) {
            if (scanning) scanning->pause=true;
        } else if (id==NextRoot || id==PrevRoot) {
            selectedRoot=id==NextRoot?(selectedRoot==count-1?-1:selectedRoot+1):
                         selectedRoot<0?count-1:selectedRoot-1;
            inventoryOffset=0;
            scanView=FilesView;
            pathSearch.clear();
        } else if (id==NextFiles || id==PrevFiles) {
            int step=selectedRoot<0?4:scanView==PathsView?5:6;
            inventoryOffset=std::max(0,inventoryOffset+(id==NextFiles?step:-step));
        }
        else if (id==SummaryCsv) storageAction(id);
        else { startScan(id); return; }
        refresh();
    }

    void overview() {
        int a=210, width=w-a-36, half=(width-20)/2;
        label(a,77,width,L"Overview",Heading,Ink,42);
        label(a,126,width,L"Set up your workspace",Bold,Muted);
        box(a,168,width,156);
        label(a+24,185,width-48,L"Library locations",Bold);
        label(a+24,226,half-20,std::to_wstring(saved.sources.size())+L"   Source folders",Heading,Ink,40);
        label(a+half+12,226,half-20,std::to_wstring(saved.plex.size())+L"   Plex folders",Heading,Ink,40);
        label(a+24,282,width-48,L"Open Library to scan saved locations and inspect the inventory.",Body,Muted);
        box(a,346,half,175);
        box(a+half+20,346,width-half-20,175);
        label(a+24,362,half-44,L"Getting started",Bold);
        label(a+24,400,half-44,L"Add folders and review your preferences.",Body,Muted);
        child(Locations,L"Open settings",a+24,455,154,38);
        child(StartScan,L"Start scan",a+188,455,132,38);
        label(a+half+44,362,half-44,L"External tools",Bold);
        int y=396;
        for (Text tool:{L"HandBrakeCLI",L"FFmpeg",L"FFprobe"}) {
            label(a+half+44,y,half-44,tool+L"   ·   "+toolStatus(saved.values.at(tool),tool),Body,Muted);
            y+=33;
        }
        label(a,548,width,storageStatus,Body,Muted);
    }

    auto& roots() { return source?draft.sources:draft.plex; }
    int selectedRow() const {
        if (temporary) return int(draft.sources.size()+draft.plex.size());
        return int(index+(source?0:draft.sources.size()));
    }
    Text rowText(int row) const {
        if (row<int(draft.sources.size())) return L"Source     "+draft.sources[row].at(L"path");
        row-=int(draft.sources.size());
        if (row<int(draft.plex.size())) return L"Plex          "+draft.plex[row].at(L"path");
        const auto& path=draft.values.at(L"temporary");
        return L"Temporary work     "+(path.empty()?Text(L"Not set"):path);
    }
    void updateChecks() {
        if (page!=Preferences || tab!=Locations || building) return;
        Text issue=locationIssue(draft);
        bool empty=draft.sources.empty() && draft.plex.empty();
        bool excluded=!draft.values.at(L"temporary").empty();
        auto& overlap=labels.at(checkIndex);
        overlap.text=!issue.empty()?issue:empty?L"Add scan locations":L"✓   No overlapping roots found";
        overlap.color=issue.empty()?Ink:Warning;
        auto& temp=labels.at(checkIndex+1);
        temp.text=!excluded?L"Temporary work not configured":
            issue.empty()?L"✓   Temporary subtree excluded":L"Check temporary exclusion";
        temp.color=excluded && issue.empty()?Ink:Warning;
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    void locations() {
        if (roots().empty()) {
            if (!temporary && (!draft.sources.empty() || !draft.plex.empty())) source=!draft.sources.empty();
            else temporary=true;
        }
        if (!temporary) index=std::min(index,roots().size()-1);
        int split=220+(w-268)*57/100;
        label(220,169,130,L"Scan locations",Bold);
        child(Add,L"+ Source",352,168,91,30);
        child(Plex,L"+ Plex",450,168,78,30);
        if (!temporary) child(Remove,L"Remove",535,168,86,30);
        auto r=rect(220,205,split-240,85);
        HWND list=CreateWindowExW(WS_EX_CLIENTEDGE,L"LISTBOX",nullptr,
            WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS|WS_TABSTOP|WS_VSCROLL|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,
            r.left,r.top,r.right-r.left,r.bottom-r.top,hwnd,HMENU(INT_PTR(RootList)),nullptr,nullptr);
        controls.push_back(list);
        SendMessageW(list,WM_SETFONT,WPARAM(fonts[Body]),FALSE);
        for (int i=0;i<=int(draft.sources.size()+draft.plex.size());++i)
            SendMessageW(list,LB_ADDSTRING,0,LPARAM(rowText(i).c_str()));
        SendMessageW(list,LB_SETCURSEL,selectedRow(),0);
        box(split,168,w-split-48,122,Tint);
        int width=w-split-76;
        label(split+14,172,width,L"Safety checks",Bold);
        checkIndex=labels.size();
        label(split+14,200,width,L"");
        label(split+14,228,width,L"");
        label(split+14,256,width,draft.values.at(L"stable")+L" minute stability interval",Body,Muted);
        if (temporary) {
            field(L"Temporary work folder   ·   excluded subtree",draft.values.at(L"temporary"),290,220,0,1);
            label(220,351,w-268,L"Excluded from scans, monitoring and cleanup. Leave blank if no temporary folder is used.",Body,Muted);
        } else {
            auto& f=roots()[index];
            field(source?L"Source folder":L"Plex folder",f.at(L"path"),290,220,0,1);
            label(220,354,143,L"Exclusions",Bold);
            int id=FirstField+int(bindings.size());
            bindings[id]={&f.at(L"exclude"),false,0,false};
            child(id,f.at(L"exclude"),358,355,w-(source?600:406),27,true);
            if (source) toggle(L"Monitor this folder",f.at(L"monitor"),w-235,351,187);
        }
        box(220,393,w-268,1,Edge);
        label(220,396,w-268,L"Processing destinations",Bold);
        int col=(w-292)/2;
        int i=0;
        for (Text k:{L"TV",L"Movie",L"Encode",L"Quarantine"}) {
            field(k+L" Destination",draft.values.at(k),424+(i/2)*67,220+(i%2)*(col+24),col,1);
            ++i;
        }
    }
    void updateTools() {
        if (page!=Preferences || tab!=Encoder || building) return;
        size_t pos=toolIndex;
        for (Text key:{L"HandBrakeCLI",L"FFmpeg",L"FFprobe"}) {
            auto& text=labels.at(pos++);
            text.text=key+L" executable   /   "+toolStatus(draft.values.at(key),key);
        }
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    void settings() {
        label(196,59,350,L"Settings",Heading,Ink,48);
        child(Import,L"Import…",w-244,67,100,34);
        child(Export,L"Export…",w-136,67,108,34);
        int width=w-224;
        for (int i=0;i<9;++i)
            child(Locations+i,tabs[i],196+i*width/9,115,(i+1)*width/9-i*width/9-2,34);
        box(196,159,width,h-272);
        auto& v=draft.values;
        int col=(w-292)/2;
        int right=244+col;
        int third=(w-308)/3;
        auto hint=[&](int y,Text msg) { label(220,y,w-268,msg,Body,Muted); };
        auto pair=[&](int y,Text a,Text k,Text b,Text j) {
            field(a,v.at(k),y,220,col);
            field(b,v.at(j),y,right,col);
        };
        switch(tab) {
        case Locations: locations(); break;
        case Appearance:
            label(220,180,400,L"Color theme",Bold);
            child(Light,L"Light",220,224,150,42);
            child(Dark,L"Dark",382,224,150,42);
            hint(284,L"Preview changes immediately. Save to keep the theme next time.");
            hint(324,L"Windows high contrast takes precedence over your theme.");
            break;
        case Scanning:
            pair(175,L"File stability (minutes)",L"stable",L"Retry offline drives (minutes)",L"retry");
            field(L"Global exclusions   ·   separate folders, patterns or extensions with ;",v.at(L"exclude"),247);
            if (!temporary && !roots().empty()) {
                auto& f=roots().at(index);
                hint(323,Text(source?L"Source   /   ":L"Plex   /   ")+f.at(L"path"));
                field(L"Incremental scan interval (minutes)",f.at(L"minutes"),360,220,col);
                hint(434,L"0 disables the schedule. Use 1440 for daily or 10080 for weekly.");
            } else hint(336,L"Select a Source or Plex folder in Locations to configure its scan interval.");
            hint(501,L"Schedules run while MOP is open. Missed runs are combined on startup.");
            break;
        case Limits: {
            child(Global,L"Global",220,176,100,33);
            child(Hosts,L"NAS / computer",328,176,148,33);
            if (hostView) {
                auto& list=draft.hosts;
                child(Add,L"+ Add host",488,176,110,33);
                if (list.empty()) {
                    hint(246,L"Add a shared limit for all drives and shares on the same computer.");
                    break;
                }
                hostIndex=std::min(hostIndex,list.size()-1);
                child(Remove,L"Remove",608,176,98,33);
                child(Previous,L"‹",w-225,176,42,33);
                label(w-170,178,76,std::to_wstring(hostIndex+1)+L" of "+std::to_wstring(list.size()));
                child(Next,L"›",w-90,176,42,33);
                auto& host=list[hostIndex];
                field(L"Computer name or NAS address",host.at(L"host"),236,220,col);
                field(L"Simultaneous scans",host.at(L"scans"),236,right,col);
                field(L"Normal (MB/s)",host.at(L"limit"),321,220,third);
                field(L"Override hours (08-18)",host.at(L"hours"),321,240+third,third);
                field(L"Override (MB/s)",host.at(L"peak"),321,260+2*third,third);
                hint(409,L"Use 0 for unlimited bandwidth. Leave hours blank for no override.");
                hint(458,L"Global limits still apply across all computers.");
            } else {
                pair(221,L"CPU limit (%)",L"cpu",L"Concurrent drive scans",L"scans");
                field(L"Normal (MB/s)",v.at(L"bandwidth"),286,220,third);
                field(L"Override hours (08-18)",v.at(L"hours"),286,240+third,third);
                field(L"Override (MB/s)",v.at(L"peak"),286,260+2*third,third);
                hint(349,L"Use 0 for unlimited bandwidth. Leave hours blank for no override.");
                int i=0;
                for (Text k:{L"TV",L"Movie",L"Encode",L"Quarantine"}) {
                    field(k+L" reserve (GB)",v.at(k+L"GB"),388+(i/2)*72,220+(i%2)*(col+24),col);
                    ++i;
                }
            }
            break;
        }
        case Playback: {
            field(L"External player   ·   blank uses the Windows default",v.at(L"player"),177,220,0,2);
            label(220,267,450,L"Title identification (%)",Bold);
            label(220,392,450,L"Visual duplicates (%)",Bold);
            const wchar_t* names[]={L"Accept",L"Recommend",L"Candidate",L"High confidence",L"Probable",L"Possible"};
            int i=0;
            for (auto k:{L"accept",L"recommend",L"candidate",L"high",L"probable",L"possible"}) {
                field(names[i],v.at(k),304+(i/3)*125,220+(i%3)*(third+20),third);
                ++i;
            }
            hint(522,L"Each row must descend from left to right. Scores never authorize deletion.");
            break;
        }
        case Encoder: {
            toolIndex=labels.size();
            int y=169;
            for (Text k:{L"HandBrakeCLI",L"FFmpeg",L"FFprobe"}) {
                field(k+L" executable   /   "+toolStatus(v.at(k),k),v.at(k),y,220,0,2);
                y+=60;
            }
            pair(351,L"720p preset",L"720p",L"1080p preset",L"1080p");
            pair(414,L"720p subtitle preset",L"720p-Subs",L"1080p subtitle preset",L"1080p-Subs");
            field(L"Concurrent encodes",v.at(L"jobs"),487,220,third);
            toggle(L"Hardware acceleration",v.at(L"hardware"),240+third,505,third);
            child(Detect,L"Check / find tools",260+2*third,505,third,35);
            field(L"Exported HandBrake presets (.json)   /   Read only",v.at(L"presetFile"),545,220,0,2);
            break;
        }
        case Services: {
            label(220,180,w-268,L"Environment variables   /   Last successful connection (local time)",Bold);
            int y=220;
            for (auto key:{L"TMDB_API_KEY",L"TVDB_API_KEY",L"PLEX_URL",L"PLEX_TOKEN",L"OPENROUTER_API_KEY"}) {
                label(220,y,270,key);
                label(456,y,90,present(key)?L"Present":L"Missing",Bold);
                if (y==286 && available()) {
                    try { label(556,y,w-735,storage->providerHealth(2),Body,Muted); }
                    catch (...) { label(556,y,220,L"Status unavailable"); }
                    child(TestPlex,L"Test",w-154,y,94,28);
                } else if (y<=253 && available()) {
                    try { label(556,y,w-735,storage->providerHealth(y==253),Body,Muted); }
                    catch (...) { label(556,y,220,L"Status unavailable"); }
                    child(y==220?TestMovie:TestTv,L"Test",w-154,y,94,28);
                } else label(556,y,w-620,busy()?L"Working":L"Not connected",Body,Muted);
                y+=33;
            }
            toggle(L"OpenRouter assistance",v.at(L"router"),220,397,245);
            pair(446,L"Model identifier",L"model",L"Monthly limit (whole USD)",L"budget");
            hint(524,L"Use Review to look up titles. Credentials stay in the environment.");
            break;
        }
        case Recovery:
            field(L"Data Folder   ·   changes take effect on restart",v.at(L"data"),171,220,0,1);
            field(L"Automatic backups   ·   blank uses Data Folder / Backups   ·   restart to change",v.at(L"backup"),235,220,0,1);
            label(220,306,w-268,storageStatus,Bold,available()?Ink:Warning);
            child(BackupDb,L"Back up now…",220,346,156,35);
            child(RestoreDb,L"Restore backup…",388,346,168,35);
            child(RebuildDb,L"Rebuild database…",568,346,180,35);
            hint(388,L"Seven daily backups are kept when data changes. Manual copies are retained.");
            child(WriteDecisions,L"Export decisions…",220,428,181,34);
            child(ReadDecisions,L"Import decisions…",413,428,181,34);
            label(220,472,w-268,L"Startup settings file   ·   separate from the database",Bold);
            {
                auto edit=child(490,config.wstring(),220,505,w-268,29,true);
                SendMessageW(edit,EM_SETREADONLY,TRUE,0);
            }
            break;
        case Startup:
            toggle(L"Minimize to system tray",v.at(L"tray"),220,187,270);
            toggle(L"Encoding notifications",v.at(L"notify"),220,240,270);
            hint(295,L"Automatic shutdown is off. It requires a one-time choice when a queue is available.");
            label(220,364,w-268,L"Windows sign-in",Bold);
            child(Autostart,startupValue().empty()?L"Enable Start with Windows":L"Disable Start with Windows",220,409,270,38);
            hint(464,L"This changes Windows immediately after confirmation and is excluded from exports.");
            break;
        }
        child(Revert,L"Discard",w-302,h-92,110,38);
        child(Apply,L"Save settings",w-180,h-92,152,38);
        noticeIndex=labels.size();
        label(202,h-87,w-518,notice.empty()?(saved==draft?L"Saved preferences":L"Unsaved changes"):notice,Bold,Muted);
    }

    void refresh(int focus=0) {
        if (building || IsIconic(hwnd)) return;
        building=true;
        showPoster=false;
        HWND old=GetFocus();
        DWORD start=0,end=0;
        if (!focus && old && IsChild(hwnd,old)) {
            focus=GetDlgCtrlID(old);
            SendMessageW(old,EM_GETSEL,WPARAM(&start),LPARAM(&end));
        }
        for (auto c:controls) DestroyWindow(c);
        controls.clear();
        bindings.clear();
        boxes.clear();
        labels.clear();
        RECT client{};
        GetClientRect(hwnd,&client);
        scale=GetDpiForWindow(hwnd)/96.;
        // Keep text at the Windows DPI size. Scroll the logical canvas
        // when it no longer fits, including after a monitor change.
        for (int pass=0;pass<3;++pass) {
            GetClientRect(hwnd,&client);
            SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE|SIF_POS,0,px(1060)-1,UINT(client.right),xOffset};
            SetScrollInfo(hwnd,SB_HORZ,&info,TRUE);
            info.nMax=px(695)-1;
            info.nPage=UINT(client.bottom);
            info.nPos=yOffset;
            SetScrollInfo(hwnd,SB_VERT,&info,TRUE);
        }
        GetClientRect(hwnd,&client);
        int viewportWidth=client.right;
        client.right=std::max(client.right,LONG(px(1060)));
        client.bottom=std::max(client.bottom,LONG(px(695)));
        if (scale<=0) { building=false; return; }
        w=int(client.right/scale+0.5);
        h=int(client.bottom/scale+0.5);
        palette();
        for (int i=0;i<4;++i) {
            DeleteObject(fonts[i]);
            fonts[i]=CreateFontW(-px(i==Heading?26:i==Symbol?17:15),0,0,0,
                i==Bold || i==Heading?FW_SEMIBOLD:FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,
                i==Symbol?L"Segoe MDL2 Assets":L"Segoe UI");
        }
#ifdef MOP_SANDBOX
        saved.values[L"dry"]=lab->dry?L"1":L"0";
        createHeader(viewportWidth);
        sandboxPage();
#else
        box(0,0,174,h,Rail);
        for (int i=0;i<8;++i) child(Overview+i,nav[i],0,i==7?h-85:72+i*49,174,45);
        createHeader(viewportWidth);
        if (page==Preferences) settings();
        else if (page==Overview) overview();
        else if (page==Library) library();
        else if (page==Review) titlePage();
        else if (page==Compare) comparePage();
        else if (page==Encoding) encodingPage();
        else if (page==Activity) activity();
        else {
            label(208,79,w-250,nav[page-Overview],Heading,Ink,42);
            box(208,152,w-240,138);
            label(234,176,w-300,L"This workspace is planned for a later phase.",Bold);
            label(234,219,w-300,L"Open Library → Coverage for staging and Activity for results.",Body,Muted);
        }
        box(174,h-36,w-174,36,Surface);
        label(196,h-33,w-450,scanning?L"Scanning     /     Open Library for progress and pause":busy()?L"Working     /     Database operation in progress":L"Idle     /     No active jobs",Body,Muted);
        label(w-200,h-33,185,L"Phase 10   ·   Checks",Body,Muted);
#endif
        int left=GetScrollPos(hwnd,SB_HORZ), top=GetScrollPos(hwnd,SB_VERT);
        xOffset=yOffset=0;
        scroll(SB_HORZ,left);
        scroll(SB_VERT,top);
        building=false;
        updateChecks();
        auto next=GetDlgItem(hwnd,focus?focus:page);
        if (next) {
            SetFocus(next);
            if (bindings.count(focus) && bindings.at(focus).value && !bindings.at(focus).toggle)
                SendMessageW(next,EM_SETSEL,start,end);
        }
        RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    }
    struct Prompt {
        Window* window;
        Text text;
        bool question, recovery;
        Text existing{}, incoming{};
    };
    bool reviewConflict(const Decision& old,const Decision& next) {
        auto describe=[](const Decision& d) {
            return L"Title: "+d.title+L"\r\nProvider: "+d.provider+
                   L"\r\nProvider ID: "+d.providerId+L"\r\nChoice: "+d.choice;
        };
        Prompt p{this,old.key,true,false,describe(old),describe(next)};
        auto result=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(104),
                                    hwnd,dialogProc,LPARAM(&p));
        if (result==-1) throw StorageError{L"Cannot display the complete conflict. Import canceled."};
        return result==IDYES;
    }
    static INT_PTR CALLBACK dialogProc(HWND dialog,UINT msg,WPARAM wp,LPARAM lp) {
        auto p=reinterpret_cast<Prompt*>(GetWindowLongPtrW(dialog,DWLP_USER));
        if (msg==WM_INITDIALOG) {
            p=reinterpret_cast<Prompt*>(lp);
            SetWindowLongPtrW(dialog,DWLP_USER,lp);
            SendMessageW(dialog,WM_SETICON,ICON_SMALL,LPARAM(appIcon()));
            BOOL dark=p->window->colors[Surface]==RGB(24,32,43);
            DwmSetWindowAttribute(dialog,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
            if (!p->existing.empty()) {
                int id=1001;
                for (auto value:{&p->text,&p->existing,&p->incoming}) {
                    auto edit=GetDlgItem(dialog,id++);
                    SendMessageW(edit,EM_SETLIMITTEXT,200000,0);
                    if (!SetWindowTextW(edit,value->c_str()) || caption(edit)!=*value) {
                        EndDialog(dialog,-1);
                        return TRUE;
                    }
                }
            } else SetDlgItemTextW(dialog,1001,p->text.c_str());
            if (!p->recovery && p->existing.empty()) {
                SetWindowTextW(dialog,p->question?L"MOP — Confirm change":L"MOP — Check settings");
                if (!p->question) {
                    ShowWindow(GetDlgItem(dialog,IDYES),SW_HIDE);
                    SetDlgItemTextW(dialog,IDNO,L"OK");
                }
            }
            SetFocus(GetDlgItem(dialog,p->recovery?IDCANCEL:IDNO));
            return FALSE;
        }
        if (!p) return FALSE;
        auto& app=*p->window;
        if (msg==WM_CTLCOLORDLG || msg==WM_CTLCOLORSTATIC || msg==WM_CTLCOLOREDIT) {
            SetBkColor(HDC(wp),app.colors[Surface]);
            SetTextColor(HDC(wp),app.colors[Ink]);
            return INT_PTR(app.surface);
        }
        if (msg==WM_DRAWITEM) {
            auto& d=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            bool focus=d.itemState&(ODS_FOCUS|ODS_SELECTED);
            app.fill(d.hDC,d.rcItem,focus?Accent:Tint);
            SetBkMode(d.hDC,TRANSPARENT);
            SetTextColor(d.hDC,app.colors[focus?White:Ink]);
            DrawTextW(d.hDC,caption(d.hwndItem).c_str(),-1,&d.rcItem,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
            if (focus) DrawFocusRect(d.hDC,&d.rcItem);
            return TRUE;
        }
        if (msg==WM_CLOSE) { EndDialog(dialog,IDCANCEL); return TRUE; }
        if (msg==WM_COMMAND && HIWORD(wp)==BN_CLICKED) {
            int id=LOWORD(wp);
            if (id==IDOK) id=GetDlgCtrlID(GetFocus());
            if (id==IDCANCEL || (p->recovery && (id==IDRETRY || id==1002 || id==1003)) ||
                (!p->recovery && (id==IDNO || (id==IDYES && p->question)))) {
                EndDialog(dialog,id);
                return TRUE;
            }
        }
        return FALSE;
    }
    INT_PTR prompt(Text text,bool question,bool recovery=false) {
        Prompt p{this,std::move(text),question,recovery};
        return DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(recovery?103:102),
                               hwnd,dialogProc,LPARAM(&p));
    }
    bool ask(Text message) { return prompt(message,true)==IDYES; }
    void warn(Text message) { prompt(message,false); }

    bool startup() {
        draft=defaults();
        palette();
        for (;;) {
            try {
                hadConfig=fs::exists(config);
                disk=hadConfig?readStartup(config):defaults(true);
                saved=disk;
                if (!locationIssue(saved).empty() || !outsideMedia(saved,config)) {
                    saved.values.at(L"dry")=L"1";
                    page=Preferences;
                    tab=Locations;
                    notice=L"Dry Run active. Correct the folder conflict and save.";
                }
                draft=saved;
                return true;
            } catch (...) {
                auto choice=prompt(config.wstring(),false,true);
                if (choice==IDRETRY) continue;
                if (choice!=1002 && choice!=1003) return false;
                try {
                    Settings next=defaults();
                    if (choice==1002) {
                        auto file=chooseSettings(true);
                        if (file.empty()) continue;
                        next=load(file);
                    }
                    if (!ask(L"Back up the unreadable settings and replace them with "+
                             Text(choice==1002?L"the selected export":L"default settings")+
                             L"? MOP will restart in Dry Run.")) continue;
                    recover(config,next);
                    logEvent(Outcome::Completed,operation(Recovery),L"Previous settings preserved");
                    deferred=choice==1003;
                } catch (...) {
                    failure(Recovery,L"Recovery failed. Check the export, file permissions and free space. The original settings were preserved.");
                }
            }
        }
    }
    bool discard() {
        return saved==draft || ask(L"Discard unsaved settings?");
    }
    bool revokeBeforeLive=false;
    bool revokePendingMoves() {
        if (!revokeBeforeLive) return true;
        if (!available()) return false;
        try {
            storage->enterDryRun();
            selectedPlans.clear();report={};coverageRows.clear();cursor=0;
            revokeBeforeLive=false;
        } catch (...) { notice=L"Cannot withdraw pending approvals. Check storage."; }
        return !revokeBeforeLive;
    }
    void enableDryRun() {
        if (busy() && (running==SavePlan || running==ResumeTransfers)) {
            if (ask(L"Interrupt staging and switch to Dry Run once writes stop? Choose No to wait in Live mode.")) {
                switchingDry=true;
                stopTitles=true;
                storageStatus=L"Stopping staging before enabling Dry Run…";
            }
            return;
        }
        selectedPlans.clear();
        // A scan or backup may own the writer. Finish revocation when it yields.
        revokeBeforeLive=true;
        revokePendingMoves();
        suppressAutoRefresh=true;
        // Protection takes effect even when the disk is unavailable.
        saved.values.at(L"dry")=draft.values.at(L"dry")=L"1";
        refresh();
        try {
            if (!outsideMedia(saved,config)) throw StorageError{L"Settings overlap a media folder."};
            if (hadConfig) protectStartup(config,disk);
            else {
                fs::create_directories(config.parent_path());
                save(config,saved,false);
            }
            disk=saved;
            hadConfig=true;
            notice=L"Dry Run saved separately";
            if (locationIssue(saved).empty()) logEvent(Outcome::Completed,L"Dry Run enabled");
        } catch (...) {
            notice=L"Dry Run active for this session only";
            failure(Dry,L"Dry Run is active now, but could not be saved. Check the settings file and permissions. The next launch may restore Live mode.");
        }
    }
    bool persist(const Settings& next) {
        if (busy()) { warn(L"Wait for the current task to finish before saving settings."); return false; }
        auto issue=validate(next);
        if (!issue.empty()) { logEvent(Outcome::Failed,operation(Apply),L"Invalid settings or conflicting locations."); warn(issue); return false; }
        if (!outsideMedia(next,config) || !outsideMedia(next,executable().parent_path()/L"MOP.settings") ||
            !outsideMedia(next,appData()/L"MOP.settings")) {
            warn(L"Keep the application and settings outside media folders.");return false;
        }
        if (storage && !storage->safeScope(next)) {
            warn(L"Move the Data Folder or backup location in Settings and restart before reusing the old folder for media.");return false;
        }
        if (!next.on(L"dry") && !revokePendingMoves()) {
            warn(L"Finish withdrawing stored approvals before enabling Live mode.");return false;
        }
        if (saved.on(L"dry") && !next.on(L"dry") &&
            !ask(L"Disable Dry Run? Live mode permits filesystem changes, including moves and automatic deletion. This choice persists across restarts. Plex checks may refresh libraries. Staging requires fresh approval. Approved moves may resume automatically.")) return false;
        try {
            fs::create_directories(config.parent_path());
            if (fs::exists(config)!=hadConfig || (hadConfig && !(readStartup(config)==disk))) {
                failure(Apply,L"Settings changed outside this window. Restart before saving.");
                return false;
            }
            save(config,next,hadConfig);
            hadConfig=true;
            bool rescore=false;
            for (auto key:{L"accept",L"recommend",L"candidate"})
                rescore|=saved.values.at(key)!=next.values.at(key);
            disk=saved=next;
            report={};coverageRows.clear();selectedPlans.clear();cursor=0;
            notice=L"Settings saved";
            if (storage && outsideMedia(saved,storage->database()))
                logEvent(Outcome::Completed,L"Settings saved",saved.on(L"dry")?L"Dry Run":L"Live mode");
            if (available()) {
                try {
                    if (rescore) runStorage(Rescore);
                    else storage->titleSettings(saved);
                } catch (...) {
                    warn(L"Settings saved. Restart to refresh title filters.");
                }
            }
            return true;
        } catch (...) {
            failure(Apply,L"Could not save settings. Check file permissions and available space. Existing settings were preserved.");
            return false;
        }
    }
    fs::path chooseSettings(bool importing) {
        wchar_t name[32768]{};
        OPENFILENAMEW dlg{sizeof(dlg)};
        dlg.hwndOwner=hwnd;
        dlg.lpstrFilter=L"MOP settings\0*.settings\0";
        dlg.lpstrFile=name;
        dlg.nMaxFile=32768;
        dlg.lpstrDefExt=L"settings";
        dlg.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_DONTADDTORECENT|(importing?OFN_FILEMUSTEXIST:0);
        if (importing?GetOpenFileNameW(&dlg):GetSaveFileNameW(&dlg)) return name;
        if (CommDlgExtendedError()) throw StorageError{L"Windows could not open the settings file dialog."};
        return {};
    }
    void transfer(bool importing) {
        if (importing && !discard()) return;
        auto name=chooseSettings(importing);
        if (name.empty()) return;
        if (importing) {
            auto candidate=load(name);
            if (!ask(L"Preview imported preferences? Check all folders and executable paths before saving. Your current Dry Run mode will be preserved.")) return;
            candidate.values.at(L"dry")=saved.values.at(L"dry");
            draft=std::move(candidate);
            index=0;
            notice=L"Imported for review. Save to apply.";
            logEvent(Outcome::Completed,operation(Import),L"Loaded for review");
        } else {
            if (upperExtension(name)!=L".SETTINGS" || identityConfig(name)) {
                failure(Export,L"Choose a new .settings file separate from startup settings.");
                return;
            }
            if (!outsideMedia(saved,name) || !outsideMedia(draft,name)) {
                failure(Export,L"Choose a location outside configured media folders.");
                return;
            }
            if (fs::exists(name)) {
                failure(Export,L"The destination already exists. Choose a new filename.");
                return;
            }
            save(name,draft,false);
            notice=L"Settings exported";
            logEvent(Outcome::Completed,operation(Export),notice);
        }
    }
    static Text upperExtension(const fs::path& path) {
        auto e=path.extension().wstring();
        CharUpperBuffW(e.data(),DWORD(e.size()));
        return e;
    }
    bool identityConfig(const fs::path& path) const {
        return _wcsicmp(path.filename().c_str(),config.filename().c_str())==0;
    }
    void collect() {
        if (building) return;
        if (auto field=GetDlgItem(hwnd,SearchTitle)) searchTitle=caption(field);
        for (const auto& [id,b] : bindings)
            if (b.value && !b.toggle) *b.value=caption(GetDlgItem(hwnd,id));
    }
    void command(int id,int code,HWND control) {
        if (building) return;
#ifdef MOP_SANDBOX
        sandboxCommand(id);
        return;
#endif
        if (id==RootList && code==LBN_SELCHANGE) {
            int row=int(SendMessageW(control,LB_GETCURSEL,0,0));
            if (row<0) return;
            collect();
            temporary=row==int(draft.sources.size()+draft.plex.size());
            if (!temporary) {
                source=row<int(draft.sources.size());
                index=source?size_t(row):row-draft.sources.size();
            }
            refresh(RootList);
            return;
        }
        if (code==BN_CLICKED) collect();
        if (id>=FirstField && bindings.count(id)) {
            auto b=bindings.at(id);
            if ((b.edit || b.toggle) && code!=BN_CLICKED) return;
            if (b.edit) {
                auto result=browse(hwnd,b.file,bindings.at(b.edit).value==&draft.values.at(L"presetFile"));
                if (!result.empty()) SetDlgItemTextW(hwnd,b.edit,result.c_str());
            } else if (b.toggle) {
                *b.value=*b.value==L"1"?L"0":L"1";
                notice.clear();
                refresh();
            } else if (code==EN_CHANGE) {
                *b.value=caption(control);
                notice.clear();
                labels.at(noticeIndex).text=saved==draft?L"Saved preferences":L"Unsaved changes";
                InvalidateRect(hwnd,nullptr,FALSE);
                if (page==Preferences && tab==Encoder) SetTimer(hwnd,2,300,nullptr);
                if (page==Preferences && tab==Locations) {
                    if (id==FirstField) {
                        auto list=GetDlgItem(hwnd,RootList);
                        int row=selectedRow();
                        SendMessageW(list,LB_DELETESTRING,row,0);
                        SendMessageW(list,LB_INSERTSTRING,row,LPARAM(rowText(row).c_str()));
                        SendMessageW(list,LB_SETCURSEL,row,0);
                    }
                    SetTimer(hwnd,1,250,nullptr);
                }
            }
            return;
        }
        if (code!=BN_CLICKED) return;
        notice.clear();
        if (id>=Preflight && id<=SaveLanguage) {
            try {previewAction(id);}
            catch (const StorageError& e) {warn(e.message);}
            catch (...) {warn(L"Cannot update the preview queue.");}
            return;
        }
        if (id>=CoverageView && id<=RecoverTransfer) {
            try { coverageAction(id); }
            catch (const StorageError& e) {warn(e.message);}
            catch (...) {warn(L"Cannot update coverage. Check storage and folder settings.");}
            return;
        }
        if (id>=PreviewFile && id<=PlayPair) { mediaAction(id); return; }
        if (id>=Analyze && id<=ResetPair) { compareAction(id); return; }
        if (id>=Identify && id<=ClearGroup) { titleAction(id); return; }
        if (id>=FilesView && id<=FindPath) {
            if (id==FindPath) pathSearch=caption(GetDlgItem(hwnd,SearchTerm));
            else { scanView=id; pathSearch.clear(); }
            inventoryOffset=0;
            refresh();
            return;
        }
        if (id>=StartScan && id<=SummaryCsv) { scanCommand(id); return; }
        if (id>=BackupDb && id<=Newer) { storageAction(id); refresh(); return; }
        if (id>=Overview && id<=Preferences) {
            if (page==Preferences && id!=Preferences) {
                if (!discard()) return;
                draft=saved;
                index=0;
            }
            page=id;
        } else if (id>=Locations && id<=Startup) {
            page=Preferences;
            tab=id;
        } else switch (id) {
        case Light: case Dark: draft.values.at(L"dark")=id==Dark?L"1":L"0"; break;

        case Global: case Hosts: hostView=id==Hosts; break;
        case Plex: case Add:
            if (tab==Limits) {
                hostIndex=draft.hosts.size();
                draft.hosts.push_back(hostDefaults());
            } else {
                temporary=false;
                source=id!=Plex;
                index=roots().size();
                roots().push_back(rootDefaults(source));
            }
            refresh(FirstField);
            return;
        case Remove: case Previous: case Next: {
            auto& list=tab==Limits?draft.hosts:roots();
            auto& current=tab==Limits?hostIndex:index;
            if (list.empty()) return;
            if (id!=Remove) current=(current+(id==Next?1:list.size()-1))%list.size();
            else if (ask(L"Remove this entry from settings? Files will stay untouched.")) {
                list.erase(list.begin()+current);
                current=0;
            }
            break;
        }
        case Apply: if (!persist(draft)) return; break;
        case Revert: draft=saved; index=0; break;
        case Import: case Export:
            try { transfer(id==Import); }
            catch (const StorageError& e) { failure(id,e.message); }
            catch (...) { failure(id,id==Import?L"Cannot read or validate the selected settings file.":
                                                 L"Cannot write settings. Check permissions and free space."); }
            break;
        case Dry: {
            if (!saved.on(L"dry")) { enableDryRun(); break; }
            auto next=saved;
            next.values.at(L"dry")=L"0";
            if (!persist(next)) return;
            draft.values.at(L"dry")=saved.values.at(L"dry");
            notice=L"Mode saved separately";
            break;
        }
        case Detect: {
            auto tools=defaults(true);
            for (auto k:{L"HandBrakeCLI",L"FFmpeg",L"FFprobe"})
                if (draft.values.at(k).empty()) draft.values.at(k)=tools.values.at(k);
            notice=L"Checked local tool paths";
            break;
        }
        case Autostart:
            if (ask(L"Change the Windows sign-in setting for this executable now?")) {
                if (changeStartup()) logEvent(Outcome::Completed,operation(id));
                else failure(id,L"Could not change startup. An existing entry for a different executable will be preserved.");
            }
            break;
        case ShowWindowItem: restore(); return;
        case Quit: SendMessageW(hwnd,WM_CLOSE,0,0); return;
        default: return;
        }
        refresh();
    }
    void minimize() {
        if (!saved.on(L"tray") || inTray) return;
        tray.cbSize=sizeof(tray);
        tray.hWnd=hwnd;
        tray.uID=1;
        tray.uFlags=NIF_MESSAGE|NIF_TIP|NIF_ICON;
        tray.uCallbackMessage=trayMessage;
        tray.hIcon=appIcon();
        wcscpy_s(tray.szTip,L"MOP — Media Organizer for Plex");
        if (Shell_NotifyIconW(NIM_ADD,&tray)) {
            inTray=true;
            ShowWindow(hwnd,SW_HIDE);
        }
    }
    void restore() {
        if (inTray) Shell_NotifyIconW(NIM_DELETE,&tray);
        inTray=false;
        ShowWindow(hwnd,SW_RESTORE);
        SetForegroundWindow(hwnd);
    }
    void trayMenu() {
        POINT point{};
        GetCursorPos(&point);
        HMENU menu=CreatePopupMenu();
        AppendMenuW(menu,MF_STRING,ShowWindowItem,L"Open MOP");
#ifdef MOP_SANDBOX
        AppendMenuW(menu,MF_STRING,701,lab->paused?L"Resume queue":L"Pause queue");
        for (size_t i=0;i<lab->jobs.size();++i) {
            auto& job=lab->jobs[i];
            if (job.resumable())
                AppendMenuW(menu,MF_STRING,720+i,(job.title()+L" — "+jobStatus(job)).c_str());
        }
#endif
        AppendMenuW(menu,MF_STRING,Quit,L"Exit");
        SetForegroundWindow(hwnd);
        TrackPopupMenu(menu,TPM_RIGHTBUTTON,point.x,point.y,0,hwnd,nullptr);
        DestroyMenu(menu);
    }
};

LRESULT CALLBACK dispatch(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto self=reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (msg==WM_NCCREATE) {
        self=static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,LONG_PTR(self));
        self->hwnd=hwnd;
    }
    if (!self) return DefWindowProcW(hwnd,msg,wp,lp);
    if (msg==taskbarCreated && self->inTray) { self->restore(); return 0; }
    switch (msg) {
    case WM_GETMINMAXINFO: {
        auto info=reinterpret_cast<MINMAXINFO*>(lp);
        info->ptMinTrackSize={850,610};
        return 0;
    }
    case WM_DPICHANGED: {
        auto r=reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER);
        self->refresh();
        return 0;
    }
    case WM_SIZE:
        if (wp==SIZE_MINIMIZED) self->minimize();
        else { self->collect(); self->refresh(); }
        return 0;
    case WM_SETTINGCHANGE: case WM_THEMECHANGED:
        if (!self->controls.empty()) { self->collect(); self->refresh(); }
        return 0;
    case WM_MOUSEWHEEL: {
        int bar=(GET_KEYSTATE_WPARAM(wp)&MK_SHIFT)?SB_HORZ:SB_VERT;
        self->scroll(bar,GetScrollPos(hwnd,bar)-GET_WHEEL_DELTA_WPARAM(wp)*self->px(48)/WHEEL_DELTA);
        return 0;
    }
    case WM_HSCROLL: case WM_VSCROLL: {
        if (lp) break;
        int bar=msg==WM_HSCROLL?SB_HORZ:SB_VERT;
        SCROLLINFO info{sizeof(info),SIF_ALL};
        GetScrollInfo(hwnd,bar,&info);
        int pos=info.nPos;
        switch (LOWORD(wp)) {
        case SB_LINEUP: pos-=self->px(24); break;
        case SB_LINEDOWN: pos+=self->px(24); break;
        case SB_PAGEUP: pos-=int(info.nPage); break;
        case SB_PAGEDOWN: pos+=int(info.nPage); break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: pos=info.nTrackPos; break;
        case SB_TOP: pos=0; break;
        case SB_BOTTOM: pos=info.nMax; break;
        }
        self->scroll(bar,pos);
        return 0;
    }
    case WM_TIMER:
#ifdef MOP_SANDBOX
        if (wp==14 && !self->building && IsWindowEnabled(hwnd)) self->sandboxTick();
        return 0;
#endif
        if (wp==3 && !self->building) {
            SetTimer(hwnd,3,15*60*1000,nullptr);
            self->maintenance();
        }
        if (wp==4 && !self->building) {
            if (self->scanning && self->page==Library)
                SetDlgItemTextW(hwnd,471,self->progress().c_str());
            if (self->analyzing && self->page==Compare)
                SetDlgItemTextW(hwnd,489,self->analysisProgress().c_str());
            self->pollStorage();
        }
        if (wp==5 && !self->building && IsWindowEnabled(hwnd)) {
            SetTimer(hwnd,5,15000,nullptr);
            self->retryTransfers();
            self->startScan(Scheduled);
        }
        if (wp==1) { KillTimer(hwnd,1); self->updateChecks(); }
        if (wp==2) { KillTimer(hwnd,2); self->updateTools(); }
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: self->paint(); return 0;
    case WM_DRAWITEM: self->buttonPaint(*reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
    case WM_CTLCOLORLISTBOX: case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC:
        SetTextColor(HDC(wp),self->colors[Ink]);
        SetBkColor(HDC(wp),self->colors[Surface]);
        return LRESULT(self->surface);
    case WM_COMMAND: self->command(LOWORD(wp),HIWORD(wp),HWND(lp)); return 0;
    case trayMessage:
        if (lp==WM_LBUTTONUP) self->restore();
        else if (lp==WM_RBUTTONUP) self->trayMenu();
        return 0;
    case WM_APP+2: self->restore(); return 0;
    case WM_CLOSE:
#ifdef MOP_SANDBOX
        if (self->sandboxClose()) DestroyWindow(hwnd);
        return 0;
#endif
        self->collect();
        if (self->busy()) {
            if (self->scanning) self->scanning->interrupt=true;
            self->stopTitles=true;
            if (self->analyzing) self->analyzing->pause=true;
            self->closeAfterTask=true;
            return 0;
        }
        if (self->discard()) DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (self->inTray) Shell_NotifyIconW(NIM_DELETE,&self->tray);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}

int run(HINSTANCE instance,int show) {
    Window app;
#ifdef MOP_SANDBOX
    fs::current_path(fs::path(MOP_TEST_ROOT));
    app.saved=app.draft=app.disk=defaults(false);
    app.page=Encoding;
    Text workspace=L"QueueLab";
#ifdef MOP_QUEUE_TEST
    workspace=L"Screen-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
#endif
    Text key=instanceName((fs::current_path()/workspace).wstring());
#else
    app.config=configPath(executable().parent_path(),appData());
    if (!app.startup()) return 0;
    Text key=instanceName(app.saved.values.at(L"data"));
#endif
    HANDLE lock=CreateMutexW(nullptr,FALSE,key.c_str());
    if (!lock) return 1;
    if (GetLastError()==ERROR_ALREADY_EXISTS) {
        for (HWND other=nullptr;(other=FindWindowExW(nullptr,other,windowClass,nullptr));) {
            if (GetPropW(other,key.c_str())) { PostMessageW(other,WM_APP+2,0,0); break; }
        }
        CloseHandle(lock);
        return 0;
    }
#ifdef MOP_SANDBOX
    app.lab=std::make_unique<sandbox::Queue>(workspace);
    app.saved.values[L"tray"]=app.lab->tray?L"1":L"0";
#else
    app.openStorage();
#endif
    WNDCLASSW wc{};
    wc.lpfnWndProc=dispatch;
    wc.hInstance=instance;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hIcon=appIcon();
    wc.lpszClassName=windowClass;
    if (!RegisterClassW(&wc)) return 1;
    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&area,0);
    auto dpi=GetDpiForSystem();
    int width=std::min(int(area.right-area.left),MulDiv(1190,dpi,96));
    int height=std::min(int(area.bottom-area.top),MulDiv(810,dpi,96));
    HWND hwnd=CreateWindowExW(WS_EX_CONTROLPARENT,windowClass,title,WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
        (area.left+area.right-width)/2,(area.top+area.bottom-height)/2,width,height,
        nullptr,nullptr,instance,&app);
    if (!hwnd) return 1;
    SetPropW(hwnd,key.c_str(),HANDLE(INT_PTR(1)));
    ShowWindow(hwnd,show);
#ifdef MOP_SANDBOX
    SetTimer(hwnd,14,150,nullptr);
#else
    SetTimer(hwnd,3,2500,nullptr);
    SetTimer(hwnd,5,1000,nullptr);
    // A conflict detected on launch must not silently restore Live mode
    // the next time the mapping changes. Only the lock holder may save.
    if (app.saved.on(L"dry") && !app.disk.on(L"dry")) {
        app.enableDryRun();
        app.notice=L"Dry Run active. Correct the folder conflict and save.";
        app.refresh();
    }
#endif
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) {
        if (app.viewer && (msg.hwnd==app.viewer || IsChild(app.viewer,msg.hwnd))) {
            if (msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE) PostMessageW(app.viewer,WM_CLOSE,0,0);
            else if (!IsDialogMessageW(app.viewer,&msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
            continue;
        }
        if (msg.message==WM_KEYDOWN && (GetKeyState(VK_CONTROL)&0x8000)) {
            if (msg.wParam=='S' && app.page==Preferences) { app.command(Apply,0,nullptr); continue; }
            if (msg.wParam==VK_OEM_COMMA) { app.command(Preferences,0,nullptr); continue; }
        }
        bool tabbing=msg.message==WM_KEYDOWN && msg.wParam==VK_TAB;
        if (!IsDialogMessageW(hwnd,&msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (tabbing) app.reveal(GetFocus());
    }
    if (app.task.valid()) app.task.wait();
    app.storage.reset();
#ifdef MOP_SANDBOX
    app.lab.reset();
    SetThreadExecutionState(ES_CONTINUOUS);
#endif
    CloseHandle(lock);
    return 0;
}
}
#ifdef MOP_QUEUE_TEST
int testDesktop() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 1;
    int result=run(GetModuleHandleW(nullptr),SW_SHOWNOACTIVATE);
    CoUninitialize();
    return result;
}
#else
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
#ifdef MOP_SANDBOX
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    LocalFree(argv);
    if (argc!=1) return 2;
#endif
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 1;
    int result=1;
    try { result=run(instance,show); }
    catch (...) {
#ifdef MOP_SANDBOX
        MessageBoxW(nullptr,L"Cannot open the isolated queue. Check the build directory, tools and database. No reset was attempted.",title,MB_ICONERROR);
#else
        MessageBoxW(nullptr,L"Unable to load MOP settings. Check the saved file and permissions. No settings were reset.",title,MB_ICONERROR);
#endif
    }
    CoUninitialize();
    return result;
}
#endif
