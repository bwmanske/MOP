#pragma once
#include "scan.h"

namespace mop {
// A journal entry represents one physical file, even for a season pack.
struct Transfer {
    long long id=0,file=0,revision=0,size=0,modified=0,changed=0;
    Text source,root,physical,digest,target,volume,temp,owner,phase=L"Approved",reason;
    int failures=0;
    Text anchor;
};
using Checkpoint=std::function<void(const Transfer&)>;
bool sourceBusy(const Text&);
Text stagingAnchor(const fs::path&);
Text downloadIssue(const Settings&,const Text&);
Text stagingVolume(const fs::path&);
void transfer(Transfer&,const Settings&,const Checkpoint&,const Canceled& stop={},bool forceCopy=false,bool verifyOnly=false,bool publishedOnly=false);
}
