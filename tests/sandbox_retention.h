// Included inside namespace sandbox after Store. This journal is never linked into MOP.
#ifndef MOP_SANDBOX
#error Disposable sandbox only
#endif
struct Queue;
namespace retention {
enum Reason { Encoded=1, Existing=2, Duplicate=4, Unplayable=8, Multiple=16 };
inline Text label(int reason) {
    switch (reason) {
    case Encoded:return L"Encoded Originals";
    case Existing:return L"Existing in Plex";
    case Duplicate:return L"Duplicates";
    case Unplayable:return L"Unplayable";
    case Multiple:return L"Multiple copies";
    default:throw std::runtime_error("Unknown quarantine reason");
    }
}
struct Original {
    int id;
    Text type,drive;
    fs::path original,stage;
    Text stamp;
};
struct Replacement {
    Text key;
    fs::path output;
    Text digest;
};
struct Inventory {
    bool complete=false;
    // Only satisfactory copies appear here. Multiple matches are ambiguous.
    std::multimap<Text,Text> copies;
};
struct Plan {
    std::vector<Original> sources;
    std::set<Text> required;
    std::vector<Replacement> produced;
    Inventory disk,server;
    int primary=Encoded,reasons=Encoded;
    Text detail;
    bool approved=false,individual=false;
    int confidence=100;
    Text edition;
#ifdef MOP_CLEANUP_TEST
    Text mediaId; // Movie identity or series identity plus season.
#endif
private:
    friend struct Journal;
    friend struct sandbox::Queue;
    friend struct MediaVerifier;
    // Issued only by the verified desktop job or the generated-media verifier.
    // Bind the complete selection, including contributor order and file identities.
    Text receipt;
    Text binding() const {
        std::wostringstream out;
        out<<primary<<L' '<<std::quoted(edition);
#ifdef MOP_CLEANUP_TEST
        out<<L" I "<<std::quoted(mediaId);
#endif
        for (auto& s:sources) out<<L" S "<<s.id<<std::quoted(s.type)<<std::quoted(s.drive)
            <<std::quoted(s.original.wstring())<<std::quoted(s.stage.wstring())<<std::quoted(s.stamp);
        for (auto& k:required) out<<L" K "<<std::quoted(k);
        for (auto& r:produced) out<<L" R "<<std::quoted(r.key)<<std::quoted(r.output.wstring())<<std::quoted(r.digest);
        return out.str();
    }
    void certify() {receipt=binding();}
};
struct Entry {
    int id=0;
    Text reason,reasons,origin,stage,path,stamp,state,target,evidence,date,policy;
};
struct Journal {
    Store& store;
    FixtureTree& tree;
    const fs::path& root;
    const bool& dry;
    using Query=Store::Statement;
    void init() {
        store.sql("CREATE TABLE IF NOT EXISTS entering_group(operation INTEGER,member INTEGER PRIMARY KEY,total INTEGER);"
            "CREATE TABLE IF NOT EXISTS restored_input(id INTEGER PRIMARY KEY,stage TEXT,stamp TEXT);"
            "CREATE TABLE IF NOT EXISTS quarantine("
            "id INTEGER PRIMARY KEY,reason TEXT,reasons TEXT,origin TEXT,stage TEXT,path TEXT UNIQUE,"
            "stamp TEXT,state TEXT,target TEXT,evidence TEXT,created TEXT DEFAULT CURRENT_TIMESTAMP,policy TEXT);"
            "CREATE TABLE IF NOT EXISTS retention_history(at TEXT DEFAULT CURRENT_TIMESTAMP,"
            "item INTEGER,name TEXT,action TEXT,reason TEXT);"
            "DELETE FROM retention_history WHERE at < datetime('now','-30 days');");
        for (auto& e:list()) if (e.state==L"Restoring" || (e.state==L"Entering" && !grouped(e.id))) reconcile(e);
    }
    std::vector<Entry> list(int id=0,const Text& reason={},const Text& location={},const Text& date={}) const {
        Query q(store.db,"SELECT id,reason,reasons,origin,stage,path,stamp,state,target,evidence,created,policy "
            "FROM quarantine WHERE (?=0 OR id=?) AND instr(reasons,?) AND instr(origin,?) AND instr(created,?) ORDER BY id");
        sqlite3_bind_int(q.q,1,id);sqlite3_bind_int(q.q,2,id);
        q.bind(3,reason);q.bind(4,location);q.bind(5,date);
        std::vector<Entry> rows;
        auto field=[&](int i)->Text {
            auto p=static_cast<const wchar_t*>(sqlite3_column_text16(q.q,i));
            REQUIRE(p && wcslen(p)*sizeof(wchar_t)==size_t(sqlite3_column_bytes16(q.q,i)));
            return p;
        };
        int rc;
        while ((rc=sqlite3_step(q.q))==SQLITE_ROW)
            rows.push_back({sqlite3_column_int(q.q,0),field(1),field(2),field(3),field(4),field(5),
                field(6),field(7),field(8),field(9),field(10),field(11)});
        REQUIRE(rc==SQLITE_DONE);
        return rows;
    }
    bool held(int id) const {return !list(id).empty();}
    // Validate even persisted paths. Never accept a device, ADS, link or parent traversal.
    void pathCheck(const fs::path& p,const Text& area) const {
        auto relative=p.lexically_relative(root);
        REQUIRE(p.is_absolute() && p.lexically_normal()==p && !relative.empty() &&
            *relative.begin()==area && destinationIssue(p.wstring()).empty());
        for (auto& part:relative) REQUIRE(part!=L".." && part!=L"." && part.native().find(L':')==Text::npos);
        REQUIRE(videoName(p.wstring()));
    }
    void folders(const fs::path& file,bool create) {
        auto current=root;
        for (auto& part:file.parent_path().lexically_relative(root)) {
            current/=part;
            if (create && !fs::exists(current)) tree.ensure(current);
            else tree.reopen(current);
        }
    }
    void check(const Entry& e) const {
        pathCheck(e.path,L"Quarantine");
        if (e.origin!=e.stage) pathCheck(e.origin,L"Source");
        auto stage=fs::path(e.stage);
        auto relative=stage.lexically_relative(root);
        REQUIRE(!relative.empty());
        auto area=relative.begin()->wstring();
        REQUIRE(area==L"Movie" || area==L"TV" || area==L"Source");
        pathCheck(stage,area);
        if (!e.target.empty() && e.target!=e.origin && e.target!=e.stage) {
            pathCheck(e.target,L"Alternative");
            REQUIRE(fs::path(e.target).filename()==fs::path(e.origin).filename());
        }
    }
    void record(const Entry& e,const Text& action,bool removed=false,bool nested=false) {
        if (!nested) store.sql("BEGIN IMMEDIATE");
        try {
            if (action==L"Restored" && e.target==e.stage && e.reason==label(Encoded)) {
                Query pending(store.db,"INSERT OR REPLACE INTO restored_input VALUES(?,?,?)");
                sqlite3_bind_int(pending.q,1,e.id);
                pending.bind(2,e.stage);pending.bind(3,e.stamp);
                REQUIRE(sqlite3_step(pending.q)==SQLITE_DONE);
            }
            Query log(store.db,"INSERT INTO retention_history(item,name,action,reason) VALUES(?,?,?,?)");
            sqlite3_bind_int(log.q,1,e.id);
            log.bind(2,fs::path(e.origin).filename().wstring());log.bind(3,action);log.bind(4,e.reasons);
            REQUIRE(sqlite3_step(log.q)==SQLITE_DONE);
            Query change(store.db,removed?"DELETE FROM quarantine WHERE id=?1":
                "UPDATE quarantine SET state=?2,target=?3 WHERE id=?1");
            sqlite3_bind_int(change.q,1,e.id);
            if (!removed) {change.bind(2,action);change.bind(3,e.target);}
            REQUIRE(sqlite3_step(change.q)==SQLITE_DONE && sqlite3_changes(store.db)==1);
            if (!nested) store.sql("COMMIT");
        } catch (...) {if (!nested) sqlite3_exec(store.db,"ROLLBACK",nullptr,nullptr,nullptr);throw;}
    }
    static void verifyHandle(const Handle& h,const Text& stamp) {
        BY_HANDLE_FILE_INFORMATION info{};
        REQUIRE(GetFileInformationByHandle(h.h,&info) && info.nNumberOfLinks==1 &&
            !(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)));
        Observation o{};
        o.size=(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
        REQUIRE(o.size && !checksum(h.h,[](unsigned){return true;},o));
        Copy c;
        c.bytes=o.size;c.digest=o.digest;
        auto ticks=[](FILETIME t){return (uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
        c.modified=ticks(info.ftLastWriteTime);
        c.physical=std::to_wstring(info.dwVolumeSerialNumber)+L"/"+
            std::to_wstring((uint64_t(info.nFileIndexHigh)<<32)|info.nFileIndexLow)+L"/"+
            std::to_wstring(ticks(info.ftCreationTime));
        REQUIRE(c.stamp()==stamp);
    }
    // Atomic, same-volume rename of the checked handle. No copy/delete fallback.
    void move(const fs::path& from,const fs::path& to,const Text& stamp) {
        REQUIRE(!dry);
        tree.destination(to);
        Handle h{CreateFileW(from.c_str(),GENERIC_READ|DELETE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
        verifyHandle(h,stamp);
        DWORD bytes=DWORD(to.native().size()*sizeof(wchar_t));
        std::vector<BYTE> storage(sizeof(FILE_RENAME_INFO)+bytes);
        auto rename=reinterpret_cast<FILE_RENAME_INFO*>(storage.data());
        rename->ReplaceIfExists=FALSE;rename->FileNameLength=bytes;
        memcpy(rename->FileName,to.c_str(),bytes);
        REQUIRE(SetFileInformationByHandle(h.h,FileRenameInfo,rename,DWORD(storage.size())));
    }
    bool reconcile(const Entry& e) {
        if (grouped(e.id)) return false;
        try {
            check(e);
            bool entering=e.state==L"Entering";
            fs::path src=entering?e.stage:e.path,dst=entering?e.path:e.target;
            folders(src,false);folders(dst,false);
            if (!fs::exists(src) && fingerprint(dst).stamp()==e.stamp) {
                record(e,entering?L"Retained":L"Restored",!entering);
                return true;
            }
            if (fingerprint(src).stamp()==e.stamp && !fs::exists(dst))
                record(e,entering?L"Entry interrupted":L"Restore interrupted",entering);
        } catch (...) { /* Ambiguous or offline. Keep the journal intact. */ }
        return false;
    }
    bool restore(int id,bool approved,bool online=true,bool alternative=false,bool failedJob=false) {
        if (dry || !approved || grouped(id)) return false;
        auto rows=list(id);
        if (rows.size()!=1 || id<=0) return false;
        auto e=rows.front();
        if (e.state==L"Entering" || e.state==L"Restoring") return reconcile(e) && !held(id);
        if (failedJob && e.reason!=label(Encoded)) return false;
        e.target=failedJob?e.stage:alternative?(root/L"Alternative"/fs::path(e.origin).filename()).wstring():e.origin;
        check(e);
        if (!online) {record(e,L"Offline");return false;}
        try {
            folders(e.path,false);
            REQUIRE(fingerprint(e.path).stamp()==e.stamp);
            auto relative=fs::path(e.target).lexically_relative(root);
            auto area=*relative.begin();
            auto anchor=root/area;
            if (area==L"Source") {
                auto drive=std::next(relative.begin());
                REQUIRE(drive!=relative.end() && std::next(drive)!=relative.end());
                anchor/=*drive;
            }
            // Missing share roots are not missing subdirectories.
            if (area!=L"Alternative" && !fs::is_directory(anchor)) {record(e,L"Offline");return false;}
            folders(e.target,true);
            if (fs::exists(e.target)) {record(e,L"Conflict");return false;}
            tree.destination(e.target);
            e.state=L"Restoring";record(e,e.state);
            move(e.path,e.target,e.stamp);
        } catch (...) {
            if (e.state!=L"Restoring") record(e,L"Review");
            else return reconcile(e);
            return false;
        }
        return reconcile(e);
    }
    std::vector<int> restoreBatch(const std::vector<int>& ids,bool approved,const std::set<int>& offline={}) {
        std::vector<int> unresolved;
        for (auto id:ids) {
            try {if (restore(id,approved,!offline.count(id))) continue;} catch (...) {}
            unresolved.push_back(id);
        }
        return unresolved;
    }
    bool grouped(int id) const {
        Query row(store.db,"SELECT 1 FROM entering_group WHERE member=?");
        sqlite3_bind_int(row.q,1,id);
        int rc=sqlite3_step(row.q);
        REQUIRE(rc==SQLITE_ROW || rc==SQLITE_DONE);
        return rc==SQLITE_ROW;
    }
    // No contributor becomes independently restorable until every rename is
    // confirmed. Interrupted batches roll back together, including after restart.
    bool settle(int operation,bool rollback) {
        if (dry) return false;
        std::vector<Entry> members;
        std::vector<bool> moved;
        {
            Query rows(store.db,"SELECT member,total FROM entering_group WHERE operation=? ORDER BY member");
            sqlite3_bind_int(rows.q,1,operation);
            int total=0,rc;
            while ((rc=sqlite3_step(rows.q))==SQLITE_ROW) {
                int expected=sqlite3_column_int(rows.q,1);
                if (total && total!=expected) return false;
                total=expected;
                auto found=list(sqlite3_column_int(rows.q,0));
                if (found.size()!=1 || found.front().state!=L"Entering") return false;
                members.push_back(found.front());
            }
            REQUIRE(rc==SQLITE_DONE);
            if (total<2 || members.size()!=size_t(total)) return false;
        }
        try {
            for (auto& e:members) {
                check(e);folders(e.stage,false);folders(e.path,false);
                bool atDestination=fs::exists(e.path);
                if (atDestination==fs::exists(e.stage) || (!rollback && !atDestination)) return false;
                if (fingerprint(atDestination?e.path:e.stage).stamp()!=e.stamp) return false;
                moved.push_back(atDestination);
            }
            if (rollback) for (size_t i=0;i<members.size();++i) if (moved[i]) {
                auto& e=members[i];
                move(e.path,e.stage,e.stamp);
                REQUIRE(!fs::exists(e.path) && fingerprint(e.stage).stamp()==e.stamp);
            }
        } catch (...) {return false;}
        store.sql("BEGIN IMMEDIATE");
        try {
            for (auto& e:members) record(e,rollback?L"Group returned to staging":L"Retained",rollback,true);
            Query clear(store.db,"DELETE FROM entering_group WHERE operation=?");
            sqlite3_bind_int(clear.q,1,operation);
            REQUIRE(sqlite3_step(clear.q)==SQLITE_DONE);
            store.sql("COMMIT");
        } catch (...) {sqlite3_exec(store.db,"ROLLBACK",nullptr,nullptr,nullptr);throw;}
        return true;
    }
    bool recoverGroups() {
        if (dry) return false;
        std::vector<int> operations;
        Query rows(store.db,"SELECT DISTINCT operation FROM entering_group");
        int rc;
        while ((rc=sqlite3_step(rows.q))==SQLITE_ROW) operations.push_back(sqlite3_column_int(rows.q,0));
        REQUIRE(rc==SQLITE_DONE);
        bool complete=true;
        for (int id:operations) if (!settle(id,true)) complete=false;
        return complete;
    }
#ifdef MOP_RETENTION_TEST
    bool interruptGroup=false;
#endif
    bool enter(const Plan& p) {
        if (dry || !p.approved || p.sources.empty()) return false;
        std::vector<Entry> entries;
        std::vector<std::unique_ptr<Handle>> locks;
        try {
            REQUIRE((p.reasons&p.primary) && !(p.reasons&~31) && !p.detail.empty());
            Text all,proof=p.detail;
            for (int bit=1;bit<=Multiple;bit*=2) if (p.reasons&bit)
                all+=(all.empty()?Text{}:L", ")+label(bit);
            REQUIRE(!(p.reasons&Encoded) || p.primary==Encoded);
            if (p.reasons&(Duplicate|Multiple))
                REQUIRE(p.confidence>=85 && p.confidence<=100 && (p.confidence>=99 || (p.individual && p.sources.size()==1)));
            if (p.primary==Encoded || p.primary==Existing) {
                REQUIRE(!p.required.empty() && ((p.primary==Encoded)==!p.produced.empty()));
                if (p.primary==Encoded) REQUIRE(p.receipt==p.binding());
                if (p.sources.size()>1) REQUIRE(p.individual);
                for (auto& s:p.sources) {
                    REQUIRE(s.type==p.sources.front().type);
                    if (s.type!=L"TV") continue;
                    auto staged=parseTitle(s.stage),original=parseTitle(s.original);
                    REQUIRE(!staged.ambiguous && !original.ambiguous && staged.season>=0 &&
                        original.season==staged.season && original.episodes==staged.episodes);
                    std::set<Text> expected;
                    for (int number:staged.episodes) {
                        REQUIRE(number>0);
                        expected.insert(Text(L"E")+(number<10?L"0":L"")+std::to_wstring(number));
                    }
                    REQUIRE(expected==p.required);
                }
                proof+=L"\nEdition "+p.edition;
                auto missing=p.required;
                std::set<Text> files;
                for (auto& output:p.produced) {
                    REQUIRE(missing.erase(output.key)==1 && !output.key.empty());
                    pathCheck(output.output,L"Encode");
                    folders(output.output,false);
                    auto lock=std::make_unique<Handle>();
                    lock->h=CreateFileW(output.output.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
                        OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
                    REQUIRE(lock->h!=INVALID_HANDLE_VALUE);
                    locks.push_back(std::move(lock));
                    auto observed=fingerprint(output.output);
                    REQUIRE(observed.digest==output.digest && files.insert(observed.physical).second);
                    proof+=L"\nVerified "+output.key+L" "+output.output.wstring()+L" "+output.digest;
                }
                for (auto& key:missing) {
                    REQUIRE(!key.empty() && p.disk.complete && p.server.complete &&
                        p.disk.copies.count(key)==1 && p.server.copies.count(key)==1);
                    auto disk=p.disk.copies.find(key)->second;
                    REQUIRE(!disk.empty() && disk==p.server.copies.find(key)->second);
                    proof+=L"\nBoth inventories "+key+L" "+disk;
                }
            } else REQUIRE(p.produced.empty() && p.required.empty());
            std::set<fs::path> claimed;
            for (auto& row:list()) claimed.insert(row.path);
            std::set<int> ids;
            std::set<Text> unique;
            for (auto& source:p.sources) {
                REQUIRE(ids.insert(source.id).second);
                proof+=L"\nContributor "+std::to_wstring(source.id)+L" / "+source.drive+L" / "+source.stamp;
            }
            for (auto& source:p.sources) {
                REQUIRE(source.id>0 && !held(source.id) && !source.drive.empty() &&
                    source.drive.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-")==Text::npos);
                REQUIRE(source.type==L"Movie" || source.type==L"TV" || source.type==L"Unidentified");
                bool generated=source.drive==L"LAB" && source.stage==source.original && source.type==L"Movie";
                if (!generated) {
                    pathCheck(source.original,L"Source");
                    REQUIRE(source.original.parent_path()!=root/L"Source");
                    REQUIRE(source.original.lexically_relative(root/L"Source").begin()->wstring()==source.drive);
                }
                if (p.primary==Encoded) REQUIRE(source.type!=L"Unidentified" && (generated || source.stage!=source.original));
                pathCheck(source.stage,!generated && source.stage==source.original?L"Source":source.type);
                folders(source.stage,false);
                auto observed=fingerprint(source.stage);
                REQUIRE(observed.stamp()==source.stamp && unique.insert(observed.physical).second);
                auto dir=root/L"Quarantine"/source.type;
                if (source.type!=L"Unidentified") dir/=label(p.primary);
                dir/=source.drive;
                if (source.type==L"TV") {
                    auto season=source.stage.parent_path();
                    REQUIRE(season.parent_path()!=root && season.parent_path().parent_path()!=root);
                    dir/=season.parent_path().filename();dir/=season.filename();
                }
                auto name=source.stage.filename();
                auto dest=dir/name;
                pathCheck(dest,L"Quarantine");
                entries.push_back({source.id,label(p.primary),all,source.original.wstring(),source.stage.wstring(),
                    dest.wstring(),source.stamp,L"Entering",{},proof,{},p.primary==Encoded?L"Protected":L"Indefinite"});
            }
            for (auto& e:entries) {
                check(e);folders(e.path,true);
                fs::path base=e.path;
                for (int n=2;fs::exists(e.path) || claimed.count(e.path);++n) {
                    REQUIRE(n<10000);
                    e.path=(base.parent_path()/(base.stem().wstring()+L" ("+std::to_wstring(n)+L")"+base.extension().wstring())).wstring();
                    check(e);
                }
                claimed.insert(e.path);tree.destination(e.path);
            }
        } catch (...) {return false;}
        // Journal every contributor before the first rename.
        const int operation=entries.front().id;
        const bool group=entries.size()>1;
        store.sql("BEGIN IMMEDIATE");
        try {
            for (auto& e:entries) {
                if (group) {
                    Query member(store.db,"INSERT INTO entering_group VALUES(?,?,?)");
                    sqlite3_bind_int(member.q,1,operation);sqlite3_bind_int(member.q,2,e.id);
                    sqlite3_bind_int(member.q,3,int(entries.size()));
                    REQUIRE(sqlite3_step(member.q)==SQLITE_DONE);
                }
                Query q(store.db,"INSERT INTO quarantine(id,reason,reasons,origin,stage,path,stamp,state,target,evidence,policy)"
                    " VALUES(?,?,?,?,?,?,?,?,?,?,?)");
                sqlite3_bind_int(q.q,1,e.id);
                int i=2;
                for (auto value:{&e.reason,&e.reasons,&e.origin,&e.stage,&e.path,&e.stamp,&e.state,&e.target,&e.evidence,&e.policy})
                    q.bind(i++,*value);
                REQUIRE(sqlite3_step(q.q)==SQLITE_DONE);
            }
            store.sql("COMMIT");
        } catch (...) {sqlite3_exec(store.db,"ROLLBACK",nullptr,nullptr,nullptr);throw;}
        try {
            for (auto& e:entries) {
                move(e.stage,e.path,e.stamp);
#ifdef MOP_RETENTION_TEST
                if (group && interruptGroup) return false;
#endif
                if (!group) REQUIRE(reconcile(e));
            }
            if (group) REQUIRE(settle(operation,false));
        } catch (...) {
            if (group) {settle(operation,true);return false;}
            for (auto& e:entries) {
                auto rows=list(e.id);
                if (!rows.empty() && rows.front().state==L"Entering") reconcile(e);
                if (held(e.id)) restore(e.id,true,true,false,e.reason==label(Encoded));
            }
            return false;
        }
        return true;
    }
};
}
