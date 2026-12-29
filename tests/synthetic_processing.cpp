// Opt-in integration test only. No media arguments, desktop settings, queue or user presets.
#include "output_checks.h"
#include <algorithm>
#include <objbase.h>
#include <fstream>
#include <iostream>
#include <sstream>
#include <ctime>
#include <cwctype>

using namespace mop;
namespace {
#define REQUIRE(test) do { if (!(test)) throw std::runtime_error("Check failed at line "+std::to_string(__LINE__)+": " #test); } while(false)
struct Handle {
    HANDLE h;
    ~Handle(){if (h && h!=INVALID_HANDLE_VALUE) CloseHandle(h);}
};
Text quote(const Text& arg) {
    REQUIRE(arg.find_first_of(L"\"\r\n")==Text::npos);
    return L"\""+arg+L"\"";
}
Text arg(const fs::path& path) {return quote(path.wstring());}
bool plain(const fs::path& path) {
    auto attr=GetFileAttributesW(path.c_str());
    return attr!=INVALID_FILE_ATTRIBUTES && !(attr&FILE_ATTRIBUTE_REPARSE_POINT);
}
void localFolder(fs::path path) {
    REQUIRE(path.is_absolute() && GetDriveTypeW(path.root_path().c_str())==DRIVE_FIXED);
    for (;;) {
        REQUIRE(plain(path) && fs::is_directory(path));
        if (path==path.root_path()) break;
        path=path.parent_path();
    }
}
Copy fingerprint(const fs::path& path) {
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    REQUIRE(plain(path) && GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&attr));
    Observation o{};
    o.oldEnough=true;o.size=fs::file_size(path);
    o.modifiedTicks=(uint64_t(attr.ftLastWriteTime.dwHighDateTime)<<32)|attr.ftLastWriteTime.dwLowDateTime;
    REQUIRE(inspectFile(path,o,{},true,0,0,[](unsigned){return true;})==0 && o.singleLink && o.digest.size()==64);
    Copy c;
    c.path=path.wstring();c.digest=o.digest;c.bytes=o.size;
    c.modified=o.modifiedTicks;c.changed=o.changeTicks;c.physical=o.physical;
    return c;
}
Text date() {
    std::time_t now=std::time(nullptr);
    std::tm utc{};wchar_t day[16]{};
    REQUIRE(gmtime_s(&utc,&now)==0 && wcsftime(day,16,L"%Y-%m-%d",&utc));
    return day;
}
struct Lab {
    Settings settings=defaults(false);
    fs::path root;
    int runs=0;
    Lab(wchar_t** tools) {
        int index=1;
        for (Text key:{L"HandBrakeCLI",L"FFmpeg",L"FFprobe"}) {
            auto file=fs::absolute(tools[index++]).make_preferred();
            REQUIRE(toolStatus(file.wstring(),key)==L"Available");
            settings.values[key]=file.wstring();
        }
        auto base=fs::current_path();
        localFolder(base);
        REQUIRE(base==fs::path(MOP_TEST_ROOT));
        GUID id{};wchar_t name[40]{};
        REQUIRE(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id,name,40));
        root=base/(Text(L"synthetic-")+name);
        REQUIRE(fs::create_directory(root));
        for (auto sub:{L"Inputs",L"Work",L"Verified"}) REQUIRE(fs::create_directory(root/sub));
        settings.values[L"Encode"]=(root/L"Verified").wstring();
        std::wcout<<L"Isolated run "<<root.filename().wstring()<<std::endl;
    }
    // Commands are fixed by the test. Only stdout is parsed. No inherited
    // provider variables, GUI configuration, FFREPORT or shell expansion.
    std::string run(const Text& key,const Text& args) {
        localFolder(root);
        auto exe=settings.values.at(key);
        Text command=quote(exe)+L" "+args;
        auto log=root/L"Work"/std::to_wstring(++runs);
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        Handle input{CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr)};
        Handle output{CreateFileW(log.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&sa,CREATE_NEW,0,nullptr)};
        Handle errors{CreateFileW((log.wstring()+L".log").c_str(),GENERIC_WRITE,FILE_SHARE_READ,&sa,CREATE_NEW,0,nullptr)};
        REQUIRE(input.h!=INVALID_HANDLE_VALUE && output.h!=INVALID_HANDLE_VALUE && errors.h!=INVALID_HANDLE_VALUE);
        STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;
        si.hStdInput=input.h;si.hStdOutput=output.h;si.hStdError=errors.h;
        wchar_t windows[MAX_PATH]{};
        auto n=GetWindowsDirectoryW(windows,MAX_PATH);
        REQUIRE(n && n<MAX_PATH);
        Text env;
        for (Text var:{L"APPDATA",L"LOCALAPPDATA",L"SystemRoot",L"TEMP",L"TMP",L"USERPROFILE"}) {
            env+=var+L"="+(var==L"SystemRoot"?Text(windows):root.wstring());
            env.push_back(0);
        }
        PROCESS_INFORMATION pi{};
        REQUIRE(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,TRUE,
            CREATE_NO_WINDOW|CREATE_UNICODE_ENVIRONMENT,env.data(),root.c_str(),&si,&pi));
        Handle proc{pi.hProcess},thread{pi.hThread};
        if (WaitForSingleObject(proc.h,90000)!=WAIT_OBJECT_0) {
            TerminateProcess(proc.h,1);WaitForSingleObject(proc.h,5000);
            throw std::runtime_error("Synthetic tool timeout");
        }
        DWORD code=1;
        if (!GetExitCodeProcess(proc.h,&code) || code)
            throw std::runtime_error("Tool failed, see Work/"+std::to_string(runs)+".log");
        CloseHandle(output.h);output.h=nullptr;
        REQUIRE(fs::file_size(log)<4*1024*1024);
        std::ifstream read(log);
        REQUIRE(read.good());
        return {std::istreambuf_iterator<char>(read),{}};
    }
    std::string ff(const Text& args) {return run(L"FFmpeg",L"-v error -xerror -nostdin -n "+args);}
    void preset(Text name,bool hd,bool subs) {
        auto file=root/L"Work"/(name+L".json");
        REQUIRE(!fs::exists(file));
        run(L"HandBrakeCLI",L"-Z "+quote(hd?L"Fast 1080p30":L"Fast 720p30")+
            L" -e x264 --encoder-level 4.1 --encoder-preset ultrafast -b 1200 --no-multi-pass "
            L"--crop-mode none -s none --subtitle-burned=none "
            L"-f "+(subs?L"av_mkv":L"av_mp4")+L" --preset-export "+name+L" --preset-export-file "+arg(file));
        // Some CLI exports retain the old auto-crop flag even with crop mode none.
        // Normalize only this newly generated fixture before importing it.
        std::ifstream json(file,std::ios::binary);
        std::string data{std::istreambuf_iterator<char>(json),{}};
        json.close();
        std::string flag="\"PictureAutoCrop\": true";
        auto pos=data.find(flag);
        if (pos!=std::string::npos) data.replace(pos,flag.size(),"\"PictureAutoCrop\": false");
        auto fixture=root/L"Work"/(name+L"-fixture.json");
        REQUIRE(!fs::exists(fixture));
        std::ofstream(fixture,std::ios::binary)<<data;
        settings.values[L"presetFile"]=fixture.wstring();
        settings.values[Text(hd?L"1080p":L"720p")+(subs?L"-Subs":L"")]=name;
    }
    void audioDuration(const fs::path& file,Clip& clip) {
        // Matroska frequently omits stream.duration. Require packet evidence
        // before accepting a generated soundtrack with that omission.
        REQUIRE(clip.sound.size()==1);
        auto& sound=clip.sound.front();
        if (sound.durationMs) return;
        auto packets=run(L"FFprobe",L"-v error -select_streams a:0 -show_entries "
            L"packet=stream_index,pts_time,duration_time -of csv=p=0 "+arg(file));
        auto timing=analyzeTiming({},packets,clip);
        const auto& spans=timing.cues.at(sound.index);
        REQUIRE(!spans.empty() && std::abs(spans.front().start)<=100);
        auto end=spans.front().start;
        for (auto& span:spans) {
            REQUIRE(span.end>span.start && std::abs(span.start-end)<=5);
            end=span.end;
        }
        sound.durationMs=end-spans.front().start;
    }
    std::map<Text,Text> metadata(const fs::path& file) {
        std::istringstream data(run(L"FFprobe",L"-v error -show_entries format_tags -of default=nw=1 "+arg(file)));
        std::map<Text,Text> result;
        for (std::string line;std::getline(data,line);) {
            auto pos=line.find('=');
            if (line.rfind("TAG:",0)!=0 || pos==std::string::npos) continue;
            Text key(line.begin()+4,line.begin()+pos);
            std::transform(key.begin(),key.end(),key.begin(),[](wchar_t ch){return wchar_t(towlower(ch));});
            result[key]=Text(line.begin()+pos+1,line.end());
        }
        return result;
    }
    std::string packets(const fs::path& file) {
        auto result=ff(L"-i "+arg(file)+L" -map 0:v:0 -map 0:a:0 -c copy -f streamhash -hash sha256 -");
        // New FFmpeg builds include time base and wrapper-specific headers.
        std::istringstream lines(result);
        std::string hashes;
        int streams=0;
        for (std::string line;std::getline(lines,line);) {
            if (line.empty() || line[0]=='#') continue;
            REQUIRE(line.rfind(std::to_string(streams)+",",0)==0 && line.size()>=64);
            hashes+=line.substr(line.size()-64);
            ++streams;
        }
        REQUIRE(streams==2);
        return hashes;
    }
};

