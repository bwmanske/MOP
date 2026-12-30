#pragma once
#ifndef MOP_SANDBOX
#error This queue is only for the isolated test build.
#endif
#include "synthetic_lab.h"
#include <winsqlite/winsqlite3.h>
#include <tlhelp32.h>
#include <atomic>
#include <future>
#include <iomanip>
#include <memory>
#include <mutex>

namespace sandbox {
using namespace synthetic;
constexpr unsigned long long reserve=10ull<<30, allowance=128ull<<20;
enum State { Preparing, Review, Ready, Waiting, Running, Stopped, Publishing, Verified, Failed, Held, AwaitingOutput };
struct SpaceWait : std::runtime_error {
    SpaceWait():std::runtime_error("Insufficient reserved space") {}
};
struct Job {
    int id=0;
    State state=Preparing;
    Text evidence, digest, issue;
    int attempts=0;
    Text title() const {return L"Harbor "+std::to_wstring(id);}
    Text name() const {return title()+L" (2020).mp4";}
    bool active() const {return state==Running || state==Stopped || state==Preparing;}
    bool resumable() const {return state==Running || state==Stopped || state==Held;}
};
struct Result {
    Text evidence,digest;
    fs::path candidate;
};
struct Control {
    std::atomic<bool> stop{false},pause{false},frozen{false};
    std::atomic<int> percent{0};
    std::future<Result> result;
    ~Control() {stop=true;if(result.valid()) result.wait();}
};

// Suspend only threads of this worker's private tool. Repeat the snapshot
// until no thread created during the first pass remains runnable.
struct Suspension {
    std::map<DWORD,HANDLE> threads;
    void pause(HANDLE child) {
        auto id=GetProcessId(child);
        REQUIRE(id && WaitForSingleObject(child,0)==WAIT_TIMEOUT);
        for (int pass=0;pass<8;++pass) {
            Handle snapshot{CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0)};
            THREADENTRY32 entry{sizeof(entry)};
            REQUIRE(snapshot.h!=INVALID_HANDLE_VALUE && Thread32First(snapshot.h,&entry));
            bool added=false;
            do {
                auto tid=entry.th32ThreadID;
                if (entry.th32OwnerProcessID!=id || threads.count(tid)) continue;
                auto handle=OpenThread(THREAD_SUSPEND_RESUME|THREAD_QUERY_INFORMATION|SYNCHRONIZE,FALSE,tid);
                if (!handle) {
                    if (GetLastError()==ERROR_INVALID_PARAMETER) continue;
                    throw std::runtime_error("Cannot pause tool");
                }
                if (GetProcessIdOfThread(handle)!=id || WaitForSingleObject(child,0)!=WAIT_TIMEOUT ||
                    SuspendThread(handle)==DWORD(-1)) {
                    bool ended=WaitForSingleObject(handle,0)==WAIT_OBJECT_0;
                    CloseHandle(handle);
                    if (ended) continue;
                    throw std::runtime_error("Pause failed");
                }
                threads.emplace(tid,handle);
                added=true;
            } while (Thread32Next(snapshot.h,&entry));
            if (!added && !threads.empty()) return;
        }
        throw std::runtime_error("Pause unavailable");
    }
    ~Suspension() {
        for (auto& t:threads) {ResumeThread(t.second);CloseHandle(t.second);}
    }
};

inline void watch(Control& c,HANDLE child,HANDLE initial,const Text& tool,const fs::path& log,
                  const std::function<void()>& checkSpace) {
    Handle group{CreateJobObjectW(nullptr,nullptr)};
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    REQUIRE(group.h && SetInformationJobObject(group.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits)));
    REQUIRE(AssignProcessToJobObject(group.h,child));
    // A pause between stages must also hold a newly created, still suspended child.
    if (c.pause) {
        c.frozen=true;
        while (c.pause && !c.stop) Sleep(20);
        c.frozen=false;
    }
    REQUIRE(!c.stop);
    checkSpace();
    REQUIRE(ResumeThread(initial)!=DWORD(-1));
    auto start=GetTickCount64();
    while (WaitForSingleObject(child,30)==WAIT_TIMEOUT) {
        REQUIRE(!c.stop);
        if (c.pause) {
            auto at=GetTickCount64();
            {
                Suspension hold;
                hold.pause(child);
                c.frozen=true;
                while (c.pause && !c.stop) Sleep(20);
                c.frozen=false;
                REQUIRE(!c.stop);
            }
            start+=GetTickCount64()-at;
        }
        checkSpace();
        REQUIRE(GetTickCount64()-start<120000);
        if (tool==L"HandBrakeCLI" && c.percent>=15) {
            std::ifstream file(log,std::ios::binary);
            if (!file) continue;
            std::string text{std::istreambuf_iterator<char>(file),{}};
            auto pos=text.rfind(" %");
            if (pos!=std::string::npos && pos>0) {
                auto space=text.rfind(' ',pos-1);
                if (space!=std::string::npos)
                    c.percent=std::max(c.percent.load(),15+std::clamp(std::atoi(text.c_str()+space+1),0,100)*65/100);
            }
        }
    }
}

