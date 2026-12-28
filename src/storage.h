#pragma once
#include "scan.h"
#include "identity.h"
#include "coverage.h"
#include "encoding.h"
#include "staging.h"
#include <atomic>
#include <ctime>
#include <functional>
#include <memory>

namespace mop {
using IntegrityCheck=std::function<Text(const Copy&,const Settings&,const Canceled&)>;
Text stagingIntegrity(const Copy&,const Settings&,const Canceled&);
enum class Outcome { Completed, Failed, Simulated };
struct Event {
    Text time, result, action, detail;
};
struct Decision {
    Text key, title, provider, providerId, choice;
    bool operator==(const Decision& b) const {
        return key==b.key && title==b.title && provider==b.provider &&
               providerId==b.providerId && choice==b.choice;
    }
};
using Resolve = std::function<bool(const Decision&,const Decision&)>;
struct StorageError { Text message; };

enum class ScanMode { Due, Incremental, Full, Resume };
struct ScanControl {
    std::atomic<bool> pause{false}, interrupt{false};
    std::atomic<long long> credited{0}, previousSeconds{0}, processed{0};
    std::atomic<bool> estimating{false};
    Text progress(unsigned long long seconds) const;
    std::atomic<long long> examined{0}, expected{0}, completed{0}, total{0};
};
struct ScanSummary {
    Text role,path,status;
    long long examined=0,added=0,modified=0,missing=0,deferred=0,errors=0,elapsed=0;
    long long pending=0,unidentified=0;
    long long duplicates=0,recoverable=0,visual=0;
};
struct InventoryItem {
    Text path;
    long long size;
    bool available,oldEnough;
};

// A single writer owns the local database. Opening never implicitly replaces it.
class Storage {
    struct State;
    std::unique_ptr<State> state;
    Settings active;
    IntegrityCheck integrity;
    fs::path file, backups;
    void submit(const PlexSnapshot&,const std::vector<Proposal>&,bool,bool,bool);
    void checkOutput(const fs::path&) const;
    void replace(const fs::path& source);
    void refreshAssessments();
    void reuseCopies();
    void visitComparisons(const std::function<void(const Comparison&)>&,const Canceled& stop={}) const;
public:
    explicit Storage(const Settings&,IntegrityCheck check={});
    ~Storage();
    const fs::path& database() const { return file; }
    const fs::path& backupFolder() const { return backups; }
    bool safeScope(const Settings&) const;
    bool ready() const { return bool(state); }
    void open();
    void backup(const fs::path& destination);
    bool maintain(time_t now=std::time(nullptr));
    void restore(const fs::path& source);
    void rebuild();
    void record(Outcome,const Text& action,const Text& detail={},time_t now=std::time(nullptr));
    int purge(time_t now=std::time(nullptr));
    std::vector<Event> events(int offset,int limit,bool simulations) const;
    void exportCsv(const fs::path&,bool simulations) const;
    bool scanDue(const Settings&,time_t now=std::time(nullptr)) const;
    void scan(const Settings&,ScanMode,int selected,ScanControl&,time_t now=std::time(nullptr));
    std::vector<ScanSummary> summaries() const;
    std::vector<InventoryItem> inventory(const ScanRoot&,int offset,int limit) const;
    std::vector<Text> scanReview(const ScanRoot&,const Text& category,int offset,int limit,
                                 const Text& search=L"") const;
    void exportSummary(const fs::path&) const;
    TitleReview title(long long file,const Settings&) const;
    Copy playable(const TitleReview&) const;
    long long nextTitle(long long from,bool backwards,const Text& filter) const;
    int identify(const Settings&,const Provider&,long long file=0,const Text& search={},
                 const Canceled& stop={});
    int identifySelected(const Settings&,const Provider&,const std::vector<TitleSelection>&,
                         const Canceled& stop={});
    void correctNumbering(const TitleReview&,const Text&);
    void decide(const TitleReview&,Choice,int index=-1);
    std::vector<TitleReview> seriesMatches(const TitleReview&) const;
    void applySeries(const TitleReview&,const std::vector<TitleReview>&);
    Text titleCounts() const;
    void titleSettings(const Settings&);
    Coverage coverage(const PlexSnapshot&,const Canceled& stop={}) const;
    void savePlans(const PlexSnapshot&,const std::vector<Proposal>&,bool defer,bool reject=false);
    void approveStaging(const PlexSnapshot&,const std::vector<Proposal>&);
    PreviewQueue previews() const;
    void changePreview(QueueAction,const Text& key={},const PreviewOptions& options={});
    Text preflight(const Canceled& stop={});
    bool pendingTransfers() const;
    Transfer transferAt(size_t& index,size_t& count) const;
    Text runTransfers(const PlexSnapshot&,const Canceled& stop={},long long recovery=0,
                      const std::function<bool(const Text&)>& silentConfirmation={});
    void suspendTransfers();
    void enterDryRun();
    void planDraft(const Proposal* row,bool remove);
    Text providerHealth(int tv) const;
    void recordProvider(int tv,bool success);
    void updateTitles(const Settings&);
    std::vector<Comparison> comparisons(bool history=false,bool all=false) const;
    Comparison comparisonAt(bool history,size_t& index,size_t& count) const;
    void reviewPair(const Comparison&,PairChoice);
    void analyze(const Settings&,Analysis&,bool fresh=false,const Sampler& sampler=sampleVideo);
    void remember(const Decision&);
    std::vector<Decision> decisions() const;
    void exportDecisions(const fs::path&) const;
    int importDecisions(const fs::path&,const Resolve&);
};
}
