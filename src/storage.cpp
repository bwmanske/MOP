#include "storage.h"
#include "playback.h"
#include "preflight.h"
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
        ensure(p!=nullptr,L"Unexpected NULL in a database text field.");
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
void installTracking(Db& db) {
    db.exec(R"sql(
        CREATE TABLE file_state(file INTEGER PRIMARY KEY REFERENCES files(id),
            physical TEXT NOT NULL, changed INTEGER NOT NULL, since INTEGER NOT NULL,
            single_link INTEGER NOT NULL);
        CREATE INDEX physical_lookup ON file_state(physical);
        CREATE INDEX digest_lookup ON revisions(digest) WHERE digest<>'';
        CREATE TABLE scan_history(root INTEGER NOT NULL REFERENCES roots(id),pass INTEGER NOT NULL,
            finished INTEGER NOT NULL,status TEXT NOT NULL,examined INTEGER NOT NULL,
            added INTEGER NOT NULL,modified INTEGER NOT NULL,missing INTEGER NOT NULL,
            errors INTEGER NOT NULL,elapsed INTEGER NOT NULL, PRIMARY KEY(root,pass));
        CREATE TABLE scan_details(root INTEGER NOT NULL REFERENCES roots(id),pass INTEGER NOT NULL,
            category TEXT NOT NULL,path TEXT NOT NULL,detail TEXT NOT NULL,
            PRIMARY KEY(root,pass,category,path));
        CREATE TABLE scan_progress(root INTEGER PRIMARY KEY REFERENCES roots(id),
            expected INTEGER NOT NULL,seconds INTEGER NOT NULL);
        INSERT INTO scan_history SELECT root,pass,finished,status,examined,added,modified,missing,errors,elapsed
            FROM scans WHERE status NOT IN ('Paused','Running');
        UPDATE roots SET volume=(SELECT substr(rules,1,instr(rules,char(10))-1)
            FROM scans WHERE scans.root=roots.id AND instr(rules,char(10))>1)
            WHERE volume IS NULL AND EXISTS(SELECT 1 FROM files WHERE files.root=roots.id);
        PRAGMA user_version=3;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installTitles(Db& db) {
    db.exec(R"sql(
        CREATE TABLE title_work(
            file INTEGER PRIMARY KEY REFERENCES files(id) ON DELETE CASCADE,
            revision INTEGER NOT NULL REFERENCES revisions(id) ON DELETE CASCADE,
            identity TEXT NOT NULL, lookup TEXT NOT NULL, status TEXT NOT NULL,
            reason TEXT NOT NULL, updated INTEGER NOT NULL, likely TEXT NOT NULL);
        CREATE INDEX title_status ON title_work(status,file);
        CREATE TABLE provider_health(tv INTEGER PRIMARY KEY,ok INTEGER NOT NULL,success INTEGER NOT NULL);
        CREATE TRIGGER service_changed AFTER UPDATE ON provider_health
            BEGIN UPDATE metadata SET revision=revision+1 WHERE id=1; END;
        INSERT INTO provider_health VALUES(0,0,0),(1,0,0);
        CREATE TABLE title_cache(lookup TEXT PRIMARY KEY,updated INTEGER NOT NULL);
        CREATE TABLE candidates(
            lookup TEXT NOT NULL REFERENCES title_cache(lookup) ON DELETE CASCADE,
            provider TEXT NOT NULL, provider_id TEXT NOT NULL, title TEXT NOT NULL,
            year TEXT NOT NULL, synopsis TEXT NOT NULL, poster TEXT NOT NULL,
            alias TEXT NOT NULL, episodes TEXT NOT NULL, complete INTEGER NOT NULL,
            PRIMARY KEY(lookup,provider,provider_id));
        CREATE TRIGGER title_changed AFTER UPDATE ON title_work
            BEGIN UPDATE metadata SET revision=revision+1 WHERE id=1; END;
        PRAGMA user_version=4;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installTitleContext(Db& db) {
    db.exec(R"sql(
        CREATE TABLE title_context(
            file INTEGER PRIMARY KEY REFERENCES title_work(file) ON DELETE CASCADE,
            path TEXT NOT NULL, evidence TEXT NOT NULL, retry TEXT,
            conflict INTEGER NOT NULL DEFAULT 0, policy TEXT NOT NULL DEFAULT '');
        CREATE INDEX title_lookup ON title_work(lookup);
        PRAGMA user_version=5;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installVisual(Db& db) {
    db.exec(R"sql(
        CREATE TABLE visual_cache(digest TEXT PRIMARY KEY, algorithm INTEGER NOT NULL,
            runtime INTEGER NOT NULL, technical TEXT NOT NULL, frames TEXT NOT NULL);
        CREATE TABLE visual_match(a TEXT NOT NULL,b TEXT NOT NULL,score INTEGER NOT NULL,
            reordered INTEGER NOT NULL,evidence TEXT NOT NULL,PRIMARY KEY(a,b));
        PRAGMA user_version=6;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installReview(Db& db) {
    db.exec(R"sql(
        CREATE TABLE visual_pending(digest TEXT PRIMARY KEY,sampled INTEGER NOT NULL);
        CREATE TABLE visual_check(a TEXT NOT NULL,b TEXT NOT NULL,proof INTEGER NOT NULL,
            PRIMARY KEY(a,b),FOREIGN KEY(a,b) REFERENCES visual_match(a,b) ON DELETE CASCADE);
        PRAGMA user_version=7;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installQuality(Db& db) {
    db.exec(R"sql(
        CREATE TABLE quality(digest TEXT PRIMARY KEY REFERENCES visual_cache(digest) ON DELETE CASCADE,
            width INTEGER,height INTEGER,detail INTEGER,noise INTEGER,blocks INTEGER,frames INTEGER,
            audio INTEGER,english INTEGER,forced INTEGER,unknown INTEGER);
        PRAGMA user_version=8;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installTrackEvidence(Db& db) {
    db.exec(R"sql(
        ALTER TABLE quality ADD COLUMN bitrate INTEGER;
        ALTER TABLE quality ADD COLUMN full_dialog INTEGER;
        ALTER TABLE quality ADD COLUMN signs INTEGER;
        ALTER TABLE quality ADD COLUMN audio_codec TEXT;
        PRAGMA user_version=9;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installPlans(Db& db) {
    db.exec(R"sql(
        CREATE TABLE staging_plans(plan_key TEXT PRIMARY KEY,identity TEXT,source TEXT,root TEXT,
            stamp TEXT,proposed TEXT,destination TEXT,status TEXT,choice TEXT,updated INTEGER);
        CREATE TABLE season_totals(series TEXT,season INTEGER,total INTEGER,PRIMARY KEY(series,season));
        INSERT OR IGNORE INTO provider_health VALUES(2,0,0);
        PRAGMA user_version=10;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installTransfers(Db& db) {
    db.exec(R"sql(
        CREATE TABLE transfers(id INTEGER PRIMARY KEY,file INTEGER,revision INTEGER,bytes INTEGER,
            modified INTEGER,changed INTEGER,source TEXT,root TEXT,physical TEXT,digest TEXT,
            target TEXT,volume TEXT,temp TEXT DEFAULT '',owner TEXT DEFAULT '',phase TEXT DEFAULT 'Approved',
            reason TEXT DEFAULT '',failures INTEGER DEFAULT 0);
        CREATE TABLE transfer_items(job INTEGER REFERENCES transfers(id),plan_key TEXT,identity TEXT,
            proposed TEXT,status TEXT,detail TEXT,PRIMARY KEY(job,plan_key));
        PRAGMA user_version=11;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installFolders(Db& db) {
    db.exec(R"sql(
        CREATE TABLE staging_integrity(digest TEXT PRIMARY KEY,result TEXT NOT NULL);
        CREATE TABLE transfer_folders(job INTEGER PRIMARY KEY REFERENCES transfers(id),anchor TEXT NOT NULL);
        UPDATE transfers SET phase='Review',reason='Confirm destination identity again'
            WHERE phase IN ('Approved','Waiting');
        PRAGMA user_version=12;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installAnalysisIssues(Db& db) {
    db.exec(R"sql(
        CREATE TABLE episode_numbers(identity TEXT PRIMARY KEY,numbering TEXT NOT NULL);
        CREATE TABLE analysis_issues(digest TEXT PRIMARY KEY,reason TEXT NOT NULL);
        PRAGMA user_version=13;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installFrameRates(Db& db) {
    db.exec(R"sql(
        CREATE TABLE visual_rates(digest TEXT PRIMARY KEY REFERENCES visual_cache(digest) ON DELETE CASCADE,
            fps_milli INTEGER NOT NULL);
        PRAGMA user_version=14;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installPreviews(Db& db) {
    db.exec(R"sql(
        CREATE TABLE preview_state(id INTEGER PRIMARY KEY CHECK(id=1),paused INTEGER NOT NULL);
        INSERT INTO preview_state VALUES(1,0);
        CREATE TABLE encode_previews(plan_key TEXT PRIMARY KEY, position INTEGER NOT NULL,
            flags INTEGER NOT NULL DEFAULT 0, original TEXT NOT NULL DEFAULT '',
            output TEXT NOT NULL DEFAULT '', summary TEXT NOT NULL DEFAULT '', review TEXT NOT NULL DEFAULT '');
        INSERT INTO encode_previews(plan_key,position)
            SELECT plan_key,rowid FROM staging_plans WHERE choice='Planned';
        PRAGMA user_version=15;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}
void installPreviewContext(Db& db) {
    db.exec(R"sql(
        CREATE TABLE preview_context(id INTEGER PRIMARY KEY CHECK(id=1), settings TEXT NOT NULL);
        CREATE TABLE dialogue_exceptions(identity TEXT PRIMARY KEY NOT NULL CHECK(length(identity)>0));
        INSERT OR IGNORE INTO dialogue_exceptions
            SELECT s.identity FROM staging_plans s JOIN encode_previews e ON e.plan_key=s.plan_key
            WHERE s.choice='Planned' AND (e.flags & 4)<>0 AND length(s.identity)>0;
        UPDATE encode_previews SET flags=flags & ~4,output='',summary='',review='';
        PRAGMA user_version=16;
        UPDATE metadata SET revision=revision+1 WHERE id=1;
    )sql");
}

// Length framing lets paths and preset names contain punctuation. Only persist
// inputs that affect planning, never provider credentials or unrelated fields.
Text previewContext(const Settings& s) {
    Text result=L"phase10/review1/";
    auto append=[&](const Text& value) {result+=std::to_wstring(value.size())+L":"+value;};
    for (auto key:{L"Encode",L"EncodeGB",L"720p",L"1080p",L"720p-Subs",L"1080p-Subs",
                   L"presetFile",L"HandBrakeCLI",L"FFprobe",L"FFmpeg",L"Movie",L"TV",L"hardware",
                   L"exclude",L"temporary",L"stable",L"accept",L"recommend",L"candidate"}) {
        append(key);
        append(s.values.at(key));
    }
    for (auto roots:{&s.sources,&s.plex}) {
        append(std::to_wstring(roots->size()));
        for (auto& root:*roots) append(root.at(L"path"));
    }
    return result;
}

void initialize(Db& db,int version=16) {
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
    if (version>=2) installScanSchema(db);
    if (version>=3) installTracking(db);
    if (version>=4) installTitles(db);
    if (version>=5) installTitleContext(db);
    if (version>=6) installVisual(db);
    if (version>=7) installReview(db);
    if (version>=8) installQuality(db);
    if (version>=9) installTrackEvidence(db);
    if (version>=10) installPlans(db);
    if (version>=11) installTransfers(db);
    if (version>=12) installFolders(db);
    if (version>=13) installAnalysisIssues(db);
    if (version>=14) installFrameRates(db);
    if (version>=15) installPreviews(db);
    if (version>=16) installPreviewContext(db);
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
Schema referenceSchema(bool decisionsOnly,int version=16) {
    Db memory(L":memory:",true);
    if (decisionsOnly) memory.exec(decisionsTable);
    else initialize(memory,version);
    return schemaOf(memory);
}
void check(const Db& db,bool decisionsOnly=false) {
    static const auto full=referenceSchema(false);
    static const auto choices=referenceSchema(true);
    static const auto legacy=referenceSchema(false,1);
    static const auto second=referenceSchema(false,2);
    static const auto third=referenceSchema(false,3);
    static const auto fourth=referenceSchema(false,4);
    static const auto fifth=referenceSchema(false,5);
    static const auto sixth=referenceSchema(false,6);
    static const auto seventh=referenceSchema(false,7);
    static const auto eighth=referenceSchema(false,8);
    static const auto fifteenth=referenceSchema(false,15);
    static const auto fourteenth=referenceSchema(false,14);
    static const auto thirteenth=referenceSchema(false,13);
    static const auto twelfth=referenceSchema(false,12);
    static const auto eleventh=referenceSchema(false,11);
    static const auto tenth=referenceSchema(false,10);
    static const auto ninth=referenceSchema(false,9);
    auto version=scalar(db,"PRAGMA user_version");
    ensure(schemaOf(db)==(decisionsOnly?choices:version==L"1"?legacy:version==L"2"?second:
                         version==L"3"?third:version==L"4"?fourth:version==L"5"?fifth:version==L"6"?sixth:version==L"7"?seventh:version==L"8"?eighth:version==L"9"?ninth:version==L"10"?tenth:version==L"11"?eleventh:version==L"12"?twelfth:version==L"13"?thirteenth:version==L"14"?fourteenth:version==L"15"?fifteenth:full),
           L"Unexpected database structure. Check tables, indexes and change tracking.");
    ensure(scalar(db,"PRAGMA integrity_check")==L"ok" &&
           (version==L"1" || (!decisionsOnly && (version==L"2" || version==L"3" || version==L"4" || version==L"5" || version==L"6" || version==L"7" || version==L"8" || version==L"9" || version==L"10" || version==L"11" || version==L"12" || version==L"13" || version==L"14" || version==L"15" || version==L"16"))) &&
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
// Version 6 used inventory row numbers for pair decisions. Translate only
// records still bound to both original physical revisions in that database.
void upgradePairKeys(const Db& db) {
    Query saved(db,"SELECT identity,title,choice FROM decisions WHERE identity GLOB 'pair/*'");
    std::vector<Decision> previous;
    while (saved.row()) previous.push_back({saved.text(),saved.text(1),{},{},saved.text(2)});
    if (previous.empty()) return;
    std::map<Text,Copy> known;
    Query rows(db,"SELECT w.identity,w.file,w.revision,v.size,v.modified,v.digest,p.physical "
                  "FROM title_work w JOIN revisions v ON v.id=w.revision JOIN file_state p ON p.file=w.file "
                  "WHERE p.physical<>'' AND length(v.digest)=64");
    while (rows.row()) {
        Copy c;
        c.file=rows.number(1); c.revision=rows.number(2); c.bytes=rows.number(3);
        c.modified=rows.number(4); c.digest=rows.text(5); c.physical=rows.text(6);
        auto key=rows.text()+L"/"+std::to_wstring(c.file)+L"/"+std::to_wstring(c.revision);
        known.emplace(key,std::move(c));
    }
    for (auto d:previous) {
        auto split=d.key.find(L'|');
        if (split==Text::npos) continue;
        auto a=known.find(d.key.substr(5,split-5)),b=known.find(d.key.substr(split+1));
        if (a==known.end() || b==known.end()) continue;
        Comparison pair;
        pair.a=a->second; pair.b=b->second;
        if (pair.a.file>pair.b.file) std::swap(pair.a,pair.b);
        if (d.choice==L"Prefer A" || d.choice==L"Prefer B") {
            d.providerId=d.choice==L"Prefer A"?pair.a.stamp():pair.b.stamp();
            d.choice=L"Keeper";
        }
        Query drop(db,"DELETE FROM decisions WHERE identity=?");
        drop.bind(1,d.key); drop.row();
        d.key=pair.key();
        put(db,d);
    }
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

// SQLite's built-in lower() only folds ASCII. Compare literal Windows paths
// before pagination, preserving diacritics and treating wildcard characters literally.
static void pathContains(sqlite3_context* context,int,sqlite3_value** args) {
    auto path=static_cast<const wchar_t*>(sqlite3_value_text16(args[0]));
    auto term=static_cast<const wchar_t*>(sqlite3_value_text16(args[1]));
    if (!path || !term) { sqlite3_result_error_nomem(context); return; }
    sqlite3_result_int(context,!term[0] || FindStringOrdinal(FIND_FROMSTART,path,-1,term,-1,TRUE)>=0);
}

static Text displayTime(time_t when) {
    tm calendar{};
    wchar_t stamp[32]{};
    if (!localtime_s(&calendar,&when) && wcsftime(stamp,32,L"%Y-%m-%d %H:%M:%S",&calendar))
        return stamp;
    if (!gmtime_s(&calendar,&when) && wcsftime(stamp,32,L"%Y-%m-%d %H:%M:%S UTC",&calendar))
        return stamp;
    return L"Time unavailable";
}

struct Storage::State : Db {
    explicit State(const fs::path& path):Db(path,true) {
        checkSql(sqlite3_create_function(db,"path_contains",2,SQLITE_UTF16|SQLITE_DIRECTONLY,
                                        nullptr,pathContains,nullptr,nullptr));
        exec("PRAGMA foreign_keys=ON");
        check(*this);
        ensure(sqlite3_db_readonly(db,"main")==0,L"Database is read-only. Choose a writable local Data Folder.");
        auto version=scalar(*this,"PRAGMA user_version");
        if (version!=L"16") {
            Transaction tx(*this);
            if (version==L"1") installScanSchema(*this);
            if (version==L"1" || version==L"2") installTracking(*this);
            if (std::stoi(version)<4) installTitles(*this);
            if (std::stoi(version)<5) installTitleContext(*this);
            if (std::stoi(version)<6) installVisual(*this);
            if (std::stoi(version)<7) installReview(*this);
            if (std::stoi(version)<8) installQuality(*this);
            if (std::stoi(version)<9) installTrackEvidence(*this);
            if (std::stoi(version)<10) installPlans(*this);
            if (std::stoi(version)<11) installTransfers(*this);
            if (std::stoi(version)<12) installFolders(*this);
            if (std::stoi(version)<13) installAnalysisIssues(*this);
            if (std::stoi(version)<14) installFrameRates(*this);
            if (std::stoi(version)<15) installPreviews(*this);
            installPreviewContext(*this);
            if (version==L"6") upgradePairKeys(*this);
            check(*this);
            tx.commit();
        }
    }
};

Text stagingIntegrity(const Copy& source,const Settings& settings,const Canceled& stop) {
    auto clip=probeVideo(source,settings,stop);
    if (clip.duration<=0) return L"Cannot verify video stream or duration. Check FFprobe and the source.";
    for (auto at:{0LL,clip.duration*9/10}) {
        auto sample=decode(source,settings,at,250,clip.audio,stop,&clip);
        if (sample.frames.empty()) return L"Video sample failed. Check FFmpeg or review a possible incomplete download.";
        if (clip.audio && sample.pcm.empty()) return L"Audio sample failed. Review the source.";
    }
    return clip.audio?Text{}:L"Missing audio";
}

Storage::Storage(const Settings& settings,IntegrityCheck check):active(settings),integrity(std::move(check)) {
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
    try {
        state->exec("CREATE TEMP TABLE title_scope(role TEXT,path TEXT,rules TEXT,PRIMARY KEY(role,path))");
        Transaction tx(*state);
        titleSettings(active);
        updateTitles(active);
        tx.commit();
    } catch (...) { state.reset(); throw; }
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
        // Never publish a restored approval that the scheduler could replay.
        restored.exec("UPDATE transfers SET phase='Review',reason='Restored backup requires fresh approval' "
                      "WHERE phase IN ('Approved','Waiting');UPDATE metadata SET backed=0,day='',revision=revision+1");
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
        rows.push_back({displayTime(q.number()),q.text(1),q.text(2),q.text(3)});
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
    Query titles(*state,R"sql(
        SELECT r.role,r.path,sum(w.status='Pending' OR ctx.retry IS NOT NULL),sum(w.status='Unidentified')
        FROM title_work w JOIN files f ON f.id=w.file JOIN roots r ON r.id=f.root
        JOIN title_context ctx ON ctx.file=w.file
        JOIN title_scope scope ON scope.role=r.role AND scope.path=r.path
        JOIN scans sc ON sc.root=r.id AND scope.rules=substr(sc.rules,instr(sc.rules,char(10))+1)
        JOIN sightings obs ON obs.file=f.id AND obs.pass=sc.pass
        WHERE sc.status='Complete' AND obs.old_enough=1 AND f.available=1
          AND (ctx.retry IS NOT NULL OR (w.status IN ('Pending','Unidentified')
          AND NOT EXISTS(SELECT 1 FROM decisions d WHERE d.identity=w.identity AND d.choice IN ('User Verified','Exact copy'))))
        GROUP BY r.id
    )sql");
    while (titles.row()) for (auto& summary:result)
        if (summary.role==titles.text() && summary.path==titles.text(1)) {
            summary.pending=titles.number(2); summary.unidentified=titles.number(3);
        }
    // Count each extra independent copy once. Visual evidence cannot
    // establish how many bytes could be recovered.
    visitComparisons([&](const Comparison& pair) {
        if (pair.blocked || pair.runoff || pair.choice==L"Distinct") return;
        auto& extra=pair.b;
        for (auto& s:result) if (s.role==extra.role && s.path==extra.root) {
            if (pair.score) ++s.visual;
            else { ++s.duplicates; s.recoverable+=extra.bytes; }
        }
    });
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

std::vector<Text> Storage::scanReview(const ScanRoot& root,const Text& category,int offset,int limit,
                                       const Text& search) const {
    ensure(ready() && offset>=0 && limit>0);
    const char* sql=category==L"History"?R"sql(
        SELECT h.finished,'   # '||h.pass||'   '||h.status||
            '   '||h.examined||' examined   '||h.added||' new   '||h.modified||' modified   '||
            h.missing||' missing   '||h.errors||' errors   '||h.elapsed||' s'
        FROM scan_history h JOIN roots r ON r.id=h.root WHERE r.role=?1 AND r.path=?2
        ORDER BY h.pass DESC LIMIT ?3 OFFSET ?4
    )sql":category==L"Paths"?R"sql(
        SELECT h.observed,h.path,f.id
        FROM path_history h JOIN files f ON f.id=h.file JOIN roots r ON r.id=f.root
        WHERE r.role=?1 AND r.path=?2 AND path_contains(h.path,?5)
        ORDER BY h.observed DESC,h.rowid DESC LIMIT ?3 OFFSET ?4
    )sql":R"sql(
        SELECT 'Scan '||d.pass||'   '||d.category||'   '||d.path||'   '||d.detail
        FROM scan_details d JOIN roots r ON r.id=d.root JOIN scans s ON s.root=r.id
        WHERE r.role=?1 AND r.path=?2 AND
            ((d.category=?5 AND d.pass=s.pass) OR ?5='Details')
        ORDER BY d.pass DESC,d.category,d.path LIMIT ?3 OFFSET ?4
    )sql";
    Query q(*state,sql);
    q.bind(1,root.role()); q.bind(2,root.path); q.bind(3,limit); q.bind(4,offset);
    if (category!=L"History") q.bind(5,category==L"Paths"?search:category);
    std::vector<Text> result;
    while (q.row()) {
        if (category==L"History") result.push_back(displayTime(q.number())+q.text(1));
        else if (category==L"Paths")
            result.push_back(L"File "+q.text(2)+L"   "+displayTime(q.number())+L"   "+q.text(1));
        else result.push_back(q.text());
    }
    return result;
}

Text ScanControl::progress(unsigned long long seconds) const {
    long long done=processed.load(),files=credited.load()+done,estimate=expected.load();
    Text remaining=L"Estimating remaining work";
    if (!estimating && estimate>files && done>0 && seconds)
        remaining=L"~"+std::to_wstring(estimate-files)+L" left / ~"+
            std::to_wstring((estimate-files)*seconds/done)+L" s";
    return Text(pause?L"Pausing":L"Scanning")+L"   ·   "+std::to_wstring(examined.load())+
        L" checked this session   ·   "+std::to_wstring(files)+
        L" saved   ·   "+std::to_wstring(previousSeconds.load()+seconds)+L" s   ·   "+
        std::to_wstring(seconds?examined.load()/seconds:0)+L" files/s   ·   "+remaining;
}

void Storage::exportSummary(const fs::path& dest) const {
    checkOutput(dest);
    Staged tmp(dest);
    std::ofstream out(tmp.path,std::ios::binary);
    out<<"\xef\xbb\xbfRole,Folder,Status,Examined,New,Modified,Missing candidates,Waiting,Errors,Seconds,Exact extra copies,Unidentified,Potential exact bytes,Pending titles,Visual pairs\r\n";
    for (auto& s:summaries()) {
        csvValue(out,s.role); out<<','; csvValue(out,s.path); out<<','; csvValue(out,s.status);
        out<<','<<s.examined<<','<<s.added<<','<<s.modified<<','<<s.missing<<','<<s.deferred
           <<','<<s.errors<<','<<s.elapsed<<',';
        if (s.status==L"Complete" && s.role!=L"Quarantine")
            out<<s.duplicates<<','<<s.unidentified<<','<<s.recoverable<<','<<s.pending<<','<<s.visual;
        else out<<"Not analyzed,Not analyzed,Not analyzed,Not analyzed,Not analyzed";
        out<<"\r\n";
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
    bool remapped=false, offline=false;
    DWORD accessError=0;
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
    if (q.text()==L"Running" || q.text()==L"Finalizing") return true;
    if (q.number(2)>0) return (!q.number(3) || root.minutes>0) && now>=q.number(2);
    return root.minutes && now>=q.number(1)+root.minutes*60;
}

void detail(const Db& db,const Job& job,const Text& category,const Text& path,const Text& message) {
    Query q(db,"INSERT OR REPLACE INTO scan_details VALUES(?,?,?,?,?)");
    q.bind(1,job.id); q.bind(2,job.pass); q.bind(3,category); q.bind(4,path); q.bind(5,message); q.row();
}

PreviousFile lookup(const Db& db,const Job& job,const Text& name) {
    Query q(db,"SELECT v.size,v.modified,coalesce(v.digest,''),coalesce(p.physical,''),p.changed,p.since "
               "FROM files f JOIN revisions v ON v.id=(SELECT max(id) FROM revisions WHERE file=f.id) "
               "LEFT JOIN file_state p ON p.file=f.id WHERE f.root=? AND f.path=?");
    q.bind(1,job.id); q.bind(2,name);
    if (!q.row()) return {};
    return {q.text(3),q.text(2),q.number(),q.number(1),q.number(4),q.number(5),true};
}

void track(const Db& db,Id id,const Observation& file) {
    Query q(db,"INSERT OR REPLACE INTO file_state VALUES(?,?,?,?,?)");
    q.bind(1,id); q.bind(2,file.physical); q.bind(3,file.changeTicks);
    q.bind(4,file.since); q.bind(5,file.singleLink); q.row();
}

// The original uniqueness constraint reserves (root,path). Move a retired
// entry into a namespace Windows filenames cannot occupy. Keep its evidence.
void retire(const Db& db,Id id,bool displaced=false) {
    Query detach(db,"UPDATE files SET path=?||id,available=0 WHERE id=?");
    detach.bind(1,displaced?L":displaced:":L":retired:"); detach.bind(2,id); detach.row();
    Query forget(db,"DELETE FROM sightings WHERE file=?");
    forget.bind(1,id); forget.row();
}

bool saveFile(const Db& db,const Job& job,const Observation& file,time_t now) {
    auto name=file.relative.wstring();
    auto previous=lookup(db,job,name);
    Query prior(db,"SELECT f.id,t.pass,t.kind FROM files f LEFT JOIN sightings t ON t.file=f.id "
                   "WHERE f.root=? AND f.path=?");
    prior.bind(1,job.id); prior.bind(2,name);
    bool known=prior.row();
    Id id=known?prior.number():0;
    bool counted=known && prior.number(1)==job.pass;
    bool replacement=known && ((!previous.physical.empty() && !file.physical.empty() &&
                               previous.physical!=file.physical) ||
                               (!previous.digest.empty() && !file.digest.empty() && previous.digest!=file.digest));
    if (replacement) {
        // A different physical file now occupies the name. The original
        // may still be discovered elsewhere, including in a later pass.
        retire(db,id,!previous.physical.empty() && !file.physical.empty() && previous.physical!=file.physical);
        detail(db,job,L"Review",name,L"Replacement recorded with a new inventory ID");
        known=false;
    }
    bool changed=!known || previous.size!=Id(file.size) || previous.modified!=Id(file.modifiedTicks);
    if (!known) {
        Query add(db,"INSERT INTO files(root,path) VALUES(?,?)");
        add.bind(1,job.id); add.bind(2,name); add.row();
        id=sqlite3_last_insert_rowid(db.db);
        Query history(db,"INSERT INTO path_history VALUES(?,?,?)");
        history.bind(1,id); history.bind(2,(fs::path(job.root.path)/file.relative).wstring());
        history.bind(3,now); history.row();
    } else {
        Query back(db,"UPDATE files SET available=1 WHERE id=? AND available=0");
        back.bind(1,id); back.row();
    }
    if (changed) {
        Query revision(db,"INSERT INTO revisions(file,size,modified,digest) VALUES(?,?,?,?)");
        revision.bind(1,id); revision.bind(2,Id(file.size)); revision.bind(3,Id(file.modifiedTicks));
        revision.bind(4,file.digest); revision.row();
    } else if (previous.digest.empty() && !file.digest.empty()) {
        Query digest(db,"UPDATE revisions SET digest=? WHERE id=(SELECT max(id) FROM revisions WHERE file=?)");
        digest.bind(1,file.digest); digest.bind(2,id); digest.row();
    }
    track(db,id,file);
    Text kind=!known?L"New":changed?L"Modified":L"Unchanged";
    if (known && counted && (!changed || prior.text(2)==L"New")) kind=prior.text(2);
    Query sight(db,"INSERT OR REPLACE INTO sightings VALUES(?,?,?,?)");
    sight.bind(1,id); sight.bind(2,job.pass); sight.bind(3,kind); sight.bind(4,file.oldEnough); sight.row();
    return !counted;
}

// Revisit a destination seen before its source was scanned. Only consider
// the latest completed sighting of a newer ID with the same physical key.
void reconcile(const Db& db,const Job& job,Id now,Id interval,CpuPacer& cpu,
               std::map<Id,Id>& refresh,bool previousPass=false) {
    if (!Query(db,"SELECT 1 FROM files WHERE available=0 LIMIT 1").row()) return;
    Query fresh(db,R"sql(
        SELECT f.id,f.path,p.physical,p.single_link,v.size,v.modified,coalesce(v.digest,''),s.old_enough
        FROM files f JOIN file_state p ON p.file=f.id JOIN sightings s ON s.file=f.id
        JOIN revisions v ON v.id=(SELECT max(id) FROM revisions WHERE file=f.id)
        WHERE f.root=?1 AND s.pass=?2 AND f.available=1 AND (
            (?3=0 AND s.kind='New') OR
            (s.kind IN ('New','Unchanged') AND p.physical<>'' AND EXISTS (
                SELECT 1 FROM file_state old JOIN files prior ON prior.id=old.file
                WHERE old.physical=p.physical AND prior.id<f.id AND prior.available=0)))
    )sql");
    fresh.bind(1,job.id); fresh.bind(2,job.pass); fresh.bind(3,previousPass);
    struct Match { Id oldId,newId,oldRoot; Text name,oldName; };
    std::vector<Match> matches;
    while (fresh.row()) {
        cpu.pace({});
        Query candidates(db,R"sql(
            SELECT f.id,f.root,CASE WHEN s.file IS NULL THEN
                (SELECT path FROM path_history WHERE file=f.id ORDER BY rowid DESC LIMIT 1)
                ELSE f.path END,p.physical,p.single_link,v.size,v.modified,coalesce(v.digest,''),s.file IS NULL
            FROM files f JOIN file_state p ON p.file=f.id LEFT JOIN sightings s ON s.file=f.id
            JOIN revisions v ON v.id=(SELECT max(id) FROM revisions WHERE file=f.id)
            WHERE f.available=0 AND f.id IN (
                SELECT file FROM file_state WHERE ?1<>'' AND physical=?2
                UNION SELECT file FROM revisions WHERE ?3<>'' AND digest<>'' AND digest=?4
            ) AND (p.physical=?2 OR (?4<>'' AND v.digest=?4))
            AND (s.file IS NOT NULL OR (f.path=':displaced:'||f.id AND p.physical=?2 AND ?2<>''))
        )sql");
        candidates.bind(1,fresh.text(2)); candidates.bind(2,fresh.text(2));
        candidates.bind(3,fresh.text(6)); candidates.bind(4,fresh.text(6));
        if (!candidates.row()) continue;
        Match m{candidates.number(),fresh.number(),candidates.number(1),fresh.text(1),candidates.text(2)};
        if (candidates.number(8)) {
            Query source(db,"SELECT path FROM roots WHERE id=?");
            source.bind(1,m.oldRoot); ensure(source.row());
            m.oldName=fs::path(m.oldName).lexically_relative(source.text()).wstring();
        }
        bool exact=m.oldId<m.newId && !fresh.text(2).empty() && fresh.text(2)==candidates.text(3) &&
            fresh.number(3) && candidates.number(4) && fresh.number(4)==candidates.number(5) &&
            fresh.number(5)==candidates.number(6) &&
            (fresh.text(6).empty() || candidates.text(7).empty() || fresh.text(6)==candidates.text(7));
        // An equally plausible second destination must not receive or
        // displace the original identification, even across roots.
        Query active(db,"SELECT count(*) FROM file_state p JOIN files f ON p.file=f.id "
                        "WHERE p.physical=? AND f.available=1");
        active.bind(1,fresh.text(2));
        // Never discard an independently reviewed destination or collapse
        // a record that has accumulated its own revision or move history.
        Query independent(db,"SELECT EXISTS(SELECT 1 FROM decisions WHERE identity=?1 OR "
                             "identity=(SELECT identity FROM title_work WHERE file=?2)) OR "
                             "EXISTS(SELECT 1 FROM revisions WHERE file=?2 LIMIT 1 OFFSET 1) OR "
                             "EXISTS(SELECT 1 FROM path_history WHERE file=?2 LIMIT 1 OFFSET 1)");
        independent.bind(1,std::to_wstring(m.newId)); independent.bind(2,m.newId);
        if (exact && !candidates.row() && active.row() && active.number()==1 &&
            independent.row() && !independent.number()) matches.push_back(m);
        else detail(db,job,L"Review",m.name,L"Possible move from "+m.oldName+L" — identification held");
    }
    for (auto& m:matches) {
        cpu.pace({});
        Query seen(db,"SELECT old_enough FROM sightings WHERE file=?");
        seen.bind(1,m.newId); ensure(seen.row(),L"Provisional sighting unavailable.");
        bool stable=seen.number()!=0;
        Query hold(db,"SELECT since FROM file_state WHERE file=?");
        hold.bind(1,m.oldId);
        if (hold.row() && hold.number()>0 && now-hold.number()<interval) stable=false;
        retire(db,m.newId);
        Query provisional(db,"DELETE FROM path_history WHERE file=?");
        provisional.bind(1,m.newId); provisional.row();
        Query move(db,"UPDATE files SET root=?,path=?,available=1 WHERE id=?");
        move.bind(1,job.id); move.bind(2,m.name); move.bind(3,m.oldId); move.row();
        Query copy(db,"INSERT OR REPLACE INTO file_state SELECT ?,physical,changed,max(since,"
                      "(SELECT since FROM file_state WHERE file=?)),single_link FROM file_state WHERE file=?");
        copy.bind(1,m.oldId); copy.bind(2,m.oldId); copy.bind(3,m.newId); copy.row();
        Query carry(db,"UPDATE revisions SET digest=(SELECT digest FROM revisions WHERE file=? ORDER BY id DESC LIMIT 1) "
                       "WHERE id=(SELECT max(id) FROM revisions WHERE file=?) AND coalesce(digest,'')=''");
        carry.bind(1,m.newId); carry.bind(2,m.oldId); carry.row();
        Query sight(db,"INSERT OR REPLACE INTO sightings(pass,kind,old_enough,file) VALUES(?,'Moved',?,?)");
        sight.bind(1,job.pass); sight.bind(2,stable); sight.bind(3,m.oldId); sight.row();
        // Only the original inventory ID survives a confirmed move.
        for (auto sql:{"DELETE FROM file_state WHERE file=?","DELETE FROM revisions WHERE file=?",
                       "DELETE FROM files WHERE id=?"}) {
            Query drop(db,sql); drop.bind(1,m.newId); drop.row();
        }
        Query history(db,"INSERT INTO path_history VALUES(?,?,?)");
        history.bind(1,m.oldId); history.bind(2,(fs::path(job.root.path)/m.name).wstring());
        history.bind(3,now); history.row();
        detail(db,job,L"Moved",m.name,L"Previously "+m.oldName);
        Query clear(db,"DELETE FROM scan_details WHERE root=? AND pass=(SELECT pass FROM scans WHERE root=?) "
                       "AND category='Missing' AND path=?");
        clear.bind(1,m.oldRoot); clear.bind(2,m.oldRoot); clear.bind(3,m.oldName); clear.row();
        refresh[job.id]=job.pass;
        if (sqlite3_changes(db.db)) {
            Query source(db,"SELECT pass FROM scans WHERE root=?");
            source.bind(1,m.oldRoot);
            if (source.row()) refresh[m.oldRoot]=source.number();
        }
    }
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
        std::error_code ec;
        bool reachable=fs::is_directory(root.path,ec);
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
        job.offline=!reachable;
        job.accessError=ec?DWORD(ec.value()):ERROR_PATH_NOT_FOUND;
        job.remapped=reachable && !get.text(1).empty() && get.text(1)!=identity;
        if (reachable && get.text(1).empty()) {
            Query pin(db,"UPDATE roots SET volume=? WHERE id=?");
            pin.bind(1,identity); pin.bind(2,job.id); pin.row();
        }
        Query previous(db,"SELECT pass,status,rules,full,scheduled FROM scans WHERE root=?");
        previous.bind(1,job.id);
        bool known=previous.row();
        bool continuing=known && (previous.text(1)==L"Running" || previous.text(1)==L"Paused" || previous.text(1)==L"Finalizing");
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
        count.bind(1,job.id); ensure(count.row());
        Id expected=count.number();
        if (job.resumed) {
            Query done(db,"SELECT count(*) FROM files f JOIN sightings s ON s.file=f.id WHERE f.root=? AND s.pass=?");
            done.bind(1,job.id); done.bind(2,job.pass); ensure(done.row());
            control.credited+=done.number();
            Query saved(db,"SELECT expected,seconds FROM scan_progress WHERE root=?");
            saved.bind(1,job.id);
            if (saved.row()) { expected=saved.number(); control.previousSeconds+=saved.number(1); }
        } else {
            Query init(db,"INSERT OR REPLACE INTO scan_progress VALUES(?,?,0)");
            init.bind(1,job.id); init.bind(2,expected); init.row();
        }
        if (!expected) control.estimating=true;
        control.expected+=expected;
        tx.commit();
        jobs.push_back(job);
    }
    control.total=Id(jobs.size());
    auto plan=jobs;
    ScanLimits limits(settings);
    std::mutex writer;
    auto stopped=[&] { return control.pause.load() || control.interrupt.load(); };
    auto run=[&](const Job& job) {
        const auto began=seconds();
        CpuPacer cpu(std::stoi(settings.values.at(L"cpu")));
        Checkpoints checkpoints;
        checkpoints.full=job.full;
        checkpoints.charge=[&](unsigned bytes) {
            return cpu.pace(stopped) && limits.admit(job.host,bytes,stopped);
        };
        checkpoints.inspect=[&](Observation& item) {
            PreviousFile previous;
            {
                std::lock_guard<std::mutex> lock(writer);
                previous=lookup(db,job,item.relative.wstring());
            }
            auto prefix=job.host.empty()?Text{}:job.host+L"/";
            if (!prefix.empty() && previous.physical.find(prefix)==0) previous.physical.erase(0,prefix.size());
            auto code=inspectFile(fs::path(job.root.path)/item.relative,item,previous,job.full,now+seconds(),
                                  std::stoll(settings.values.at(L"stable"))*60,checkpoints.charge);
            if (!item.physical.empty()) item.physical=prefix+item.physical;
            return code;
        };
        Id carried=0;
        {
            std::lock_guard<std::mutex> lock(writer);
            Query elapsed(db,"SELECT seconds FROM scan_progress WHERE root=?");
            elapsed.bind(1,job.id); if (elapsed.row()) carried=elapsed.number();
        }
        if (job.resumed) {
            std::lock_guard<std::mutex> lock(writer);
            Query done(db,"SELECT path FROM checkpoints WHERE root=?");
            done.bind(1,job.id);
            while (done.row()) checkpoints.completed.insert(done.text());
        }
        std::vector<Observation> batch;
        std::vector<Text> completed;
        bool switched=false;
        auto lastFlush=seconds();
        auto flush=[&] {
            if (batch.empty() && completed.empty()) return;
            if (locationIdentity(job.root.path)!=job.identity) { switched=true; return; }
            std::lock_guard<std::mutex> lock(writer);
            Transaction tx(db);
            for (auto& item:batch) if (saveFile(db,job,item,now+seconds())) ++control.processed;
            Query tick(db,"UPDATE scan_progress SET seconds=? WHERE root=?");
            tick.bind(1,carried+seconds()-began); tick.bind(2,job.id); tick.row();
            for (auto& path:completed) {
                Query save(db,"INSERT OR IGNORE INTO checkpoints VALUES(?,?)");
                save.bind(1,job.id); save.bind(2,path); save.row();
            }
            tx.commit();
            batch.clear(); completed.clear();
            lastFlush=seconds();
        };
        checkpoints.finish=[&](const Text& path) {
            completed.push_back(path);
            if (completed.size()>=64 || seconds()-lastFlush>=2) flush();
        };
        auto result=job.offline?ScanResult{job.root.location,job.root.path,ScanState::Unavailable,0,0,0,1,job.accessError}:
            job.remapped?ScanResult{job.root.location,job.root.path,ScanState::Incomplete}:
            discoverRoot(settings,job.root,[&](const ScanResult&,const Observation& item) {
            batch.push_back(item);
            ++control.examined;
            if (batch.size()>=128 || seconds()-lastFlush>=2) flush();
        },[&]{return switched || stopped();},checkpoints);
        flush();
        if (switched) result.state=ScanState::Incomplete;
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
        if (job.remapped || switched) {
            status=L"Location changed";
            ++result.errors;
        }
        for (auto& issue:result.issues) detail(db,job,L"Error",issue.path,issue.detail);
        if (result.errors && result.issues.empty())
            detail(db,job,L"Error",L"",status+(result.firstError?L" / Windows error "+std::to_wstring(result.firstError):L""));
        for (auto& link:result.protectedPaths) detail(db,job,L"Skipped",link,L"Reparse point left untouched");
        if (complete && !job.resumed) {
            Query unseen(db,"SELECT f.id,f.path FROM files f JOIN sightings t ON f.id=t.file "
                            "WHERE f.root=? AND f.available=1 AND t.pass<>?");
            unseen.bind(1,job.id); unseen.bind(2,job.pass);
            std::vector<Id> absent;
            while (unseen.row()) {
                auto path=unseen.text(1);
                if (!included(path)) continue;
                bool protectedPath=false;
                for (auto& link:result.protectedPaths) {
                    auto prefix=link+L"\\";
                    if (link.empty() || !_wcsnicmp((path+L"\\").c_str(),prefix.c_str(),prefix.size())) {
                        protectedPath=true; break;
                    }
                }
                if (protectedPath) continue;
                detail(db,job,L"Missing",path,L"Absent during a complete scan. Record retained.");
                absent.push_back(unseen.number());
            }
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
        Query end(db,"UPDATE scans SET status=?,finished=?,retry=?,errors=?,missing=?,elapsed=?,"
                     "examined=?,added=?,modified=?,waiting=? WHERE root=?");
        // Keep completed discovery resumable until moves and summaries have
        // committed together. A crash here must not strand provisional IDs.
        end.bind(1,complete?L"Finalizing":status); end.bind(2,finished);
        end.bind(3,!complete && !canceled && result.errors && !job.remapped && !switched?
                   finished+60*std::stoll(settings.values.at(L"retry")):0);
        end.bind(4,Id(result.errors)); end.bind(5,missing); end.bind(6,carried+seconds()-began);
        for (int i=0;i<4;++i) end.bind(7+i,counts.number(i));
        end.bind(11,job.id);
        end.row();
        Query progress(db,"UPDATE scan_progress SET seconds=? WHERE root=?");
        progress.bind(1,carried+seconds()-began); progress.bind(2,job.id); progress.row();
        if (!canceled && !complete) {
            Text detail=job.root.role()+L" / "+status+L" / "+std::to_wstring(counts.number())+L" examined";
            if (result.firstError) detail+=L" / Windows error "+std::to_wstring(result.firstError);
            if (result.skippedLinks) detail+=L" / skipped links "+std::to_wstring(result.skippedLinks);
            record(Outcome::Failed,L"Inventory scan",detail,finished);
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
    if (plan.empty()) return;
    CpuPacer finalizeCpu(std::stoi(settings.values.at(L"cpu")));
    Transaction tx(db);
    std::map<Id,Id> refresh;
    auto interval=std::stoll(settings.values.at(L"stable"))*60;
    // A source-only scan can confirm absence after an earlier destination
    // scan. Reconcile only configured, completed roots with a matching key.
    for (const auto& root:roots) {
        Query pending(db,R"sql(
            SELECT r.id,s.pass FROM roots r JOIN scans s ON s.root=r.id
            WHERE r.role=? AND r.path=? AND s.status='Complete' AND EXISTS (
                SELECT 1 FROM files f JOIN file_state p ON p.file=f.id
                JOIN file_state old ON old.physical=p.physical JOIN files prior ON prior.id=old.file
                JOIN scans origin ON origin.root=prior.root
                WHERE f.root=r.id AND f.available=1 AND p.physical<>'' AND prior.id<f.id
                AND prior.available=0 AND origin.status='Finalizing')
        )sql");
        pending.bind(1,root.role()); pending.bind(2,root.path);
        if (pending.row()) {
            Job other;
            other.root=root; other.id=pending.number(); other.pass=pending.number(1);
            reconcile(db,other,now+seconds(),interval,finalizeCpu,refresh,true);
        }
    }
    for (auto& job:plan) {
        refresh[job.id]=job.pass;
        Query completed(db,"SELECT status FROM scans WHERE root=?");
        completed.bind(1,job.id);
        if (completed.row() && completed.text()==L"Finalizing") {
            reconcile(db,job,now+seconds(),interval,finalizeCpu,refresh);
            Query finish(db,"UPDATE scans SET status='Complete' WHERE root=?");
            finish.bind(1,job.id); finish.row();
            Query report(db,"SELECT examined,(SELECT count(*) FROM scan_details WHERE root=?1 AND pass=?2 AND category='Skipped') "
                            "FROM scans WHERE root=?1");
            report.bind(1,job.id); report.bind(2,job.pass); ensure(report.row());
            Text message=job.root.role()+L" / Complete / "+std::to_wstring(report.number())+L" examined";
            if (report.number(1)) message+=L" / skipped links "+std::to_wstring(report.number(1));
            record(Outcome::Completed,L"Inventory scan",message,now+seconds());
            ++control.completed;
        }
    }
    for (auto [rootId,pass]:refresh) {
        Query update(db,"UPDATE scans SET missing=(SELECT count(*) FROM scan_details WHERE root=? AND pass=? AND category='Missing'),"
                        "added=(SELECT count(*) FROM sightings s JOIN files f ON f.id=s.file WHERE f.root=? AND s.pass=? AND s.kind='New'),"
                        "waiting=(SELECT count(*) FROM sightings s JOIN files f ON f.id=s.file WHERE f.root=?1 AND s.pass=?2 AND s.old_enough=0) WHERE root=?5");
        update.bind(1,rootId); update.bind(2,pass); update.bind(3,rootId); update.bind(4,pass); update.bind(5,rootId); update.row();
        Query history(db,"INSERT OR REPLACE INTO scan_history SELECT root,pass,finished,status,examined,added,modified,missing,"
                         "errors,elapsed FROM scans WHERE root=? AND status NOT IN ('Running','Paused')");
        history.bind(1,rootId); history.row();
    }
    titleSettings(settings);
    updateTitles(settings);
    tx.commit();
}

namespace {
constexpr char eligibleTitles[]=R"sql(
    FROM title_work w JOIN files f ON f.id=w.file JOIN roots r ON r.id=f.root
    JOIN scans sc ON sc.root=f.root JOIN sightings obs ON obs.file=f.id
    JOIN title_scope scope ON scope.role=r.role AND scope.path=r.path
        AND scope.rules=substr(sc.rules,instr(sc.rules,char(10))+1)
    JOIN revisions v ON v.id=w.revision
    JOIN file_state p ON p.file=f.id JOIN title_context ctx ON ctx.file=f.id
    LEFT JOIN decisions d ON d.identity=w.identity AND d.choice IN ('User Verified','Exact copy')
    WHERE sc.status='Complete' AND obs.pass=sc.pass AND obs.old_enough=1 AND f.available=1
)sql";
Text rejectedKey(const TitleReview& row,const Candidate& c) {
    return row.key+L"/reject/"+row.digest+L"/"+c.provider+L"/"+c.id;
}
Text evidenceKey(const Evidence& e) {
    return requestFor(e).key()+L"\n"+e.episodeTitle+L"\n"+e.edition+(e.ambiguous?L"\n?":L"");
}
Text scorePolicy(const Settings& s) {
    return s.values.at(L"accept")+L"/"+s.values.at(L"recommend")+L"/"+s.values.at(L"candidate");
}
void saveAssessment(const Db& db,const TitleReview& row) {
    Query save(db,"UPDATE title_work SET status=?,likely=?,updated=? WHERE file=? AND revision=?");
    save.bind(1,row.status);
    save.bind(2,!row.verified.empty()?row.verified:
              row.items.empty() || row.items.front().rejected?Text{}:row.items.front().title);
    save.bind(3,time(nullptr)); save.bind(4,row.file); save.bind(5,row.revision); save.row();
}
}

namespace {
void setScope(const Db& db,const Settings& settings) {
    db.exec("DELETE FROM title_scope");
    for (auto& root:scanRoots(settings)) {
        if (root.location==Location::Quarantine) continue;
        Query add(db,"INSERT INTO title_scope VALUES(?,?,?)");
        add.bind(1,root.role()); add.bind(2,root.path);
        add.bind(3,settings.values.at(L"temporary")+L"\n"+settings.values.at(L"stable")+
                   L"\n"+settings.values.at(L"exclude")+L"\n"+root.exclude);
        add.row();
    }
}

// Use the same completed, in-scope observations as Review. Hard links
// are not independent physical copies and must not count towards savings.
void checkCoverageStop(const Canceled& stop) {
    if (stop && stop()) throw StorageError{L"Coverage stopped. No partial results published."};
}
std::vector<Copy> copies(const Db& db,bool exactOnly,bool includeVisual=false,Id selected=0,const Canceled& stop={}) {
    auto sql=std::string("SELECT f.id,v.id,v.size,r.path,f.path,r.role,v.digest,p.physical,w.identity,"
        "coalesce(d.title,''),coalesce(d.provider,''),coalesce(d.provider_id,''),ctx.conflict,"
        "ctx.retry IS NOT NULL,w.status,coalesce(d.choice,''),v.modified,p.changed,"
        "EXISTS(SELECT 1 FROM analysis_issues WHERE digest=v.digest),"
        "coalesce((SELECT numbering FROM episode_numbers WHERE identity=w.identity),'') ")+eligibleTitles;
    sql+=" AND v.size>0 AND length(v.digest)=64 AND p.physical<>'' AND p.single_link=1 ";
    if (exactOnly) {
        sql+=" AND v.digest IN (SELECT digest FROM revisions WHERE digest<>'' GROUP BY digest HAVING count(*)>1";
        if (includeVisual) sql+=" UNION SELECT a FROM visual_match UNION SELECT b FROM visual_match";
        sql+=")";
    }
    if (selected) sql+=" AND f.id=?";
    sql+=" ORDER BY f.id";
    Query q(db,sql.c_str());
    if (selected) q.bind(1,selected);
    std::vector<Copy> rows;
    while (q.row()) {
        checkCoverageStop(stop);
        Copy c;
        c.file=q.number(); c.revision=q.number(1); c.bytes=q.number(2);
        c.root=q.text(3); c.path=(fs::path(c.root)/q.text(4)).wstring(); c.role=q.text(5);
        c.digest=q.text(6); c.physical=q.text(7); c.key=q.text(8);
        c.verified=q.text(9); c.provider=q.text(10); c.providerId=q.text(11);
        c.conflict=q.number(12)!=0 || q.number(18)!=0;
        c.numberingOverride=q.text(19);
        c.held=q.number(13)!=0 || q.text(14)==L"Deferred";
        c.inherited=q.text(15)==L"Exact copy";
        c.modified=q.number(16); c.changed=q.number(17);
        rows.push_back(std::move(c));
    }
    return rows;
}

Text pairChoice(const Db& db,const Comparison& pair) {
    Query q(db,"SELECT choice,provider_id FROM decisions WHERE identity=?");
    q.bind(1,pair.key());
    if (!q.row()) return {};
    if (q.text()==L"Keeper") return q.text(1)==pair.a.stamp()?L"Prefer A":L"Prefer B";
    return q.text();
}
}

Copy Storage::playable(const TitleReview& item) const {
    ensure(ready() && item.file!=0);
    auto rows=copies(*state,false,false,item.file);
    ensure(rows.size()==1 && rows.front().revision==item.revision && rows.front().path==item.path &&
           rows.front().key==item.key,L"This video changed. Refresh Review before opening it.");
    return rows.front();
}

void Storage::reuseCopies() {
    // An inherited value never acts as a new source of authority.
    auto rows=copies(*state,true);
    std::map<Text,const Copy*> sources;
    for (auto& c:rows) if (!c.verified.empty() && !c.inherited) {
        auto [it,first]=sources.emplace(c.digest,&c);
        if (c.conflict || c.held || (!first && it->second && !copyConflict(*it->second,c).empty()))
            it->second=nullptr;
    }
    for (auto& c:rows) {
        if (!c.verified.empty() && !c.inherited) continue;
        auto it=sources.find(c.digest);
        if (it==sources.end()) continue;
        auto source=it->second;
        auto target=c;
        if (target.inherited) target.verified.clear();
        bool ok=source && source->physical!=c.physical && source->bytes==c.bytes &&
                !c.held && copyConflict(*source,target).empty();
        if (ok) {
            Comparison pair;
            pair.a=*source; pair.b=c;
            Query reject(*state,"SELECT 1 FROM decisions WHERE identity=? AND choice='Rejected'");
            reject.bind(1,c.key+L"/reject/"+c.digest+L"/"+source->provider+L"/"+source->providerId);
            ok=!reject.row() && pairChoice(*state,pair)!=L"Distinct";
        }
        if (ok && (!c.inherited || c.verified!=source->verified || c.providerId!=source->providerId ||
                   c.provider!=source->provider)) {
            put(*state,{c.key,source->verified,source->provider,source->providerId,L"Exact copy"});
            record(Outcome::Completed,L"Identification reused",L"Matching full SHA-256");
        } else if (!ok && c.inherited) {
            Query drop(*state,"DELETE FROM decisions WHERE identity=? AND choice='Exact copy'");
            drop.bind(1,c.key); drop.row();
            Query reset(*state,"UPDATE title_work SET status='Pending',likely='' WHERE file=? AND status='User Verified'");
            reset.bind(1,c.file); reset.row();
            saveAssessment(*state,title(c.file,active));
        }
    }
}

void Storage::analyze(const Settings& settings,Analysis& progress,bool fresh,const Sampler& sampler) {
    ensure(ready() && settings.sources==active.sources && settings.plex==active.plex &&
           fs::path(settings.values.at(L"data"))/L"MOP.sqlite"==file && validate(settings).empty(),
           L"Check saved locations and restart after changing the Data Folder.");
    // Keep every decoder and checkpoint on its own SQLite connection.
    // The desktop retains its own short read and decision transactions.
    Db worker(file,true);
    worker.exec("PRAGMA foreign_keys=ON");
    worker.exec("CREATE TEMP TABLE title_scope(role TEXT,path TEXT,rules TEXT,PRIMARY KEY(role,path))");
    setScope(worker,settings);
    auto rows=copies(worker,false);
    worker.exec("CREATE TEMP TABLE targets(digest TEXT PRIMARY KEY)");
    {
        Transaction tx(worker);
        for (auto& c:rows) {
            Query add(worker,"INSERT OR IGNORE INTO targets VALUES(?)");
            add.bind(1,c.digest); add.row();
        }
        if (fresh) {
            worker.exec("INSERT OR REPLACE INTO visual_pending SELECT digest,0 FROM targets");
            worker.exec("UPDATE metadata SET revision=revision+1 WHERE id=1");
        }
        tx.commit();
    }
    auto nextCheck=GetTickCount64()+15000;
    auto stop=[&] {
        if (GetTickCount64()>=nextCheck) {
            nextCheck=GetTickCount64()+15000;
            for (auto& root:scanRoots(settings))
                if (eligible(worker,root,ScanMode::Due,time(nullptr))) progress.yielded=true;
        }
        return progress.pause || progress.yielded;
    };
    std::map<Text,Visual> cache;
    progress.total=int(rows.size());
    for (auto& c:rows) {
        if (stop()) return;
        if (!cache.count(c.digest)) {
            Visual v;
            {
                Query q(worker,"SELECT runtime,technical,substr(frames,1,?2),length(frames),fps_milli "
                               "FROM visual_cache JOIN visual_rates USING(digest) WHERE digest=?1 "
                               "AND algorithm=5 AND NOT EXISTS(SELECT 1 FROM visual_pending WHERE digest=?1 AND sampled=0)");
                q.bind(1,c.digest); q.bind(2,frameCount*frameSize);
                if (q.row() && q.number(3)==frameCount*frameSize+denseCount(q.number())*denseSize)
                    v={q.number(),q.text(1),q.text(2),{},{},int(q.number(4))};
            }
            if (v.frames.size()!=frameCount*frameSize) {
                v=sampler(c,settings,stop);
                if (stop()) return;
                auto needsTimeline=[](const Visual& clip) {
                    return clip.milliseconds>0 && clip.frames.size()==frameCount*frameSize &&
                        clip.dense.size()!=size_t(denseCount(clip.milliseconds)*denseSize);
                };
                if (needsTimeline(v)) {
                    ++progress.retried;
                    auto retry=sampler(c,settings,stop);
                    if (stop()) return;
                    if (retry.milliseconds==v.milliseconds && retry.frames==v.frames && !needsTimeline(retry))
                        v=std::move(retry);
                    else {
                        ++progress.incomplete;
                        v.dense.clear();
                        v.technical=L"Timeline incomplete · "+v.technical;
                    }
                }
                bool incompleteTimeline=needsTimeline(v);
                Transaction tx(worker);
                if (v.frames.size()!=frameCount*frameSize || v.milliseconds<=0) {
                    Query drop(worker,"DELETE FROM visual_cache WHERE digest=?");
                    drop.bind(1,c.digest); drop.row();
                    Query clear(worker,"DELETE FROM visual_match WHERE a=?1 OR b=?1");
                    clear.bind(1,c.digest); clear.row();
                    ++progress.failed;
                    v={};
                } else {
                    Query save(worker,"INSERT OR REPLACE INTO visual_cache VALUES(?,5,?,?,?)");
                    save.bind(1,c.digest); save.bind(2,v.milliseconds);
                    save.bind(3,v.technical); save.bind(4,v.frames+v.dense); save.row();
                    Query rate(worker,"INSERT OR REPLACE INTO visual_rates VALUES(?,?)");
                    rate.bind(1,c.digest); rate.bind(2,v.fpsMilli); rate.row();
                    Query quality(worker,"INSERT OR REPLACE INTO quality VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
                    quality.bind(1,c.digest);
                    auto& x=v.quality;
                    int column=2;
                    for (auto value:{x.width,x.height,x.detail,x.noise,x.blocks,x.frames,x.audio,x.englishSubs,x.forced,x.unknown,
                                     x.bitrate,x.full,x.signs})
                        quality.bind(column++,value);
                    quality.bind(column,x.audioCodec);
                    quality.row();
                    Text{}.swap(v.dense);
                }
                // A failed or incomplete decode is a review hold, not a diagnosis.
                // Clear it only on a complete sample of the same content.
                if (!v.milliseconds || incompleteTimeline) {
                    Query issue(worker,"INSERT OR REPLACE INTO analysis_issues VALUES(?,?)");
                    issue.bind(1,c.digest);
                    issue.bind(2,v.milliseconds?Text(L"Timeline incomplete. Check playback and retry."):
                        Text(L"Sampling failed. Check playback, file access and decoding tools."));
                    issue.row();
                } else {
                    Query clear(worker,"DELETE FROM analysis_issues WHERE digest=?");
                    clear.bind(1,c.digest); clear.row();
                }
                Query finish(worker,"UPDATE visual_pending SET sampled=1 WHERE digest=?");
                finish.bind(1,c.digest); finish.row();
                worker.exec("UPDATE metadata SET revision=revision+1 WHERE id=1");
                tx.commit();
            }
            if (v.milliseconds>0) cache.emplace(c.digest,std::move(v));
        }
        ++progress.done;
    }
    auto policy=settings;
    policy.values[L"possible"]=L"0";
    policy.values[L"high"]=L"99";
    auto readDense=[&](const Text& digest) {
        Query q(worker,"SELECT substr(frames,?2) FROM visual_cache WHERE digest=?1 AND algorithm=5");
        q.bind(1,digest); q.bind(2,frameCount*frameSize+1);
        return q.row()?q.text():Text{};
    };
    // Sampling can create or clear playback holds. Compare the current
    // evidence so a successful retry is reflected in this same pass.
    rows=copies(worker,false);
    auto pairs=visualPairs(rows,cache,policy,stop,readDense);
    if (stop()) return;
    Transaction tx(worker);
    worker.exec("DELETE FROM visual_pending WHERE digest IN targets");
    worker.exec("DELETE FROM visual_match WHERE a IN targets AND b IN targets");
    for (auto& p:pairs) {
        if (stop()) return;
        Query save(worker,"INSERT INTO visual_match VALUES(?,?,?,?,?)");
        save.bind(1,p.a.digest); save.bind(2,p.b.digest); save.bind(3,p.score);
        save.bind(4,p.reordered); save.bind(5,p.evidence); save.row();
        Query proof(worker,"INSERT INTO visual_check VALUES(?,?,?)");
        proof.bind(1,p.a.digest); proof.bind(2,p.b.digest);
        proof.bind(3,p.confirmed?1:p.gap?-1:0); proof.row();
    }
    worker.exec("UPDATE metadata SET revision=revision+1 WHERE id=1");
    tx.commit();
}

void Storage::visitComparisons(const std::function<void(const Comparison&)>& visit,const Canceled& stop) const {
    ensure(ready());
    auto rows=copies(*state,true,true,0,stop);
    std::map<Text,const Copy*> first,byStamp;
    std::map<Text,std::vector<const Copy*>> groups;
    std::set<Text> displayed,defeated;
    auto exact=[&](const Copy& a,const Copy& b,bool runoff) {
        if (a.physical==b.physical || a.bytes!=b.bytes || a.digest!=b.digest) return;
        Comparison pair;
        pair.a=a; pair.b=b;
        if (pair.a.file>pair.b.file) std::swap(pair.a,pair.b);
        if (!displayed.insert(pair.key()).second) return;
        auto conflict=copyConflict(pair.a,pair.b);
        pair.blocked=!conflict.empty();
        pair.band=pair.blocked?L"Review required":runoff?L"Choose final keeper":L"Exact duplicate";
        pair.runoff=runoff;
        pair.evidence=L"Full SHA-256 match";
        if (pair.blocked) pair.evidence+=L" · "+conflict;
        pair.choice=pairChoice(*state,pair);
        if (!pair.blocked) {
            if (pair.choice==L"Prefer A") defeated.insert(pair.b.stamp());
            if (pair.choice==L"Prefer B") defeated.insert(pair.a.stamp());
        }
        visit(pair);
    };
    for (auto& c:rows) {
        checkCoverageStop(stop);
        Query info(*state,"SELECT v.technical,q.width,q.height,q.detail,q.noise,q.blocks,q.frames,q.audio,q.english,q.forced,q.unknown,"
                          "q.bitrate,q.full_dialog,q.signs,q.audio_codec "
                          "FROM visual_cache v JOIN quality q ON v.digest=q.digest WHERE v.digest=? AND v.algorithm=5");
        info.bind(1,c.digest);
        if (info.row()) {
            c.technical=info.text();
            auto& x=c.quality;
            int column=1;
            for (auto value:{&x.width,&x.height,&x.detail,&x.noise,&x.blocks,&x.frames,&x.audio,&x.englishSubs,&x.forced,&x.unknown,
                             &x.bitrate,&x.full,&x.signs})
                *value=int(info.number(column++));
            x.audioCodec=info.text(column);
        }
        byStamp.emplace(c.stamp(),&c);
        groups[c.digest].push_back(&c);
        first.emplace(c.digest,&c);
    }
    // Replay previously reviewed edges even if discovery order changed.
    Query saved(*state,"SELECT identity FROM decisions WHERE identity GLOB 'pair2/*'");
    while (saved.row()) {
        checkCoverageStop(stop);
        auto key=saved.text();
        auto split=key.find(L'|');
        if (split==Text::npos) continue;
        auto x=byStamp.find(key.substr(6,split-6)),y=byStamp.find(key.substr(split+1));
        if (x==byStamp.end() || y==byStamp.end()) continue;
        auto& a=*x->second; auto& b=*y->second;
        exact(a,b,first[a.digest]!=&a && first[a.digest]!=&b);
    }
    for (auto& [digest,group]:groups) {
        checkCoverageStop(stop);
        if (group.size()<2) continue;
        auto anchor=group.front();
        for (size_t i=1;i<group.size();++i) exact(*anchor,*group[i],false);
        if (!defeated.count(anchor->stamp())) continue;
        const Copy* lead=nullptr;
        for (auto c:group) if (!defeated.count(c->stamp())) {
            if (!lead) lead=c;
            else if (copyConflict(*lead,*c).empty()) exact(*lead,*c,true);
        }
    }
    auto threshold=[&](const wchar_t* key){ return std::stoi(active.values.at(key)); };
    Query hits(*state,"SELECT m.a,m.b,m.score,m.reordered,m.evidence,coalesce(v.proof,0),"
                     "EXISTS(SELECT 1 FROM visual_pending WHERE digest IN (m.a,m.b)) FROM visual_match m "
                     "LEFT JOIN visual_check v ON m.a=v.a AND m.b=v.b WHERE m.score>=? ORDER BY m.score DESC,m.a,m.b");
    hits.bind(1,threshold(L"possible"));
    while (hits.row()) {
        checkCoverageStop(stop);
        auto a=first.find(hits.text()),b=first.find(hits.text(1));
        if (a==first.end() || b==first.end() || a->second->physical==b->second->physical) continue;
        Comparison p;
        p.a=*a->second; p.b=*b->second;
        p.score=int(hits.number(2)); p.reordered=hits.number(3)!=0;
        auto conflict=copyConflict(p.a,p.b);
        if (p.reordered) conflict+=L" Scene order may differ";
        p.pending=hits.number(6)!=0;
        p.gap=hits.number(5)<0;
        p.confirmed=!p.pending && hits.number(5)==1;
        if (!p.confirmed) p.score=std::min(p.score,threshold(L"high")-1);
        if (p.score<threshold(L"possible")) continue;
        p.blocked=!conflict.empty() || p.gap || p.pending;
        if (p.pending) conflict=L"Fresh analysis incomplete";
        p.band=p.blocked?L"Review required":p.score>=threshold(L"high")?L"High confidence":
               p.score>=threshold(L"probable")?L"Probable duplicate":L"Possible duplicate";
        auto evidence=hits.text(4);
        if (auto percent=evidence.find(L"% · ");percent<4) evidence.erase(0,percent+4);
        p.evidence=std::to_wstring(p.score)+L"% · "+(conflict.empty()?Text{}:conflict+L" · ")+evidence;
        p.choice=pairChoice(*state,p);
        visit(p);
    }
}

std::vector<Comparison> Storage::comparisons(bool history,bool all) const {
    std::vector<Comparison> result;
    visitComparisons([&](const Comparison& p) {
        if (all || history==!p.choice.empty()) result.push_back(p);
    });
    return result;
}

Comparison Storage::comparisonAt(bool history,size_t& index,size_t& count) const {
    count=0;
    Comparison selection;
    visitComparisons([&](const Comparison& pair) {
        if (history!=!pair.choice.empty()) return;
        if (!count || count==index) selection=pair;
        ++count;
    });
    if (index>=count) index=0;
    return selection;
}

void Storage::reviewPair(const Comparison& reviewed,PairChoice choice) {
    ensure(ready());
    Transaction tx(*state);
    Comparison matched;
    std::map<Text,std::vector<Text>> wins;
    visitComparisons([&](const Comparison& p) {
        if (p.key()==reviewed.key() && p.a.unchanged(reviewed.a) && p.b.unchanged(reviewed.b) &&
               p.pending==reviewed.pending && p.confirmed==reviewed.confirmed && p.blocked==reviewed.blocked && p.score==reviewed.score && p.runoff==reviewed.runoff &&
               p.choice==reviewed.choice && p.band==reviewed.band && p.evidence==reviewed.evidence) matched=p;
        if (!p.blocked && p.a.digest==reviewed.a.digest && p.b.digest==reviewed.a.digest && p.key()!=reviewed.key()) {
            if (p.choice==L"Prefer A") wins[p.a.stamp()].push_back(p.b.stamp());
            if (p.choice==L"Prefer B") wins[p.b.stamp()].push_back(p.a.stamp());
        }
    });
    ensure(matched.a.file,L"These files or the comparison changed. Review again.");
    ensure(!matched.pending,L"Resume the fresh comparison before saving a decision.");
    bool keep=choice==PairChoice::KeepA || choice==PairChoice::KeepB;
    ensure(!keep || !matched.blocked,L"Resolve conflicting evidence first.");
    Text action=choice==PairChoice::KeepA?L"Prefer A":choice==PairChoice::KeepB?L"Prefer B":
                choice==PairChoice::Distinct?L"Distinct":choice==PairChoice::Defer?L"Deferred":L"Reset";
    if (choice==PairChoice::Reset) {
        Query drop(*state,"DELETE FROM decisions WHERE identity=?");
        drop.bind(1,matched.key()); drop.row();
    } else if (keep) {
        auto& preferred=choice==PairChoice::KeepA?matched.a:matched.b;
        // Do not let a history edit produce a cycle with no possible keeper.
        std::vector<Text> todo{choice==PairChoice::KeepA?matched.b.stamp():matched.a.stamp()};
        std::set<Text> seen;
        while (!todo.empty()) {
            auto current=todo.back();
            todo.pop_back();
            ensure(current!=preferred.stamp(),L"Conflicting preferences. Return an earlier choice to review first.");
            if (seen.insert(current).second) for (auto& next:wins[current]) todo.push_back(next);
        }
        put(*state,{matched.key(),matched.band,L"",preferred.stamp(),L"Keeper"});
    } else put(*state,{matched.key(),matched.band,L"",L"",action});
    if (choice==PairChoice::Distinct || choice==PairChoice::Reset) reuseCopies();
    record(Outcome::Completed,L"Comparison review",action+L" · No file operation");
    tx.commit();
}

// Called in the scan finalization transaction, after provisional move IDs
// have been reconciled. A rescan never initiates an external request here.
void Storage::updateTitles(const Settings& settings) {
    auto& db=*state;
    for (auto& root:scanRoots(settings)) {
        if (root.location==Location::Quarantine) continue;
        Query rows(db,R"sql(
            SELECT f.id,f.path,v.id,v.digest,p.physical,coalesce(w.identity,''),
                   coalesce(ctx.evidence,''),coalesce(w.revision,0),coalesce(w.lookup,''),
                   EXISTS(SELECT 1 FROM decisions WHERE identity=w.identity AND choice='User Verified'),
                   coalesce(ctx.conflict,0)
            FROM roots r JOIN files f ON f.root=r.id JOIN scans sc ON sc.root=r.id
            JOIN sightings t ON t.file=f.id JOIN file_state p ON p.file=f.id
            JOIN revisions v ON v.id=(SELECT max(id) FROM revisions WHERE file=f.id)
            LEFT JOIN title_work w ON w.file=f.id
            LEFT JOIN title_context ctx ON ctx.file=f.id
            WHERE r.role=? AND r.path=? AND sc.status='Complete' AND f.available=1
              AND t.pass=sc.pass AND t.old_enough=1 AND length(v.digest)=64
              AND (ctx.file IS NULL OR w.revision<>v.id OR ctx.path<>r.path||char(10)||f.path
                   OR substr(ctx.evidence,1,3)<>'v2:')
        )sql");
        rows.bind(1,root.role()); rows.bind(2,root.path);
        while (rows.row()) {
            fs::path name=rows.text(1);
            if (!videoName(name)) {
                Query drop(db,"DELETE FROM title_work WHERE file=?");
                drop.bind(1,rows.number()); drop.row();
                continue;
            }
            auto evidence=parseTitle(fs::path(root.path)/name);
            auto fingerprint=evidenceKey(evidence);
            auto previous=rows.text(5);
            auto key=L"title/"+rows.text(3)+L"/"+rows.text(4);
            bool legacy=rows.text(6).empty() && !previous.empty();
            bool changed=legacy?(!rows.text(8).empty() && rows.text(8)!=requestFor(evidence).key()):
                         !previous.empty() && rows.text(6)!=fingerprint && rows.text(6)!=L"v2:"+fingerprint;
            bool revised=rows.number(7)!=rows.number(2);
            // Rebind a confirmed decision only within the same inventory
            // record on the same physical file. Replacements get a new ID.
            if (!previous.empty() && previous!=key && rows.number(9)) {
                const auto physical=rows.text(4);
                if (!physical.empty() && previous.size()==key.size() &&
                    previous.compare(previous.size()-physical.size(),physical.size(),physical)==0) {
                    Query rebind(db,"UPDATE decisions SET identity=? WHERE identity=? AND choice='User Verified'");
                    rebind.bind(1,key); rebind.bind(2,previous); rebind.row();
                } else {
                    // Leave the original decision intact for manual recovery.
                    changed=true;
                }
            }
            if (changed || revised || previous!=key) {
                // A derived label has no independent authority on a rename.
                // Reuse only after checking the source in the current scope.
                Query discard(db,"DELETE FROM decisions WHERE identity=? AND choice='Exact copy'");
                discard.bind(1,previous); discard.row();
            }
            if (revised || changed || previous!=key) {
                Query add(db,"INSERT OR REPLACE INTO title_work VALUES(?,?,?,'','Pending','',?,'')");
                add.bind(1,rows.number()); add.bind(2,rows.number(2)); add.bind(3,key);
                add.bind(4,time(nullptr)); add.row();
            }
            Query context(db,"INSERT INTO title_context(file,path,evidence,conflict,policy) VALUES(?,?,?,?,?) "
                             "ON CONFLICT(file) DO UPDATE SET path=excluded.path,evidence=excluded.evidence");
            context.bind(1,rows.number()); context.bind(2,root.path+L"\n"+rows.text(1));
            context.bind(3,L"v2:"+fingerprint); context.bind(4,(changed || rows.number(10)) && rows.number(9));
            context.bind(5,legacy?Text{}:scorePolicy(settings)); context.row();
        }
    }
    refreshAssessments();
    reuseCopies();
}

long long Storage::nextTitle(long long from,bool backwards,const Text& filter) const {
    ensure(ready());
    std::string sql=std::string("SELECT w.file ")+eligibleTitles;
    if (filter==L"Playback issues") sql+=" AND EXISTS(SELECT 1 FROM analysis_issues WHERE digest=v.digest)";
    else if (filter==L"User Verified") sql+=" AND d.identity IS NOT NULL";
    else if (filter==L"Review required") sql+=" AND ((w.status=?1 AND d.identity IS NULL) OR "
        "EXISTS(SELECT 1 FROM title_context WHERE file=w.file AND conflict=1))";
    else if (filter==L"Pending") sql+=" AND (w.status='Pending' AND d.identity IS NULL OR "
        "EXISTS(SELECT 1 FROM title_context WHERE file=w.file AND retry IS NOT NULL))";
    else if (!filter.empty()) sql+=" AND w.status=?1 AND d.identity IS NULL";
    sql+=backwards?" AND w.file<?2 ORDER BY w.file DESC LIMIT 1":
                   " AND w.file>?2 ORDER BY w.file ASC LIMIT 1";
    Query rows(*state,sql.c_str());
    if (!filter.empty() && filter!=L"User Verified" && filter!=L"Pending" && filter!=L"Playback issues") rows.bind(1,filter);
    rows.bind(2,backwards && !from?INT64_MAX:from);
    return rows.row()?rows.number():0;
}
TitleReview Storage::title(long long fileId,const Settings& settings) const {
    ensure(ready());
    TitleReview row;
    std::string sql=std::string("SELECT r.path,f.path,w.identity,w.status,w.reason,w.revision,v.digest,"
        "coalesce(d.title,''),coalesce(d.provider,''),coalesce(d.provider_id,''),w.lookup,"
        "ctx.conflict,coalesce(d.choice,'') ")+eligibleTitles+" AND w.file=?";
    Query info(*state,sql.c_str());
    info.bind(1,fileId);
    if (!info.row()) return row;
    row.file=fileId; row.path=(fs::path(info.text())/info.text(1)).wstring();
    row.evidence=parseTitle(row.path);
    row.key=info.text(2); row.status=info.text(3); row.reason=info.text(4);
    row.revision=info.number(5); row.digest=info.text(6);
    row.verified=info.text(7); row.provider=info.text(8); row.providerId=info.text(9);
    row.evidenceChanged=info.number(11)!=0;
    Query numbers(*state,"SELECT numbering FROM episode_numbers WHERE identity=?");
    numbers.bind(1,row.key);
    if (numbers.row() && !applyNumbering(row.evidence,numbers.text())) row.evidenceChanged=true;
    row.inherited=info.text(12)==L"Exact copy";
    if (row.evidenceChanged) row.reason=L"File evidence changed. Check the identification. "+row.reason;
    Query candidates(*state,"SELECT provider,provider_id,title,year,synopsis,poster,alias,episodes,complete "
                            "FROM candidates WHERE lookup=? ORDER BY rowid");
    candidates.bind(1,info.text(10));
    while (candidates.row()) {
        Candidate c;
        c.provider=candidates.text(); c.id=candidates.text(1); c.title=candidates.text(2);
        c.year=candidates.text(3); c.synopsis=candidates.text(4); c.poster=candidates.text(5);
        c.alias=candidates.text(6); c.episodes=candidates.text(7); c.complete=candidates.number(8)!=0;
        Query rejected(*state,"SELECT 1 FROM decisions WHERE identity=? AND choice='Rejected'");
        rejected.bind(1,rejectedKey(row,c));
        c.rejected=rejected.row();
        row.items.push_back(std::move(c));
    }
    assess(row,settings);
    Query issue(*state,"SELECT reason FROM analysis_issues WHERE digest=?");
    issue.bind(1,row.digest);
    if (issue.row()) row.playbackIssue=issue.text();
    // Keep revision-specific history even if a later search or provider
    // refresh no longer returns the rejected record.
    auto prefix=row.key+L"/reject/"+row.digest+L"/";
    Query history(*state,"SELECT title,provider,provider_id FROM decisions WHERE identity>=? AND identity<? "
                         "AND choice='Rejected' ORDER BY identity");
    history.bind(1,prefix); history.bind(2,prefix.substr(0,prefix.size()-1)+L"0");
    while (history.row()) {
        Candidate c;
        c.title=history.text(); c.provider=history.text(1); c.id=history.text(2);
        if (std::any_of(row.items.begin(),row.items.end(),[&](const auto& item){
            return c.id==item.id && c.provider==item.provider;
        })) continue;
        c.historical=c.rejected=true;
        c.reason=L"Past rejection. Reconsider to allow a new provider search.";
        row.items.push_back(std::move(c));
    }
    return row;
}

int Storage::identify(const Settings& settings,const Provider& provider,long long fileId,const Text& search,
                      const Canceled& stop) {
    ensure(ready());
    int count=0;
    long long after=0;
    // Share a rollback journal across small groups of cache hits. Never
    // hold a write transaction across a network request or a retry delay.
    std::unique_ptr<Transaction> batch;
    auto flush=[&] {
        if (batch) { batch->commit(); batch.reset(); }
    };
    while (!stop || !stop()) {
        auto id=fileId?fileId:nextTitle(after,false,L"Pending");
        if (!id) break;
        after=id;
        auto row=title(id,settings);
        ensure(row.file!=0,L"Scan this file again before identifying it.");
        Text term=search;
        bool retrying=false;
        if (!fileId) {
            Query pending(*state,"SELECT retry FROM title_context WHERE file=? AND retry IS NOT NULL");
            pending.bind(1,id);
            if (pending.row()) { term=pending.text(); retrying=true; }
        }
        Lookup request;
        try { request=requestFor(row.evidence,term); }
        catch (const std::invalid_argument&) { throw StorageError{L"Enter a title with optional year or # followed by a numeric ID."}; }
        auto key=request.key();
        bool cached=false;
        {
            Query cache(*state,"SELECT 1 FROM title_cache WHERE lookup=?");
            cache.bind(1,key); cached=cache.row();
        }
        Matches found;
        bool fetch=!cached || fileId || retrying;
        if (fetch && (request.query.empty() && request.id.empty())) {
            found.error=L"Enter a title or provider ID";
        } else if (fetch) {
            flush();
            if (fileId) {
                // Save the explicit request before leaving SQLite so a stop
                // or interrupted network call cannot turn it into a guess.
                Transaction intent(*state);
                Query pending(*state,"UPDATE title_context SET retry=? WHERE file=?");
                pending.bind(1,term); pending.bind(2,id); pending.row();
                Query hold(*state,"UPDATE title_work SET status='Pending',lookup='',likely='',"
                                  "reason='Lookup unfinished' WHERE file=?");
                hold.bind(1,id); hold.row();
                intent.commit();
            }
            found=provider(request);
            recordProvider(request.evidence.tv(),found.error.empty());
        }
        if (stop && stop()) break;
        if (!batch) batch=std::make_unique<Transaction>(*state);
        bool withdrawn=found.error==L"No matching provider record";
        if (fetch && (found.error.empty() || withdrawn)) {
            if (withdrawn) found.items.clear();
            Query invalidate(*state,"UPDATE title_context SET policy='' WHERE file IN "
                                     "(SELECT file FROM title_work WHERE lookup=?)");
            invalidate.bind(1,key); invalidate.row();
            Query clearReason(*state,"UPDATE title_work SET reason='' WHERE lookup=? AND reason<>''");
            clearReason.bind(1,key); clearReason.row();
            Query store(*state,"INSERT OR REPLACE INTO title_cache VALUES(?,?)");
            store.bind(1,key); store.bind(2,time(nullptr)); store.row();
            for (auto& c:found.items) {
                Query insert(*state,"INSERT OR REPLACE INTO candidates VALUES(?,?,?,?,?,?,?,?,?,?)");
                insert.bind(1,key); insert.bind(2,c.provider); insert.bind(3,c.id); insert.bind(4,c.title);
                insert.bind(5,c.year); insert.bind(6,c.synopsis); insert.bind(7,c.poster); insert.bind(8,c.alias);
                if (c.seasonTotal>0 && request.evidence.tv()) {
                    Query season(*state,"INSERT OR REPLACE INTO season_totals VALUES(?,?,?)");
                    season.bind(1,c.id);season.bind(2,request.evidence.season);season.bind(3,c.seasonTotal);season.row();
                }
                insert.bind(9,c.episodes); insert.bind(10,int(c.complete)); insert.row();
            }
        }
        bool retry=!found.error.empty() && !withdrawn &&
                   found.error!=L"Enter a title or provider ID";
        Query context(*state,"UPDATE title_context SET retry=CASE WHEN ?1 THEN ?2 ELSE NULL END WHERE file=?3");
        context.bind(1,retry); context.bind(2,term); context.bind(3,id); context.row();
        Query update(*state,"UPDATE title_work SET lookup=CASE WHEN ?1 THEN '' ELSE ?2 END,"
                            "status=?3,reason=?4 WHERE file=?5");
        update.bind(1,retry); update.bind(2,key);
        update.bind(3,retry?L"Pending":L"Unidentified"); update.bind(4,found.error); update.bind(5,id); update.row();
        row=title(id,settings);
        if (retry && row.verified.empty()) row.status=L"Pending";
        saveAssessment(*state,row);
        if (fetch && cached && !retry) refreshAssessments();
        ++count;
        if (fetch || count%64==0) flush();
        if (fileId) break;
    }
    flush();
    return count;
}

int Storage::identifySelected(const Settings& settings,const Provider& provider,
                              const std::vector<TitleSelection>& selected,const Canceled& stop) {
    ensure(ready());
    std::set<long long> seen;
    for (const auto& item:selected)
        ensure(seen.insert(item.file).second && item.matches(title(item.file,settings)),
               L"Selection changed. Clear it and select the files again.");
    int count=0;
    for (const auto& item:selected) {
        if (stop && stop()) break;
        count+=identify(settings,provider,item.file,{},stop);
    }
    return count;
}

void Storage::correctNumbering(const TitleReview& reviewed,const Text& input) {
    ensure(ready());
    Transaction tx(*state);
    auto row=title(reviewed.file,active);
    ensure(TitleSelection(reviewed).matches(row) && row.verified==reviewed.verified &&
           reviewed.evidence.numbering()==row.evidence.numbering(),L"This file changed. Review it again.");
    ensure(applyNumbering(row.evidence,input),L"Enter aired numbering such as S06E13 or S04E05E06.");
    Query save(*state,"INSERT OR REPLACE INTO episode_numbers VALUES(?,?)");
    save.bind(1,row.key); save.bind(2,row.evidence.numbering()); save.row();
    Query reset(*state,"UPDATE title_work SET lookup='',likely='',status='Pending',reason='' WHERE file=?");
    reset.bind(1,row.file); reset.row();
    Query clear(*state,"UPDATE title_context SET retry=NULL,conflict=? WHERE file=?");
    clear.bind(1,int(!row.verified.empty())); clear.bind(2,row.file); clear.row();
    suspendTransfers();
    record(Outcome::Completed,L"Episode numbering",L"Aired numbers corrected. Refresh the series match.");
    tx.commit();
}

void Storage::decide(const TitleReview& reviewed,Choice action,int index) {
    ensure(ready());
    Transaction tx(*state);
    auto row=title(reviewed.file,active);
    ensure(TitleSelection(reviewed).matches(row) &&
           row.verified==reviewed.verified,L"This item changed. Review it again.");
    if (action==Choice::Defer) {
        ensure(row.verified.empty(),L"A verified title cannot be deferred.");
        Query cancel(*state,"UPDATE title_context SET retry=NULL WHERE file=?");
        cancel.bind(1,row.file); cancel.row();
        row.status=L"Deferred";
    } else {
        ensure(index>=0 && size_t(index)<reviewed.items.size(),L"Choose a candidate first.");
        const auto& item=reviewed.items[index];
        auto current=std::find_if(row.items.begin(),row.items.end(),[&](const Candidate& c){
            return c.id==item.id && c.provider==item.provider && c.title==item.title && c.episodes==item.episodes;
        });
        ensure(current!=row.items.end() && current->historical==item.historical &&
               current->rejected==item.rejected,L"Candidates changed. Review again.");
        if (action==Choice::Confirm) {
            ensure(!current->rejected,L"Reconsider this candidate before confirming.");
            put(*state,{row.key,current->title,current->provider,current->id,L"User Verified"});
            Query clear(*state,"UPDATE title_context SET conflict=0,retry=NULL WHERE file=?");
            clear.bind(1,row.file); clear.row();
        } else {
            ensure(row.provider!=current->provider || row.providerId!=current->id,L"Change the verified choice first.");
            put(*state,{rejectedKey(row,*current),current->title,current->provider,current->id,
                        action==Choice::Reject?L"Rejected":L"Reconsidered"});
        }
        row=title(row.file,active);
        if (row.status==L"Deferred") { row.status=L"Unidentified"; assess(row,active); }
    }
    saveAssessment(*state,row);
    if (action==Choice::Confirm) reuseCopies();
    record(Outcome::Completed,L"Title review",row.status);
    tx.commit();
}

Coverage Storage::coverage(const PlexSnapshot& snapshot,const Canceled& stop) const {
    ensure(ready());
    bool complete=!active.plex.empty();
    for (auto& f:active.plex) {
        checkCoverageStop(stop);
        Query q(*state,"SELECT 1 FROM scans s JOIN roots r ON r.id=s.root JOIN title_scope t "
            "ON t.path=r.path AND t.role=r.role WHERE r.role='Plex' AND r.path=? AND s.status='Complete' "
            "AND s.errors=0 AND s.waiting=0 AND t.rules=substr(s.rules,instr(s.rules,char(10))+1)");
        q.bind(1,f.at(L"path"));
        std::error_code error;
        if (!q.row() || !fs::is_directory(f.at(L"path"),error)) complete=false;
    }
    std::vector<MediaItem> items;
    std::set<Id> stale;
    for (auto& c:copies(*state,false,false,0,stop)) {
        checkCoverageStop(stop);
        auto row=title(c.file,active);
        MediaItem item;
        item.copy=c;item.evidence=row.evidence;
        if (!currentVideo(c)) {
            item.copy.held=true;
            if (c.role==L"Plex") complete=false;
            else stale.insert(c.file);
        }
        if (!row.verified.empty()) {
            for (auto& candidate:row.items)
                if (candidate.provider==row.provider && candidate.id==row.providerId && !candidate.rejected)
                    item.title=candidate;
            item.title.title=row.verified;item.title.provider=row.provider;item.title.id=row.providerId;
        } else if (row.status==L"Accepted" && !row.items.empty()) item.title=row.items.front();
        if (item.title.year.empty()) item.title.year=item.evidence.year;
        if (item.evidence.tv()) {
            Query total(*state,"SELECT total FROM season_totals WHERE series=? AND season=?");
            total.bind(1,item.title.id);total.bind(2,item.evidence.season);
            if (total.row()) item.total=int(total.number());
        }
        items.push_back(std::move(item));
    }
    std::vector<Comparison> pairs;
    visitComparisons([&](const Comparison& pair){ checkCoverageStop(stop);pairs.push_back(pair); },stop);
    checkCoverageStop(stop);
    auto result=reconcile(items,pairs,snapshot,complete,active,stop);
    checkCoverageStop(stop);
    for (auto& p:result.rows) if (p.source.role==L"Source") {
        checkCoverageStop(stop);
        if (stale.count(p.source.file)) {
            p.status=L"Source changed or unavailable · rescan";
            p.decision=L"Needs review";
            p.eligible=false;
            continue;
        }
        Query q(*state,"SELECT source,stamp,proposed,destination,status,choice FROM staging_plans WHERE plan_key=?");
        q.bind(1,p.key());
        if (q.row()) {
            if (q.text()==p.source.path && q.text(1)==p.source.stamp() && q.text(2)==p.target && (q.text(4)==p.status || q.text(5)!=L"Planned")) {
                p.decision=q.text(5);
                if (p.decision==L"Planned") p.target=q.text(3);
            } else p.decision=L"Needs review";
        }
        Query draft(*state,"SELECT destination FROM staging_plans WHERE plan_key=? AND source=? AND stamp=? AND proposed=? AND status=?");
        draft.bind(1,Text(active.on(L"dry")?L"draft/":L"live/")+p.key());draft.bind(2,p.source.path);draft.bind(3,p.source.stamp());
        draft.bind(4,p.proposed);draft.bind(5,p.status);
        auto checkTarget=[](const Text& target) -> Text {
            auto issue=destinationIssue(target);
            if (!issue.empty()) return issue;
            std::error_code ec;
            if (fs::exists(target,ec)) return L"Destination exists · resolve collision";
            return ec?L"Cannot verify destination":Text{};
        };
        if (p.eligible && p.block.empty()) p.block=checkTarget(p.target);
        if (!p.block.empty() && p.decision==L"Planned") p.decision=L"Needs review";
        if (draft.row() && p.eligible) {
            auto issue=checkTarget(draft.text());
            if (issue.empty()) p.draft=draft.text();
            else {
                p.decision=L"Needs review";
                p.draftIssue=L" · Draft: "+issue;
            }
        }
    }
    checkCoverageStop(stop);
    return result;
}

void Storage::planDraft(const Proposal* p,bool remove) {
    ensure(ready());
    Transaction tx(*state);
    Text prefix=active.on(L"dry")?L"draft/":L"live/";
    if (!p) {
        Query clear(*state,"DELETE FROM staging_plans WHERE choice='Draft' AND plan_key GLOB ?");
        clear.bind(1,prefix+L"*");clear.row();
    }
    else if (remove) {
        Query drop(*state,"DELETE FROM staging_plans WHERE plan_key=?");
        drop.bind(1,prefix+p->key());drop.row();
    } else {
        ensure(p->eligible && p->source.role==L"Source" && destinationIssue(p->target).empty());
        Query q(*state,"INSERT OR REPLACE INTO staging_plans VALUES(?,?,?,?,?,?,?,?,'Draft',?)");
        q.bind(1,prefix+p->key());q.bind(2,p->identity);q.bind(3,p->source.path);q.bind(4,p->source.root);
        q.bind(5,p->source.stamp());q.bind(6,p->proposed);q.bind(7,p->target);q.bind(8,p->status);
        q.bind(9,time(nullptr));q.row();
    }
    state->exec("UPDATE metadata SET revision=revision+1 WHERE id=1");
    tx.commit();
}
void Storage::savePlans(const PlexSnapshot& snapshot,const std::vector<Proposal>& selection,bool defer,bool reject) {
    submit(snapshot,selection,defer,reject,false);
}

void Storage::approveStaging(const PlexSnapshot& snapshot,const std::vector<Proposal>& selection) {
    submit(snapshot,selection,false,false,true);
}

void Storage::submit(const PlexSnapshot& snapshot,const std::vector<Proposal>& selection,bool defer,bool reject,bool live) {
    ensure(ready() && !selection.empty(),L"Select items to review.");
    ensure(defer || (active.on(L"dry")!=live && safeScope(active) && locationIssue(active).empty()),L"Check mode and folder settings.");
    std::map<Id,Id> approved;
    auto checked=coverage(snapshot);
    std::map<Text,const Proposal*> current;
    std::map<Text,Text> keepers,targets,paths;
    std::set<Text> changing;
    for (auto& row:selection) changing.insert(row.key());
    for (auto& p:checked.rows) if (p.source.role==L"Source") {
        current.emplace(p.key(),&p);
        if (p.decision==L"Planned" && p.eligible && !changing.count(p.key())) {
            keepers[p.identity]=p.source.path;
            targets[locationIdentity(p.target)]=p.source.path;
            paths[p.source.path]=p.target;
        }
    }
    Transaction tx(*state);
    for (auto& p:selection) {
        auto it=current.find(p.key());
        ensure(it!=current.end() && (defer?it->second->source.unchanged(p.source):it->second->matches(p)) && p.source.role==L"Source" &&
               currentVideo(p.source),L"Source or coverage changed. Check again.");
        auto& fresh=*it->second;
        if (!defer) {
            ensure(fresh.eligible && !fresh.proposed.empty() && snapshot.complete && checked.diskComplete,
                   L"Resolve coverage or naming issues before planning.");
            auto root=fs::path(active.values.at(parseTitle(p.source.path).tv()?L"TV":L"Movie"));
            auto relative=fs::path(p.target).lexically_relative(root);
            auto proposed=fs::path(fresh.proposed).parent_path().lexically_relative(root);
            ensure((relative.parent_path()==proposed || relative.parent_path()==fs::path(spelling(proposed.wstring())) ||
                    (relative.parent_path().empty() && proposed==L".")) &&
                destinationIssue(p.target).empty() && !relative.empty() &&
                relative.begin()->wstring()!=L".." && fs::path(p.target).extension()==fs::path(p.source.path).extension() &&
                locationIdentity(p.target).rfind(locationIdentity(root.wstring()),0)==0,
                L"Check the proposed name, extension and destination.");
            std::error_code ec;
            ensure(!fs::exists(p.target,ec) && !ec,L"Target exists or cannot be checked.");
            auto unique=[](auto& map,const Text& key,const Text& value) {
                auto entry=map.emplace(key,value);
                return entry.second || entry.first->second==value;
            };
            ensure(unique(keepers,p.identity,p.source.path) && unique(targets,locationIdentity(p.target),p.source.path) &&
                   unique(paths,p.source.path,p.target),L"Choose one source per episode or edition and one target per file.");
        }
        if (live) {
            auto& c=fresh.source;
            auto issue=downloadIssue(active,c.path);
            if (!issue.empty()) throw StorageError{issue};
            Query occupied(*state,"SELECT 1 FROM transfer_items i JOIN transfers t ON t.id=i.job "
                "WHERE i.identity=? AND t.phase IN ('Approved','Waiting','Staged')");
            occupied.bind(1,p.identity);
            ensure(!occupied.row(),L"This episode or edition is staged or awaiting transfer.");
            auto& id=approved[c.file];
            if (!id) {
                auto volume=stagingVolume(p.target);
                ensure(!volume.empty(),L"Connect the destination drive before approving.");
                Query conflict(*state,"SELECT 1 FROM transfers WHERE phase IN ('Approved','Waiting') "
                    "AND (file=? OR target=? COLLATE NOCASE)");
                conflict.bind(1,c.file);conflict.bind(2,p.target);
                ensure(!conflict.row(),L"Already staged or pending. Review the transfer first.");
                Query add(*state,"INSERT INTO transfers(file,revision,bytes,modified,changed,source,root,physical,digest,target,volume)"
                    " VALUES(?,?,?,?,?,?,?,?,?,?,?)");
                add.bind(1,c.file);add.bind(2,c.revision);add.bind(3,c.bytes);add.bind(4,c.modified);add.bind(5,c.changed);
                add.bind(6,c.path);add.bind(7,c.root);add.bind(8,c.physical);add.bind(9,c.digest);
                add.bind(10,p.target);add.bind(11,volume);add.row();
                id=sqlite3_last_insert_rowid(state->db);
                auto anchor=stagingAnchor(p.target);
                ensure(!anchor.empty(),L"Cannot identify staging directory. Check links and permissions.");
                Query folder(*state,"INSERT INTO transfer_folders VALUES(?,?)");
                folder.bind(1,id);folder.bind(2,anchor);folder.row();
                Query reuse(*state,"UPDATE transfers SET (temp,owner)=(SELECT temp,owner FROM transfers "
                    "WHERE id=?1) WHERE id=?2");
                Query prior(*state,"SELECT id,temp FROM transfers WHERE file=? AND revision=? AND target=? AND phase='Review' "
                    "AND volume=? AND owner<>'' AND temp<>'' ORDER BY id DESC LIMIT 1");
                prior.bind(1,c.file);prior.bind(2,c.revision);prior.bind(3,p.target);prior.bind(4,volume);
                if (prior.row()) {
                    std::error_code error;
                    if (fs::exists(prior.text(1),error)) {
                        reuse.bind(1,prior.number());reuse.bind(2,id);reuse.row();
                    }
                    ensure(!error,L"Cannot verify the earlier partial file.");
                }
                record(Outcome::Completed,L"Staging approved",c.path+L" → "+p.target);
            }
            Query item(*state,"INSERT INTO transfer_items VALUES(?,?,?,?,?,?)");
            item.bind(1,id);item.bind(2,p.key());item.bind(3,p.identity);item.bind(4,p.proposed);
            item.bind(5,p.status);item.bind(6,p.detail);item.row();
            Query clear(*state,"DELETE FROM staging_plans WHERE plan_key=?");
            clear.bind(1,L"live/"+p.key());clear.row();
            Query resolved(*state,"DELETE FROM staging_plans WHERE plan_key=? AND choice IN ('Deferred','Rejected')");
            resolved.bind(1,p.key());resolved.row();
            continue;
        }
        Query save(*state,"INSERT OR REPLACE INTO staging_plans VALUES(?,?,?,?,?,?,?,?,?,?)");
        save.bind(1,p.key());save.bind(2,p.identity);save.bind(3,p.source.path);save.bind(4,p.source.root);
        save.bind(5,p.source.stamp());
        save.bind(6,fresh.proposed);
        save.bind(7,p.target);save.bind(8,p.status);save.bind(9,defer?(reject?L"Rejected":L"Deferred"):L"Planned");
        save.bind(10,time(nullptr));save.row();
        Query queue(*state,defer?"DELETE FROM encode_previews WHERE plan_key=?":
            "INSERT OR IGNORE INTO encode_previews(plan_key,position) SELECT ?,coalesce(max(position),0)+1 FROM encode_previews");
        queue.bind(1,p.key());queue.row();
        state->exec("UPDATE encode_previews SET output='',summary='',review=''");
        Query drop(*state,"DELETE FROM staging_plans WHERE plan_key=?");
        drop.bind(1,Text(active.on(L"dry")?L"draft/":L"live/")+p.key());drop.row();
        record(defer?Outcome::Completed:Outcome::Simulated,defer?(reject?L"Review rejected":L"Review deferred"):L"Staging preview",
               p.episode+L" · "+p.source.path+(defer?Text{}:L" → "+p.target));
    }
    state->exec("UPDATE metadata SET revision=revision+1 WHERE id=1");
    tx.commit();
}

PreviewQueue Storage::previews() const {
    ensure(ready());
    PreviewQueue queue;
    queue.paused=scalar(*state,"SELECT paused FROM preview_state WHERE id=1")==L"1";
    Query q(*state,"SELECT e.plan_key,s.source,s.destination,e.output,e.summary,e.review,e.flags,e.original,"
        "EXISTS(SELECT 1 FROM dialogue_exceptions d WHERE d.identity=s.identity) "
        "FROM encode_previews e JOIN staging_plans s ON e.plan_key=s.plan_key WHERE s.choice='Planned' "
        "ORDER BY e.position,e.plan_key");
    while (q.row()) {
        auto flags=q.number(6);
        queue.jobs.push_back({q.text(),q.text(1),q.text(2),q.text(3),q.text(4),q.text(5),
            {bool(flags&1),bool(flags&2),bool(q.number(8)),bool(flags&8),q.text(7)}});
    }
    return queue;
}

void Storage::changePreview(QueueAction action,const Text& key,const PreviewOptions& opt) {
    ensure(ready() && active.on(L"dry"),L"Switch to Dry Run to edit simulations.");
    Transaction tx(*state);
    if (action==QueueAction::Pause || action==QueueAction::Resume) {
        Query q(*state,"UPDATE preview_state SET paused=? WHERE id=1");
        q.bind(1,action==QueueAction::Pause);q.row();
    } else {
        auto jobs=previews().jobs;
        auto it=std::find_if(jobs.begin(),jobs.end(),[&](auto& j){return j.key==key;});
        ensure(it!=jobs.end(),L"Refresh the queue.");
        if (action==QueueAction::Remove || action==QueueAction::Options) {
            if (action==QueueAction::Remove) {
                Query q(*state,"DELETE FROM encode_previews WHERE plan_key=?");
                q.bind(1,key);q.row();
            } else {
                ensure(opt.original.empty() || recognizedLanguage(opt.original),
                    L"Use a recognized lowercase language code matching FFprobe, or leave it blank.");
                if (it->options.silent!=opt.silent) {
                    Query decision(*state,opt.silent?
                        "INSERT INTO dialogue_exceptions SELECT identity FROM staging_plans WHERE plan_key=?":
                        "DELETE FROM dialogue_exceptions WHERE identity=(SELECT identity FROM staging_plans WHERE plan_key=?)");
                    decision.bind(1,key);decision.row();
                }
                Query q(*state,"UPDATE encode_previews SET flags=?,original=? WHERE plan_key=?");
                q.bind(1,opt.anime+2*opt.cartoon+8*opt.foreign);
                q.bind(2,opt.original);q.bind(3,key);q.row();
            }
            // Changing editions or target wrappers can affect other jobs' paths.
            state->exec("UPDATE encode_previews SET output='',summary='',review=''");
        } else {
            if (action==QueueAction::Earlier && it!=jobs.begin()) std::iter_swap(it,it-1);
            if (action==QueueAction::Later && it+1!=jobs.end()) std::iter_swap(it,it+1);
            if (action==QueueAction::First) std::rotate(jobs.begin(),it,it+1);
            int position=0;
            for (auto& job:jobs) {
                Query q(*state,"UPDATE encode_previews SET position=? WHERE plan_key=?");
                q.bind(1,++position);q.bind(2,job.key);q.row();
            }
        }
    }
    record(Outcome::Simulated,L"Encoding queue",L"Updated preview settings or order");
    tx.commit();
}

Text Storage::preflight(const Canceled& stop) {
    ensure(ready() && active.on(L"dry") && safeScope(active) && locationIssue(active).empty(),
           L"Check Dry Run and folder settings.");
    auto queue=previews();
    ensure(!queue.paused && !queue.jobs.empty(),L"Resume the preview queue or save Dry Run selections in Coverage.");
    // Reuse the saved Plex decision. No server, staging operation or encoder is invoked here.
    auto local=coverage({},stop);
    std::map<Text,const Proposal*> rows;
    for (auto& row:local.rows) if (row.source.role==L"Source") rows.emplace(row.key(),&row);
    std::map<Text,std::set<Text>> editions;
    std::map<Text,const Proposal*> valid;
    for (auto& j:queue.jobs) {
        auto it=rows.find(j.key);
        if (it==rows.end()) continue;
        auto& p=*it->second;
        Query check(*state,"SELECT stamp,proposed FROM staging_plans WHERE plan_key=?");
        check.bind(1,j.key);
        if (!p.identified || p.source.path!=j.source || !check.row() ||
            check.text()!=p.source.stamp() || check.text(1)!=p.proposed || !currentVideo(p.source)) continue;
        valid.emplace(j.key,&p);
        if (!p.parts) editions[p.group].insert(p.editionName);
    }
    auto profiles=readProfiles(active);
    std::map<Text,Timing> timing;
    std::map<Text,Clip> clips;
    std::map<Text,EncodePreview> plans;
    std::map<Text,int> outputs;
    for (auto& j:queue.jobs) {
        checkCoverageStop(stop);
        auto& plan=plans[j.key];
        if (!valid.count(j.key)) {plan.hold(L"Source or identification changed. Recheck Coverage.");continue;}
        auto& p=*valid.at(j.key);
        auto [it,first]=clips.try_emplace(j.source);
        if (first) {
            auto& clip=it->second;
            clip=probeVideo(p.source,active,stop);
            if (clip.duration>0) {
                auto frames=p.parts?readLuma(p.source,active,stop):std::string{};
                checkCoverageStop(stop);
                auto packets=clip.captions.empty()?std::string{}:readCues(p.source,active,{},stop);
                timing[j.source]=analyzeTiming(frames,packets,clip);
            }
        }
        plan=planEncode(p,it->second,active,j.options,!p.parts &&
            editions.at(p.group).size()>1);
        validatePreview(p,it->second,active,profiles,timing[j.source],plan,stop);
        if (!plan.output.empty()) ++outputs[locationIdentity(plan.output)];
        std::error_code ec;
        if (fs::exists(j.stage,ec) || ec) plan.hold(L"Staging destination occupied or unavailable.");
    }
    checkCoverageStop(stop);
    checkDestinations(plans,active);
    Transaction tx(*state);
    int held=0;
    for (auto& j:queue.jobs) {
        checkCoverageStop(stop);
        auto& plan=plans.at(j.key);
        if (!plan.output.empty() && outputs[locationIdentity(plan.output)]>1)
            plan.hold(L"Another preview uses this output path.");
        if (valid.count(j.key) && !currentVideo(valid.at(j.key)->source))
            plan.hold(L"Source changed during preflight. Rescan.");
        Text summary=plan.operation.empty()?L"No stream plan":plan.operation+L" · "+plan.preset+
            L"\r\nAudio   "+plan.audio+L"\r\nSubtitles   "+plan.subtitles+L"\r\nTitle and year   "+plan.metadata;
        summary+=L"\r\n"+plan.timeline+plan.checks;
        Query save(*state,"UPDATE encode_previews SET output=?,summary=?,review=? WHERE plan_key=?");
        save.bind(1,plan.output);save.bind(2,summary);save.bind(3,plan.review);save.bind(4,j.key);save.row();
        if (!plan.review.empty()) ++held;
    }
    Text result=std::to_wstring(queue.jobs.size())+L" simulated · "+std::to_wstring(held)+L" for review";
    Query context(*state,"INSERT OR REPLACE INTO preview_context VALUES(1,?)");
    context.bind(1,previewContext(active));context.row();
    record(Outcome::Simulated,L"Encoding preflight",result);
    checkCoverageStop(stop);
    tx.commit();
    return result;
}

void Storage::enterDryRun() {
    active.values.at(L"dry")=L"1";
    suspendTransfers();
}

void Storage::suspendTransfers() {
    ensure(ready());
    state->exec("UPDATE transfers SET phase='Review',reason='Fresh approval required' WHERE phase IN ('Approved','Waiting')");
    if (sqlite3_changes(state->db)) {
        state->exec("UPDATE metadata SET revision=revision+1 WHERE id=1");
        record(Outcome::Completed,L"Staging suspended",L"Fresh approval required");
    }
}

bool Storage::pendingTransfers() const {
    if (!ready() || active.on(L"dry")) return false;
    Query q(*state,"SELECT 1 FROM transfers WHERE phase IN ('Approved','Waiting') LIMIT 1");
    return q.row();
}

static Transfer readTransfer(const Query& q) {
    return {q.number(),q.number(1),q.number(2),q.number(3),q.number(4),q.number(5),
            q.text(6),q.text(7),q.text(8),q.text(9),q.text(10),q.text(11),q.text(12),q.text(13),
            q.text(14),q.text(15),int(q.number(16)),{}};
}

Transfer Storage::transferAt(size_t& index,size_t& count) const {
    ensure(ready());
    count=std::stoull(scalar(*state,"SELECT count(*) FROM transfers"));
    index=count?std::min(index,count-1):0;
    Query q(*state,"SELECT * FROM transfers ORDER BY phase IN ('Approved','Waiting') DESC,id DESC LIMIT 1 OFFSET ?");
    q.bind(1,index);
    return q.row()?readTransfer(q):Transfer{};
}

Text Storage::runTransfers(const PlexSnapshot& snapshot,const Canceled& stop,Id recovery,
                           const std::function<bool(const Text&)>& silentConfirmation) {
    ensure(ready() && !active.on(L"dry") && safeScope(active) && locationIssue(active).empty(),
           L"Live staging requires separate, verified locations.");
    if (!snapshot.complete) return L"Staging waiting for Plex";
    auto report=coverage(snapshot,stop);
    if (!report.diskComplete) return L"Staging waiting for Plex folders";
    std::map<Text,const Proposal*> current;
    for (auto& row:report.rows) if (row.source.role==L"Source") current.emplace(row.key(),&row);
    std::vector<Transfer> jobs;
    {
        Query q(*state,recovery?
            "SELECT * FROM transfers WHERE id=? AND phase='Review' AND owner<>''":
            "SELECT * FROM transfers WHERE phase IN ('Approved','Waiting') ORDER BY id");
        if (recovery) q.bind(1,recovery);
        while (q.row()) jobs.push_back(readTransfer(q));
    }
    int done=0,waiting=0,review=0;
    Text reason;
    for (auto& job:jobs) {
        if (stop && stop()) break;
        {
            Query folder(*state,"SELECT anchor FROM transfer_folders WHERE job=?");
            folder.bind(1,job.id);
            if (folder.row()) job.anchor=folder.text();
        }
        if (recovery) {
            ensure(fs::is_regular_file(job.target),L"No published file here. Select the source again in Coverage.");
            // Schema 11 did not capture a directory ID. Only a new, explicit
            // published-file review can bind one for an older journal entry.
            if (job.anchor.empty()) job.anchor=stagingAnchor(job.target);
            job.phase=L"Approved";job.reason.clear();
            record(Outcome::Completed,L"Recovery approved",job.target);
        }
        auto save=[&](const Transfer& t) {
            Transaction tx(*state);
            Query q(*state,"UPDATE transfers SET temp=?,owner=?,phase=?,reason=?,failures=? WHERE id=?");
            // A recovery approval permits this verification only, never an automatic retry later.
            q.bind(1,t.temp);q.bind(2,t.owner);q.bind(3,recovery && t.phase!=L"Staged"?L"Review":t.phase);q.bind(4,t.reason);
            q.bind(5,t.failures);q.bind(6,t.id);q.row();
            Query folder(*state,"INSERT OR REPLACE INTO transfer_folders VALUES(?,?)");
            folder.bind(1,t.id);folder.bind(2,t.anchor);folder.row();
            if (t.phase==L"Staged") {
                Query history(*state,"INSERT INTO path_history VALUES(?,?,?)");
                history.bind(1,t.file);history.bind(2,t.target);history.bind(3,time(nullptr));history.row();
                Query gone(*state,"UPDATE files SET available=0 WHERE id=? AND (SELECT max(id) FROM revisions WHERE file=?)=?");
                gone.bind(1,t.file);gone.bind(2,t.file);gone.bind(3,t.revision);gone.row();
                record(Outcome::Completed,L"Staged",t.source+L" → "+t.target);
            } else if (!t.reason.empty()) {
                record(Outcome::Failed,L"Staging · "+t.phase,t.source+L" · "+t.reason);
            }
            state->exec("UPDATE metadata SET revision=revision+1 WHERE id=1");
            tx.commit();
        };
        std::error_code ec;
        if (!fs::is_directory(job.root,ec) || stagingVolume(job.target).empty()) {
            job.phase=L"Waiting";job.reason=L"Waiting for drive";save(job);
        } else {
            // A crash after retirement can leave only the published file.
            // The engine still checks ownership and the complete digest.
            bool published=!job.owner.empty() && !fs::exists(job.source,ec) && !ec && fs::exists(job.target,ec);
            bool valid=false;
            const Proposal* selected=nullptr;
            Query items(*state,"SELECT plan_key,proposed,status,detail FROM transfer_items WHERE job=?");
            items.bind(1,job.id);
            while (items.row()) {
                auto it=current.find(items.text());
                if (it==current.end()) {valid=false;break;}
                auto& row=*it->second;
                auto& c=row.source;
                selected=&row;
                valid=row.eligible && c.file==job.file && c.revision==job.revision && c.path==job.source &&
                    c.root==job.root && c.changed==job.changed && c.physical==job.physical &&
                    c.digest==job.digest && c.modified==job.modified && c.bytes==job.size &&
                    row.proposed==items.text(1) && row.status==items.text(2) && row.detail==items.text(3) &&
                    row.decision!=L"Deferred" && row.decision!=L"Rejected";
                if (!valid) break;
            }
            if (job.anchor.empty()) {
                job.phase=L"Review";job.reason=L"Missing folder identity. Confirm the destination again.";save(job);
            } else if (!valid && !published && sourceBusy(job.source)) {
                job.phase=L"Waiting";job.reason=L"Waiting for source lock";save(job);
            } else if (!valid && !published) {
                job.phase=L"Review";job.reason=L"Source or coverage changed";save(job);
            } else {
                Text issue;
                if (!published) {
                    issue=downloadIssue(active,job.source);
                    if (issue.empty()) {
                        Query cache(*state,"SELECT result FROM staging_integrity WHERE digest=?");
                        cache.bind(1,job.digest);
                        if (!integrity && cache.row()) issue=cache.text();
                        else {
                            issue=integrity?integrity(selected->source,active,stop):stagingIntegrity(selected->source,active,stop);
                            if (stop && stop()) break;
                            if (issue==L"Missing audio" && silentConfirmation && silentConfirmation(job.source))
                                issue.clear();
                            if (!integrity && issue.empty()) {
                                Query put(*state,"INSERT OR REPLACE INTO staging_integrity VALUES(?,?)");
                                put.bind(1,job.digest);put.bind(2,issue);put.row();
                            }
                        }
                    }
                }
                if (!issue.empty()) {
                    job.phase=sourceBusy(job.source)?L"Waiting":L"Review";
                    job.reason=issue;save(job);
                } else transfer(job,active,save,stop,false,published,recovery!=0);
            }
        }
        if (recovery && job.phase!=L"Staged") job.phase=L"Review";
        if (job.phase==L"Staged") ++done;
        else {
            if (job.phase==L"Review") ++review; else ++waiting;
            reason=L" · "+job.reason;
        }
    }
    return L"Staged "+std::to_wstring(done)+L" · Waiting "+std::to_wstring(waiting)+
           L" · Review "+std::to_wstring(review)+reason;
}

Text Storage::providerHealth(int tv) const {
    ensure(ready());
    Query q(*state,"SELECT ok,success FROM provider_health WHERE tv=?");
    q.bind(1,tv); ensure(q.row());
    if (!q.number(1)) return q.number()<0?L"Failed · no success yet":L"Not tested";
    return Text(q.number()>0?L"OK · ":L"Failed · last OK ")+displayTime(q.number(1));
}
void Storage::recordProvider(int tv,bool success) {
    ensure(ready());
    Query q(*state,"UPDATE provider_health SET ok=?1,success=CASE WHEN ?1>0 THEN ?2 ELSE success END WHERE tv=?3");
    q.bind(1,success?1:-1); q.bind(2,time(nullptr)); q.bind(3,tv); q.row();
}
void Storage::refreshAssessments() {
    auto policy=scorePolicy(active);
    std::vector<Id> dirty;
    {
        Query q(*state,"SELECT file FROM title_context WHERE policy<>?");
        q.bind(1,policy);
        while (q.row()) dirty.push_back(q.number());
    }
    for (auto id:dirty) {
        auto row=title(id,active);
        if (!row.file) continue; // Recheck when this root returns to scope.
        saveAssessment(*state,row);
        Query clear(*state,"UPDATE title_context SET policy=? WHERE file=?");
        clear.bind(1,policy); clear.bind(2,id); clear.row();
    }
}
bool Storage::safeScope(const Settings& settings) const {
    // These remain the active locations until the current instance closes.
    return outsideMedia(settings,file) && outsideMedia(settings,backups);
}
void Storage::titleSettings(const Settings& settings) {
    ensure(ready() && safeScope(settings),L"Restart with separate data and backup folders before adding this media location.");
    std::unique_ptr<Transaction> tx;
    if (sqlite3_get_autocommit(state->db)) tx=std::make_unique<Transaction>(*state);
    // Only expose a root when its latest scan used today's exclusions and
    // stability settings. No filesystem queries on the review thread.
    setScope(*state,settings);
    if (settings.on(L"dry") || active.sources!=settings.sources || active.plex!=settings.plex ||
        active.values.at(L"TV")!=settings.values.at(L"TV") || active.values.at(L"Movie")!=settings.values.at(L"Movie"))
        suspendTransfers();
    active.hosts=settings.hosts;
    active.sources=settings.sources;
    active.plex=settings.plex;
    // Compare with the context that produced the snapshot, including at startup
    // when active and settings already refer to the same configuration.
    Query changed(*state,"SELECT 1 FROM preview_context WHERE settings<>?");
    changed.bind(1,previewContext(settings));
    if (changed.row()) {
        state->exec("UPDATE encode_previews SET output='',summary='',review=''");
        state->exec("DELETE FROM preview_context");
        state->exec("UPDATE metadata SET revision=revision+1 WHERE id=1");
    }
    for (auto key:{L"accept",L"recommend",L"candidate",L"high",L"probable",L"possible",L"exclude",L"temporary",L"stable",L"dry",L"Movie",L"TV",L"TVGB",L"MovieGB",L"FFmpeg",L"FFprobe",L"Encode",L"EncodeGB",L"720p",L"1080p",L"720p-Subs",L"1080p-Subs",L"hardware",L"presetFile",L"HandBrakeCLI",L"Quarantine",L"cpu",L"bandwidth",L"hours",L"peak"})
        active.values[key]=settings.values.at(key);
    refreshAssessments();
    if (tx) tx->commit();
}
Text Storage::titleCounts() const {
    ensure(ready());
    auto sql=std::string("SELECT count(*),sum((w.status='Pending' AND d.identity IS NULL) OR "
                         "EXISTS(SELECT 1 FROM title_context WHERE file=w.file AND retry IS NOT NULL)),"
                         "sum(w.status='Unidentified' AND d.identity IS NULL),count(d.identity) ")+eligibleTitles;
    Query counts(*state,sql.c_str());
    ensure(counts.row());
    return std::to_wstring(counts.number())+(counts.number()==1?L" video   ·   ":L" videos   ·   ")+std::to_wstring(counts.number(1))+
        L" pending   ·   "+std::to_wstring(counts.number(2))+L" unidentified   ·   "+
        std::to_wstring(counts.number(3))+L" verified";
}

std::vector<TitleReview> Storage::seriesMatches(const TitleReview& source) const {
    ensure(ready() && !source.evidenceChanged && source.provider==L"TheTVDB" && !source.verified.empty() &&
           !source.evidence.title.empty(),L"Confirm the series first.");
    std::vector<TitleReview> matches;
    Query linked(*state,"SELECT w.file FROM title_work w JOIN candidates c ON w.lookup=c.lookup "
                        "WHERE c.provider='TheTVDB' AND c.provider_id=? AND c.complete=1 AND w.file<>?");
    linked.bind(1,source.providerId); linked.bind(2,source.file);
    while (linked.row()) {
        auto row=title(linked.number(),active);
        if (!row.file || !row.verified.empty() || row.status==L"Deferred" || row.status==L"Pending" || row.items.empty() ||
            row.evidence.ambiguous || row.evidence.year!=source.evidence.year ||
            _wcsicmp(row.evidence.title.c_str(),source.evidence.title.c_str())) continue;
        auto& best=row.items.front();
        if (!best.rejected && !best.conflict && best.complete && best.id==source.providerId &&
            row.status!=L"Review required" && row.status!=L"Unidentified") matches.push_back(std::move(row));
    }
    return matches;
}
void Storage::applySeries(const TitleReview& source,const std::vector<TitleReview>& selected) {
    ensure(ready());
    Transaction tx(*state);
    auto current=title(source.file,active);
    ensure(current.providerId==source.providerId && current.key==source.key && current.verified==source.verified);
    auto eligible=seriesMatches(current);
    for (auto& pick:selected) {
        auto it=std::find_if(eligible.begin(),eligible.end(),[&](auto& row){
            return pick.file==row.file && pick.key==row.key && pick.revision==row.revision;
        });
        ensure(it!=eligible.end(),L"The series changed. Review the episodes again.");
        put(*state,{it->key,current.verified,current.provider,current.providerId,L"User Verified"});
        saveAssessment(*state,title(it->file,active));
    }
    reuseCopies();
    record(Outcome::Completed,L"Series confirmation",std::to_wstring(selected.size())+L" episodes");
    tx.commit();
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
        // Recompute inherited labels from live inventory after a rebuild.
        for (const auto& item:decisions()) if (item.choice!=L"Exact copy") put(output,item);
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
    if (!accepted.empty()) {
        state->exec("UPDATE title_context SET policy=''");
        refreshAssessments();
        reuseCopies();
    }
    tx.commit();
    return int(accepted.size());
}
} // namespace mop