struct Store {
    sqlite3* db=nullptr;
    void sql(const char* text) {REQUIRE(sqlite3_exec(db,text,nullptr,nullptr,nullptr)==SQLITE_OK);}
    void open(const fs::path& file,bool fresh) {
        for (auto suffix:{L"",L"-journal",L"-wal",L"-shm"}) {
            fs::path part=file.wstring()+suffix;
            if (GetFileAttributesW(part.c_str())!=INVALID_FILE_ATTRIBUTES)
                REQUIRE(plain(part) && fs::is_regular_file(part) && fs::hard_link_count(part)==1);
            else REQUIRE(GetLastError()==ERROR_FILE_NOT_FOUND);
        }
        REQUIRE(fresh!=fs::exists(file));
        REQUIRE(sqlite3_open_v2(file.u8string().c_str(),&db,SQLITE_OPEN_READWRITE|(fresh?SQLITE_OPEN_CREATE:0),nullptr)==SQLITE_OK);
        sqlite3_db_config(db,SQLITE_DBCONFIG_DEFENSIVE,1,nullptr);
        sqlite3_db_config(db,SQLITE_DBCONFIG_TRUSTED_SCHEMA,0,nullptr);
        if (!fresh) {
            Statement marker(db,"PRAGMA application_id");
            REQUIRE(sqlite3_step(marker.q)==SQLITE_ROW && sqlite3_column_int(marker.q,0)==140014);
        } else sql("PRAGMA application_id=140014");
        sql("PRAGMA locking_mode=EXCLUSIVE; PRAGMA synchronous=FULL; BEGIN EXCLUSIVE;"
            "CREATE TABLE IF NOT EXISTS checkpoint(id INTEGER PRIMARY KEY, data TEXT NOT NULL);"
            "CREATE TABLE IF NOT EXISTS events(at TEXT DEFAULT CURRENT_TIMESTAMP, job INTEGER, state INTEGER, detail TEXT); COMMIT;");
    }
    struct Statement {
        sqlite3_stmt* q=nullptr;
        Statement(sqlite3* db,const char* text) {REQUIRE(sqlite3_prepare_v2(db,text,-1,&q,nullptr)==SQLITE_OK);}
        ~Statement(){sqlite3_finalize(q);}
        void bind(int index,const Text& text) {REQUIRE(sqlite3_bind_text16(q,index,text.c_str(),-1,SQLITE_TRANSIENT)==SQLITE_OK);}
    };
    Text load() {
        Statement row(db,"SELECT data FROM checkpoint WHERE id=1");
        auto rc=sqlite3_step(row.q);
        if (rc==SQLITE_DONE) return {};
        REQUIRE(rc==SQLITE_ROW && sqlite3_column_bytes16(row.q,0)>0);
        return static_cast<const wchar_t*>(sqlite3_column_text16(row.q,0));
    }
    void save(const Text& text,const Job* changed) {
        sql("BEGIN IMMEDIATE");
        try {
            Statement row(db,"INSERT OR REPLACE INTO checkpoint VALUES(1,?)");
            row.bind(1,text);
            REQUIRE(sqlite3_step(row.q)==SQLITE_DONE);
            if (changed) {
                Statement log(db,"INSERT INTO events(job,state,detail) VALUES(?,?,?)");
                sqlite3_bind_int(log.q,1,changed->id);
                sqlite3_bind_int(log.q,2,changed->state);
                log.bind(3,changed->issue);
                REQUIRE(sqlite3_step(log.q)==SQLITE_DONE);
            }
            sql("DELETE FROM events WHERE at < datetime('now','-30 days'); COMMIT;");
        } catch (...) {sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr);throw;}
    }
    ~Store(){sqlite3_close(db);}
};

