#include "storage.h"
#include <future>
#include <mutex>
#include <chrono>
#include <winsqlite/winsqlite3.h>
#include <algorithm>
#include <objbase.h>
#include <fstream>
#include <stdexcept>

namespace mop {
namespace {
void ensure(bool ok,const wchar_t* message=L"Database operation failed. Check access, available space and database integrity.") {
    if (!ok) throw StorageError{message};
}

// Use only SQLite's fixed error descriptions. Connection messages can
// include filenames or values supplied by an imported database.
void checkSql(int rc) {
    if (rc==SQLITE_OK) return;
    std::string reason=sqlite3_errstr(rc);
    throw StorageError{L"SQLite error "+std::to_wstring(rc)+L" ("+Text(reason.begin(),reason.end())+L")."};
}

struct Db {
    sqlite3* db=nullptr;
    explicit Db(const fs::path& path,bool writable=false) {
        int flags=path==L":memory:" ? SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE :
            writable?SQLITE_OPEN_READWRITE:SQLITE_OPEN_READONLY;
        auto rc=sqlite3_open_v2(path.u8string().c_str(),&db,flags,nullptr);
        if (rc!=SQLITE_OK) {
            sqlite3_close(db);
            checkSql(rc);
        }
        sqlite3_busy_timeout(db,1000);
        sqlite3_db_config(db,SQLITE_DBCONFIG_DEFENSIVE,1,nullptr);
        sqlite3_db_config(db,SQLITE_DBCONFIG_TRUSTED_SCHEMA,0,nullptr);
    }
    Db(const Db&)=delete;
    ~Db() { sqlite3_close(db); }
    void exec(const char* sql) const { checkSql(sqlite3_exec(db,sql,nullptr,nullptr,nullptr)); }
};

struct Query {
    sqlite3_stmt* q=nullptr;
    Query(const Db& db,const char* sql) {
        checkSql(sqlite3_prepare_v2(db.db,sql,-1,&q,nullptr));
    }
    Query(const Query&)=delete;
    ~Query() { sqlite3_finalize(q); }
    void bind(int i,const Text& value) {
        checkSql(sqlite3_bind_text16(q,i,value.c_str(),-1,SQLITE_TRANSIENT));
    }
    void bind(int i,sqlite3_int64 value) { checkSql(sqlite3_bind_int64(q,i,value)); }
    bool row() {
        int rc=sqlite3_step(q);
        if (rc!=SQLITE_ROW && rc!=SQLITE_DONE) checkSql(rc);
        return rc==SQLITE_ROW;
    }
    Text text(int i=0) const {
        auto p=static_cast<const wchar_t*>(sqlite3_column_text16(q,i));
        ensure(p!=nullptr);
        return Text(p,size_t(sqlite3_column_bytes16(q,i))/sizeof(wchar_t));
    }
    sqlite3_int64 number(int i=0) const { return sqlite3_column_int64(q,i); }
};

struct Transaction {
    const Db& db;
    bool active=true;
    explicit Transaction(const Db& d):db(d) { db.exec("BEGIN IMMEDIATE"); }
    void commit() { db.exec("COMMIT"); active=false; }
    ~Transaction() { if (active) sqlite3_exec(db.db,"ROLLBACK",nullptr,nullptr,nullptr); }
};

Text scalar(const Db& db,const char* sql) {
    Query query(db,sql);
    ensure(query.row());
    return query.text();
}

constexpr char decisionsTable[]=R"sql(
CREATE TABLE decisions(
    identity TEXT PRIMARY KEY NOT NULL, title TEXT NOT NULL, provider TEXT NOT NULL,
    provider_id TEXT NOT NULL, choice TEXT NOT NULL
);
)sql";

void installScanSchema(Db& db) {
    db.exec(R"sql(
        CREATE TABLE scans(root INTEGER PRIMARY KEY REFERENCES roots(id), pass INTEGER NOT NULL,
            status TEXT NOT NULL, rules TEXT NOT NULL, full INTEGER NOT NULL,
            started INTEGER NOT NULL, finished INTEGER NOT NULL, retry INTEGER NOT NULL,
            errors INTEGER NOT NULL DEFAULT 0, missing INTEGER NOT NULL DEFAULT 0,
            elapsed INTEGER NOT NULL DEFAULT 0, scheduled INTEGER NOT NULL,
            examined INTEGER NOT NULL DEFAULT 0, added INTEGER NOT NULL DEFAULT 0,
            modified INTEGER NOT NULL DEFAULT 0, waiting INTEGER NOT NULL DEFAULT 0);
        CREATE TABLE checkpoints(root INTEGER NOT NULL REFERENCES roots(id),
            path TEXT NOT NULL, PRIMARY KEY(root,path));
        CREATE TABLE sightings(file INTEGER PRIMARY KEY REFERENCES files(id), pass INTEGER NOT NULL,
            kind TEXT NOT NULL, old_enough INTEGER NOT NULL);
        CREATE INDEX revision_file ON revisions(file,id);
        CREATE INDEX sightings_pass ON sightings(pass,kind);
        CREATE TRIGGER scan_changed AFTER UPDATE ON scans
            BEGIN UPDATE metadata SET revision=revision+1 WHERE id=1; END;
        PRAGMA user_version=2;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void initialize(Db& db,bool legacy=false) {
    Transaction tx(db);
    db.exec(R"sql(
        PRAGMA application_id=1297043506;
        PRAGMA user_version=1;
        CREATE TABLE metadata(id INTEGER PRIMARY KEY CHECK(id=1), revision INTEGER NOT NULL,
            backed INTEGER NOT NULL, day TEXT NOT NULL, owner TEXT NOT NULL, snapshot TEXT NOT NULL);
        INSERT INTO metadata VALUES(1,1,0,'',lower(hex(randomblob(16))),'');
        CREATE TABLE activity(
            id INTEGER PRIMARY KEY, occurred INTEGER NOT NULL,
            result TEXT NOT NULL CHECK(result IN ('Completed','Failed','Simulated')),
            action TEXT NOT NULL, detail TEXT NOT NULL);
        CREATE INDEX activity_time ON activity(occurred);
        CREATE TABLE roots(id INTEGER PRIMARY KEY, role TEXT NOT NULL, path TEXT NOT NULL,
            volume TEXT, UNIQUE(role,path));
        CREATE TABLE files(id INTEGER PRIMARY KEY, root INTEGER NOT NULL REFERENCES roots(id),
            path TEXT NOT NULL, available INTEGER NOT NULL DEFAULT 1, UNIQUE(root,path));
        CREATE TABLE revisions(id INTEGER PRIMARY KEY, file INTEGER NOT NULL REFERENCES files(id),
            size INTEGER NOT NULL, modified INTEGER NOT NULL, digest TEXT);
        CREATE TABLE path_history(file INTEGER NOT NULL REFERENCES files(id),
            path TEXT NOT NULL, observed INTEGER NOT NULL);
        CREATE INDEX history_path ON path_history(path);
    )sql");
    db.exec(decisionsTable);
    for (auto table:{"activity","decisions","roots","files","revisions","path_history"}) {
        for (auto op:{"INSERT","UPDATE","DELETE"}) {
            auto sql=std::string("CREATE TRIGGER changed_")+table+op+" AFTER "+op+" ON "+table+
                " BEGIN UPDATE metadata SET revision=revision+1 WHERE id=1; END";
            db.exec(sql.c_str());
        }
    }
    if (!legacy) installScanSchema(db);
    tx.commit();
}

// Compare versioned DDL against the same schema used to create new files.
using Schema = std::map<Text,Text>;
Schema schemaOf(const Db& db) {
    Query rows(db,"SELECT name,sql FROM sqlite_master WHERE name NOT LIKE 'sqlite\\_%' ESCAPE '\\'");
    Schema result;
    while (rows.row()) {
        auto sql=rows.text(1);
        sql.erase(std::remove(sql.begin(),sql.end(),L'\r'),sql.end());
        ensure(result.emplace(rows.text(),std::move(sql)).second);
    }
    return result;
}
Schema referenceSchema(bool decisionsOnly,bool legacy=false) {
    Db memory(L":memory:",true);
    if (decisionsOnly) memory.exec(decisionsTable);
    else initialize(memory,legacy);
    return schemaOf(memory);
}
void check(const Db& db,bool decisionsOnly=false) {
    static const auto full=referenceSchema(false);
    static const auto choices=referenceSchema(true);
    static const auto legacy=referenceSchema(false,true);
    auto version=scalar(db,"PRAGMA user_version");
    ensure(schemaOf(db)==(decisionsOnly?choices:version==L"1"?legacy:full),
           L"Unexpected database structure. Check tables, indexes and change tracking.");
    ensure(scalar(db,"PRAGMA integrity_check")==L"ok" &&
           (version==L"1" || (!decisionsOnly && version==L"2")) &&
           scalar(db,"PRAGMA application_id")== (decisionsOnly?L"1297043507":L"1297043506") &&
           !Query(db,"PRAGMA foreign_key_check").row(),
           L"Invalid, damaged or unsupported MOP database. No reset was performed.");
    if (!decisionsOnly)
        ensure(scalar(db,"SELECT count(*) FROM metadata WHERE id=1 AND revision>=1 "
                         "AND backed BETWEEN 0 AND revision AND length(owner)=32 "
                         "AND owner NOT GLOB '*[^0-9a-f]*'")==L"1",
               L"Invalid backup tracking information.");
}

// Reserve a unique file in the target directory. Publish only after validation.
struct Staged {
    fs::path path;
    explicit Staged(const fs::path& dest) {
        GUID guid{};
        wchar_t name[40]{};
        ensure(SUCCEEDED(CoCreateGuid(&guid)) && StringFromGUID2(guid,name,40));
        path=dest.parent_path()/(Text(name)+L".partial");
        HANDLE h=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        ensure(h!=INVALID_HANDLE_VALUE,L"Cannot create a temporary file at this destination.");
        CloseHandle(h);
    }
    ~Staged() { if (!path.empty()) DeleteFileW(path.c_str()); }
    void publish(const fs::path& dest,bool replace=false) {
        ensure(MoveFileExW(path.c_str(),dest.c_str(),MOVEFILE_WRITE_THROUGH|
            (replace?MOVEFILE_REPLACE_EXISTING:0))!=0,L"Unable to publish the file. Check permissions and filename conflicts.");
        path.clear();
    }
};

void snapshot(const Db& source,const fs::path& path,const Text& name={}) {
    {
        Db dst(path,true);
        auto copy=sqlite3_backup_init(dst.db,"main",source.db,"main");
        if (!copy) checkSql(sqlite3_errcode(dst.db));
        ensure(copy!=nullptr,L"Unable to initialize a database snapshot.");
        int step=sqlite3_backup_step(copy,-1);
        int finish=sqlite3_backup_finish(copy);
        checkSql(finish);
        ensure(step==SQLITE_DONE,L"Snapshot could not finish. Check free space and database access.");
        Query tag(dst,"UPDATE metadata SET snapshot=? WHERE id=1");
        tag.bind(1,name);
        tag.row();
    }
    check(Db(path));
}

Text dateKey(time_t now) {
    tm calendar{};
    wchar_t buf[16]{};
    ensure(!localtime_s(&calendar,&now) && wcsftime(buf,16,L"%Y%m%d",&calendar));
    return buf;
}
void validateDecision(const Decision& d) {
    ensure(!d.key.empty() && !d.choice.empty(),L"Incomplete identification decision.");
    for (auto s:{&d.key,&d.title,&d.provider,&d.providerId,&d.choice})
        ensure(s->size()<32768 && s->find(L'\0')==Text::npos);
}
void put(const Db& db,const Decision& d) {
    validateDecision(d);
    Query q(db,"INSERT OR REPLACE INTO decisions(identity,title,provider,provider_id,choice) VALUES(?,?,?,?,?)");
    q.bind(1,d.key); q.bind(2,d.title); q.bind(3,d.provider); q.bind(4,d.providerId); q.bind(5,d.choice);
    q.row();
}
std::vector<Decision> readDecisions(const Db& db) {
    Query rows(db,"SELECT identity,title,provider,provider_id,choice FROM decisions ORDER BY identity");
    std::vector<Decision> out;
    while (rows.row()) {
        Decision d{rows.text(0),rows.text(1),rows.text(2),rows.text(3),rows.text(4)};
        validateDecision(d);
        out.push_back(std::move(d));
    }
    return out;
}
} // namespace

struct Storage::State : Db {
    explicit State(const fs::path& path):Db(path,true) {
        exec("PRAGMA foreign_keys=ON");
        check(*this);
        ensure(sqlite3_db_readonly(db,"main")==0,L"Database is read-only. Choose a writable local Data Folder.");
        if (scalar(*this,"PRAGMA user_version")==L"1") {
            Transaction tx(*this);
            installScanSchema(*this);
            check(*this);
            tx.commit();
        }
    }
};

Storage::Storage(const Settings& settings):active(settings) {
    file=fs::path(active.values.at(L"data"))/L"MOP.sqlite";
    backups=active.values.at(L"backup");
    if (backups.empty()) backups=file.parent_path()/L"Backups";
}
Storage::~Storage()=default;

static void checkCompanions(const fs::path& file) {
    for (auto suffix:{L"-journal",L"-wal",L"-shm"}) {
        DWORD attributes=GetFileAttributesW((file.wstring()+suffix).c_str());
        ensure(attributes==INVALID_FILE_ATTRIBUTES && GetLastError()==ERROR_FILE_NOT_FOUND,
               L"Recovery paused. Preserve the database and SQLite companion files for review.");
    }
}
static void checkLiveFile(const fs::path& file) {
    auto attributes=GetFileAttributesW(file.c_str());
    ensure(attributes!=INVALID_FILE_ATTRIBUTES &&
           !(attributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)),
           L"Choose a regular local database file.");
    ensure(fs::hard_link_count(file)==1,
           L"Database has multiple hard links. Choose a private, single-link database.");
}

void Storage::open() {
    ensure(!state);
    ensure(locationIssue(active).empty(),L"Resolve folder conflicts in Settings and restart.");
    ensure(isLocalDataFolder(file.parent_path()),L"Choose a writable local Data Folder and restart.");
    fs::create_directories(file.parent_path());
    if (!fs::exists(file)) {
        checkCompanions(file);
        Staged tmp(file);
        {
            Db db(tmp.path,true);
            initialize(db);
            check(db);
        }
        checkCompanions(file);
        tmp.publish(file);
    }
    checkLiveFile(file);
    state=std::make_unique<State>(file);
}

void Storage::checkOutput(const fs::path& dest) const {
    ensure(outsideMedia(active,dest),L"Choose a path outside the configured media folders.");
    ensure(!fs::exists(dest),L"Choose a new filename. Existing files are preserved.");
}
void Storage::backup(const fs::path& dest) {
    ensure(ready());
    checkOutput(dest);
    Staged tmp(dest);
    snapshot(*state,tmp.path);
    tmp.publish(dest);
}

bool Storage::maintain(time_t now) {
    ensure(ready());
    purge(now);
    auto today=dateKey(now);
    auto& db=*state;
    Text owner;
    sqlite3_int64 revision=0;
    {
        Query q(db,"SELECT owner,revision,backed,day FROM metadata WHERE id=1");
        ensure(q.row());
        owner=q.text(0);
        revision=q.number(1);
        if (q.number(2)==revision || q.text(3)>=today) return false;
    }
    ensure(owner.size()==32 && owner.find_first_not_of(L"0123456789abcdef")==Text::npos);
    auto prefix=L"MOP-auto-"+owner+L"-";
    auto filename=prefix+today+L".sqlite";
    auto dest=backups/filename;
    ensure(outsideMedia(active,dest),L"Backup folder overlaps a media location.");
    if (fs::exists(dest)) {
        // A restore can rewind the watermark. Never replace today's snapshot.
        Db prior(dest);
        check(prior);
        ensure(scalar(prior,"SELECT owner FROM metadata")==owner &&
               scalar(prior,"SELECT snapshot FROM metadata")==filename,
               L"Backup filename conflict. The existing file was preserved.");
        return false;
    }
    checkOutput(dest);
    fs::create_directories(backups);
    Staged tmp(dest);
    snapshot(db,tmp.path,filename);
    tmp.publish(dest);
    check(Db(dest));
    {
        Transaction tx(db);
        record(Outcome::Completed,L"Automatic backup",L"Snapshot verified",now);
        // Logging the backup alone must not make the next backup due.
        Query mark(db,"UPDATE metadata SET backed=?,day=? WHERE id=1");
        mark.bind(1,revision+1);
        mark.bind(2,today);
        mark.row();
        tx.commit();
    }

    // Rotate only verified automatic snapshots issued for this inventory.
    std::vector<fs::path> copies;
    for (const auto& entry:fs::directory_iterator(backups)) {
        auto path=entry.path();
        auto name=path.filename().wstring();
        if (name.size()!=prefix.size()+15 || name.find(prefix)!=0 ||
            path.extension()!=L".sqlite" || !entry.is_regular_file() ||
            (GetFileAttributesW(path.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        try {
            Db candidate(path);
            if (scalar(candidate,"SELECT owner FROM metadata")==owner &&
                scalar(candidate,"SELECT snapshot FROM metadata")==name) {
                check(candidate);
                copies.push_back(path);
            }
        } catch (const StorageError&) { /* Leave unreadable files untouched. */ }
    }
    std::sort(copies.begin(),copies.end());
    for (size_t i=7;i<copies.size();++i) {
        auto& old=copies[i-7];
        ensure(outsideMedia(active,old) && DeleteFileW(old.c_str()),
               L"Backup verified, but rotation could not finish. Review the backup folder.");
    }
    return true;
}

void Storage::replace(const fs::path& source) {
    ensure(isLocalDataFolder(file.parent_path()) && locationIssue(active).empty());
    checkLiveFile(file);
    checkCompanions(file);
    Staged tmp(file);
    if (source.empty()) {
        Db fresh(tmp.path,true);
        initialize(fresh);
    } else {
        ensure(outsideMedia(active,source) && !fs::equivalent(file,source),
               L"Choose a separate MOP backup outside the media folders.");
        Db input(source);
        check(input);
        snapshot(input,tmp.path);
        State restored(tmp.path);
        restored.exec("UPDATE metadata SET backed=0,day=''");
    }
    check(Db(tmp.path));
    checkLiveFile(file);
    checkCompanions(file);
    auto archive=tmp.path;
    archive.replace_extension(L".previous.sqlite");
    state.reset();
    try {
        ensure(CopyFileW(file.c_str(),archive.c_str(),TRUE)!=0,L"Could not preserve the current database. Replacement canceled.");
        checkCompanions(file);
        tmp.publish(file,true);
        open();
    } catch (...) {
        try { open(); } catch (...) {}
        throw;
    }
}
void Storage::restore(const fs::path& source) {
    ensure(!source.empty());
    replace(source);
}
void Storage::rebuild() { replace({}); }

void Storage::record(Outcome result,const Text& action,const Text& detail,time_t now) {
    ensure(ready() && !action.empty());
    Query q(*state,"INSERT INTO activity(occurred,result,action,detail) VALUES(?,?,?,?)");
    q.bind(1,now);
    q.bind(2,result==Outcome::Simulated?L"Simulated":result==Outcome::Failed?L"Failed":L"Completed");
    q.bind(3,action);
    q.bind(4,detail);
    q.row();
}
int Storage::purge(time_t now) {
    ensure(ready());
    Query q(*state,"DELETE FROM activity WHERE occurred < ?");
    q.bind(1,now-30LL*86400);
    q.row();
    return sqlite3_changes(state->db);
}
std::vector<Event> Storage::events(int offset,int limit,bool simulated) const {
    ensure(ready());
    Query q(*state,"SELECT occurred,result,action,detail FROM activity "
                   "WHERE (result='Simulated')=? ORDER BY occurred DESC,id DESC LIMIT ? OFFSET ?");
    q.bind(1,simulated);
    q.bind(2,limit);
    q.bind(3,offset);
    std::vector<Event> rows;
    while (q.row()) {
        time_t when=q.number();
        tm local{};
        wchar_t stamp[32]{};
        ensure(!localtime_s(&local,&when) && wcsftime(stamp,32,L"%Y-%m-%d %H:%M:%S",&local));
        rows.push_back({stamp,q.text(1),q.text(2),q.text(3)});
    }
    return rows;
}
static void csvValue(std::ofstream& out,Text value) {
        auto first=value.find_first_not_of(L" \t\r\n");
        if (first!=Text::npos && Text(L"+-=@").find(value[first])!=Text::npos) value.insert(0,1,L'\'');
        for (size_t i=0;(i=value.find(L'"',i))!=Text::npos;i+=2) value.insert(i,1,L'"');
        int n=WideCharToMultiByte(CP_UTF8,0,value.c_str(),-1,nullptr,0,nullptr,nullptr);
        ensure(n>0);
        std::string encoded(n,0);
        WideCharToMultiByte(CP_UTF8,0,value.c_str(),-1,encoded.data(),n,nullptr,nullptr);
        out<<'"'<<encoded.c_str()<<'"';
}

std::vector<ScanSummary> Storage::summaries() const {
    ensure(ready());
    Query rows(*state,R"sql(
        SELECT r.role,r.path,s.status,s.examined,s.added,s.modified,s.missing,s.waiting,s.errors,s.elapsed
          FROM scans s JOIN roots r ON r.id=s.root ORDER BY s.finished DESC,r.id
    )sql");
    std::vector<ScanSummary> result;
    while (rows.row()) result.push_back({rows.text(),rows.text(1),rows.text(2),rows.number(3),rows.number(4),
        rows.number(5),rows.number(6),rows.number(7),rows.number(8),rows.number(9)});
    return result;
}

std::vector<InventoryItem> Storage::inventory(const ScanRoot& root,int offset,int limit) const {
    ensure(ready() && offset>=0 && limit>0);
    Query q(*state,"SELECT f.path,v.size,f.available,t.old_enough FROM roots r JOIN files f ON r.id=f.root "
                   "JOIN revisions v ON v.id=(SELECT max(id) FROM revisions WHERE file=f.id) "
                   "JOIN sightings t ON t.file=f.id WHERE r.role=? AND r.path=? ORDER BY f.path LIMIT ? OFFSET ?");
    q.bind(1,root.role()); q.bind(2,root.path); q.bind(3,limit); q.bind(4,offset);
    std::vector<InventoryItem> rows;
    while (q.row()) rows.push_back({q.text(),q.number(1),q.number(2)!=0,q.number(3)!=0});
    return rows;
}

void Storage::exportSummary(const fs::path& dest) const {
    checkOutput(dest);
    Staged tmp(dest);
    std::ofstream out(tmp.path,std::ios::binary);
    out<<"\xef\xbb\xbfRole,Folder,Status,Examined,New,Modified,Missing candidates,Waiting,Errors,Seconds,Duplicates,Unidentified,Recoverable bytes\r\n";
    for (auto& s:summaries()) {
        csvValue(out,s.role); out<<','; csvValue(out,s.path); out<<','; csvValue(out,s.status);
        out<<','<<s.examined<<','<<s.added<<','<<s.modified<<','<<s.missing<<','<<s.deferred
           <<','<<s.errors<<','<<s.elapsed<<",Not analyzed,Not analyzed,Not analyzed\r\n";
    }
    out.close();
    ensure(bool(out),L"Cannot write scan summary.");
    tmp.publish(dest);
}

void Storage::exportCsv(const fs::path& dest,bool simulated) const {
    checkOutput(dest);
    Staged tmp(dest);
    std::ofstream out(tmp.path,std::ios::binary);
    out<<"\xef\xbb\xbfLocal time,Result,Action,Detail\r\n";
    auto cell=[&](const Text& value) { csvValue(out,value); };
    for (int offset=0;;offset+=200) {
        auto batch=events(offset,200,simulated);
        for (auto& event:batch) {
            cell(event.time); out<<','; cell(event.result); out<<',';
            cell(event.action); out<<','; cell(event.detail); out<<"\r\n";
        }
        if (batch.size()<200) break;
    }
    out.close();
    ensure(bool(out),L"CSV write failed. Check available space and permissions.");
    tmp.publish(dest);
}

namespace {
using Id=sqlite3_int64;
struct Job {
    ScanRoot root;
    Id id=0,pass=0;
    Text host;
    int limit=1;
    bool resumed=false, full=false;
    Text identity;
    bool remapped=false;
};

bool eligible(const Db& db,const ScanRoot& root,ScanMode mode,time_t now) {
    Query q(db,"SELECT status,finished,retry,scheduled FROM scans s JOIN roots r ON s.root=r.id "
               "WHERE r.role=? AND r.path=?");
    q.bind(1,root.role()); q.bind(2,root.path);
    bool exists=q.row();
    if (mode==ScanMode::Resume) return exists && q.text()==L"Paused";
    if (exists && q.text()==L"Paused") return false;
    if (mode!=ScanMode::Due) return true;
    if (!exists) return root.minutes>0;
    if (q.text()==L"Running") return true;
    if (q.number(2)>0) return (!q.number(3) || root.minutes>0) && now>=q.number(2);
    return root.minutes && now>=q.number(1)+root.minutes*60;
}

void saveFile(const Db& db,const Job& job,const Observation& file,time_t now) {
    const auto name=file.relative.wstring();
    Query prior(db,"SELECT f.id,f.available,v.size,v.modified,coalesce(t.pass,0),coalesce(t.kind,''),t.old_enough "
                   "FROM files f LEFT JOIN revisions v ON v.id=(SELECT max(id) FROM revisions WHERE file=f.id) "
                   "LEFT JOIN sightings t ON t.file=f.id WHERE f.root=? AND f.path=?");
    prior.bind(1,job.id); prior.bind(2,name);
    bool known=prior.row();
    bool changed=!known || prior.number(2)!=Id(file.size) || prior.number(3)!=Id(file.modifiedTicks);
    // An interrupted flat directory is enumerated again. Already committed
    // entries in this pass need no second inventory update.
    if (job.resumed && known && !changed && prior.number(4)==job.pass && (prior.number(6)!=0)==file.oldEnough) return;
    Id id;
    if (!known) {
        Query add(db,"INSERT INTO files(root,path) VALUES(?,?)");
        add.bind(1,job.id); add.bind(2,name); add.row();
        id=sqlite3_last_insert_rowid(db.db);
        Query history(db,"INSERT INTO path_history VALUES(?,?,?)");
        history.bind(1,id); history.bind(2,name); history.bind(3,now); history.row();
    } else {
        id=prior.number();
        if (!prior.number(1)) {
            Query back(db,"UPDATE files SET available=1 WHERE id=?");
            back.bind(1,id); back.row();
        }
    }
    if (changed) {
        Query revision(db,"INSERT INTO revisions(file,size,modified) VALUES(?,?,?)");
        revision.bind(1,id); revision.bind(2,Id(file.size)); revision.bind(3,Id(file.modifiedTicks));
        revision.row();
    }
    Text kind=!known?L"New":changed?L"Modified":L"Unchanged";
    if (known && prior.number(4)==job.pass && (!changed || prior.text(5)==L"New")) kind=prior.text(5);
    Query sight(db,"INSERT OR REPLACE INTO sightings VALUES(?,?,?,?)");
    sight.bind(1,id); sight.bind(2,job.pass); sight.bind(3,kind); sight.bind(4,file.oldEnough); sight.row();
}
} // namespace

bool Storage::scanDue(const Settings& settings,time_t now) const {
    ensure(ready());
    for (auto& root:scanRoots(settings))
        if (eligible(*state,root,ScanMode::Due,now)) return true;
    return false;
}

void Storage::scan(const Settings& settings,ScanMode mode,int selected,ScanControl& control,time_t now) {
    ensure(ready() && validate(settings).empty() && outsideMedia(settings,file) && outsideMedia(settings,backups),
           L"Check saved locations before scanning.");
    auto& db=*state;
    const auto start=std::chrono::steady_clock::now();
    auto seconds=[&] { return std::chrono::duration_cast<std::chrono::seconds>(
                             std::chrono::steady_clock::now()-start).count(); };
    std::vector<Job> jobs;
    auto roots=scanRoots(settings);
    ensure(selected>=-1 && selected<int(roots.size()),L"Select a configured folder.");
    int maxWorkers=std::stoi(settings.values.at(L"scans"));
    for (int index=0;index<int(roots.size());++index) {
        auto& root=roots[index];
        if ((selected>=0 && index!=selected) || !eligible(db,root,mode,now)) continue;
        Job job;
        job.root=root;
        job.identity=locationIdentity(root.path);
        const auto& identity=job.identity;
        job.limit=maxWorkers;
        if (identity.rfind(L"\\\\",0)==0 && identity.rfind(L"\\\\?\\",0)!=0) {
            job.host=identity.substr(2,identity.find(L'\\',2)-2);
            for (auto& host:settings.hosts)
                if (!_wcsicmp(job.host.c_str(),host.at(L"host").c_str())) job.limit=std::stoi(host.at(L"scans"));
        }
        Text rules=identity+L"\n"+settings.values.at(L"temporary")+L"\n"+settings.values.at(L"stable")+
                   L"\n"+settings.values.at(L"exclude")+L"\n"+root.exclude;
        Transaction tx(db);
        Query insert(db,"INSERT OR IGNORE INTO roots(role,path) VALUES(?,?)");
        insert.bind(1,root.role()); insert.bind(2,root.path); insert.row();
        Query get(db,"SELECT id,coalesce(volume,'') FROM roots WHERE role=? AND path=?");
        get.bind(1,root.role()); get.bind(2,root.path); ensure(get.row());
        job.id=get.number();
        job.remapped=!get.text(1).empty() && get.text(1)!=identity;
        Query previous(db,"SELECT pass,status,rules,full,scheduled FROM scans WHERE root=?");
        previous.bind(1,job.id);
        bool known=previous.row();
        bool continuing=known && (previous.text(1)==L"Running" || previous.text(1)==L"Paused");
        job.resumed=continuing && previous.text(2)==rules && mode!=ScanMode::Full;
        job.full=mode==ScanMode::Full || (continuing && previous.number(3));
        job.pass=(known?previous.number():0)+(job.resumed?0:1);
        if (job.resumed) {
            Query resume(db,"UPDATE scans SET status='Running' WHERE root=?");
            resume.bind(1,job.id); resume.row();
        } else {
            Query clear(db,"DELETE FROM checkpoints WHERE root=?");
            clear.bind(1,job.id); clear.row();
            Query create(db,"INSERT OR REPLACE INTO scans(root,pass,status,rules,full,started,finished,retry,scheduled) "
                            "VALUES(?,?,'Running',?,?,?,0,0,?)");
            create.bind(1,job.id); create.bind(2,job.pass); create.bind(3,rules);
            create.bind(4,job.full);
            create.bind(5,now);
            bool retry=known && (previous.text(1)==L"Offline" || previous.text(1)==L"Incomplete" || previous.text(1)==L"Location changed");
            create.bind(6,mode==ScanMode::Due && (!retry || previous.number(4)));
            create.row();
        }
        Query count(db,"SELECT count(*) FROM files WHERE root=? AND available=1");
        count.bind(1,job.id); ensure(count.row()); control.expected+=count.number();
        tx.commit();
        jobs.push_back(job);
    }
    control.total=Id(jobs.size());
    std::mutex writer;
    auto stopped=[&] { return control.pause.load() || control.interrupt.load(); };
    auto run=[&](const Job& job) {
        const auto began=seconds();
        Checkpoints checkpoints;
        checkpoints.full=job.full;
        if (job.resumed) {
            std::lock_guard<std::mutex> lock(writer);
            Query done(db,"SELECT path FROM checkpoints WHERE root=?");
            done.bind(1,job.id);
            while (done.row()) checkpoints.completed.insert(done.text());
        }
        std::vector<Observation> batch;
        std::vector<Text> completed;
        auto flush=[&] {
            if (batch.empty() && completed.empty()) return;
            std::lock_guard<std::mutex> lock(writer);
            Transaction tx(db);
            for (auto& item:batch) saveFile(db,job,item,now+seconds());
            for (auto& path:completed) {
                Query save(db,"INSERT OR IGNORE INTO checkpoints VALUES(?,?)");
                save.bind(1,job.id); save.bind(2,path); save.row();
            }
            tx.commit();
            batch.clear(); completed.clear();
        };
        checkpoints.finish=[&](const Text& path) {
            completed.push_back(path);
            if (completed.size()>=64) flush();
        };
        auto result=job.remapped?ScanResult{job.root.location,job.root.path,ScanState::Incomplete}:
            discoverRoot(settings,job.root,[&](const ScanResult&,const Observation& item) {
            batch.push_back(item);
            ++control.examined;
            if (batch.size()>=128) flush();
        },stopped,checkpoints);
        flush();
        auto included=inclusionFilter(settings,job.root);
        if (result.state==ScanState::Complete) {
            std::error_code ec;
            if (locationIdentity(job.root.path)!=job.identity || !fs::is_directory(job.root.path,ec)) {
                result.state=ScanState::Incomplete;
                result.firstError=ec?DWORD(ec.value()):ERROR_PATH_NOT_FOUND;
                ++result.errors;
            }
        }
        std::lock_guard<std::mutex> lock(writer);
        Transaction tx(db);
        bool canceled=result.state==ScanState::Canceled;
        bool complete=result.state==ScanState::Complete;
        Text status=canceled?(control.pause?L"Paused":L"Running"):complete?L"Complete":
                    result.state==ScanState::Unavailable?L"Offline":L"Incomplete";
        Id missing=0;
        // Never infer absence from a partial traversal or a stale checkpoint.
        if (complete) {
            Query pin(db,"UPDATE roots SET volume=? WHERE id=? AND volume IS NULL");
            pin.bind(1,job.identity); pin.bind(2,job.id); pin.row();
        }
        if (job.remapped) {
            status=L"Location changed";
            ++result.errors;
        }
        if (complete && !job.resumed) {
            Query unseen(db,"SELECT f.id,f.path FROM files f JOIN sightings t ON f.id=t.file "
                            "WHERE f.root=? AND f.available=1 AND t.pass<>?");
            unseen.bind(1,job.id); unseen.bind(2,job.pass);
            std::vector<Id> absent;
            while (unseen.row()) if (included(unseen.text(1))) absent.push_back(unseen.number());
            for (auto id:absent) {
                Query mark(db,"UPDATE files SET available=0 WHERE id=?");
                mark.bind(1,id); mark.row();
                ++missing;
            }
        }
        if (!canceled) {
            Query clear(db,"DELETE FROM checkpoints WHERE root=?");
            clear.bind(1,job.id); clear.row();
        }
        auto finished=now+seconds();
        // Aggregate on the worker so resizing or paging Library never scans
        // the entire inventory on the window thread.
        Query counts(db,"SELECT count(*),sum(t.kind='New'),sum(t.kind='Modified'),sum(t.old_enough=0) "
                        "FROM files f JOIN sightings t ON t.file=f.id WHERE f.root=? AND t.pass=?");
        counts.bind(1,job.id); counts.bind(2,job.pass); ensure(counts.row());
        Query end(db,"UPDATE scans SET status=?,finished=?,retry=?,errors=?,missing=?,elapsed=elapsed+?,"
                     "examined=?,added=?,modified=?,waiting=? WHERE root=?");
        end.bind(1,status); end.bind(2,finished);
        end.bind(3,!complete && !canceled?finished+60*std::stoll(settings.values.at(L"retry")):0);
        end.bind(4,Id(result.errors)); end.bind(5,missing); end.bind(6,seconds()-began);
        for (int i=0;i<4;++i) end.bind(7+i,counts.number(i));
        end.bind(11,job.id);
        end.row();
        if (!canceled) {
            Text detail=job.root.role()+L" / "+status+L" / "+std::to_wstring(counts.number())+L" examined";
            if (result.firstError) detail+=L" / Windows error "+std::to_wstring(result.firstError);
            if (result.skippedLinks) detail+=L" / skipped links "+std::to_wstring(result.skippedLinks);
            record(complete?Outcome::Completed:Outcome::Failed,L"Inventory scan",detail,finished);
            ++control.completed;
        }
        tx.commit();
    };

    // Limit discovery workers globally and per server. Only the writer above
    // touches SQLite while enumeration is in progress.
    std::mutex queue;
    std::map<Text,int> activeHosts;
    auto worker=[&] {
        SetThreadExecutionState(ES_CONTINUOUS|ES_SYSTEM_REQUIRED);
        struct Reset { ~Reset(){SetThreadExecutionState(ES_CONTINUOUS);} } reset;
        for (;;) {
            Job job;
            {
                std::lock_guard<std::mutex> lock(queue);
                auto it=std::find_if(jobs.begin(),jobs.end(),[&](const Job& j){return activeHosts[j.host]<j.limit;});
                if (it==jobs.end()) return;
                job=std::move(*it);
                jobs.erase(it);
                ++activeHosts[job.host];
            }
            run(job);
            std::lock_guard<std::mutex> lock(queue);
            --activeHosts[job.host];
        }
    };
    std::vector<std::future<void>> pool;
    auto workers=std::min<size_t>(jobs.size(),std::min(maxWorkers,32));
    for (size_t i=1;i<workers;++i) pool.push_back(std::async(std::launch::async,worker));
    worker();
    for (auto& f:pool) f.get();
}

void Storage::remember(const Decision& item) {
    ensure(ready());
    put(*state,item);
}
std::vector<Decision> Storage::decisions() const {
    ensure(ready());
    return readDecisions(*state);
}
void Storage::exportDecisions(const fs::path& dest) const {
    ensure(ready());
    checkOutput(dest);
    Staged tmp(dest);
    {
        Db output(tmp.path,true);
        Transaction tx(output);
        output.exec("PRAGMA application_id=1297043507;PRAGMA user_version=1;");
        output.exec(decisionsTable);
        for (const auto& item:decisions()) put(output,item);
        tx.commit();
    }
    check(Db(tmp.path),true);
    tmp.publish(dest);
}
int Storage::importDecisions(const fs::path& source,const Resolve& confirm) {
    ensure(ready());
    ensure(outsideMedia(active,source),L"Choose a decision file outside configured media folders.");
    Db input(source);
    check(input,true);
    std::map<Text,Decision> previous;
    for (auto& d:decisions()) previous.emplace(d.key,d);
    std::vector<Decision> accepted;
    for (auto& d:readDecisions(input)) {
        auto it=previous.find(d.key);
        if (it==previous.end() || (!(it->second==d) && confirm && confirm(it->second,d))) accepted.push_back(d);
    }
    Transaction tx(*state);
    for (const auto& d:accepted) put(*state,d);
    tx.commit();
    return int(accepted.size());
}
} // namespace mop
