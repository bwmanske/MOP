    // Included only in the opt-in second build of the native window.
    std::unique_ptr<sandbox::Queue> lab;
    unsigned seen=0;
    Text lastDisplay;
    bool halted=false,finished=false;
    Text jobStatus(const sandbox::Job& j) {
        using namespace sandbox;
        if (halted) return L"Stopped · Check storage";
        if (j.state==AwaitingOutput) return L"Output pending · Retrying";
        auto held=lab->vault.list(j.id);
        if (!held.empty()) return held.front().reason+L" · "+held.front().state;
        switch (j.state) {
        case Preparing: return L"Generating sample and checking preset";
        case sandbox::Review: return L"Awaiting fresh approval";
        case Ready: return j.issue.empty()?L"Approved and queued":j.issue;
        case Waiting: return L"Waiting for 128 MiB above reserve";
        case Held: return L"Paused · Resume to restart";
        case Running: {
            auto percent=lab->workers.at(j.id)->percent.load();
            return Text(percent<15?L"Rechecking  ":percent<83?L"Encoding  ":L"Verifying  ")+std::to_wstring(percent)+L"%";
        }
        case Stopped: {
            auto& c=*lab->workers.at(j.id);
            return c.frozen || c.result.wait_for(std::chrono::milliseconds(0))==std::future_status::ready?L"Paused":L"Pausing";
        }
        case Publishing: return L"Checking publication";
        case Verified: return L"Verified   ·   Source retained";
        default: return L"Review   ·   "+j.issue;
        }
    }
    void sandboxPage() {
        auto& q=*lab;
        label(26,73,310,q.paused?L"Queue paused":L"Encoding queue",Heading,Ink,40);
        label(26,115,w-64,L"Encode Destination     "+q.output.wstring(),Body,Muted);
        if (!q.dry) {
            child(701,q.paused?L"Resume queue":L"Pause queue",w-367,75,155,35);
            if (q.jobs.size()<3 && q.workers.size()<size_t(q.limit)) child(702,L"Add sample",w-195,75,167,35);
        }
        if (q.jobs.empty()) {
            box(26,164,w-54,174);
            label(50,190,w-110,L"Start with a disposable movie",Heading,Ink,40);
            label(50,244,w-110,L"Enable the sandbox and add a generated sample. Check the plan, then approve the job.");
            label(50,277,w-110,L"No library access, Plex connection or real shutdown. Queue and outputs stay in this build folder.",Body,Muted);
        }
        for (size_t i=0;i<q.jobs.size();++i) {
            auto& job=q.jobs[i];
            bool retained=q.vault.held(job.id);
            int y=157+int(i)*100;
            box(26,y,w-54,90);
            label(44,y+9,236,job.name(),Bold);
            label(278,y+9,w-705,jobStatus(job),Bold,job.state==sandbox::Failed?Warning:Accent);
            label(44,y+47,w-460,L"Queue720   /   1280 × 720   /   12 s   /   English stereo   /   Attempt "+std::to_wstring(job.attempts),Body,Muted);
            if (!q.dry && job.resumable())
                child(720+int(i),job.state==sandbox::Running?L"Pause job":L"Resume job",job.state==sandbox::Held?w-420:w-197,y+26,130,36);
            if (!job.active()) {
                if (!q.dry && !retained && (job.state==sandbox::Review || job.state==sandbox::Failed) && !job.evidence.empty())
                    child(710+int(i),L"Approve",w-410,y+26,110,36);
                if (job.state==sandbox::Verified) child(750+int(i),L"Open folder",w-422,y+26,122,36);
                else if (i && !retained) child(730+int(i),L"Run first",w-285,y+26,110,36);
                if (retained || (!q.dry && job.state==sandbox::Verified))
                    child(760+int(i),retained?L"Review":L"Quarantine",w-290,y+26,120,36);
                if (!retained) child(740+int(i),L"Remove",w-160,y+26,112,36);
                else if (!q.dry) child(770+int(i),L"Restore",w-160,y+26,112,36);
            }
        }
        std::error_code ec;
        auto space=fs::space(q.root,ec);
        label(26,462,w-400,ec?L"Cannot read capacity":std::to_wstring(space.available>>20)+
            L" MiB free    ·    10 GiB reserve    ·    128 MiB per active job",Body,Muted);
        child(703,L"Concurrent jobs: "+std::to_wstring(q.limit),w-235,461,207,34);
        child(704,q.notify?L"Notifications on":L"Notifications off",26,516,190,35);
        child(705,q.tray?L"Minimize to tray: on":L"Minimize to tray: off",230,516,216,35);
        if (!q.dry) child(706,q.armed?L"Cancel simulated shutdown":L"Simulate shutdown on success",464,516,292,35);
        if (q.deadline) {
            auto now=GetTickCount64();
            label(770,519,w-790,L"Countdown: "+std::to_wstring(q.deadline>now?(q.deadline-now+999)/1000:0)+L" s",Bold,Warning);
        }
        box(26,575,w-54,64,q.dry?Tint:Amber);
        label(44,592,w-105,halted?L"Queue stopped. Close and check sandbox storage.":q.notice.empty()?
            L"Quarantine requires a verified output. Restore never overwrites a file.":q.notice,Bold);
        label(26,h-43,w-55,L"Pausing the queue lets active jobs finish. Pausing a job holds its current tool. Interrupted encodes restart from the beginning.",Body,Muted);
    }
    void sandboxTick() {
        if (halted) return;
        try {
            auto& q=*lab;
            q.tick();
            SetThreadExecutionState(q.workers.empty()?ES_CONTINUOUS:ES_CONTINUOUS|ES_SYSTEM_REQUIRED);
            if (q.complete() && !finished && !q.simulated)
                q.event(L"Queue finished. All outputs verified and all originals protected.");
            finished=q.complete();
            if (seen!=q.notices) {
                seen=q.notices;
                q.pendingErrors.clear();
                if (q.notify) {
                    if (inTray) {
                        auto note=tray;
                        note.uFlags=NIF_INFO;
                        wcscpy_s(note.szInfoTitle,L"MOP sandbox");
                        wcsncpy_s(note.szInfo,q.notice.c_str(),_TRUNCATE);
                        Shell_NotifyIconW(NIM_MODIFY,&note);
                    } else FlashWindow(hwnd,TRUE);
                }
            }
            Text current=q.notice+std::to_wstring(q.deadline?GetTickCount64()/1000:0);
            for (auto& j:q.jobs) current+=jobStatus(j);
            if (lastDisplay!=current) {lastDisplay=current;refresh();}
        } catch (...) {sandboxFault();}
    }
    void sandboxFault() {
        halted=true;
        for (auto& worker:lab->workers) worker.second->stop=true;
        KillTimer(hwnd,14);
        SetThreadExecutionState(ES_CONTINUOUS);
        refresh();
        warn(L"Queue stopped. Check private workspace permissions and free space before reopening.");
    }
    void retentionCommand(sandbox::Job& j,bool restore) {
        auto& q=*lab;
        auto rows=q.vault.list(j.id);
        if (rows.empty()) {
            if (restore || q.dry || j.state!=sandbox::Verified) return;
            if (!ask(L"Move this generated original into Movie / Encoded Originals / LAB?\n\n"+
                     q.input(j).wstring()+L"\nVerified output: "+q.target(j).wstring()+L"\nNo files will be deleted.")) return;
            q.event(q.quarantine(j,true)?L"Original protected in Quarantine.":L"Move blocked. Review the source and verified output.");
            return;
        }
        auto& e=rows.front();
        if (!restore || q.dry) {
            MessageBoxW(hwnd,(e.reasons+L" · "+e.date+L" UTC\n"+e.state+L" · "+e.policy+
                L"\n\nStaging: "+e.stage+L"\nQuarantine: "+e.path+L"\n\n"+e.evidence).c_str(),title,MB_OK);
            return;
        }
        bool alternate=false;
        if (e.state==L"Conflict") {
            int choice=MessageBoxW(hwnd,L"Restore conflict\n\nYes — Retry the original location\nNo — Use the Alternative folder\nCancel — Leave in Quarantine",
                title,MB_YESNOCANCEL|MB_ICONQUESTION|MB_DEFBUTTON3);
            if (choice!=IDYES && choice!=IDNO) return;
            alternate=choice==IDNO;
        }
        auto dest=alternate?q.root/L"Alternative"/fs::path(e.origin).filename():fs::path(e.stage);
        if (!ask(L"Restore this generated original?\n\n"+e.path+L"\n→ "+dest.wstring()+L"\nExisting files will remain untouched.")) return;
        q.armed=false;q.deadline=0;
        q.event(q.restoreOriginal(j,alternate)?L"Original restored.":
            L"Restore pending. Select Restore again to review conflict options.");
    }
    void sandboxCommand(int id) {
        if (id==ShowWindowItem) {restore();return;}
        if (id==Quit) {PostMessageW(hwnd,WM_CLOSE,0,0);return;}
        if (halted) return;
        auto& q=*lab;
        try {
            if (id==700) {
                if (q.dry && !ask(L"Allow the sandbox to create generated media and write approved outputs? Saved previews grant no approval.")) return;
                q.mode(!q.dry);
                q.event(q.dry?L"Dry Run active. Pending approvals revoked.":L"Sandbox enabled. Add a sample or approve a pending job.");
            } else if (id==701 && !q.dry) {q.paused=!q.paused;q.deadline=0;q.save();}
            else if (id==702 && !q.dry) {
                if (!q.capacity(q.workers.size()+1)) q.event(L"Insufficient space for sample generation.");
                else if (q.jobs.size()<3 && q.workers.size()<size_t(q.limit)) q.add();
            } else if (id==703) {q.limit=q.limit%3+1;q.save();}
            else if (id==704) {q.notify=!q.notify;q.save();}
            else if (id==705) {q.tray=!q.tray;saved.values[L"tray"]=q.tray?L"1":L"0";q.save();}
            else if (id==706 && !q.dry) {q.armed=!q.armed;q.deadline=0;q.simulated=false;}
            else if (id>=710 && id<=772 && size_t(id%10)<q.jobs.size()) {
                size_t i=id%10;
                auto& j=q.jobs[i];
                if (id/10==76 || id/10==77) retentionCommand(j,id/10==77);
                else if (id/10==71 && !q.dry && !q.vault.held(j.id) && (j.state==sandbox::Review || j.state==sandbox::Failed) && !j.evidence.empty()) {
                    if (ask(L"Approve one sandbox encode?\n\n"+q.input(j).wstring()+L"\n→ "+q.target(j).wstring()+
                        L"\n\nQueue720, H.264, English stereo, no subtitles. Allow 128 MiB. The source stays in staging.")) q.approve(j);
                } else if (id/10==72 && !q.dry && j.resumable()) q.toggle(j);
                else if (id/10==73 && !j.active()) q.priority(i,false);
                else if (id/10==74 && !j.active() && !q.vault.held(j.id) && ask(L"Remove this queue entry? All files will remain in the sandbox.")) q.priority(i,true);
                else if (id/10==75 && j.state==sandbox::Verified) ShellExecuteW(hwnd,L"open",q.output.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
            }
            if (!q.complete()) finished=false;
            refresh();
        } catch (...) {sandboxFault();}
    }
    bool sandboxClose() {
        if (halted || lab->workers.empty()) return true;
        int choice=MessageBoxW(hwnd,L"Yes — minimize and continue\nNo — pause processing and stay open\nCancel — review exit and restart options",
            title,MB_YESNOCANCEL|MB_ICONQUESTION);
        if (choice==IDYES) ShowWindow(hwnd,SW_MINIMIZE);
        else if (choice==IDNO) {
            try {
                lab->paused=true;
                for (auto& j:lab->jobs) if (j.state==sandbox::Running) lab->toggle(j);
                lab->save();refresh();
            } catch (...) {sandboxFault();}
        } else return ask(L"Exit now? Approved interrupted encodes restart from the beginning on reopening. Paused queues stay paused.");
        return false;
    }
