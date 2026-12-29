#include "fixture_tree.h"
#include <iostream>
namespace fs=std::filesystem;
template<class Test> void rejected(Test test) {
    try {test();} catch (const std::runtime_error&) {return;}
    throw std::runtime_error("Unsafe fixture path accepted");
}
int wmain(int argc,wchar_t** argv) try {
    if (argc!=3) return 2;
    fs::path target=argv[1],alias=argv[2];
    if (target.parent_path()!=alias.parent_path() || !fs::equivalent(target,alias)) return 3;
    rejected([&]{FixtureTree invalid(alias);});
    FixtureTree tree(target.parent_path());
    rejected([&]{tree.ensure(alias/L"unexpected");});
    rejected([&]{tree.destination(alias/L"file");});
    rejected([&]{tree.ensure(target.parent_path()/L".."/L"escape");});
    if (!fs::is_empty(target)) return 4;
    // Pin a real directory and confirm a replacement cannot be staged.
    auto root=target/L"Owned";
    bool moved=false;
    {
        FixtureTree owned(target);
        owned.ensure(root);
        owned.destination(root/L"new");
        rejected([&]{owned.destination(alias/L"outside");});
        moved=MoveFileW(root.c_str(),(target/L"renamed").c_str())!=FALSE;
        if (!moved) owned.check();
    }
    if (moved) {
        RemoveDirectoryW((target/L"renamed").c_str());
        return 5;
    }
    if (!RemoveDirectoryW(root.c_str())) return 6;
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what();return 1;}
