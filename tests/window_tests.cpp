#include "settings.h"
#include <iostream>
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
                if (pid==pi.dwProcessId && IsWindowVisible(h)) return h;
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
    CHECK(GetDlgItem(h,id));

    DWORD_PTR result{};
    if (!SendMessageTimeoutW(GetDlgItem(h,id),BM_CLICK,0,0,SMTO_BLOCK,2500,&result)) {
        auto pop=GetLastActivePopup(h);
        wchar_t msg[512]{};
        GetDlgItemTextW(pop,65535,msg,512);
        std::wcerr<<msg<<L"\n";
        throw std::runtime_error("Command timeout");
    }
}
int wmain(int argc,wchar_t** argv) try {
    CHECK(argc==2);
    auto dir=fs::current_path()/(L"ui-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(dir));
    auto exe=dir/L"MOP.exe";
    auto config=dir/L"MOP.settings";
    fs::copy_file(argv[1],exe);
    for (auto key:{L"TMDB_API_KEY",L"TVDB_API_KEY",L"PLEX_URL",L"PLEX_TOKEN",L"OPENROUTER_API_KEY"})
        SetEnvironmentVariableW(key,nullptr);
    Settings s=defaults();
    s.values.at(L"data")=dir.wstring()+L"\\Data";
    save(config,s,false);
    {
        Child first(exe);
        HWND h=first.find(L"MOP.Main");
        Child second(exe);
        second.wait();
        click(h,107);
        click(h,309); // Add a source
        CHECK(SendMessageW(GetDlgItem(h,500),WM_SETTEXT,0,LPARAM((dir/L"Synthetic").c_str())));
        click(h,201);
        click(h,200);
        wchar_t value[512]{};
        SendDlgItemMessageW(h,500,WM_GETTEXT,512,LPARAM(value));
        CHECK(Text(value)==(dir/L"Synthetic").wstring());
        click(h,201);
        click(h,306);
        SetWindowPos(h,nullptr,0,0,1000,700,SWP_NOMOVE|SWP_NOZORDER);
        for (int id=200;id<=208;++id) click(h,id);
        click(h,203);
        click(h,318);
        click(h,309);
        CHECK(SendDlgItemMessageW(h,500,WM_SETTEXT,0,LPARAM(L"example.invalid")));
        click(h,300);
        auto read=load(config);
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
        click(h,304);
        CHECK(load(config).on(L"dry") && load(config).on(L"dark"));
        PostMessageW(h,WM_CLOSE,0,0);
        again.wait();
    }
    CHECK(!fs::exists(dir/L"Synthetic") && !fs::exists(dir/L"Data"));
    fs::remove(exe);
    fs::remove(config);
    CHECK(fs::remove(dir));
    std::cout<<"Window checks passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<"\n";
    return 1;
}