enum class Case { Pass,Remux,SD,UHD,Episode };
struct Job {
    Case kind;
    Text title;
    fs::path relative;
    int width,height;
};
Text seconds(long long ms) {
    REQUIRE(ms>=0);
    return std::to_wstring(ms/1000)+L"."+std::to_wstring(1000+ms%1000).substr(1);
}
void publish(const fs::path& candidate,const fs::path& target) {
    localFolder(target.parent_path());
    REQUIRE(plain(candidate) && !fs::exists(target));
    REQUIRE(MoveFileW(candidate.c_str(),target.c_str()));
}
void exercise(Lab& lab,const Job& job) {
    auto& s=lab.settings;
    auto work=lab.root/L"Work"/job.title;
    REQUIRE(fs::create_directory(work));
    bool tv=job.kind==Case::Episode,hd=job.kind==Case::UHD;
    bool encode=tv || hd || job.kind==Case::SD;
    const auto input=lab.root/L"Inputs"/(job.title+(tv?L"-S01e01e02.mkv":job.kind==Case::Remux?L".mkv":L".mp4"));
    Text video=tv?L"color=white:s=320x180:r=10:d=18,drawbox=c=black:t=fill:enable='between(t,1,1.95)+between(t,8,8.95)+between(t,15,15.95)'":
        hd?L"color=blue:s=3840x2160:r=10:d=3":L"testsrc2=size=320x180:rate=10:duration=3";
    Text generate=L"-f lavfi -i "+quote(video)+L" -f lavfi -i sine=frequency=400:sample_rate=48000:duration="+
        (tv?L"18":L"3");
    if (tv) {
        auto file=work/L"forced.srt";
        std::ofstream(file)<<"1\n00:00:04,000 --> 00:00:05,000\nFirst\n\n2\n00:00:10,000 --> 00:00:11,000\nSecond\n\n";
        generate+=L" -i "+arg(file)+L" -map 0:v -map 1:a -map 2:s -c:s srt -metadata:s:s:0 language=eng -disposition:s:0 default+forced";
    }
    generate+=encode?L" -c:v mpeg4 -q:v 3":L" -c:v libx264 -preset ultrafast -level:v 4.1";
    lab.ff(generate+L" -pix_fmt yuv420p -ac 2 -c:a aac -metadata:s:a:0 language=eng -disposition:a:0 default "+arg(input));
    Proposal p;
    p.source=fingerprint(input);
    p.seriesName=job.title;p.releaseYear=L"2020";
    if (tv) {
        p.interval=2;p.parts=2;p.number=L"S01e02";p.seasonFolder=L"Season 01";
        p.episodeName=L"Second";p.airYear=L"2021";
    }
    if (job.kind==Case::Remux) p.editionName=L"Colorized";
    if (encode) lab.preset(tv?L"SyntheticSubs":hd?L"Synthetic1080":L"Synthetic720",hd,tv);
    auto source=probeVideo(p.source,s,{});
    REQUIRE(source.sound.size()==1 && source.duration>0);
    auto plan=planEncode(p,source,s,{},!p.editionName.empty());
    auto timing=tv?analyzeTiming(readLuma(p.source,s,{}),readCues(p.source,s,{},{}),source):Timing{};
    validatePreview(p,source,s,encode?readProfiles(s):Text{},timing,plan,{});
    Text operation=encode?L"Encode":job.kind==Case::Pass?L"Pass through":L"Remux";
    REQUIRE(plan.operation.rfind(operation,0)==0 && plan.encode==encode && plan.sound.index==1);
    auto target=lab.root/L"Verified"/job.relative;
    REQUIRE(target==fs::path(plan.output) && !fs::exists(target));
    // Known generated fixtures have independent timing and stream expectations.
    // No saved preview is ever an execution approval.
    // Only the fixture's independently checked cuts and missing Matroska
    // duration may be resolved here. Any other review reason fails the run.
    if (!plan.review.empty()) {
        std::wistringstream issues(plan.review);
        for (Text line;std::getline(issues,line);) {
            if (!line.empty() && line.back()==L'\r') line.pop_back();
            if (tv && line==L"Confirm cut points and story continuity before splitting or trimming.") continue;
            if (line==L"Audio duration unavailable. Verify synchronization.") {
                lab.audioDuration(input,source);
                REQUIRE(std::abs(source.sound.front().durationMs-source.duration)<=100);
                continue;
            }
            std::wcerr<<line<<std::endl;
            throw std::runtime_error("Unexpected preflight review item");
        }
    }
    REQUIRE(!plan.estimateIncomplete && plan.intervalKnown && plan.estimate>0);
    REQUIRE(!encode || plan.checks.find(L"Export checks passed")!=Text::npos);
    REQUIRE(plan.captions.size()==size_t(tv) && plan.external.empty());
    if (tv) {
        REQUIRE(std::abs(plan.startMs-8500)<100 && std::abs(plan.endMs-15500)<100);
        REQUIRE(plan.captions[0].index==2 && plan.checks.find(L"1 cue within bounds")!=Text::npos);
    }
    const auto reserve=std::stoull(s.values.at(L"EncodeGB"))*1024*1024*1024;
    REQUIRE(fs::space(work).available>reserve+3*plan.estimate && currentVideo(p.source));
    auto intermediate=input;
    auto duration=plan.endMs-plan.startMs;
    if (encode) {
        intermediate=work/(tv?L"encoded.mkv":L"encoded.mp4");
        REQUIRE(!fs::exists(intermediate));
        Text trim=tv?L" --start-at seconds:"+seconds(plan.startMs)+L" --stop-at seconds:"+seconds(duration):L"";
        lab.run(L"HandBrakeCLI",L"--preset-import-file "+quote(s.values.at(L"presetFile"))+L" -Z "+quote(plan.preset)+
            L" -i "+arg(input)+L" -o "+arg(intermediate)+
            L" -s none --subtitle-burned=none --disable-hw-decoding --no-markers"+trim);
    }
    auto candidate=work/(tv?L"candidate.mkv":L"candidate.mp4");
    OutputExpectation want;
    want.width=job.width;want.height=job.height;want.durationMs=tv?7000:3000;
    want.encoded=encode;want.container=tv?L"mkv":L"mp4";want.channels=2;want.language=L"eng";
    Text comment=L"Source="+input.filename().wstring()+L"; Original="+std::to_wstring(source.quality.width)+L"x"+
        std::to_wstring(source.quality.height)+L"; Status="+(encode?L"Encoded":job.kind==Case::Pass?L"Passed through":L"Remuxed");
    if (encode) comment+=L"; Date="+date()+L"; Preset="+plan.preset;
    if (!p.editionName.empty()) comment+=L"; Edition="+p.editionName;
    want.tags={{L"title",tv?p.episodeName:job.title},{L"date",tv?p.airYear:p.releaseYear},{L"comment",comment}};
    Text mux=L"-i "+arg(intermediate);
    if (tv) {
        want.tags[L"show"]=p.seriesName;want.tags[L"season_number"]=L"1";want.tags[L"episode_sort"]=L"2";
        want.forcedEnglish.push_back({1500,2500});
        mux+=L" -ss "+seconds(plan.startMs)+L" -t "+seconds(duration)+L" -i "+arg(input);
    }
    mux+=L" -map 0:v:0 -map 0:a:0 -map_metadata -1 -map_chapters -1 -c copy -disposition:a:0 default -metadata:s:a:0 language=eng";
    if (tv) mux+=L" -map 1:2 -disposition:s:0 default+forced -metadata:s:s:0 language=eng";
    for (auto& [key,value]:want.tags) mux+=L" -metadata "+quote(key+L"="+value);
    lab.ff(mux+L" "+arg(candidate));
    auto file=fingerprint(candidate);
    auto clip=probeVideo(file,s,{});
    lab.audioDuration(candidate,clip);
    auto tags=lab.metadata(candidate);
    std::vector<Cue> cues;
    if (!clip.captions.empty()) {
        auto result=analyzeTiming({},readCues(file,s,{},{}),clip);
        cues=result.cues[clip.captions.front().index];
    }
    lab.ff(L"-i "+arg(candidate)+L" -map 0:v:0 -map 0:a:0 -f null -");
    if (tv) {
        auto text=lab.ff(L"-i "+arg(candidate)+L" -map 0:s:0 -c:s srt -f srt -");
        REQUIRE(text.find("Second")!=std::string::npos && text.find("First")==std::string::npos);
        // The fixture is solid white during this cue. A rendered subtitle
        // would change the luma range of the decoded video frame.
        auto luma=lab.ff(L"-ss 2 -i "+arg(candidate)+L" -frames:v 1 -an -sn -vf "
            L"signalstats,metadata=mode=print:key=lavfi.signalstats.YMIN:file=- -f null -");
        REQUIRE(luma.find("YMIN=235")!=std::string::npos);
    }
    auto preserved=lab.packets(intermediate)==lab.packets(candidate);
    REQUIRE(preserved);
    auto issue=outputIssue(want,clip,tags,cues,true,preserved);
    if (!issue.empty()) std::wcerr<<issue<<std::endl;
    REQUIRE(issue.empty());
    REQUIRE(!outputIssue(want,clip,tags,cues,false,true).empty());
    REQUIRE(!outputIssue(want,clip,{},cues,true,true).empty());
    auto wrong=want;wrong.durationMs+=1000;
    REQUIRE(!outputIssue(wrong,clip,tags,cues,true,true).empty());
    if (!encode) REQUIRE(!outputIssue(want,clip,tags,cues,true,false).empty());
    wrong=want;wrong.width+=2;
    REQUIRE(!outputIssue(wrong,clip,tags,cues,true,true).empty());
    auto bad=clip;bad.sound.front().codec=L"mp3";
    REQUIRE(!outputIssue(want,bad,tags,cues,true,true).empty());
    if (tv) {
        REQUIRE(!outputIssue(want,clip,tags,{{3000,4000}},true,true).empty());
        bad=clip;bad.captions.front().preferred=false;
        REQUIRE(!outputIssue(want,bad,tags,cues,true,true).empty());
    }
    REQUIRE(currentVideo(p.source) && fingerprint(input).digest==p.source.digest && currentVideo(file));
    fs::create_directories(target.parent_path());
    publish(candidate,target);
    // Attempt a collision using a second disposable file. Neither file may change.
    auto other=work/L"occupied.bin";
    std::ofstream(other)<<"collision";
    bool rejected=false;
    try {publish(other,target);} catch (const std::runtime_error&) {rejected=true;}
    REQUIRE(rejected && fs::file_size(other)==9 && fingerprint(target).digest==file.digest);
    std::wcout<<L"Verified "<<job.relative.wstring()<<std::endl;
}
}
int wmain(int argc,wchar_t** argv) try {
    REQUIRE(argc==4);
    Lab lab(argv);
    int failures=0;
    for (const Job& job:std::vector<Job>{
        {Case::Pass,L"Sunrise",L"Movie/Sunrise (2020).mp4",320,180},
        {Case::Remux,L"River",L"Movie/River (2020)/Other/Colorized - River (2020).mp4",320,180},
        {Case::SD,L"Sea",L"Movie/Sea (2020).mp4",320,180},
        {Case::UHD,L"Sky",L"Movie/Sky (2020).mp4",1920,1080},
        {Case::Episode,L"Harbor",L"TV/Harbor (2020)/Season 01/S01e02-Second.mkv",320,180}}) {
        try {exercise(lab,job);}
        catch (const std::exception& e) {++failures;std::cerr<<e.what()<<std::endl;}
    }
    return failures?1:0;
} catch (const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
