#include "playback.h"
#include <algorithm>
#include <future>
#include <memory>
#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <mmsystem.h>

namespace mop {
void Timeline::seek(int side,long long ms) {
    if (!length[side]) return;
    if (!linked || !length[1]) {
        at[side]=std::clamp(ms,0LL,length[side]-1);
        return;
    }
    auto low=std::max(0LL,-offset);
    auto high=std::min(length[0],length[1]-offset)-1;
    at[0]=std::clamp(ms-(side?offset:0),low,high);
    at[1]=at[0]+offset;
}
void Timeline::align(long long shift) {
    if (!length[1]) return;
    linked=true;
    offset=std::clamp(shift,1-length[0],length[1]-1);
    seek(0,at[0]);
}
long long Timeline::remaining() const {
    auto left=length[0]-at[0];
    return length[1]?std::min(left,length[1]-at[1]):left;
}
bool openVideo(HWND owner,const Copy& c,const Settings& settings,bool folder) {
    if (!currentVideo(c)) return false;
    if (folder) {
        PIDLIST_ABSOLUTE id=ILCreateFromPathW(c.path.c_str());
        if (!id) return false;
        auto result=SHOpenFolderAndSelectItems(id,0,nullptr,0);
        CoTaskMemFree(id);
        return SUCCEEDED(result);
    }
    auto app=settings.values.at(L"player");
    if (!app.empty() && toolStatus(app)!=L"Available") return false;
    Text args=L"\""+c.path+L"\"";
    SHELLEXECUTEINFOW open{};
    open.cbSize=sizeof(open);open.hwnd=owner;
    open.fMask=SEE_MASK_FLAG_NO_UI|SEE_MASK_NOASYNC;
    open.lpVerb=L"open";open.nShow=SW_SHOWNORMAL;
    open.lpFile=app.empty()?c.path.c_str():app.c_str();
    open.lpParameters=app.empty()?nullptr:args.c_str();
    return ShellExecuteExW(&open)!=FALSE;
}

namespace {
enum Control {
    Play=1000,Back,Forward,Link,Minus,Plus,Listen,Early,Middle,Late,Reset,Close,
    PreferA,PreferB,SeekA,SeekB,DetailsA,DetailsB,ExternalA,ExternalB,FolderA,FolderB
};
Text stamp(long long ms) {
    wchar_t value[32]{};
    swprintf_s(value,L"%02lld:%02lld:%02lld.%03lld",ms/3600000,ms/60000%60,ms/1000%60,ms%1000);
    return value;
}
struct Audio {
    HWAVEOUT device{};
    WAVEHDR header{};
    void stop() {
        if (device && header.lpData) {
            waveOutReset(device);
            waveOutUnprepareHeader(device,&header,sizeof(header));
            header={};
        }
    }
    bool start(std::string& data) {
        if (data.empty()) return false;
        WAVEFORMATEX format{WAVE_FORMAT_PCM,2,48000,192000,4,16,0};
        if (!device && waveOutOpen(&device,WAVE_MAPPER,&format,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR)
            return false;
        header.lpData=data.data();header.dwBufferLength=DWORD(data.size());
        return waveOutPrepareHeader(device,&header,sizeof(header))==MMSYSERR_NOERROR &&
               waveOutWrite(device,&header,sizeof(header))==MMSYSERR_NOERROR;
    }
    ~Audio(){stop();if (device) waveOutClose(device);}
};
struct Batch {
    Timeline line;
    Clip info[2];
    Segment data[2];
    int duration=0;
    Text error;
};

struct Viewer {
    HWND hwnd{};
    HFONT font{};
    HBRUSH background{};
    COLORREF paper{},ink{},accent{};
    Settings settings;
    Comparison pair;
    std::function<bool(PairChoice)> choose;
    int sides=1,active=0;
    Timeline line;
    Batch display;
    Audio sound;
    bool playing=false,closing=false,loaded=false,queued=false,draining=false;
    bool validPictures=false,dragging=false;
    void pictures(bool valid) {
        validPictures=valid;
        for (int i=0;i<sides;++i)
            if (auto button=GetDlgItem(hwnd,PreferA+i)) EnableWindow(button,valid);
    }
    int step=0;
    ULONGLONG started=0;
    std::future<Batch> job;
    std::shared_ptr<std::atomic<bool>> cancel;
    Text status=L"Checking media…";
    const Copy& copy(int side) const {return side?pair.b:pair.a;}
    ~Viewer() {
        if (cancel) *cancel=true;
        if (job.valid()) job.wait();
        DeleteObject(font);DeleteObject(background);
    }
    void launch(Timeline target,bool initial,int advance=0) {
        auto flag=std::make_shared<std::atomic<bool>>(false);
        cancel=flag;
        job=std::async(std::launch::async,[flag,target,initial,advance,selected=active,run=playing,
                                        clips=pair,s=settings,n=sides,first=display.info[0],second=display.info[1]]() mutable {
            Canceled stop=[flag]{return flag->load();};
            Batch batch;
            batch.info[0]=std::move(first); batch.info[1]=std::move(second);
            auto get=[&](int i)->const Copy& {return i?clips.b:clips.a;};
            for (int i=0;initial && i<n;++i) {
                batch.info[i]=probeVideo(get(i),s,stop);
                target.length[i]=batch.info[i].duration;
                if (!target.length[i]) {
                    batch.error=L"Cannot inspect this video. Check FFprobe, the inventory and file availability.";
                    return batch;
                }
            }
            if (initial) target.seek(0,target.remaining()/10);
            if (advance) target.seek(selected,stepVideo(get(selected),s,target.at[selected],advance>0,stop,&batch.info[selected]));
            batch.line=target;
            batch.duration=run?int(std::min(1000LL,target.remaining())):0;
            auto read=[&](int i) {
                return decode(get(i),s,target.at[i],batch.duration,target.audio==i,stop,&batch.info[i]);
            };
            std::future<Segment> other;
            if (n==2) other=std::async(std::launch::async,read,1);
            batch.data[0]=read(0);
            if (n==2) batch.data[1]=other.get();
            for (int i=0;i<n;++i) if (batch.data[i].frames.empty())
                batch.error=L"Cannot decode this position. Check FFmpeg or rescan if the file changed.";
            return batch;
        });
    }
    void request(int advance=0) {
        sound.stop();
        if (cancel) *cancel=true;
        pictures(false);
        step=advance;
        queued=true;draining=false;started=0;
        status=L"Loading frames…";
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    void captions() {
        SetDlgItemTextW(hwnd,Play,playing?L"Pause":L"Play");
        SetDlgItemTextW(hwnd,Link,line.linked?L"Unlink":L"Link");
        SetDlgItemTextW(hwnd,Listen,line.audio<0?L"Muted":line.audio?L"Audio B":L"Audio A");
        for (int i=0;i<sides;++i) {
            auto ms=line.at[i];
            if (line.length[i]) SendDlgItemMessageW(hwnd,SeekA+i,TBM_SETPOS,TRUE,LPARAM(ms*100000/line.length[i]));
        }
    }
    void tick() {
        bool ready=job.valid() && job.wait_for(std::chrono::seconds(0))==std::future_status::ready;
        if (closing) {
            if (!job.valid() || ready) DestroyWindow(hwnd);
            return;
        }
        if (dragging) return;
        if (queued) {
            if (job.valid() && !ready) return;
            if (ready) job.get();
            queued=false;
            launch(line,false,step);
            return;
        }
        if (started && playing) {
            auto elapsed=static_cast<long long>(GetTickCount64()-started);
            for (int i=0;i<sides;++i)
                line.at[i]=display.line.at[i]+std::min(elapsed,static_cast<long long>(display.duration-1));
            captions(); InvalidateRect(hwnd,nullptr,FALSE);
            if (elapsed<display.duration) return;
            sound.stop();
            started=0;
            if (draining) {
                playing=false; status=L"End of shared range";captions();return;
            }
            if (!ready) status=L"Buffering…";
        }
        if (!ready) return;
        auto batch=job.get();
        if (!batch.error.empty()) {
            pictures(false);
            status=batch.error;playing=false;captions();InvalidateRect(hwnd,nullptr,FALSE);return;
        }
        if (!loaded) {
            loaded=true;
            for (int i=0;i<sides;++i) {
                Text details=batch.info[i].tracks+L" · "+std::to_wstring(copy(i).bytes)+L" bytes";
                SetDlgItemTextW(hwnd,DetailsA+i,details.c_str());
            }
        }
        pictures(true);
        line=batch.line;display=std::move(batch);
        status=playing?L"Playing":L"Paused";
        if (playing) {
            if (line.audio>=0 && !sound.start(display.data[line.audio].pcm)) status=L"Playing · audio unavailable";
            started=GetTickCount64();
            draining=line.remaining()<=display.duration;
            if (!draining) {
                auto next=line;
                for (int i=0;i<sides;++i) next.at[i]+=display.duration;
                launch(next,false);
            }
        }
        captions();InvalidateRect(hwnd,nullptr,FALSE);
    }
    void action(int id) {
        if (closing) return;
        if (id==Close) {SendMessageW(hwnd,WM_CLOSE,0,0);return;}
        if (id>=ExternalA && id<=FolderB) {
            if (!openVideo(hwnd,copy(id==ExternalB || id==FolderB),settings,id>=FolderA))
                status=L"Cannot open. Check the file, application path and Windows association.";
            InvalidateRect(hwnd,nullptr,FALSE);return;
        }
        if (!loaded) return;
        if (id==PreferA || id==PreferB) {
            if (!validPictures) return;
            if (choose && currentVideo(pair.a) && currentVideo(pair.b) &&
                choose(id==PreferA?PairChoice::KeepA:PairChoice::KeepB)) {
                PostMessageW(hwnd,WM_CLOSE,0,0);
            } else {status=L"Decision unavailable. Check the files and reopen Compare.";InvalidateRect(hwnd,nullptr,FALSE);}
            return;
        }
        int advance=0;
        switch (id) {
        case Play: playing=!playing; break;
        case Back:case Forward:
            if (playing && started && validPictures) {
                auto elapsed=line.at[active]-display.line.at[active];
                auto frame=elapsed*previewRate/1000;
                line.seek(active,display.line.at[active]+frame*1000/previewRate);
            }
            playing=false; advance=id==Forward?1:-1;break;
        case Link: if (line.linked) line.linked=false;else line.align(line.at[1]-line.at[0]); break;
        case Minus:case Plus:case Reset:
            line.align(id==Reset?0:line.offset+(id==Plus?500:-500));break;
        case Listen: line.audio=line.audio+1>=sides?-1:line.audio+1;break;
        case Early:case Middle:case Late:
            playing=false;
            line.seek(active,line.length[active]*(id==Early?10:id==Middle?50:90)/100);
            break;
        default:return;
        }
        captions();request(advance);
    }
    RECT rect(int x,int y,int w,int h) const {
        RECT r{};GetClientRect(hwnd,&r);
        return {x*r.right/1000,y*r.bottom/640,(x+w)*r.right/1000,(y+h)*r.bottom/640};
    }
    void control(int id,const wchar_t* name,int x,int y,int w,int h,const wchar_t* cls=L"BUTTON",DWORD style=0) {
        auto r=rect(x,y,w,h);
        auto child=CreateWindowExW(0,cls,name,WS_VISIBLE|WS_CHILD|WS_TABSTOP|style,
            r.left,r.top,r.right-r.left,r.bottom-r.top,hwnd,HMENU(INT_PTR(id)),nullptr,nullptr);
        SendMessageW(child,WM_SETFONT,WPARAM(font),TRUE);
    }
    void setup() {
        HIGHCONTRASTW hc{sizeof(hc)};SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0);
        bool contrast=(hc.dwFlags&HCF_HIGHCONTRASTON)!=0;
        BOOL dark=settings.on(L"dark") && !contrast;
        DwmSetWindowAttribute(hwnd,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
        paper=contrast?GetSysColor(COLOR_WINDOW):dark?RGB(24,32,43):RGB(246,248,251);
        ink=contrast?GetSysColor(COLOR_WINDOWTEXT):dark?RGB(241,245,250):RGB(23,32,51);
        accent=contrast?ink:dark?RGB(153,198,251):RGB(17,83,157);
        background=CreateSolidBrush(paper);
        font=CreateFontW(-std::max(12L,rect(0,0,1,16).bottom),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,
            DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        for (int i=0;i<sides;++i) {
            int x=20+i*488,w=sides==2?472:960;
            control(SeekA+i,L"",x,320,w,30,TRACKBAR_CLASSW,TBS_NOTICKS);
            SendDlgItemMessageW(hwnd,SeekA+i,TBM_SETRANGEMAX,TRUE,100000);
            control(DetailsA+i,L"Reading stream info…",x,355,w,28,L"EDIT",ES_AUTOHSCROLL|ES_READONLY);
            control(ExternalA+i,L"Open player",x,392,125,33);
            control(FolderA+i,L"Show in folder",x+135,392,140,33);
            if (sides==2 && choose) control(PreferA+i,i?L"Prefer B":L"Prefer A",x+w-125,392,125,33);
        }
        control(Play,L"Play",20,453,98,36);
        control(Back,L"−1 frame",128,453,105,36);
        control(Forward,L"+1 frame",243,453,105,36);
        control(Early,L"10%",363,453,70,36);
        control(Middle,L"50%",443,453,70,36);
        control(Late,L"90%",523,453,70,36);
        control(Listen,L"Audio A",610,453,115,36);
        control(Close,L"Close",875,453,105,36);
        if (sides==2) {
            control(Link,L"Unlink",20,501,98,34);
            control(Minus,L"−0.5 s",128,501,105,34);
            control(Plus,L"+0.5 s",243,501,105,34);
            control(Reset,L"Reset offset",363,501,135,34);
        }
        pictures(false);
        launch(line,true); SetTimer(hwnd,1,20,nullptr);
    }
    void paint() {
        PAINTSTRUCT ps{}; HDC dc=BeginPaint(hwnd,&ps);
        RECT area{};GetClientRect(hwnd,&area);
        auto buffer=CreateCompatibleDC(dc);
        auto bitmap=CreateCompatibleBitmap(dc,area.right,area.bottom);
        auto old=SelectObject(buffer,bitmap);
        FillRect(buffer,&area,background); SetBkMode(buffer,TRANSPARENT);
        auto before=SelectObject(buffer,font);
        auto draw=[&](RECT r,const Text& text,COLORREF color) {
            SetTextColor(buffer,color);
            DrawTextW(buffer,text.c_str(),-1,&r,DT_NOPREFIX|DT_END_ELLIPSIS|DT_SINGLELINE|DT_VCENTER);
        };
        for (int i=0;i<sides;++i) {
            int x=20+i*488,w=sides==2?472:960;
            draw(rect(x,6,w,30),Text(i?L"B   /   ":L"A   /   ")+fs::path(copy(i).path).filename().wstring(),ink);
            auto r=rect(x,40,w,245);
            FillRect(buffer,&r,HBRUSH(GetStockObject(BLACK_BRUSH)));
            auto& bytes=display.data[i].frames;
            if (validPictures && !bytes.empty()) {
                auto index=std::min(bytes.size()/pictureBytes-1,
                    size_t(std::max(0LL,line.at[i]-display.line.at[i])*previewRate/1000));
                BITMAPINFO info{};auto& header=info.bmiHeader;
                header.biSize=sizeof(header);header.biWidth=previewWidth;header.biHeight=-previewHeight;
                header.biPlanes=1;header.biBitCount=24;header.biCompression=BI_RGB;
                int height=std::min(r.bottom-r.top,(r.right-r.left)*9/16);
                int width=height*16/9;
                SetStretchBltMode(buffer,HALFTONE);
                SetBrushOrgEx(buffer,0,0,nullptr);
                StretchDIBits(buffer,(r.left+r.right-width)/2,(r.top+r.bottom-height)/2,width,height,
                    0,0,previewWidth,previewHeight,bytes.data()+index*pictureBytes,&info,DIB_RGB_COLORS,SRCCOPY);
            }
            draw(rect(x,289,w,27),stamp(validPictures && !display.duration?display.data[i].timestamp:line.at[i])+L"  /  "+stamp(line.length[i])+
                (line.audio==i?L"   ·   Audio selected":L""),accent);
        }
        if (sides==2) {
            draw(rect(515,500,465,35),line.linked?L"Linked   ·   B offset "+std::to_wstring(line.offset)+L" ms":
                Text(L"Independent   ·   Active ")+(active?L"B":L"A"),accent);
            draw(rect(20,546,960,32),recommendation(pair),ink);
        } else draw(rect(20,520,960,32),L"Choose a preview point or drag the slider. Frame controls pause playback.",ink);
        draw(rect(20,590,960,34),status,accent);
        BitBlt(dc,0,0,area.right,area.bottom,buffer,0,0,SRCCOPY);
        SelectObject(buffer,before);SelectObject(buffer,old);DeleteObject(bitmap);DeleteDC(buffer);
        EndPaint(hwnd,&ps);
    }
};
LRESULT CALLBACK viewerProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto v=reinterpret_cast<Viewer*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (msg==WM_NCCREATE) {
        v=static_cast<Viewer*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        v->hwnd=hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,LONG_PTR(v));
    }
    if (!v) return DefWindowProcW(hwnd,msg,wp,lp);
    try {
        switch (msg) {
        case WM_CREATE: v->setup();return 0;
        case WM_TIMER:v->tick();return 0;
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:v->paint();return 0;
        case WM_CTLCOLORSTATIC:
            SetTextColor(HDC(wp),v->ink);SetBkColor(HDC(wp),v->paper);return LRESULT(v->background);
        case WM_COMMAND:
            if (HIWORD(wp)==BN_CLICKED) v->action(LOWORD(wp));
            return 0;
        case WM_HSCROLL:
            if (v->loaded && lp && !v->closing) {
                v->active=GetDlgCtrlID(HWND(lp))==SeekB;
                auto pos=SendMessageW(HWND(lp),TBM_GETPOS,0,0);
                v->line.seek(v->active,pos*v->line.length[v->active]/100000);
                v->dragging=LOWORD(wp)==TB_THUMBTRACK;
                if (v->dragging) v->playing=false;
                v->request();
            }
            return 0;
        case WM_CLOSE:
            v->closing=true;v->sound.stop();
            if (v->cancel) *v->cancel=true;
            ShowWindow(hwnd,SW_HIDE);
            if (!v->job.valid()) DestroyWindow(hwnd);
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);delete v;break;
        }
    } catch (...) {
        v->pictures(false);
        v->playing=false;v->sound.stop();v->status=L"Playback interrupted. Check the external tools and reopen the preview.";
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}
HWND preview(HWND owner,const Comparison& pair,const Settings& settings,std::function<bool(PairChoice)> choose,HWND previous) {
    // Retire the old callback before opening a different selection or mode.
    wchar_t name[64]{};
    if (previous && GetWindow(previous,GW_OWNER)==owner && GetClassNameW(previous,name,64) &&
        Text(name)==L"MOP.Playback") SendMessageW(previous,WM_CLOSE,0,0);
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_BAR_CLASSES};
    InitCommonControlsEx(&init);
    WNDCLASSW cls{};cls.lpszClassName=L"MOP.Playback";cls.hInstance=GetModuleHandleW(nullptr);
    cls.lpfnWndProc=viewerProc;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if (!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return nullptr;
    MONITORINFO mi{sizeof(mi)};GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&mi);
    auto r=mi.rcWork;
    int width=std::min({int(r.right-r.left-12),int((r.bottom-r.top-54)*1000/640),MulDiv(1040,GetDpiForWindow(owner),96)});
    int height=width*640/1000+36;
    auto v=new Viewer;
    v->pair=pair;v->settings=settings;v->choose=std::move(choose);v->sides=pair.b.file?2:1;
    return CreateWindowExW(WS_EX_CONTROLPARENT,cls.lpszClassName,pair.b.file?L"MOP  ·  Compare playback":L"MOP  ·  Video preview",
        WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_VISIBLE|WS_CLIPCHILDREN,
        (r.left+r.right-width)/2,(r.top+r.bottom-height)/2,width,height,owner,nullptr,cls.hInstance,v);
}
}
