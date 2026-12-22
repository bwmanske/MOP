#include "settings.h"
#include <windowsx.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <algorithm>

using namespace mop;
namespace {
constexpr wchar_t title[]=L"MOP — Media Organizer for Plex";
constexpr wchar_t windowClass[]=L"MOP.Main";
constexpr wchar_t runKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr UINT trayMessage=WM_APP+1;
const UINT taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
enum Command {
    Overview=100, Library, Review, Compare, Encoding, Quarantine, Activity, Preferences,
    Locations=200, Appearance, Scanning, Limits, Playback, Encoder, Services, Recovery, Startup,
    Apply=300, Revert, Import, Export, Dry, Light, Dark, Sources, Plex, Add, Remove,
    Previous, Next, Autostart, Detect, ShowWindowItem, Quit, Global, Hosts, FirstField=500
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
Text browse(HWND owner,bool file) {
    IFileOpenDialog* dlg=nullptr;
    Text path;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dlg)))) {
        DWORD flags=0;
        dlg->GetOptions(&flags);
        dlg->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_DONTADDTORECENT|(file?FOS_FILEMUSTEXIST:FOS_PICKFOLDERS));
        COMDLG_FILTERSPEC filter{L"Applications",L"*.exe"};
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

struct Window {
    HWND hwnd{};
    Settings saved, draft;
    fs::path config;
    int page=Overview, tab=Locations, w=0, h=0;
    bool source=true, building=false, inTray=false;
    size_t index=0, hostIndex=0;
    bool hostView=false;
    double scale=1;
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
        DwmSetWindowAttribute(hwnd,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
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
        for (auto& b:boxes) fill(dc,b.rect,b.color);
        for (auto& l:labels) draw(dc,l.rect,l.text,l.font,l.color);
        EndPaint(hwnd,&ps);
    }
    void buttonPaint(DRAWITEMSTRUCT& d) {
        int id=int(d.CtlID);
        bool side=id>=Overview && id<=Preferences;
        bool selected=id==tab || id==page || (id==Light && !draft.on(L"dark")) ||
            (id==Dark && draft.on(L"dark")) || (id==Global && !hostView) || (id==Hosts && hostView) ||
            (id==Sources && source) || (id==Plex && !source);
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
            WS_CHILD|WS_VISIBLE|WS_TABSTOP|(edit?ES_AUTOHSCROLL:BS_OWNERDRAW),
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
    void overview() {
        int a=210, width=w-a-36, half=(width-20)/2;
        label(a,77,width,L"Overview",Heading,Ink,42);
        label(a,126,width,L"Set up your workspace",Bold,Muted);
        box(a,168,width,156);
        label(a+24,185,width-48,L"Library locations",Bold);
        label(a+24,226,half-20,std::to_wstring(saved.sources.size())+L"   Source folders",Heading,Ink,40);
        label(a+half+12,226,half-20,std::to_wstring(saved.plex.size())+L"   Plex folders",Heading,Ink,40);
        label(a+24,282,width-48,L"These counts reflect saved settings. No folders have been scanned.",Body,Muted);
        box(a,346,half,175);
        box(a+half+20,346,width-half-20,175);
        label(a+24,362,half-44,L"Getting started",Bold);
        label(a+24,400,half-44,L"Add folders and review your preferences.",Body,Muted);
        child(Locations,L"Open settings",a+24,455,154,38);
        label(a+half+44,362,half-44,L"External tools",Bold);
        int y=396;
        for (Text tool:{L"HandBrakeCLI",L"FFmpeg",L"FFprobe"}) {
            label(a+half+44,y,half-44,tool+(saved.values.at(tool).empty()?L"   ·   No path set":L"   ·   Path set"),Body,Muted);
            y+=33;
        }
        label(a,548,width,L"Phase 1   /   Only settings are available. Media operations and connections are inactive.",Body,Muted);
    }

    auto& roots() { return source?draft.sources:draft.plex; }
    void locations() {
        auto& list=roots();
        child(Sources,L"Sources",220,178,96,34);
        child(Plex,L"Plex",320,178,74,34);
        child(Add,L"+ Add folder",408,178,118,34);
        if (list.empty()) {
            label(220,242,w-270,source?L"No incoming folders yet. Add a source for raw media.":L"No Plex folders yet. Add a vetted library folder.",Body,Muted);
        } else {
            index=std::min(index,list.size()-1);
            child(Remove,L"Remove",534,178,90,34);
            child(Previous,L"‹",w-225,178,42,34);
            label(w-170,180,76,std::to_wstring(index+1)+L" of "+std::to_wstring(list.size()));
            child(Next,L"›",w-90,178,42,34);
            auto& f=list[index];
            field(source?L"Source folder":L"Plex folder",f.at(L"path"),218,220,0,1);
            field(L"Exclusions   ·   folders, patterns or extensions separated by ;",f.at(L"exclude"),279,220,w-470);
            if (source) toggle(L"Monitor this folder",f.at(L"monitor"),w-235,304,187);
        }
        box(220,353,w-268,1,Edge);
        label(220,361,w-270,L"Processing destinations",Bold);
        int col=(w-292)/2;
        int i=0;
        for (Text k:{L"TV",L"Movie",L"Encode",L"Quarantine"}) {
            field(k+L" Destination",draft.values.at(k),393+(i/2)*72,220+(i%2)*(col+24),col,1);
            ++i;
        }
        label(220,539,w-270,L"TV and Movie hold staged inputs. Encode holds outputs. Quarantine protects originals.",Body,Muted);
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
            if (!roots().empty()) {
                auto& f=roots().at(index);
                hint(323,Text(source?L"Source   /   ":L"Plex   /   ")+f.at(L"path"));
                field(L"Incremental scan interval (minutes)",f.at(L"minutes"),360,220,col);
                hint(434,L"0 disables the schedule. Use 1440 for daily or 10080 for weekly.");
            } else hint(336,L"Add a folder in Locations to configure its scan interval.");
            hint(501,L"Choose the folder in Locations. Monitoring and scheduled scans are inactive.");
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
            int y=169;
            for (Text k:{L"HandBrakeCLI",L"FFmpeg",L"FFprobe"}) {
                field(k+L" executable",v.at(k),y,220,0,2);
                y+=60;
            }
            pair(351,L"720p preset",L"720p",L"1080p preset",L"1080p");
            pair(414,L"720p subtitle preset",L"720p-Subs",L"1080p subtitle preset",L"1080p-Subs");
            field(L"Concurrent encodes",v.at(L"jobs"),487,220,third);
            toggle(L"Hardware acceleration",v.at(L"hardware"),240+third,513,third);
            child(Detect,L"Find missing tools",260+2*third,513,third,35);
            break;
        }
        case Services: {
            label(220,180,w-268,L"Environment variables   /   Presence only",Bold);
            int y=220;
            for (auto key:{L"TMDB_API_KEY",L"TVDB_API_KEY",L"PLEX_URL",L"PLEX_TOKEN",L"OPENROUTER_API_KEY"}) {
                label(220,y,270,key);
                label(505,y,145,present(key)?L"Present":L"Missing",Bold);
                label(664,y,w-712,L"Not connected",Body,Muted);
                y+=33;
            }
            toggle(L"OpenRouter assistance",v.at(L"router"),220,397,245);
            pair(446,L"Model identifier",L"model",L"Monthly limit (whole USD)",L"budget");
            hint(524,L"No connection tests or spending in Phase 1. Credentials stay in the environment.");
            break;
        }
        case Recovery:
            field(L"Data Folder   ·   changes take effect on restart",v.at(L"data"),178,220,0,1);
            field(L"Automatic backup folder   ·   blank uses Backups inside the Data Folder",v.at(L"backup"),265,220,0,1);
            hint(356,L"No database is created or moved in Phase 1.");
            label(220,417,w-268,L"Settings file",Bold);
            {
                auto edit=child(490,config.wstring(),220,454,w-268,29,true);
                SendMessageW(edit,EM_SETREADONLY,TRUE,0);
            }
            hint(507,L"Exports contain private folder names. Keep them outside public repositories.");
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
        scale=std::min({GetDpiForWindow(hwnd)/96.,client.right/1060.,client.bottom/695.});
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
        box(0,0,174,h,Rail);
        label(20,9,148,L"MOP",Heading,RailInk,42);
        for (int i=0;i<8;++i) child(Overview+i,nav[i],0,i==7?h-85:72+i*49,174,45);
        bool dry=saved.on(L"dry");
        box(174,0,w-174,50,dry?Tint:Amber);
        label(198,10,140,dry?L"✓   DRY RUN":L"⚠   LIVE MODE",Bold,dry?Ink:Warning);
        label(342,10,w-570,dry?L"Media stays unchanged. Settings can be saved.":L"Live mode permits changes. Processing is inactive in Phase 1.",Body,dry?Ink:Warning);
        child(Dry,dry?L"Review live mode":L"Switch to Dry Run",w-206,8,178,34);
        if (page==Preferences) settings();
        else if (page==Overview) overview();
        else {
            label(208,79,w-250,nav[page-Overview],Heading,Ink,42);
            box(208,152,w-240,138);
            label(234,176,w-300,L"This workspace is planned for a later phase.",Bold);
            label(234,219,w-300,L"You can configure preferences in Settings. No media operations are available.",Body,Muted);
        }
        box(174,h-36,w-174,36,Surface);
        label(196,h-33,w-450,L"Idle     /     No active jobs     /     Locations unchecked",Body,Muted);
        label(w-200,h-33,185,L"Phase 1   ·   Foundation",Body,Muted);
        building=false;
        auto next=GetDlgItem(hwnd,focus?focus:page);
        if (next) {
            SetFocus(next);
            if (bindings.count(focus) && bindings.at(focus).value && !bindings.at(focus).toggle)
                SendMessageW(next,EM_SETSEL,start,end);
        }
        RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
    }
    bool ask(Text message) {
        return MessageBoxW(hwnd,message.c_str(),title,MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES;
    }
    void warn(Text message) {
        MessageBoxW(hwnd,message.c_str(),title,MB_OK|MB_ICONWARNING);
    }
    bool discard() {
        return saved==draft || ask(L"Discard unsaved settings?");
    }
    bool persist(const Settings& next) {
        auto issue=validate(next);
        if (!issue.empty()) { warn(issue); return false; }
        if (saved.on(L"dry") && !next.on(L"dry") &&
            !ask(L"Disable Dry Run? Live mode permits filesystem changes, including moves and automatic deletion. This choice persists across restarts. Phase 1 has no media operations.")) return false;
        try {
            fs::create_directories(config.parent_path());
            if (fs::exists(config) && !(load(config)==saved)) {
                warn(L"Settings changed outside this window. Restart before saving.");
                return false;
            }
            save(config,next,fs::exists(config));
            saved=next;
            notice=L"Settings saved";
            return true;
        } catch (...) {
            warn(L"Could not save settings. Check file permissions and available space. Existing settings were preserved.");
            return false;
        }
    }
    void transfer(bool importing) {
        wchar_t name[32768]{};
        OPENFILENAMEW dlg{sizeof(dlg)};
        dlg.hwndOwner=hwnd;
        dlg.lpstrFilter=L"MOP settings\0*.settings\0";
        dlg.lpstrFile=name;
        dlg.nMaxFile=32768;
        dlg.lpstrDefExt=L"settings";
        dlg.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_DONTADDTORECENT|(importing?OFN_FILEMUSTEXIST:0);
        if (importing) {
            if (!discard() || !GetOpenFileNameW(&dlg)) return;
            auto candidate=load(name);
            if (!ask(L"Preview imported preferences? Check all folders and executable paths before saving. Your current Dry Run mode will be preserved.")) return;
            candidate.values.at(L"dry")=saved.values.at(L"dry");
            draft=std::move(candidate);
            index=0;
            notice=L"Imported for review. Save to apply.";
        } else {
            if (!GetSaveFileNameW(&dlg)) return;
            if (upperExtension(name)!=L".SETTINGS" || identityConfig(name)) {
                warn(L"Choose a new .settings file separate from startup settings.");
                return;
            }
            save(name,draft,false);
            notice=L"Settings exported";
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
        for (const auto& [id,b] : bindings)
            if (b.value && !b.toggle) *b.value=caption(GetDlgItem(hwnd,id));
    }
    void command(int id,int code,HWND control) {
        if (building) return;
        if (code==BN_CLICKED) collect();
        if (id>=FirstField && bindings.count(id)) {
            auto b=bindings.at(id);
            if ((b.edit || b.toggle) && code!=BN_CLICKED) return;
            if (b.edit) {
                auto result=browse(hwnd,b.file);
                if (!result.empty()) SetDlgItemTextW(hwnd,b.edit,result.c_str());
            } else if (b.toggle) {
                *b.value=*b.value==L"1"?L"0":L"1";
                notice.clear();
                refresh();
            } else if (code==EN_CHANGE) {
                *b.value=caption(control);
                notice.clear();
                labels.at(noticeIndex).text=saved==draft?L"Saved preferences":L"Unsaved changes";
                InvalidateRect(hwnd,&labels.at(noticeIndex).rect,FALSE);
            }
            return;
        }
        if (code!=BN_CLICKED) return;
        notice.clear();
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
        case Sources: case Plex: source=id==Sources; index=0; break;
        case Global: case Hosts: hostView=id==Hosts; break;
        case Add:
            if (tab==Limits) {
                hostIndex=draft.hosts.size();
                draft.hosts.push_back(hostDefaults());
            } else {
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
            catch (...) { warn(L"Could not transfer settings. Use a valid MOP file for import or a new filename for export."); }
            break;
        case Dry: {
            auto next=saved;
            next.values.at(L"dry")=saved.on(L"dry")?L"0":L"1";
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
            if (ask(L"Change the Windows sign-in setting for this executable now?") && !changeStartup())
                warn(L"Could not change startup. An existing entry for a different executable will be preserved.");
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
        tray.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
        wcscpy_s(tray.szTip,L"MOP — Idle");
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
        AppendMenuW(menu,MF_STRING,ShowWindowItem,L"Open MOP — Idle");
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
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: self->paint(); return 0;
    case WM_DRAWITEM: self->buttonPaint(*reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
    case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC:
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
        self->collect();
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
    app.config=configPath(executable().parent_path(),appData());
    app.saved=fs::exists(app.config)?load(app.config):defaults(true);
    app.draft=app.saved;
    Text key=instanceName(app.saved.values.at(L"data"));
    HANDLE lock=CreateMutexW(nullptr,FALSE,key.c_str());
    if (!lock) return 1;
    if (GetLastError()==ERROR_ALREADY_EXISTS) {
        for (HWND other=nullptr;(other=FindWindowExW(nullptr,other,windowClass,nullptr));) {
            if (GetPropW(other,key.c_str())) { PostMessageW(other,WM_APP+2,0,0); break; }
        }
        CloseHandle(lock);
        return 0;
    }
    WNDCLASSW wc{};
    wc.lpfnWndProc=dispatch;
    wc.hInstance=instance;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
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
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0)>0) {
        if (msg.message==WM_KEYDOWN && (GetKeyState(VK_CONTROL)&0x8000)) {
            if (msg.wParam=='S' && app.page==Preferences) { app.command(Apply,0,nullptr); continue; }
            if (msg.wParam==VK_OEM_COMMA) { app.command(Preferences,0,nullptr); continue; }
        }
        if (!IsDialogMessageW(hwnd,&msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    CloseHandle(lock);
    return 0;
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 1;
    int result=1;
    try { result=run(instance,show); }
    catch (...) {
        MessageBoxW(nullptr,L"Unable to load MOP settings. Check the saved file and permissions. No settings were reset.",title,MB_ICONERROR);
    }
    CoUninitialize();
    return result;
}
