#pragma once
#include "settings.h"
#include <cstdint>
#include <functional>
#include <set>

namespace mop {
enum class Location { Source, Plex, Quarantine };
enum class ScanState { Complete, Incomplete, Unavailable, Canceled };

struct Observation {
    fs::path relative;
    std::uint64_t size, modifiedTicks;
    // Age is only one prerequisite. It cannot establish download completion.
    bool oldEnough;
};
struct ScanResult {
    Location location;
    fs::path root;
    ScanState state=ScanState::Complete;
    size_t observed=0, excluded=0, skippedLinks=0, errors=0;
    DWORD firstError=ERROR_SUCCESS;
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
struct Checkpoints {
    bool full=false;
    std::set<Text> completed;
    std::function<void(const Text&)> finish;
};
ScanResult discoverRoot(const Settings&,const ScanRoot&,const Observe&,const Canceled&,const Checkpoints&);
std::vector<ScanResult> discover(const Settings&,const Observe&,const Canceled& canceled={});
}