#include "sandbox_retention.h"

// An old SQLite approval alone cannot restart work. Keep an exclusive handle
// so revocation needs no new file or SQLite journal on a full volume.
struct Permit {
    Handle file{INVALID_HANDLE_VALUE};
    static constexpr char marker[]="MOP sandbox execution 14";
    bool open(const fs::path& path,bool create) {
        REQUIRE(file.h==INVALID_HANDLE_VALUE);
        file.h=CreateFileW(path.c_str(),GENERIC_READ|DELETE|(create?GENERIC_WRITE:0),0,nullptr,
            create?CREATE_NEW:OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_WRITE_THROUGH,nullptr);
        if (!create && file.h==INVALID_HANDLE_VALUE && GetLastError()==ERROR_FILE_NOT_FOUND) return false;
        BY_HANDLE_FILE_INFORMATION info{};
        REQUIRE(GetFileInformationByHandle(file.h,&info) && info.nNumberOfLinks==1 &&
            !(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)));
        DWORD n=0;
        if (create) {
            FILE_DISPOSITION_INFO cleanup{TRUE};
            REQUIRE(SetFileInformationByHandle(file.h,FileDispositionInfo,&cleanup,sizeof(cleanup)));
            REQUIRE(WriteFile(file.h,marker,sizeof(marker),&n,nullptr) && n==sizeof(marker) && FlushFileBuffers(file.h));
            cleanup.DeleteFile=FALSE;
            REQUIRE(SetFileInformationByHandle(file.h,FileDispositionInfo,&cleanup,sizeof(cleanup)));
        } else {
            char data[sizeof(marker)]{};
            REQUIRE(!info.nFileSizeHigh && info.nFileSizeLow==sizeof(marker) &&
                ReadFile(file.h,data,sizeof(data),&n,nullptr) && n==sizeof(data) && !memcmp(data,marker,sizeof(marker)));
        }
        return true;
    }
    bool revoke() {
        if (file.h==INVALID_HANDLE_VALUE) return true;
        FILE_DISPOSITION_INFO remove{TRUE};
        if (!SetFileInformationByHandle(file.h,FileDispositionInfo,&remove,sizeof(remove))) return false;
        CloseHandle(file.h);file.h=INVALID_HANDLE_VALUE;
        return true;
    }
};

