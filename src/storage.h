#pragma once
#include "settings.h"
#include <ctime>
#include <functional>
#include <memory>

namespace mop {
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

// A single writer owns the local database. Opening never implicitly replaces it.
class Storage {
    struct State;
    std::unique_ptr<State> state;
    Settings active;
    fs::path file, backups;
    void checkOutput(const fs::path&) const;
    void replace(const fs::path& source);
public:
    explicit Storage(const Settings&);
    ~Storage();
    const fs::path& database() const { return file; }
    const fs::path& backupFolder() const { return backups; }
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
    void remember(const Decision&);
    std::vector<Decision> decisions() const;
    void exportDecisions(const fs::path&) const;
    int importDecisions(const fs::path&,const Resolve&);
};
}
