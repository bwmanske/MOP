#include "settings.h"
#include <shlobj.h>
#include <winnetwk.h>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <set>

namespace mop {
namespace {
constexpr size_t maxBytes = 1024 * 1024;
void require(bool ok) {
    if (!ok) throw std::runtime_error("Settings unavailable or invalid");
}
Text folder(REFKNOWNFOLDERID id) {
    PWSTR ptr = nullptr;
    require(SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &ptr)));
    Text value(ptr);
    CoTaskMemFree(ptr);
    return value;
}
fs::path temporary(const fs::path& dir) {
    GUID id{};
    require(SUCCEEDED(CoCreateGuid(&id)));
    wchar_t name[40]{};
    StringFromGUID2(id, name, 40);
    return dir / (Text(name) + L".tmp");
}
Text detect(const Text& name) {
    const fs::path programs(folder(FOLDERID_ProgramFiles));
    std::vector<fs::path> dirs{programs / L"HandBrake", programs / L"ffmpeg/bin"};
    Text path(32768, 0);
    auto n = GetEnvironmentVariableW(L"PATH", path.data(), DWORD(path.size()));
    if (n && n < path.size()) {
        std::wistringstream paths(path.substr(0,n));
        for (Text dir; std::getline(paths, dir, L';');) dirs.emplace_back(dir);
    }
    for (const auto& dir : dirs) {
        if (!dir.is_absolute() || dir.native().find(L"\\\\") == 0 ||
            GetDriveTypeW(dir.root_path().c_str()) != DRIVE_FIXED) continue;
        std::error_code ec;
        if (fs::is_regular_file(dir / name, ec) && toolStatus((dir/name).wstring())==L"Available") return (dir / name).wstring();
    }
    return {};
}
Text upper(Text value) {
    CharUpperBuffW(value.data(), DWORD(value.size()));
    return value;
}
Text logical(Text path) {
    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (path.size() > 2 && path[1] == L':') {
        wchar_t remote[32768]{};
        DWORD size = 32768;
        if (WNetGetConnectionW(path.substr(0,2).c_str(), remote, &size) == NO_ERROR)
            path = remote + path.substr(2);
    }
    path = fs::path(path).lexically_normal().wstring();
    while (!path.empty() && path.back() == L'\\') path.pop_back();
    return upper(path) + L"\\";
}
// Resolve local junctions at the nearest existing ancestor. Appending the
// uncreated tail yields the same key before and after a directory appears.
Text identity(const Text& input) {
    Text key=logical(input);
    fs::path path(input);
    path=path.lexically_normal();
    if (key.rfind(L"\\",0)==0 || GetDriveTypeW(path.root_path().c_str())!=DRIVE_FIXED)
        return key;
    fs::path tail;
    while (!path.empty()) {
        HANDLE h=CreateFileW(path.c_str(),0,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                             nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        if (h!=INVALID_HANDLE_VALUE) {
            Text resolved(32768,0);
            DWORD n=GetFinalPathNameByHandleW(h,resolved.data(),DWORD(resolved.size()),VOLUME_NAME_GUID);
            CloseHandle(h);
            if (!n || n>=resolved.size()) return key;
            resolved.resize(n);
            return logical((fs::path(resolved)/tail).wstring());
        }
        if (path==path.root_path()) break;
        tail=path.filename()/tail;
        path=path.parent_path();
    }
    return key;
}
bool isPath(Text path) {
    if (path.empty() || path.size() >= 32767) return false;
    std::replace(path.begin(), path.end(), L'/', L'\\');
    bool unc = path.rfind(L"\\\\",0) == 0;
    if (!unc && (path.size() < 3 || !iswalpha(path[0]) || path.substr(1,2) != L":\\")) return false;
    std::wistringstream parts(path.substr(unc ? 2 : 3));
    int count = 0;
    for (Text part; std::getline(parts,part,L'\\');) {
        if (part.empty() || part.size() > 255 || part.back() == L'.' || part.back() == L' ' ||
            part.find_first_of(L"<>:\"|?*") != Text::npos) return false;
        auto stem = upper(part.substr(0,part.find(L'.')));
        if (stem == L"CON" || stem == L"NUL" || stem == L"PRN" || stem == L"AUX" ||
            (stem.size()==4 && (stem.substr(0,3)==L"COM" || stem.substr(0,3)==L"LPT") &&
             stem[3]>=L'1' && stem[3]<=L'9')) return false;
        ++count;
    }
    return !unc || count >= 2;
}
int number(const Text& s) {
    if (s.empty() || s.size() > 8 || s.find_first_not_of(L"0123456789") != Text::npos) return -1;
    return std::stoi(s);
}
bool clean(const Text& s) {
    return s.size() < 32767 && std::none_of(s.begin(),s.end(),[](wchar_t c){ return c < 32; });
}
bool sameKeys(const Fields& a, const Fields& b) {
    if (a.size()!=b.size()) return false;
    for (auto& [key,value] : a)
        if (!b.count(key) || !clean(value)) return false;
    return true;
}
}

