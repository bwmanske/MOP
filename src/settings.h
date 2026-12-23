#pragma once
#include <windows.h>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace mop {
namespace fs = std::filesystem;
using Text = std::wstring;
using Fields = std::map<Text, Text>;

struct Settings {
    Fields values;
    std::vector<Fields> sources, plex, hosts;
    bool on(const Text& key) const { return values.at(key) == L"1"; }
    bool operator==(const Settings& b) const {
        return values == b.values && sources == b.sources && plex == b.plex && hosts == b.hosts;
    }
};

fs::path appData();
fs::path executable();
fs::path configPath(const fs::path& directory, const fs::path& fallback);
Settings defaults(bool detectTools = false);
Fields hostDefaults();
Fields rootDefaults(bool source);
Text toolStatus(const Text& path, const Text& expected = {});
bool isLocalDataFolder(const fs::path&);
bool outsideMedia(const Settings&,const fs::path&);
Text locationIssue(const Settings&);
void recover(const fs::path& config, Settings settings);
Text validate(const Settings&);
Settings readStartup(const fs::path&);
void protectStartup(const fs::path&, const Settings& expected);
Settings load(const fs::path&);
void save(const fs::path&, const Settings&, bool replace);
Text locationIdentity(const Text& path);
Text instanceName(const Text& data);
bool present(const wchar_t* variable);
}