// Only generated fixed names are legal. The checkpoint never supplies paths,
// executable names, command lines, service endpoints or encoding options.
#ifdef MOP_CLEANUP_TEST
namespace cleanup { inline void recoverRemovals(Queue&); }
#endif
struct Queue {
    fs::path base=fs::current_path(),root,stage,output;
    FixtureTree tree{base};
    Store store;
    Permit permit;
    std::atomic<size_t> reserved{0};
    bool dry=true,paused=false,notify=true,tray=false,armed=false,simulated=false;
    retention::Journal vault{store,tree,root,dry};
    int limit=1,serial=0;
    ULONGLONG deadline=0;
    Text notice,pendingErrors;
    unsigned notices=0;
    std::vector<Job> jobs;
    std::map<int,std::unique_ptr<Control>> workers;
#ifdef MOP_QUEUE_TEST
    std::atomic<bool> full{false},holdProbes{false};
    std::atomic<size_t> spaceSlots{3};
    bool corruptNext=false;
#endif
    explicit Queue(Text directory=L"QueueLab") {
        REQUIRE(base==fs::path(MOP_TEST_ROOT));
        REQUIRE(directory.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-")==Text::npos);
        root=base/directory;stage=root/L"Movie";output=root/L"Encode"/L"Movie";
        bool fresh=!fs::exists(root);
        if (fresh) tree.ensure(root); else tree.reopen(root);
        store.open(root/L"queue.sqlite",fresh);
        vault.init();
        auto saved=store.load();
        if (saved.empty()) {REQUIRE(fresh);save();return;}
        std::wistringstream in(saved);
        Text version;
        int count=0;
        REQUIRE(in>>version>>dry>>paused>>notify>>tray>>limit>>serial>>count);
        REQUIRE(version==L"Q14" && limit>=1 && limit<=3 && serial>=0 && serial<1000000 && count>=0 && count<=3);
        if (!permit.open(root/L"execution.permit",false)) dry=true;
        else if (dry) REQUIRE(permit.revoke());
        std::set<int> ids;
        for (int n=0;n<count;++n) {
            Job job;
            int state;
            REQUIRE(in>>job.id>>state>>job.attempts>>std::quoted(job.evidence)>>std::quoted(job.digest)>>std::quoted(job.issue));
            REQUIRE(job.id>0 && job.id<=serial && ids.insert(job.id).second && state>=Preparing && state<=AwaitingOutput);
            job.state=State(state);
            jobs.push_back(job);
        }
        REQUIRE((in>>std::ws).eof());
        if (!dry && !vault.recoverGroups()) event(L"Contributors pending review. Check staging and quarantine.");
#ifdef MOP_CLEANUP_TEST
        if (!dry) cleanup::recoverRemovals(*this);
#endif
        if (!jobs.empty()) {
            for (auto path:{stage,output.parent_path(),output}) tree.reopen(path);
            for (auto& j:jobs) {
                recoverEvidence(j);
                if (j.state==Preparing) fail(j,L"Sample generation interrupted. Remove and add another.");
                else if (j.state==Publishing || j.state==Verified || j.state==AwaitingOutput) {
                    if (j.state==Publishing && !fs::exists(target(j))) {
                        j.state=Ready;j.issue=L"Interrupted publication. Recheck and restart.";
                    } else checkOutput(j);
                } else if (j.state==Running || j.state==Stopped) {
                    j.state=j.state==Stopped?Held:Ready;
                    j.issue=L"Interrupted. Restart from beginning.";
                }
                if (dry && j.state!=Verified && j.state!=Failed && j.state!=AwaitingOutput) j.state=Review;
            }
        }
        save();
    }
    ~Queue() {for(auto& w:workers) w.second->stop=true;workers.clear();}
    void save(const Job* changed=nullptr) {
        std::wostringstream out;
        out<<L"Q14 "<<dry<<L' '<<paused<<L' '<<notify<<L' '<<tray<<L' '<<limit<<L' '<<serial<<L' '<<jobs.size();
        for (auto& j:jobs) out<<L' '<<j.id<<L' '<<int(j.state)<<L' '<<j.attempts<<L' '<<std::quoted(j.evidence)
            <<L' '<<std::quoted(j.digest)<<L' '<<std::quoted(j.issue);
        store.save(out.str(),changed);
    }
    fs::path input(const Job& j) const {return stage/(j.title()+L".mkv");}
    fs::path preset(const Job& j) const {return stage/(j.title()+L".json");}
    fs::path target(const Job& j) const {return output/j.name();}
    bool verified(const Job& j) const {
        try {return j.digest.size()==64 && fingerprint(target(j)).digest==j.digest;}
        catch (...) {return false;}
    }
    ULONGLONG nextOutputCheck=0;
    bool checkOutput(Job& j) {
        Text observed;
        try {
            REQUIRE(j.digest.size()==64);
            observed=fingerprint(target(j)).digest;
        } catch (...) {
            armed=false;deadline=0;
            if (j.state!=AwaitingOutput) {
                j.state=AwaitingOutput;j.issue=L"Output unavailable. Verification pending.";
                event(j.title()+L" — "+j.issue);save(&j);
            }
            return false;
        }
        if (observed!=j.digest) {fail(j,L"Verified output changed.");return false;}
        if (j.state!=Verified) {j.state=Verified;j.issue.clear();save(&j);}
        return true;
    }
    void event(Text message) {notice=pendingErrors.empty()?message:pendingErrors;++notices;}
    void fail(Job& j,Text reason) {
        j.state=Failed;j.issue=reason;armed=false;deadline=0;
        if (!dry && vault.held(j.id)) {
            j.issue+=restoreOriginal(j,false)?L" Original returned to staging.":L" Restore pending.";
            reason=j.issue;
        }
        if (!pendingErrors.empty()) pendingErrors+=L"  |  ";
        pendingErrors+=j.title()+L" — "+reason;
        event(pendingErrors);save(&j);
    }
    bool capacity(size_t slots) const {
#ifdef MOP_QUEUE_TEST
        if (full || slots>spaceSlots) return false;
#endif
        return fs::space(root).available>reserve+allowance*slots;
    }
    Text evidence(const Job& job) const {
        auto revision=[](const fs::path& p) {
            auto f=fingerprint(p);
            return f.stamp()+L"/"+std::to_wstring(f.changed);
        };
        Text tools;
        for (auto path:{HB_EXE,FF_EXE,PROBE_EXE})
            tools+=Text(path)+L"/"+std::to_wstring(fs::file_size(path))+L"/"+
                std::to_wstring(fs::last_write_time(path).time_since_epoch().count())+L"/";
        return L"Movie-v1/"+tools+tree.identity(output)+L"/"+tree.identity(stage)+L"/"+
            revision(input(job))+L"/"+revision(preset(job));
    }
    bool restoreOriginal(Job& job,bool alternate) {
        if (dry || !vault.restore(job.id,true,true,alternate,!alternate)) return false;
        if (!alternate) recoverEvidence(job);
        return true;
    }
    void recoverEvidence(Job& job) {
        Store::Statement pending(store.db,"SELECT stage,stamp FROM restored_input WHERE id=?");
        sqlite3_bind_int(pending.q,1,job.id);
        int rc=sqlite3_step(pending.q);
        if (rc==SQLITE_DONE) return;
        REQUIRE(rc==SQLITE_ROW && sqlite3_column_bytes16(pending.q,0)>0 && sqlite3_column_bytes16(pending.q,1)>0);
        Text stagePath=static_cast<const wchar_t*>(sqlite3_column_text16(pending.q,0));
        Text stamp=static_cast<const wchar_t*>(sqlite3_column_text16(pending.q,1));
        REQUIRE(sqlite3_step(pending.q)==SQLITE_DONE);
        // The rename updates NTFS change time. Rebind only that field after
        // checking the original identity, digest, preset, tools and directories.
        try {
            auto copy=fingerprint(input(job));
            REQUIRE(stagePath==copy.path && stamp==copy.stamp());
            auto current=evidence(job);
            auto prefix=copy.stamp()+L"/";
            auto begin=job.evidence.find(prefix);
            if (begin!=Text::npos) {
                begin+=prefix.size();
                auto end=job.evidence.find(L'/',begin);
                auto expected=job.evidence;
                expected.replace(begin,end-begin,std::to_wstring(copy.changed));
                if (expected==current) {
                    job.evidence=current;save(&job);
                    Store::Statement clear(store.db,"DELETE FROM restored_input WHERE id=?");
                    sqlite3_bind_int(clear.q,1,job.id);
                    REQUIRE(sqlite3_step(clear.q)==SQLITE_DONE);
                    return;
                }
            }
        } catch (const std::exception&) {}
        event(L"Restored. Review source and preset before reuse.");
    }
    bool quarantine(Job& job,bool approved) {
        if (dry || !approved || job.state!=Verified || vault.held(job.id)) return false;
        if (!checkOutput(job)) return false;
        retention::Plan plan;
        plan.approved=true;
        plan.detail=job.name()+L" / 720p / English stereo / Queue720";
        plan.required.insert(job.name());
        plan.produced.push_back({job.name(),target(job),job.digest});
        try {
            auto path=input(job);
            auto copy=fingerprint(path);
            if (job.evidence!=evidence(job)) return false;
            plan.sources.push_back({job.id,L"Movie",L"LAB",path,path,copy.stamp()});
            plan.edition=job.name();
            plan.certify();
        } catch (...) {return false;}
        armed=false;deadline=0;
        return vault.enter(plan);
    }
    void checkReserved() const {
        if (!capacity(reserved.load())) throw SpaceWait();
    }
    Result process(Job job,Control& control,bool corrupt) {
        REQUIRE(!control.stop);
        checkReserved();
        wchar_t hb[]=HB_EXE,ff[]=FF_EXE,probePath[]=PROBE_EXE;
        wchar_t* args[]{nullptr,hb,ff,probePath};
        Lab lab(args);
        lab.supervise=[&](HANDLE child,HANDLE thread,const Text& tool,const fs::path& log) {
#ifdef MOP_QUEUE_TEST
            if (holdProbes && tool==L"FFprobe") control.pause=true;
#endif
            watch(control,child,thread,tool,log,[this]{checkReserved();});
        };
        auto probe=[&](const Copy& file) {
            REQUIRE(!control.stop && currentVideo(file));
            auto data=lab.run(L"FFprobe",L"-v error "+probeArguments(file));
            REQUIRE(!control.stop && currentVideo(file));
            return streamDetails(data,file.bytes);
        };
        auto work=lab.root/L"Work";
        auto& s=lab.settings;
        s.values[L"Encode"]=output.parent_path().wstring();
        s.values[L"EncodeGB"]=L"10";
        if (job.state==Preparing) {
            REQUIRE(!control.stop);
            control.percent=5;
            lab.preset(work,L"Queue720",false,false);
            auto generated=work/L"input.mkv";
            lab.tree.destination(generated);
            lab.ff(L"-f lavfi -i testsrc2=size=1280x720:rate=10:duration=12 "
                L"-f lavfi -i sine=frequency=400:sample_rate=48000:duration=12 "
                L"-c:v mpeg4 -q:v 4 -c:a aac -ac 2 -metadata:s:a:0 language=eng "
                L"-disposition:a:0 default "+arg(generated));
            REQUIRE(!control.stop);
            checkReserved();
            publish(tree,generated,input(job));
            REQUIRE(!control.stop);
            publish(tree,s.values.at(L"presetFile"),preset(job));
        }
        // Deny source and preset writes across revalidation and tool execution.
        Handle src{CreateFileW(input(job).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
        Handle profile{CreateFileW(preset(job).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
        REQUIRE(src.h!=INVALID_HANDLE_VALUE && profile.h!=INVALID_HANDLE_VALUE);
        Result result;
        result.evidence=evidence(job);
        REQUIRE(!control.stop && (job.state==Preparing || result.evidence==job.evidence));
        s.values[L"presetFile"]=preset(job).wstring();
        s.values[L"720p"]=L"Queue720";
        Proposal p;
        p.source=fingerprint(input(job));p.seriesName=job.title();p.releaseYear=L"2020";
        auto source=probe(p.source);
        REQUIRE(source.sound.size()==1 && source.captions.empty());
        lab.audioDuration(input(job),source);
        // Keep short-lived WinRT preset parser apartments from overlapping
        // activation and teardown. Tool execution remains concurrent.
        static std::mutex preflight;
        std::unique_lock<std::mutex> guard(preflight);
        auto plan=planEncode(p,source,s,{},false);
        Timing timing;
        REQUIRE(plan.external.empty());
        validatePreview(p,source,s,readProfiles(s),timing,plan,[&]{return control.stop.load();});
        guard.unlock();
#ifdef MOP_QUEUE_TEST
        if (!plan.review.empty()) std::wcerr<<L"Generated preflight: "<<plan.review<<std::endl;
#endif
        REQUIRE(plan.review.empty() && plan.encode && !plan.mkv && plan.sound.index==1 &&
            plan.preset==L"Queue720" && !plan.estimateIncomplete && plan.estimate>0 &&
            plan.estimate<allowance/2 && fs::path(plan.output)==target(job));
        REQUIRE(!control.stop);
        if (job.state==Preparing) return result;
        REQUIRE(job.state==Running && !control.stop);
        checkReserved();
        tree.destination(target(job));
        auto raw=work/L"encode.mp4";
        lab.tree.destination(raw);
        control.percent=15;
        lab.run(L"HandBrakeCLI",L"--preset-import-file "+arg(preset(job))+L" -Z Queue720 -i "+
            arg(input(job))+L" -o "+arg(raw)+L" -s none --subtitle-burned=none --disable-hw-decoding --no-markers");
        REQUIRE(!control.stop);
        checkReserved();
        control.percent=83;
        OutputExpectation expected;
        expected.width=1280;expected.height=720;expected.durationMs=12000;expected.channels=2;
        expected.encoded=true;expected.container=L"mp4";expected.language=L"eng";
        expected.tags={{L"title",job.title()},{L"date",L"2020"},{L"comment",
            L"Source="+input(job).filename().wstring()+L"; Original=1280x720; Status=Encoded; Date="+date()+L"; Preset=Queue720"}};
        Text mux=L"-i "+arg(raw)+L" -map 0:v -map 0:a -map_metadata -1 -c copy -metadata:s:a:0 language=eng -disposition:a:0 default";
        for (auto& tag:expected.tags) mux+=L" -metadata "+quote(tag.first+L"="+tag.second);
        auto candidate=work/L"candidate.mp4";
        lab.tree.destination(candidate);
        lab.ff(mux+(corrupt?L" -t 2 ":L" ")+arg(candidate));
        control.percent=90;
        auto file=fingerprint(candidate);
        auto clip=probe(file);
        REQUIRE(clip.sound.size()==1);
        lab.audioDuration(candidate,clip);
        lab.ff(L"-i "+arg(candidate)+L" -map 0:v -map 0:a -f null -");
        REQUIRE(decodedIssue(lab.decode(file,false),12000,0).empty());
        REQUIRE(outputIssue(expected,clip,lab.metadata(candidate),{},true,true).empty());
        REQUIRE(lab.packets(raw)==lab.packets(candidate) && stereoTone(lab,file,400,12));
        REQUIRE(!control.stop && currentVideo(file) && evidence(job)==job.evidence);
        result.digest=file.digest;
        result.candidate=candidate;
        control.percent=99;
        return result;
    }
    void start(Job& j) {
        const bool preparing=j.state==Preparing;
        REQUIRE(!dry && !workers.count(j.id) && (preparing || (!paused && (j.state==Ready || j.state==Waiting))));
        if (!preparing) {
            if (j.evidence.empty() || fs::exists(target(j))) {fail(j,L"Missing approval or occupied output.");return;}
            j.state=Running;++j.attempts;
        }
        j.issue.clear();
        save(&j);
        auto c=std::make_unique<Control>();
        bool corrupt=false;
#ifdef MOP_QUEUE_TEST
        if (!preparing) {corrupt=corruptNext;corruptNext=false;}
#endif
        reserved=workers.size()+1;
        c->result=std::async(std::launch::async,[this,job=j,control=c.get(),corrupt]{return process(job,*control,corrupt);});
        workers.emplace(j.id,std::move(c));
    }
    void add() {
        REQUIRE(!dry && jobs.size()<3 && workers.size()<size_t(limit) && capacity(workers.size()+1));
        if (!jobs.size()) {
            for (auto path:{stage,output.parent_path(),output}) {
                if (fs::exists(path)) tree.reopen(path);else tree.ensure(path);
            }
        }
        deadline=0;
        Job j;
        j.id=++serial;
        jobs.push_back(j);
        start(jobs.back());
    }
    void approve(Job& j) {
        REQUIRE(!dry && (j.state==Review || j.state==Failed) && !j.evidence.empty());
        bool valid=false;
        try {valid=!fs::exists(target(j)) && evidence(j)==j.evidence;} catch (...) {}
        if (!valid) {fail(j,L"Source, tool, preset or destination changed.");return;}
        j.issue.clear();j.state=Ready;j.digest.clear();save(&j);
    }
#ifdef MOP_CLEANUP_TEST
    // Approval tokens are memory-only. A reopened queue must never reissue
    // a token that a review in this process could still hold.
    inline static std::atomic<unsigned> nextEpoch{0};
    unsigned modeEpoch=++nextEpoch;
#endif
    void mode(bool simulation) {
        if (simulation==dry) return;
#ifdef MOP_CLEANUP_TEST
        modeEpoch=++nextEpoch;
#endif
        armed=false;deadline=0;
        if (simulation) {
            for (auto& w:workers) w.second->stop=true;
            dry=true;
            bool revoked=permit.revoke();
            std::exception_ptr checkpointError;
            try {save();} catch (...) {checkpointError=std::current_exception();}
            // Keep the transition synchronous. No worker or publisher survives
            // when the window reports that Dry Run has taken effect.
            workers.clear();
            reserved=0;
            for (auto& j:jobs) {
                if (j.state==Preparing) {j.state=Failed;j.issue=L"Generation cancelled. Remove this row.";}
                else if (j.state!=Verified && j.state!=Failed && j.state!=AwaitingOutput) j.state=Review;
            }
            if (checkpointError) std::rethrow_exception(checkpointError);
            REQUIRE(revoked);
        } else {
            REQUIRE(permit.open(root/L"execution.permit",true));
            dry=false;
            if (!vault.recoverGroups()) event(L"Contributors pending review.");
#ifdef MOP_CLEANUP_TEST
            cleanup::recoverRemovals(*this);
#endif
        }
        save();
    }
    void toggle(Job& j) {
        if (!dry && j.state==Held) {j.state=Ready;save(&j);return;}
        REQUIRE(!dry && (j.state==Running || j.state==Stopped));
        auto& worker=*workers.at(j.id);
        j.state=j.state==Running?Stopped:Running;
        worker.pause=j.state==Stopped;
        save(&j);
    }
    void priority(size_t index,bool remove) {
        auto& j=jobs.at(index);
        REQUIRE(!j.active() && j.state!=Publishing);
        if (remove) {
            REQUIRE(!vault.held(j.id));
            jobs.erase(jobs.begin()+index);
        }
        else std::rotate(jobs.begin(),jobs.begin()+index,jobs.begin()+index+1);
        armed=false;deadline=0;save();
    }
    bool complete() const {
        return !dry && !paused && workers.empty() && !jobs.empty() &&
            std::all_of(jobs.begin(),jobs.end(),[](const Job& j){return j.state==Verified;});
    }
    void countdown(ULONGLONG now,bool busy) {
        if (!armed || !complete() || busy) {deadline=0;return;}
        if (!deadline) {
            for (auto& j:jobs) if (!checkOutput(j)) return;
            deadline=now+60000;return;
        }
        if (now<deadline) return;
        armed=false;deadline=0;
        for (auto& j:jobs) if (!checkOutput(j)) return;
        simulated=true;
        event(L"Shutdown simulated. Windows will remain on.");
    }
    void finish(Job& j) {
        auto w=std::move(workers.at(j.id));
        workers.erase(j.id);
        struct Release {
            Queue& queue;
            ~Release(){queue.reserved=queue.workers.size();}
        } release{*this};
        try {
            auto result=w->result.get();
            REQUIRE(!dry && !w->stop);
            if (j.state==Preparing) {
                j.evidence=result.evidence;j.state=Review;save(&j);
                event(j.title()+L" is ready for review.");
                return;
            }
            REQUIRE(j.state==Running && result.evidence==j.evidence && evidence(j)==j.evidence);
            checkReserved();
            // Journal the verified digest before the non-overwriting rename.
            // After a crash only that exact final file can complete this job.
            j.digest=result.digest;j.state=Publishing;save(&j);
            FixtureTree attempt(result.candidate.parent_path());
            REQUIRE(fingerprint(result.candidate).digest==j.digest);
            publish(tree,result.candidate,target(j));
            if (!checkOutput(j)) return;
            event(j.title()+L" verified. Staging source preserved.");
        } catch (const SpaceWait&) {
            if (j.state==Preparing) {fail(j,L"Insufficient space to prepare sample.");return;}
            j.state=Waiting;save(&j);event(j.title()+L" waiting for reserved space.");
        } catch (const std::exception& e) {
            std::string reason=e.what();
            std::wcerr<<Text(reason.begin(),reason.end())<<std::endl;
            fail(j,j.state==Preparing?L"Preparation failed. Check tools and space.":
                w->percent>=83?L"Verification failed. Review output and source.":L"Check source, preset, destination or encoder.");
        }
    }
    void tick() {
        if (dry) return;
        if (GetTickCount64()>=nextOutputCheck) {
            nextOutputCheck=GetTickCount64()+5000;
            for (auto& j:jobs) if (j.state==AwaitingOutput) checkOutput(j);
        }
        for (auto& j:jobs) if (j.active() && j.state!=Stopped &&
            workers.at(j.id)->result.wait_for(std::chrono::milliseconds(0))==std::future_status::ready) finish(j);
        if (!paused) for (auto& j:jobs) {
            if (workers.size()>=size_t(limit)) break;
            if (j.state!=Ready && j.state!=Waiting) continue;
            if (!capacity(workers.size()+1)) {
                if (j.state!=Waiting) {j.state=Waiting;save(&j);event(L"Waiting for space above the 10 GB reserve.");}
            } else start(j);
        }
        countdown(GetTickCount64(),false);
    }
};
}