Text toolStatus(const Text& value, const Text& expected) {
    if (value.empty()) return L"No path set";
    if (!isPath(value)) return L"Invalid path";
    fs::path path(value);
    if (logical(value).front()==L'\\' || GetDriveTypeW(path.root_path().c_str())!=DRIVE_FIXED)
        return L"Not checked (non-local)";
    DWORD type=0;
    if (GetBinaryTypeW(path.c_str(),&type) && (type==SCS_32BIT_BINARY || type==SCS_64BIT_BINARY))
        return !expected.empty() && upper(path.filename().wstring())!=upper(expected+L".exe")
            ? L"Check filename" : L"Available";
    return L"Missing or invalid";
}
bool isLocalDataFolder(const fs::path& folder) {
    if (!isPath(folder.wstring()) || logical(folder.wstring()).front()==L'\\' ||
        GetDriveTypeW(folder.root_path().c_str())!=DRIVE_FIXED) return false;
    return identity(folder.wstring()).find(L"\\\\?\\VOLUME{")==0;
}

bool outsideMedia(const Settings& s,const fs::path& path) {
    if (!isPath(path.wstring())) return false;
    std::vector<Text> roots;
    for (auto list:{&s.sources,&s.plex})
        for (const auto& item:*list) roots.push_back(item.at(L"path"));
    for (auto key:{L"TV",L"Movie",L"Encode",L"Quarantine",L"temporary"})
        if (!s.values.at(key).empty()) roots.push_back(s.values.at(key));
    auto typed=logical(path.wstring());
    for (const auto& root:roots) if (typed.find(logical(root))==0) return false;
    auto target=identity(path.wstring());
    for (const auto& root:roots) if (target.find(identity(root))==0) return false;
    return true;
}

