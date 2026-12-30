#include "sandbox_queue.h"
using namespace sandbox;
template<class Test> void waitFor(Queue& q,Test test) {
    auto end=GetTickCount64()+60000;
    while (!test()) {
        REQUIRE(GetTickCount64()<end);
        q.tick();
        Sleep(20);
    }
}
void prepare(Queue& q) {
    q.add();
    waitFor(q,[&]{return q.workers.empty();});
    REQUIRE(q.jobs.back().state==Review);
}
int testDesktop();
void recoveryTests(const Text& dir) {
    {
        Queue q(dir);
        q.mode(false);
        prepare(q);prepare(q);
        for (auto& job:q.jobs) q.approve(job);
        q.tick();
        q.toggle(q.jobs.front());
        REQUIRE(!q.paused && q.jobs.front().state==Stopped);
    }
    {
        Queue q(dir);
        REQUIRE(!q.paused && q.jobs.front().state==Held);
        q.tick();
        REQUIRE(q.jobs[1].state==Running && !q.workers.count(q.jobs.front().id));
        q.limit=2;
        q.toggle(q.jobs.front());
        q.tick();
        REQUIRE(q.reserved==2 && q.jobs.front().attempts==2);
        // Enough space for either worker individually, but not for both.
        q.spaceSlots=1;
        q.paused=true;
        for (auto& w:q.workers) w.second->result.wait();
        q.tick();
        REQUIRE(q.reserved==0 && q.jobs[0].state==Waiting && q.jobs[1].state==Waiting);
        q.spaceSlots=2;
        q.paused=false;
        q.holdProbes=true;
        q.tick();
        waitFor(q,[&]{
            REQUIRE(q.workers.size()==2);
            for (auto& w:q.workers) if (!w.second->frozen) return false;
            return true;
        });
        // The last durable checkpoint has two approved running jobs.
        // Force SQLite to reject the Dry Run write while probes are held.
        q.store.sql("PRAGMA query_only=ON");
        bool rejected=false;
        try {q.mode(true);} catch (const std::exception&) {rejected=true;}
        REQUIRE(rejected && q.dry && q.workers.empty() && !fs::exists(q.root/L"execution.permit"));
        for (auto& job:q.jobs) REQUIRE(job.state==Review);
    }
    {
        Queue q(dir);
        REQUIRE(q.dry);
        q.mode(false);q.tick();
        REQUIRE(q.workers.empty());
        for (auto& job:q.jobs) {
            REQUIRE(job.state==Review && fs::exists(q.input(job)) && !fs::exists(q.target(job)));
            q.approve(job);
        }
        q.tick();
        waitFor(q,[&]{return q.workers.empty();});
        REQUIRE(q.complete());
        auto& first=q.jobs.front();
        REQUIRE(!q.quarantine(first,false) && q.quarantine(first,true));
        REQUIRE(!fs::exists(q.input(first)) && q.vault.held(first.id));
        // A sharing violation is not evidence of a changed output.
        Handle lock{CreateFileW(q.target(first).c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr)};
        REQUIRE(lock.h!=INVALID_HANDLE_VALUE);
        q.armed=true;q.countdown(100,false);
        REQUIRE(!q.armed && first.state==AwaitingOutput && q.vault.held(first.id) && !fs::exists(q.input(first)));
    }
    {
        Queue q(dir);
        auto& first=q.jobs.front();
        REQUIRE(first.state==Verified && q.vault.held(first.id));
        auto held=q.vault.list(first.id).at(0);
        held.target=held.stage;
        q.vault.folders(held.path,false);
        q.vault.record(held,L"Restoring");
        q.vault.move(held.path,held.target,held.stamp);
        // Stop before the quarantine journal confirms the rename.
    }
    {
        Queue q(dir);
        auto& first=q.jobs.front();
        REQUIRE(!q.vault.held(first.id) && first.evidence==q.evidence(first));
        REQUIRE(q.quarantine(first,true));
        // Stop after committing the journal, before updating the queue.
        REQUIRE(q.vault.restore(first.id,true,true,false,true));
    }
    {
        Queue q(dir);
        auto& first=q.jobs.front();
        REQUIRE(!q.vault.held(first.id) && first.evidence==q.evidence(first));
        REQUIRE(q.quarantine(first,true));
        auto output=q.target(first);
        auto missing=output.parent_path()/L"held.mp4";
        q.tree.destination(missing);
        REQUIRE(MoveFileW(output.c_str(),missing.c_str()));
        REQUIRE(!q.checkOutput(first) && first.state==AwaitingOutput && q.vault.held(first.id));
        REQUIRE(MoveFileW(missing.c_str(),output.c_str()));
        q.nextOutputCheck=0;q.tick();
        REQUIRE(first.state==Verified && q.vault.held(first.id));
        REQUIRE(q.restoreOriginal(first,false) && q.quarantine(first,true));
        std::ofstream(q.target(first),std::ios::app|std::ios::binary)<<"invalid";
        q.armed=true;q.countdown(100,false);
        REQUIRE(!q.armed && first.state==Failed && !q.vault.held(first.id) && fs::exists(q.input(first)));
        q.pendingErrors.clear();
        for (auto& job:q.jobs) q.fail(job,L"Verification failed");
        q.event(L"Later success");
        for (auto& job:q.jobs) REQUIRE(q.notice.find(job.title())!=Text::npos);
        REQUIRE(q.notice.size()<256);
    }
}
struct Screen {
    PROCESS_INFORMATION process{};
    HWND window{};
    ~Screen() {
        if (process.hProcess) {
            if (WaitForSingleObject(process.hProcess,0)==WAIT_TIMEOUT) TerminateProcess(process.hProcess,1);
            CloseHandle(process.hProcess);CloseHandle(process.hThread);
        }
    }
    HWND find(const wchar_t* name,int control) {
        for (int i=0;i<600;++i) {
            for (HWND h=nullptr;(h=FindWindowExW(nullptr,h,name,nullptr));) {
                DWORD pid=0;GetWindowThreadProcessId(h,&pid);
                if (pid==process.dwProcessId && GetDlgItem(h,control) && IsWindowVisible(h)) return h;
            }
            Sleep(30);
        }
        throw std::runtime_error("Missing sandbox window control "+std::to_string(control));
    }
    void answer(int control,int choice) {
        auto prompt=find(L"#32770",control);
        REQUIRE(GetDlgItem(prompt,choice) && PostMessageW(prompt,WM_COMMAND,choice,0));
        for (int i=0;i<200 && IsWindow(prompt);++i) Sleep(20);
        REQUIRE(!IsWindow(prompt));
    }
    void click(int id,bool confirm=false) {
        window=find(L"MOP.Sandbox",id);
        REQUIRE(PostMessageW(window,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),LPARAM(GetDlgItem(window,id))));
        if (confirm) answer(1001,IDYES);
    }
    void exercise() {
        auto started=GetTickCount64();
        STARTUPINFOW si{sizeof(si)};
        auto cmd=quote(executable().wstring())+L" --test-window";
        REQUIRE(CreateProcessW(nullptr,cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&process));
        window=find(L"MOP.Sandbox",700);
        REQUIRE(!GetDlgItem(window,702) && !GetDlgItem(window,710));
        click(700,true);
        click(702);
        find(L"MOP.Sandbox",710);
        click(701);
        Sleep(250);
        click(710,true);
        Sleep(300);
        REQUIRE(!GetDlgItem(window,720) && !GetDlgItem(window,710));
        click(701);
        find(L"MOP.Sandbox",750);
        click(760,true);
        find(L"MOP.Sandbox",770);
        REQUIRE(!GetDlgItem(window,740));
        FixtureTree tree(fs::current_path());
        fs::path root;
        auto prefix=L"Screen-"+std::to_wstring(process.dwProcessId)+L"-";
        for (auto& d:fs::directory_iterator(fs::current_path())) {
            auto name=d.path().filename().wstring();
            if (name.rfind(prefix,0)!=0) continue;
            auto tick=std::stoull(name.substr(prefix.size()));
            if (tick<started || tick>GetTickCount64()) continue;
            REQUIRE(root.empty() && name==prefix+std::to_wstring(tick));
            root=d.path();
        }
        REQUIRE(!root.empty());
        tree.reopen(root);tree.reopen(root/L"Movie");
        auto path=root/L"Movie"/L"Harbor 1.mkv";
        auto conflict=[&] {
            tree.destination(path);
            Handle temporary{CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,
                FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr)};
            REQUIRE(temporary.h!=INVALID_HANDLE_VALUE);
            click(770,true);
            SendMessageW(window,WM_NULL,0,0);
            REQUIRE(find(L"MOP.Sandbox",770)==window);
            click(770);answer(IDCANCEL,IDCANCEL);
            // Closing the prompt can precede rebuilding the parent controls.
            REQUIRE(find(L"MOP.Sandbox",770)==window);
        };
        conflict();
        click(770);answer(IDCANCEL,IDYES);answer(1001,IDYES);
        find(L"MOP.Sandbox",740);
        REQUIRE(fs::exists(path));
        click(760,true);
        find(L"MOP.Sandbox",770);
        conflict();
        click(770);answer(IDCANCEL,IDNO);answer(1001,IDYES);
        find(L"MOP.Sandbox",740);
        REQUIRE(!fs::exists(path) && fs::exists(root/L"Alternative"/path.filename()));
        click(700);
        Sleep(300);
        REQUIRE(!GetDlgItem(window,702));
        PostMessageW(window,WM_CLOSE,0,0);
        DWORD code=1;
        REQUIRE(WaitForSingleObject(process.hProcess,5000)==WAIT_OBJECT_0 &&
                GetExitCodeProcess(process.hProcess,&code) && code==0);
    }
};
int wmain(int argc,wchar_t** argv) try {
    if (argc==2 && Text(argv[1])==L"--test-window") return testDesktop();
    REQUIRE(argc==1);
    Screen{}.exercise();
    Text dir=L"TestQueue-"+std::to_wstring(GetTickCount64());
    recoveryTests(dir+L"-recovery");
    Text original;
    {
        Queue q(dir);
        REQUIRE(q.dry && !q.armed && q.limit==1);
        bool denied=false;
        try {q.add();} catch (...) {denied=true;}
        REQUIRE(denied && !fs::exists(q.stage));
        q.mode(false);
        prepare(q);
        prepare(q);
        q.priority(1,false);
        original=fingerprint(q.input(q.jobs[0])).digest;
        q.paused=true;
        for(auto& j:q.jobs) q.approve(j);
        q.tick();
        REQUIRE(q.workers.empty());
    }
    {
        Queue q(dir);
        REQUIRE(q.paused && q.jobs.at(0).id==2);
        q.paused=false;q.full=true;q.tick();
        REQUIRE(q.jobs[0].state==Waiting && q.workers.empty());
        q.full=false;q.tick();
        auto& job=q.jobs[0];
        auto& c=*q.workers.at(job.id);
        waitFor(q,[&]{REQUIRE(q.workers.count(job.id));return c.percent>=15;});
        q.toggle(job);
        waitFor(q,[&]{REQUIRE(q.workers.count(job.id));return c.frozen.load();});
        Sleep(200);
        REQUIRE(c.frozen && job.state==Stopped);
        q.toggle(job);
        waitFor(q,[&]{REQUIRE(q.workers.count(job.id));return !c.frozen;});
        REQUIRE(job.state==Running);
        // Interrupted before publication.
    }
    {
        Queue q(dir);
        REQUIRE(q.jobs[0].state==Ready && !q.paused);
        q.tick();
        REQUIRE(q.jobs[0].attempts==2);
        q.paused=true;q.save();
        waitFor(q,[&]{return q.workers.empty();});
        REQUIRE(q.jobs[0].state==Verified && q.jobs[1].state==Waiting);
        REQUIRE(fingerprint(q.input(q.jobs[0])).digest==original);
        q.paused=false;q.tick();
        waitFor(q,[&]{
            REQUIRE(q.workers.count(q.jobs[1].id));
            return q.workers.at(q.jobs[1].id)->percent>=15;
        });
        Sleep(75);
        q.mode(true);
        REQUIRE(q.jobs[1].state==Review && q.workers.empty() && !fs::exists(q.target(q.jobs[1])));
        q.mode(false);q.tick();REQUIRE(q.workers.empty());
        prepare(q);
        q.approve(q.jobs[1]);q.approve(q.jobs[2]);
        q.corruptNext=true;q.tick();
        // The corrupt output has already failed verification when space runs low.
        q.workers.at(q.jobs[1].id)->result.wait();
        q.full=true;q.tick();
        REQUIRE(q.jobs[1].state==Failed && q.jobs[1].issue.find(L"Verification")!=Text::npos);
        q.full=false;q.tick();
        waitFor(q,[&]{return q.workers.empty();});
        REQUIRE(q.jobs[1].state==Failed && q.jobs[2].state==Verified);
        REQUIRE(!fs::exists(q.target(q.jobs[1])) && q.evidence(q.jobs[1])==q.jobs[1].evidence);
        q.armed=true;q.countdown(100,false);REQUIRE(!q.deadline);
        q.approve(q.jobs[1]);q.tick();
        waitFor(q,[&]{return q.workers.empty();});
        REQUIRE(q.complete());
        q.countdown(100,true);REQUIRE(!q.deadline);
        q.countdown(200,false);REQUIRE(q.deadline==60200);
        q.armed=false;q.countdown(60300,false);REQUIRE(!q.simulated);
        q.armed=true;q.countdown(60400,false);q.countdown(120400,false);
        REQUIRE(!q.armed && q.simulated);
        // Crash after the final rename but before the verified checkpoint.
        q.jobs[0].state=Publishing;
        q.save();
    }
    {
        Queue q(dir);
        REQUIRE(q.complete() && !q.armed && q.verified(q.jobs.front()));
        q.armed=true;q.countdown(100,false);
        REQUIRE(q.deadline==60100);
        std::ofstream(q.target(q.jobs.front()),std::ios::app|std::ios::binary)<<"changed";
        q.countdown(60100,false);
        REQUIRE(!q.simulated && !q.armed && q.jobs.front().state==Failed);
        while (!q.jobs.empty()) q.priority(0,true);
        q.limit=2;
        q.add();q.add();
        REQUIRE(q.workers.size()==2);
        waitFor(q,[&]{return q.workers.empty();});
        for (auto& j:q.jobs) q.approve(j);
        q.tick();
        REQUIRE(q.workers.size()==2);
        waitFor(q,[&]{return q.workers.empty();});
        REQUIRE(q.complete());
        while (!q.jobs.empty()) q.priority(0,true);
        prepare(q);
        q.approve(q.jobs.front());
        auto& j=q.jobs.front();
        std::ofstream(q.preset(j),std::ios::app)<<" ";
        q.tick();waitFor(q,[&]{return q.workers.empty();});
        REQUIRE(j.state==Failed && !fs::exists(q.target(j)));
        q.priority(0,true);
        prepare(q);
        auto& collision=q.jobs.front();
        q.approve(collision);
        std::ofstream(q.target(collision))<<"occupied";
        q.tick();
        REQUIRE(collision.state==Failed && fs::file_size(q.target(collision))==8);
        q.priority(0,true);
        prepare(q);
        auto& changed=q.jobs.front();
        q.approve(changed);
        auto source=q.input(changed);
        fs::last_write_time(source,fs::last_write_time(source)-std::chrono::hours(1));
        q.tick();waitFor(q,[&]{return q.workers.empty();});
        REQUIRE(changed.state==Failed && !fs::exists(q.target(changed)) && fs::exists(source));
        q.mode(true);
    }
    std::cout<<"Verified isolated queue, pause, interruption, approvals, recovery and simulated shutdown\n";
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
