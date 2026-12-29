#pragma once
#include <windows.h>
#include <filesystem>
#include <map>
#include <stdexcept>

// Keep handles open without delete sharing so an ancestor cannot be
// renamed or replaced between a check and a child process opening a file.
class FixtureTree {
    using Path=std::filesystem::path;
    struct Pin {
        HANDLE h=INVALID_HANDLE_VALUE;
        Pin()=default;
        Pin(const Pin&)=delete;
        ~Pin(){if (h!=INVALID_HANDLE_VALUE) CloseHandle(h);}
        void open(const Path& path) {
            h=CreateFileW(path.c_str(),FILE_LIST_DIRECTORY|FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ|FILE_SHARE_WRITE,
                nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);
            if (h==INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot pin fixture directory");
        }
        BY_HANDLE_FILE_INFORMATION identity() const {
            BY_HANDLE_FILE_INFORMATION info{};
            if (!GetFileInformationByHandle(h,&info) || !(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) ||
                (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))
                throw std::runtime_error("Unsafe fixture directory");
            return info;
        }
    };
    Path base;
    std::map<Path,Pin> pins;
    void pin(const Path& p) {
        Pin& item=pins[p];
        item.open(p);
        item.identity();
    }
    void verify(const Path& p) const {
        auto it=pins.find(p);
        if (it==pins.end()) throw std::runtime_error("Unowned directory");
        Pin current;
        current.open(p);
        auto before=it->second.identity(),now=current.identity();
        if (before.dwVolumeSerialNumber!=now.dwVolumeSerialNumber ||
            before.nFileIndexHigh!=now.nFileIndexHigh || before.nFileIndexLow!=now.nFileIndexLow)
            throw std::runtime_error("Fixture directory changed");
    }
    Path relative(const Path& path) const {
        auto rel=path.lexically_relative(base);
        if (rel.empty() || rel.is_absolute()) throw std::runtime_error("Outside fixture root");
        for (auto& part:rel)
            if (part==L".." || part==L"." || part.empty() || part.native().find(L':')!=Path::string_type::npos)
                throw std::runtime_error("Invalid fixture component");
        return rel;
    }
public:
    explicit FixtureTree(const Path& directory):base(directory) {
        if (!base.is_absolute() || GetDriveTypeW(base.root_path().c_str())!=DRIVE_FIXED)
            throw std::runtime_error("Local build directory required");
        auto path=base.root_path();
        pin(path);
        for (auto& part:base.relative_path()) {
            path/=part;
            pin(path);
        }
    }
    void check() const {
        for (auto& item:pins) verify(item.first);
    }
#ifdef MOP_SANDBOX
    // Restore only fixed, immediate children of a pinned queue location.
    void reopen(const Path& path) {
        relative(path);
        verify(path.parent_path());
        if (!pins.count(path)) pin(path);
        verify(path);
    }
    std::wstring identity(const Path& path) const {
        verify(path);
        auto info=pins.at(path).identity();
        return std::to_wstring(info.dwVolumeSerialNumber)+L"-"+
            std::to_wstring(info.nFileIndexHigh)+L"-"+std::to_wstring(info.nFileIndexLow);
    }
#endif
    void ensure(const Path& directory) {
        auto rel=relative(directory);
        check();
        auto path=base;
        for (auto& part:rel) {
            path/=part;
            if (pins.count(path)) continue;
            // Never adopt pre-existing descendants, including junctions.
            if (!CreateDirectoryW(path.c_str(),nullptr)) throw std::runtime_error("Fixture directory occupied");
            pin(path);
        }
    }
    void destination(const Path& file) const {
        relative(file);
        check();
        verify(file.parent_path());
        if (file.parent_path()==base || GetFileAttributesW(file.c_str())!=INVALID_FILE_ATTRIBUTES ||
            GetLastError()!=ERROR_FILE_NOT_FOUND) throw std::runtime_error("Unsafe or occupied fixture path");
    }
};
