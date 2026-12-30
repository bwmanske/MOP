#pragma once
#if !defined(MOP_CLEANUP_TEST) || !defined(MOP_SANDBOX)
#error Cleanup is confined to the disposable Phase 16 test executable
#endif
#include "sandbox_queue.h"
#include "staging.h"

namespace sandbox::cleanup {
using namespace retention;
enum class Action { Hold, Review, Preview, Removed };
using Lock=std::unique_ptr<Handle>;
inline Lock lockFile(const fs::path& file,const Text& stamp,bool removing=false) {
    auto h=std::make_unique<Handle>();
    h->h=CreateFileW(file.c_str(),GENERIC_READ|(removing?DELETE:0),FILE_SHARE_READ,nullptr,
        OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    Journal::verifyHandle(*h,stamp);
    return h;
}
inline bool absent(const fs::path& path) {
    return GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES && GetLastError()==ERROR_FILE_NOT_FOUND;
}
// Only a checked, open handle can be retired. Never fall back to a path delete.
inline bool retire(Queue& q,Lock& file,const fs::path& path) {
    REQUIRE(!q.dry && file);
    q.tree.check();
    FILE_DISPOSITION_INFO remove{TRUE};
    if (!SetFileInformationByHandle(file->h,FileDispositionInfo,&remove,sizeof(remove))) return false;
    file.reset();
    return absent(path);
}
// A decision is made against an exact selection. A preview cannot be replayed
// and a restore or changed file invalidates the selection before any removal.
struct RemovalReview {
    std::vector<Entry> selection;
    uint64_t bytes=0;
    unsigned epoch;
    explicit RemovalReview(Queue& q,const std::set<int>& ids):epoch(q.modeEpoch) {
        for (auto id:ids) {
            auto rows=q.vault.list(id);
            REQUIRE(rows.size()==1 && rows[0].id==id && rows[0].state==L"Retained" &&
                rows[0].policy==L"Indefinite" && !q.vault.grouped(id));
            auto& e=rows[0];
            q.vault.check(e);q.vault.folders(e.path,false);
            auto copy=fingerprint(e.path);
            REQUIRE(copy.stamp()==e.stamp && copy.bytes>0);
            bytes+=copy.bytes;selection.push_back(e);
        }
    }
    Action confirm(Queue& q,bool approved,size_t count,uint64_t displayedBytes) const {
        if (!approved || q.dry || epoch!=q.modeEpoch || !count || count!=selection.size() ||
            displayedBytes!=bytes) return Action::Hold;
        try {
            std::vector<Lock> files;
            for (auto& e:selection) {
                auto rows=q.vault.list(e.id);
                if (rows.size()!=1 || rows[0].path!=e.path || rows[0].stamp!=e.stamp ||
                    rows[0].policy!=L"Indefinite" || rows[0].reasons!=e.reasons || rows[0].date!=e.date ||
                    rows[0].state!=L"Retained" || q.vault.grouped(e.id)) return Action::Hold;
                files.push_back(lockFile(e.path,e.stamp,true));
            }
            for (size_t i=0;i<files.size();++i) {
                auto& e=selection[i];
                q.vault.record(e,L"Removal pending");
                if (!retire(q,files[i],e.path)) {
                    if (fingerprint(e.path).stamp()==e.stamp) q.vault.record(e,L"Retained");
                    return Action::Hold;
                }
                q.vault.record(e,L"Removed by explicit confirmation",true);
            }
            return Action::Removed;
        } catch (const std::exception&) {return Action::Hold;}
    }
};
inline bool confirmAbsence(Queue& q,int id,ScanState state) {
    if (q.dry || state!=ScanState::Complete || q.vault.grouped(id)) return false;
    try {
        auto rows=q.vault.list(id);
        if (rows.size()!=1 || rows[0].id!=id) return false;
        auto& e=rows[0];
        if (e.state!=L"Retained" && e.state!=L"Removal pending") return false;
        q.vault.check(e);q.vault.folders(e.path,false);
        bool present=false;
        for (auto& f:fs::directory_iterator(fs::path(e.path).parent_path()))
            if (!_wcsicmp(f.path().c_str(),e.path.c_str())) present=true;
        if (present) {
            if (e.state==L"Removal pending") {
                auto pin=lockFile(e.path,e.stamp);
                q.modeEpoch=++Queue::nextEpoch; // Require a new review after interruption.
                q.vault.record(e,L"Retained");
            }
            return false;
        }
        if (!absent(e.path)) return false;
        q.vault.record(e,L"Confirmed absent on complete scan",true);
        return true;
    } catch (const std::exception&) {return false;}
}
inline void recoverRemovals(Queue& q) {
    if (q.dry) return;
    for (auto& e:q.vault.list()) if (e.state==L"Removal pending") {
        if (!confirmAbsence(q,e.id,ScanState::Complete) && q.vault.list(e.id).at(0).state==L"Removal pending")
            q.event(L"Interrupted cleanup needs review. Check the retained file and storage.");
    }
}
struct Part {
    Text key,edition,section,version;
    fs::path path;
    unsigned generation=0;
    Text mediaId;
    bool matches(const Part& want) const {
        return path==want.path && section==want.section && edition==want.edition &&
            key==want.key && generation>=want.generation && version==want.version && mediaId==want.mediaId;
    }
};
struct Server {
    bool complete=true;
    std::vector<Part> parts;
    std::map<fs::path,Part> pending;
    std::vector<Text> requests;
    bool refresh(bool dry,bool manual) {
        PlexSnapshot snapshot;
        snapshot.complete=complete;
        if (!complete || manual!=dry) return false;
        for (auto it=pending.begin();it!=pending.end();) {
            auto& want=it->second;
            if (std::any_of(parts.begin(),parts.end(),[&](const Part& part){return part.matches(want);})) {
                it=pending.erase(it);
                continue;
            }
            try {
                auto pin=lockFile(want.path,want.version);
                snapshot.sections.insert(want.section);
                ++it;
            } catch (const std::exception&) {it=pending.erase(it);}
        }
        bool sent=refreshPlex([&](const Text& url) {
            requests.push_back(url);return Response{200,L"",0};
        },snapshot,dry,manual);
        if (sent) pending.clear();
        return sent;
    }
};
class Delivery {
    Queue& q;
    const Plan plan;
    std::vector<Entry> originals;
    struct Placement {
        Part expected;
        Text previous;
        bool authorized=false;
    };
    std::map<Text,Placement> placed;
    std::map<Text,Text> baseline;
    std::map<Text,unsigned> approvals;
    std::set<int> retired;
public:
    Delivery(Queue& queue,const Plan& verified):q(queue),plan(verified) {
        REQUIRE(!q.dry && (plan.produced.empty() || !plan.mediaId.empty()) && q.vault.enter(plan));
        for (auto& source:plan.sources) {
            auto e=q.vault.list(source.id).at(0);
            REQUIRE(e.stamp==source.stamp && e.state==L"Retained");
            originals.push_back(e);
        }
        for (auto& r:plan.produced) {
            auto path=destination(r);
            q.vault.folders(path,false);
            if (!absent(path)) baseline[r.key]=fingerprint(path).stamp();
        }
    }
    fs::path destination(const Replacement& r) const {
        auto path=q.root/L"PlexFixture"/r.output.lexically_relative(q.root/L"Encode");
        q.vault.pathCheck(path,L"PlexFixture");
        return path;
    }
    // The fixture driver simulates the user's external placement. This observer
    // never copies an encode into Plex or overwrites an existing library file.
    bool approveReplacement(const Text& key,const Text& previous,bool individual) {
        if (q.dry || !individual || previous.empty() || baseline[key]!=previous) return false;
        for (auto& r:plan.produced) if (r.key==key && fingerprint(destination(r)).stamp()==previous) {
            approvals[key]=q.modeEpoch;
            return true;
        }
        return false;
    }
    bool observe(const Text& key,unsigned generation,const Text& previous={}) {
        bool individual=approvals.count(key) && approvals.at(key)==q.modeEpoch;
        if (placed.count(key) && generation<placed.at(key).expected.generation) return false;
        if (q.dry || !generation || baseline[key]!=previous || (!previous.empty() && !individual)) return false;
        for (auto& r:plan.produced) if (r.key==key) {
            auto path=destination(r);
            q.vault.folders(path,false);
            auto current=fingerprint(path);
            if (current.digest!=r.digest || current.stamp()==previous) return false;
            auto section=plan.sources.front().type==L"TV"?L"2":L"1";
            if (placed.count(key) && generation==placed.at(key).expected.generation &&
                current.stamp()!=placed.at(key).expected.version) return false;
            placed[key]={{key,plan.edition,section,current.stamp(),path,generation,plan.mediaId},previous,individual};
            return true;
        }
        return false;
    }
    Action reconcile(Server& server,const Inventory& disk,const Inventory& plex) {
        if (plan.primary!=Encoded || plan.reasons!=Encoded || plan.produced.empty() ||
            !server.complete || originals.empty()) return Action::Hold;
        // Record the entire snapshot before any locked or unavailable output
        // can short-circuit verification of another episode.
        for (auto& entry:placed) {
            auto& want=entry.second.expected;
            for (auto& part:server.parts)
                if (!_wcsicmp(part.path.c_str(),want.path.c_str()) && part.generation>want.generation)
                    want.generation=part.generation;
        }
        try {
            std::vector<Lock> pins;
            auto missing=plan.required;
            bool ready=true,review=false;
            for (auto& r:plan.produced) {
                if (!missing.erase(r.key) || !placed.count(r.key)) return Action::Hold;
                auto& placement=placed.at(r.key);
                auto& want=placement.expected;
                if (!placement.previous.empty() && !placement.authorized) return Action::Hold;
                q.vault.folders(want.path,false);
                pins.push_back(lockFile(want.path,want.version));
                if (fingerprint(want.path).digest!=r.digest) return Action::Hold;
                int matches=0;
                for (auto& part:server.parts) {
                    bool samePath=_wcsicmp(part.path.c_str(),want.path.c_str())==0;
                    if (!samePath && !(part.mediaId==want.mediaId && part.key==want.key &&
                        part.edition==want.edition)) continue;
                    if (!part.matches(want) || part.version==placement.previous) {review=true;continue;}
                    ++matches;
                }
                if (matches>1) review=true;
                if (!matches) {
                    ready=false;
                    server.pending[want.path]=want;
                } else server.pending.erase(want.path);
            }
            for (auto& key:missing) {
                if (!disk.complete || !plex.complete) return Action::Hold;
                if (disk.copies.count(key)!=1 || plex.copies.count(key)!=1 ||
                    disk.copies.find(key)->second!=plan.disk.copies.find(key)->second ||
                    plex.copies.find(key)->second!=disk.copies.find(key)->second) return Action::Review;
            }
            if (review) return Action::Review;
            if (!ready) return Action::Hold;
            std::map<int,Lock> inputs;
            for (auto& e:originals) {
                if (retired.count(e.id)) continue;
                auto rows=q.vault.list(e.id);
                if (rows.size()!=1 || q.vault.grouped(e.id)) return Action::Hold;
                auto& row=rows.front();
                if (row.reason!=label(Encoded) || row.policy!=L"Protected" || row.state!=L"Retained" ||
                    row.path!=e.path || row.stamp!=e.stamp || row.evidence!=e.evidence) return Action::Hold;
                q.vault.check(row);q.vault.folders(row.path,false);
                inputs[e.id]=lockFile(row.path,row.stamp,!q.dry);
            }
            if (inputs.empty()) return Action::Hold;
            if (q.dry) return Action::Preview;
            for (auto& e:originals) if (inputs.count(e.id)) {
                q.vault.record(e,L"Removal pending");
                if (!retire(q,inputs.at(e.id),e.path)) {
                    if (fingerprint(e.path).stamp()==e.stamp) q.vault.record(e,L"Retained");
                    return Action::Hold;
                }
                q.vault.record(e,L"Removed after Plex verification",true);
                retired.insert(e.id);
            }
            return Action::Removed;
        } catch (const std::exception&) {return Action::Hold;}
    }
};

class Sources {
    Queue& q;
    Settings settings=defaults(false);
    struct Item {
        Copy copy;
        Text group;
        unsigned since;
        bool removed=false;
    };
    std::map<fs::path,Item> owned;
    struct Proof {
        Copy output;
        std::map<fs::path,Text> sidecars;
    };
    std::map<Text,Proof> processed;
    std::map<fs::path,std::pair<Text,Text>> leaves;
    std::set<fs::path> roots;
    bool allowed(const fs::path& path) const {
        if (!path.is_absolute() || path.lexically_normal()!=path || roots.count(path) ||
            !destinationIssue(path.wstring()).empty()) return false;
        for (auto& root:roots) {
            auto rel=path.lexically_relative(root);
            if (rel.empty() || rel==L"." || *rel.begin()==L"..") continue;
            return inclusionFilter(settings,{Location::Source,root.wstring(),L"LocalSkip",0})(rel);
        }
        return false;
    }
    void activity(const fs::path& path,const Text& action) {
        Store::Statement log(q.store.db,"INSERT INTO retention_history(item,name,action,reason) VALUES(0,?,?,?)");
        log.bind(1,path.filename().wstring());log.bind(2,action);log.bind(3,L"Source cleanup");
        REQUIRE(sqlite3_step(log.q)==SQLITE_DONE);
    }
    bool stable(const Item& item,unsigned now) const {
        if (now<item.since || now-item.since<std::stoul(settings.values.at(L"stable"))*60) return false;
        return item.copy.unchanged(fingerprint(item.copy.path));
    }
    bool complete(const Item& item,unsigned now) const {
        if (!stable(item,now)) return false;
        if (fs::path(item.copy.path).parent_path()!=downloads) return true;
        if (item.group.empty()) return false;
        // Require a complete manifest for this download, including its siblings.
        for (auto& [file,other]:owned) if (!other.removed && file.parent_path()==downloads &&
            other.group==item.group && !stable(other,now)) return false;
        for (auto& file:fs::directory_iterator(downloads)) {
            if (file.path()==temporary) continue;
            if (!owned.count(file.path()) || owned.at(file.path()).removed) return false;
        }
        if (!downloadIssue(settings,(downloads/(item.group+L".nzb")).wstring()).empty()) return false;
        // The fixture manifest identifies opaque temporary names too. An
        // unclassified file cannot establish that this download is complete.
        for (auto& file:fs::recursive_directory_iterator(temporary)) {
            auto attrs=GetFileAttributesW(file.path().c_str());
            if (attrs==INVALID_FILE_ATTRIBUTES || (attrs&FILE_ATTRIBUTE_REPARSE_POINT)) return false;
            if (attrs&FILE_ATTRIBUTE_DIRECTORY) continue;
            auto it=owned.find(file.path());
            if (it==owned.end() || it->second.removed || it->second.group==item.group) return false;
        }
        return true;
    }
    static Text extension(const fs::path& path) {
        auto ext=path.extension().wstring();
        CharLowerBuffW(ext.data(),DWORD(ext.size()));
        return ext;
    }
    static Text directoryId(HANDLE h) {
        BY_HANDLE_FILE_INFORMATION i{};
        REQUIRE(GetFileInformationByHandle(h,&i) && (i.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) &&
            !(i.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT));
        return std::to_wstring(i.dwVolumeSerialNumber)+L"/"+std::to_wstring((uint64_t(i.nFileIndexHigh)<<32)|i.nFileIndexLow)
            +L"/"+std::to_wstring((uint64_t(i.ftCreationTime.dwHighDateTime)<<32)|i.ftCreationTime.dwLowDateTime);
    }
public:
    const fs::path downloads,moved,temporary;
    explicit Sources(Queue& queue):q(queue),downloads(q.root/L"Source"/L"Downloads"),
        moved(q.root/L"Source"/L"Moved"),temporary(downloads/L"Temporary") {
        REQUIRE(!q.dry);
        roots={downloads,moved};
        for (auto& root:roots) q.vault.folders(root/L"placeholder",true);
        settings.values[L"temporary"]=temporary.wstring();
        settings.values[L"exclude"]=L"Excluded;Protected.*";
    }
    void create(const fs::path& path,const Text& group,unsigned since=0,const std::string& content="fixture") {
        REQUIRE(!q.dry && !owned.count(path) && !group.empty() &&
            group.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-")==Text::npos);
        auto rel=path.lexically_relative(q.root);
        REQUIRE(!rel.empty() && *rel.begin()==L"Source" && path.lexically_normal()==path && destinationIssue(path.wstring()).empty());
        q.vault.folders(path,true);q.tree.destination(path);
        Handle file{CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
        DWORD n=0;
        REQUIRE(file.h!=INVALID_HANDLE_VALUE && WriteFile(file.h,content.data(),DWORD(content.size()),&n,nullptr) && n==content.size());
        CloseHandle(file.h);file.h=nullptr;
        owned.emplace(path,Item{fingerprint(path),group,since});
    }
    // Only the generated, fully decoded output with the exact selectable
    // subtitle can establish the association used for automatic removal.
    void verify(Lab& lab,const fs::path& output,const fs::path& subtitle,
                const std::set<fs::path>& artwork) {
        REQUIRE(!q.dry && allowed(subtitle) && extension(output)==L".mkv");
        q.vault.pathCheck(output,L"Encode");q.vault.folders(output,false);
        auto& item=owned.at(subtitle);
        processed.erase(item.group);
        auto sub=lockFile(subtitle,item.copy.stamp());
        auto file=fingerprint(output);
        auto pin=lockFile(output,file.stamp());
        auto clip=probeVideo(file,lab.settings,{});
        REQUIRE(clip.videos==1 && clip.sound.size()==1 && clip.captions.size()==1 &&
            clip.captions.front().codec==L"subrip" && clip.quality.width==320 && clip.quality.height==180);
        lab.ff(L"-i "+arg(output)+L" -map 0:v -map 0:a -f null -");
        REQUIRE(decodedIssue(lab.decode(file,false),1000,0).empty() && stereoTone(lab,file,400,1));
        auto extract=[&](const fs::path& path) {return lab.ff(L"-i "+arg(path)+L" -map 0:s:0 -c:s srt -f srt -");};
        auto cues=extract(subtitle);
        REQUIRE(!cues.empty() && cues==extract(output));
        Proof proof{file,{{subtitle,item.copy.stamp()}}};
        for (auto& art:artwork) {
            auto& candidate=owned.at(art);
            REQUIRE(allowed(art) && !candidate.removed && candidate.group==item.group &&
                art.parent_path()==subtitle.parent_path() && art.stem()==output.stem() &&
                (extension(art)==L".jpg" || extension(art)==L".png"));
            auto checked=lockFile(art,candidate.copy.stamp());
            proof.sidecars.emplace(art,candidate.copy.stamp());
        }
        processed[item.group]=std::move(proof);
    }
    struct Approval { Text revision;bool sample=false;unsigned epoch=0; };
    Approval approve(const fs::path& path,bool confirmedSample=false) {
        if (q.dry || !allowed(path)) return {};
        auto& item=owned.at(path);
        REQUIRE(item.copy.unchanged(fingerprint(path)));
        return {item.copy.stamp(),confirmedSample,q.modeEpoch};
    }
    Action clean(const fs::path& path,unsigned now,const Approval& approval) {
        if (!owned.count(path) || !allowed(path)) return Action::Hold;
        auto& item=owned.at(path);
        try {
            if (item.removed || !complete(item,now)) return Action::Hold;
            auto ext=extension(path);
            bool automatic=ext==L".nzb" || ext==L".par" || ext==L".par2";
            Lock output;
            if (processed.count(item.group)) {
                auto& proof=processed.at(item.group);
                auto verified=proof.sidecars.find(path);
                if (verified!=proof.sidecars.end() && verified->second==item.copy.stamp()) {
                    output=lockFile(proof.output.path,proof.output.stamp());
                    automatic=true;
                }
            }
            if (!automatic && (q.dry || approval.epoch!=q.modeEpoch || approval.revision!=item.copy.stamp() ||
                (videoName(path) && !approval.sample))) return Action::Review;
            if (q.dry) return Action::Preview;
            auto pin=lockFile(path,item.copy.stamp(),true);
            activity(path,L"Removal pending");
            if (!retire(q,pin,path)) {activity(path,L"Removal deferred");return Action::Hold;}
            item.removed=true;
            activity(path,L"Removed");
            return Action::Removed;
        } catch (const std::exception&) {return Action::Hold;}
    }
    // Only newly created leaf directories are eligible. The OS performs
    // the final empty-directory check on the same handle, without recursion.
    void createLeaf(const fs::path& path,const Text& group) {
        REQUIRE(!q.dry && path.parent_path()==moved && allowed(path));
        q.tree.destination(path);
        REQUIRE(CreateDirectoryW(path.c_str(),nullptr));
        Handle h{CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
        leaves.emplace(path,std::make_pair(directoryId(h.h),group));
    }
    Action prune(const fs::path& path,const Text& group) {
        if (!leaves.count(path) || !processed.count(group) || !allowed(path)) return Action::Hold;
        try {
            auto& proof=processed.at(group);
            auto output=lockFile(proof.output.path,proof.output.stamp());
            auto h=std::make_unique<Handle>();
            h->h=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES|(q.dry?0:DELETE),FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
                OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
            if (directoryId(h->h)!=leaves.at(path).first || group!=leaves.at(path).second || !fs::is_empty(path)) return Action::Hold;
            if (q.dry) return Action::Preview;
            if (!retire(q,h,path)) return Action::Hold;
            leaves.erase(path);activity(path,L"Removed empty directory");return Action::Removed;
        } catch (const std::exception&) {return Action::Hold;}
    }
};
}