fs::path appData() { return fs::path(folder(FOLDERID_RoamingAppData)) / L"MediaOrganizer"; }
fs::path executable() {
    Text name(32768,0);
    auto n = GetModuleFileNameW(nullptr,name.data(),DWORD(name.size()));
    require(n && n<name.size());
    return name.substr(0,n);
}
bool present(const wchar_t* variable) {
    return GetEnvironmentVariableW(variable,nullptr,0)>1;
}
fs::path configPath(const fs::path& directory, const fs::path& fallback) {
    auto local = directory / L"MOP.settings";
    auto user = fallback / L"MOP.settings";
    // Settings have not been read yet. Check directory access without creating a probe.
    HANDLE h=CreateFileW(directory.c_str(),FILE_ADD_FILE,
                         FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,
                         OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if (h == INVALID_HANDLE_VALUE) return user;
    CloseHandle(h);
    if (fs::exists(local) && (GetFileAttributesW(local.c_str()) & FILE_ATTRIBUTE_READONLY)) return user;
    return local;
}
Settings defaults(bool detectTools) {
    Settings s;
    s.values = {
        {L"dark",L"0"},{L"dry",L"1"},{L"tray",L"0"},{L"notify",L"0"},
        {L"temporary",L""},{L"data",appData().wstring()},{L"backup",L""},{L"exclude",L""},
        {L"scans",L"1"},{L"hours",L""},{L"peak",L"0"},
        {L"stable",L"10"},{L"retry",L"5"},{L"cpu",L"100"},{L"bandwidth",L"0"},
        {L"accept",L"95"},{L"recommend",L"80"},{L"candidate",L"50"},
        {L"high",L"99"},{L"probable",L"95"},{L"possible",L"85"},
        {L"hardware",L"0"},{L"jobs",L"1"},{L"player",L""},
        {L"router",L"0"},{L"model",L""},{L"budget",L"5"}
    };
    for (auto key : {L"TV",L"Movie",L"Encode",L"Quarantine"}) {
        s.values[key] = L"";
        s.values[Text(key)+L"GB"] = L"10";
    }
    for (auto tool : {L"HandBrakeCLI",L"FFmpeg",L"FFprobe"})
        s.values[tool] = detectTools ? detect(Text(tool)+L".exe") : Text{};
    s.values[L"presetFile"]=L"";
    for (auto preset : {L"720p",L"1080p",L"720p-Subs",L"1080p-Subs"})
        s.values[preset] = L"";
    return s;
}
Fields rootDefaults(bool source) {
    Fields f{{L"path",L""},{L"exclude",L""},{L"minutes",L"0"}};
    if (source) f[L"monitor"] = L"0";
    return f;
}
Fields hostDefaults() {
    return {{L"host",L""},{L"scans",L"1"},{L"limit",L"0"},{L"peak",L"0"},{L"hours",L""}};
}
bool validHours(const Text& hours) {
    if (hours.empty()) return true;
    if (hours.size()!=5 || hours[2]!=L'-') return false;
    int start=number(hours.substr(0,2)), end=number(hours.substr(3));
    return start>=0 && start<24 && end>=0 && end<24 && start!=end;
}
// A drive remap can change the relationship between two valid paths.
// Keep that runtime check separate from reading a settings snapshot.
static Text checkLocations(const Settings&, bool checkOverlap);
static Text checkSettings(const Settings& s, bool checkOverlap) {
    auto& v = s.values;
    if (!sameKeys(v,defaults().values)) return L"Invalid settings fields or control characters.";
    for (auto k : {L"dark",L"dry",L"tray",L"notify",L"hardware",L"router"})
        if (v.at(k)!=L"0" && v.at(k)!=L"1") return L"Invalid switch value.";
    for (auto k : {L"stable",L"retry",L"jobs",L"cpu",L"budget",L"scans"})
        if (number(v.at(k))<1) return Text(k)+L" must be a positive whole number.";
    if (number(v.at(L"cpu"))>100) return L"CPU limit must be between 1 and 100.";
    for (auto k : {L"TVGB",L"MovieGB",L"EncodeGB",L"QuarantineGB",L"bandwidth",L"peak"})
        if (number(v.at(k))<0) return Text(k)+L" must be a nonnegative whole number.";
    auto ordered = [&](auto a,auto b,auto c) {
        int x=number(v.at(a)), y=number(v.at(b)), z=number(v.at(c));
        return 100>=x && x>y && y>z && z>=0;
    };
    if (!ordered(L"accept",L"recommend",L"candidate") || !ordered(L"high",L"probable",L"possible"))
        return L"Use descending percentages from 100 to 0 in each confidence group.";
    if (s.on(L"router") && v.at(L"model").find_first_not_of(L" ")==Text::npos)
        return L"Choose an OpenRouter model before enabling assistance.";
    for (auto k : {L"HandBrakeCLI",L"FFmpeg",L"FFprobe",L"player"})
        if (!v.at(k).empty() && (!isPath(v.at(k)) || upper(fs::path(v.at(k)).extension())!=L".EXE"))
            return Text(k)+L" needs a full executable path or a blank field.";
    auto& presets=v.at(L"presetFile");
    if (!presets.empty() && (!isPath(presets) || upper(fs::path(presets).extension())!=L".JSON"))
        return L"Choose a HandBrake preset JSON file or leave the field blank.";
    if (!isPath(v.at(L"data"))) return L"Enter a full Data Folder path.";
    if (!validHours(v.at(L"hours"))) return L"Use distinct hours such as 08-18.";
    std::set<Text> hosts;
    for (auto& host:s.hosts) {
        if (!sameKeys(host,hostDefaults())) return L"Invalid host fields.";
        auto name=upper(host.at(L"host"));
        if (name.empty() || name.find_first_of(L" \\/@")!=Text::npos || !hosts.insert(name).second)
            return L"Enter a unique computer name or NAS address without a share path.";
        if (!validHours(host.at(L"hours")) || number(host.at(L"scans"))<1 ||
            number(host.at(L"limit"))<0 || number(host.at(L"peak"))<0)
            return L"Check the host scan count, bandwidth and override hours.";
    }
    return checkLocations(s,checkOverlap);
}
Text validate(const Settings& s) { return checkSettings(s,true); }
Text locationIssue(const Settings& s) { return checkLocations(s,true); }
static Text checkLocations(const Settings& s, bool checkOverlap) {
    const auto& v=s.values;
    std::vector<std::pair<Text,Text>> paths;
    for (auto k : {L"data",L"TV",L"Movie",L"Encode",L"Quarantine",L"backup"})
        if (!v.at(k).empty()) paths.emplace_back(k,v.at(k));
    for (auto list : {&s.sources,&s.plex}) {
        bool source = list==&s.sources;
        for (auto& f : *list) {
            if (!sameKeys(f,rootDefaults(source))) return L"Invalid directory settings.";
            if (source && f.at(L"monitor")!=L"0" && f.at(L"monitor")!=L"1")
                return L"Invalid monitoring preference.";
            if (number(f.at(L"minutes"))<0) return L"Use a nonnegative scan interval.";
            paths.emplace_back(source?L"Source":L"Plex",f.at(L"path"));
        }
    }
    if (!v.at(L"temporary").empty()) paths.emplace_back(L"Temporary work",v.at(L"temporary"));
    for (auto& [role,path] : paths)
        if (!isPath(path)) return role+L" needs a valid absolute drive or UNC path.";
    if (!checkOverlap) return {};
    // Check both the typed hierarchy and its resolved target. A junction
    // inside a source must not hide a destination behind a different name.
    for (bool resolve : {false,true}) {
        std::map<Text,Text> seen;
        for (auto& [role,path] : paths) {
            Text id=resolve?identity(path):logical(path);
            for (auto& [other,label] : seen) {
                bool nested=id!=other && id.find(other)==0;
                if (nested && ((role==L"backup" && label==L"data") ||
                               (role==L"Temporary work" && label==L"Source"))) continue;
                if (id.find(other)==0 || other.find(id)==0)
                    return role+L" overlaps "+label+L". Choose separate folders.";
            }
            seen[id]=role;
        }
    }
    return {};
}

Text locationIdentity(const Text& path) { return identity(path); }
Text instanceName(const Text& data) {
    Text key=identity(data);
    // Keep directory names out of the session object namespace.
    unsigned long long hash=14695981039346656037ull;
    for (auto c:key) hash=(hash^c)*1099511628211ull;
    return L"Global\\MOP-"+std::to_wstring(hash);
}

// A versioned UTF-16 document. Only known fields can be round-tripped.
// A short or malformed file must never silently restore defaults.
Settings readStartup(const fs::path& path) {
    auto bytes=fs::file_size(path);
    require(bytes>0 && bytes<=maxBytes && bytes%2==0);
    std::ifstream in(path,std::ios::binary);
    Text raw(size_t(bytes/2),0);
    require(bool(in.read(reinterpret_cast<char*>(raw.data()),std::streamsize(bytes))));
    std::wistringstream lines(raw);
    Text line;
    require(bool(std::getline(lines,line)));
    const bool legacy=line==L"\uFEFFMOP 1";
    const bool older=legacy || line==L"\uFEFFMOP 2";
    require(older || line==L"\uFEFFMOP 3");
    Settings s;
    Fields* fields=&s.values;
    while (std::getline(lines,line)) {
        if (line==L"END") {
            if (older) require(s.values.emplace(L"presetFile",L"").second);
            if (legacy) require(s.values.emplace(L"temporary",L"").second);
            require(lines.peek()==WEOF && checkSettings(s,false).empty());
            return s;
        }
        if (line==L"[Host]") {
            fields=&s.hosts.emplace_back();
        } else if (line==L"[Source]" || line==L"[Plex]") {
            fields=&(line==L"[Source]"?s.sources:s.plex).emplace_back();
        } else {
            auto pos=line.find(L'=');
            require(pos!=Text::npos && fields->emplace(line.substr(0,pos),line.substr(pos+1)).second);
        }
    }
    throw std::runtime_error("Incomplete settings");
}
Settings load(const fs::path& path) {
    Settings s=readStartup(path);
    require(locationIssue(s).empty());
    return s;
}
static void writeSettings(const fs::path& path, const Settings& s, bool replace) {
    require(outsideMedia(s,path));
    Text raw=L"\uFEFFMOP 3\n";
    auto write=[&](const Fields& fields) {
        for (auto& [key,value] : fields) raw+=key+L"="+value+L"\n";
    };
    write(s.values);
    for (auto& f:s.sources) { raw+=L"[Source]\n"; write(f); }
    for (auto& f:s.plex) { raw+=L"[Plex]\n"; write(f); }
    for (auto& f:s.hosts) { raw+=L"[Host]\n"; write(f); }
    raw+=L"END\n";
    require(raw.size()<=maxBytes/2);
    if (replace) require(path.filename()==L"MOP.settings");
    auto tmp=temporary(path.parent_path());
    HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(h!=INVALID_HANDLE_VALUE);
    DWORD size=DWORD(raw.size()*2), written=0;
    bool ok=WriteFile(h,raw.data(),size,&written,nullptr) && written==size && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok || !MoveFileExW(tmp.c_str(),path.c_str(),
                          MOVEFILE_WRITE_THROUGH|(replace?MOVEFILE_REPLACE_EXISTING:0))) {
        DeleteFileW(tmp.c_str());
        throw std::runtime_error("Cannot save settings");
    }
}

void save(const fs::path& path, const Settings& s, bool replace) {
    require(validate(s).empty());
    writeSettings(path,s,replace);
}

// Only the protection bit may change while saved roots conflict.
// Never serialize a pending edit or overwrite a different snapshot.
void protectStartup(const fs::path& path, const Settings& expected) {
    Settings current=readStartup(path);
    require(current==expected);
    current.values.at(L"dry")=L"1";
    writeSettings(path,current,true);
}

// Called only after the user chooses a recovery action. Preserve the
// exact original and never overwrite an earlier recovery copy.
void recover(const fs::path& config, Settings settings) {
    settings.values.at(L"dry")=L"1";
    require(validate(settings).empty() && outsideMedia(settings,config));
    auto backup=config;
    backup+=L".bak";
    if (fs::exists(backup)) backup+=temporary(config.parent_path()).stem().wstring();
    require(outsideMedia(settings,backup) && CopyFileW(config.c_str(),backup.c_str(),TRUE)!=0);
    save(config,settings,true);
}
}
