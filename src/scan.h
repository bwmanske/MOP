#pragma once
#include "settings.h"
#include <cstdint>
#include <functional>
#include <set>
#include <mutex>
#include <ctime>

namespace mop {
enum class Location { Source, Plex, Quarantine };
enum class ScanState { Complete, Incomplete, Unavailable, Canceled };

struct Observation {
    fs::path relative;
    std::uint64_t size, modifiedTicks;
    // Age is only one prerequisite. It cannot establish download completion.
    bool oldEnough;
    Text physical{}, digest{};
    long long changeTicks=0, since=0;
    bool singleLink=false;
};
struct ScanIssue { Text path,detail; };
struct ScanResult {
    Location location;
    fs::path root;
    ScanState state=ScanState::Complete;
    size_t observed=0, excluded=0, skippedLinks=0, errors=0;
    DWORD firstError=ERROR_SUCCESS;
    std::vector<ScanIssue> issues{};
    std::vector<Text> protectedPaths{};
};

// Supply a validated settings snapshot. Observations are streamed on the
// caller's thread. No result authorizes removal or modification of a file.
using Observe = std::function<void(const ScanResult&,const Observation&)>;
using Canceled = std::function<bool()>;
struct ScanRoot {
    Location location;
    Text path, exclude;
    long long minutes;
    Text role() const;
};
std::vector<ScanRoot> scanRoots(const Settings&);
using Included = std::function<bool(const fs::path&)>;
Included inclusionFilter(const Settings&,const ScanRoot&);
class ScanLimits {
    const Settings& settings;
    std::mutex lock;
    std::map<Text,long long> next;
public:
    explicit ScanLimits(const Settings& s):settings(s){}
    long long reserve(const Text& host,unsigned bytes,int hour,long long millis);
    bool admit(const Text& host,unsigned bytes,const Canceled&);
};
class CpuPacer {
    int percent;
    unsigned long long previous;
public:
    explicit CpuPacer(int percent);
    static long long delay(long long cpuMillis,int percent);
    bool pace(const Canceled&);
};
struct PreviousFile {
    Text physical,digest;
    long long size=0,modified=0,change=0,since=0;
    bool known=false;
};
using Charge=std::function<bool(unsigned)>;
// Hash the specified bytes from the current position of an already locked file.
DWORD checksum(HANDLE,const Charge&,Observation&);
DWORD inspectFile(const fs::path&,Observation&,const PreviousFile&,bool full,
                  time_t now,long long interval,const Charge&);
struct Checkpoints {
    bool full=false;
    std::set<Text> completed;
    std::function<void(const Text&)> finish;
    std::function<DWORD(Observation&)> inspect;
    Charge charge;
};
ScanResult discoverRoot(const Settings&,const ScanRoot&,const Observe&,const Canceled&,const Checkpoints&);
std::vector<ScanResult> discover(const Settings&,const Observe&,const Canceled& canceled={});
}
