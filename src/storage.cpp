#include "storage.h"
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

void initialize(Db& db) {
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
Schema referenceSchema(bool decisionsOnly) {
    Db memory(L":memory:",true);
    if (decisionsOnly) memory.exec(decisionsTable);
    else initialize(memory);
    return schemaOf(memory);
}
void check(const Db& db,bool decisionsOnly=false) {
    static const auto full=referenceSchema(false);
    static const auto choices=referenceSchema(true);
    ensure(schemaOf(db)==(decisionsOnly?choices:full),
           L"Unexpected database structure. Check tables, indexes and change tracking.");
    ensure(scalar(db,"PRAGMA integrity_check")==L"ok" &&
           scalar(db,"PRAGMA user_version")==L"1" &&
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
        Db restored(tmp.path,true);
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
void Storage::exportCsv(const fs::path& dest,bool simulated) const {
    checkOutput(dest);
    Staged tmp(dest);
    std::ofstream out(tmp.path,std::ios::binary);
    out<<"\xef\xbb\xbfLocal time,Result,Action,Detail\r\n";
    auto cell=[&](Text value) {
        auto first=value.find_first_not_of(L" \t\r\n");
        if (first!=Text::npos && Text(L"+-=@").find(value[first])!=Text::npos) value.insert(0,1,L'\'');
        for (size_t i=0;(i=value.find(L'"',i))!=Text::npos;i+=2) value.insert(i,1,L'"');
        int n=WideCharToMultiByte(CP_UTF8,0,value.c_str(),-1,nullptr,0,nullptr,nullptr);
        ensure(n>0);
        std::string encoded(n,0);
        WideCharToMultiByte(CP_UTF8,0,value.c_str(),-1,encoded.data(),n,nullptr,nullptr);
        out<<'"'<<encoded.c_str()<<'"';
    };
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
