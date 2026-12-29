#pragma once
// Opt-in integration test only. No media arguments, desktop settings, queue or user presets.
#include "output_checks.h"
#include "fixture_tree.h"
#include <cmath>
#include <set>
#include <functional>
#include <algorithm>
#include <objbase.h>
#include <fstream>
#include <iostream>
#include <sstream>
#include <ctime>
#include <cwctype>

using namespace mop;
namespace synthetic {
#define REQUIRE(test) do { if (!(test)) throw std::runtime_error("Check failed at line "+std::to_string(__LINE__)+": " #test); } while(false)
struct Handle {
    HANDLE h;
    ~Handle(){if (h && h!=INVALID_HANDLE_VALUE) CloseHandle(h);}
};
inline Text quote(const Text& arg) {
    REQUIRE(arg.find_first_of(L"\"\r\n")==Text::npos);
    return L"\""+arg+L"\"";
}
inline Text arg(const fs::path& path) {return quote(path.wstring());}
inline bool plain(const fs::path& path) {
    auto attr=GetFileAttributesW(path.c_str());
    return attr!=INVALID_FILE_ATTRIBUTES && !(attr&FILE_ATTRIBUTE_REPARSE_POINT);
}
inline Copy fingerprint(const fs::path& path) {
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
inline Text date() {
    std::time_t now=std::time(nullptr);
    std::tm utc{};wchar_t day[16]{};
    REQUIRE(gmtime_s(&utc,&now)==0 && wcsftime(day,16,L"%Y-%m-%d",&utc));
    return day;
}
// Compare complete, ordered SRT records from the generated single-line
// fixtures. Each marker must belong to its own independently probed interval.
inline bool orderedCues(const std::string& text,const std::vector<Cue>& packets,const std::vector<Cue>& schedule,
                        const std::vector<std::string>& labels) {
    if (labels.empty() || labels.size()!=schedule.size() || packets.size()!=labels.size()) return false;
    std::istringstream lines(text);
    std::string line;
    auto next=[&]() {
        if (!std::getline(lines,line)) return false;
        if (!line.empty() && line.back()=='\r') line.pop_back();
        return true;
    };
    auto timestamp=[](const std::string& value) -> long long {
        if (value.size()!=12 || value.compare(0,6,"00:00:")!=0 || value[8]!=',' ||
            value.find_first_not_of("0123456789",9)!=std::string::npos ||
            value.substr(6,2).find_first_not_of("0123456789")!=std::string::npos) return -1;
        return 1000LL*std::stoi(value.substr(6,2))+std::stoi(value.substr(9));
    };
    for (size_t i=0;i<labels.size();++i) {
        if (!next() || line!=std::to_string(i+1) || !next() || line.size()!=29 ||
            line.compare(12,5," --> ")!=0) return false;
        auto start=timestamp(line.substr(0,12)),end=timestamp(line.substr(17));
        auto expected=schedule[i];
        if (start<0 || end<=start || std::abs(start-expected.start)>100 || std::abs(end-expected.end)>100 ||
            std::abs(start-packets[i].start)>100 || std::abs(end-packets[i].end)>100 ||
            std::abs(packets[i].start-expected.start)>100 || std::abs(packets[i].end-expected.end)>100)
            return false;
        if (!next() || line!=labels[i] || !next() || !line.empty()) return false;
    }
    return !next();
}
struct Lab {
    Settings settings=defaults(false);
    FixtureTree tree{fs::current_path()};
    fs::path root;
    int runs=0;
    std::function<void(HANDLE,HANDLE,const Text&,const fs::path&)> supervise;
    Copy sharedSource;
    void writeNew(const fs::path& path,const std::string& data) {
        tree.destination(path);
        Handle handle{CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
        DWORD written=0;
        REQUIRE(handle.h!=INVALID_HANDLE_VALUE && data.size()<=MAXDWORD &&
            WriteFile(handle.h,data.data(),DWORD(data.size()),&written,nullptr) && written==data.size());
    }
    Lab(wchar_t** tools) {
        int index=1;
        for (Text key:{L"HandBrakeCLI",L"FFmpeg",L"FFprobe"}) {
            auto file=fs::absolute(tools[index++]).make_preferred();
            REQUIRE(toolStatus(file.wstring(),key)==L"Available");
            settings.values[key]=file.wstring();
        }
        auto base=fs::current_path();
        REQUIRE(base==fs::path(MOP_TEST_ROOT));
        GUID id{};wchar_t name[40]{};
        REQUIRE(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id,name,40));
        root=base/(Text(L"synthetic-")+name);
        tree.ensure(root);
        for (auto sub:{L"Inputs",L"Work",L"Verified"}) tree.ensure(root/sub);
        settings.values[L"Encode"]=(root/L"Verified").wstring();
        std::wcout<<L"Isolated run "<<root.filename().wstring()<<std::endl;
    }
    // Commands are fixed by the test. Only stdout is parsed. No inherited
    // provider variables, GUI configuration, FFREPORT or shell expansion.
    std::string run(const Text& key,const Text& args,bool binary=false) {
        tree.check();
        auto exe=settings.values.at(key);
        Text command=quote(exe)+L" "+args;
        auto log=root/L"Work"/std::to_wstring(++runs);
        tree.destination(log);
        tree.destination(log.wstring()+L".log");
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
            CREATE_NO_WINDOW|CREATE_UNICODE_ENVIRONMENT|(supervise?CREATE_SUSPENDED:0),env.data(),root.c_str(),&si,&pi));
        Handle proc{pi.hProcess},thread{pi.hThread};
        if (supervise) {
            try { supervise(proc.h,thread.h,key,log); }
            catch (...) {
                TerminateProcess(proc.h,1);
                WaitForSingleObject(proc.h,5000);
                throw;
            }
        }
        if (WaitForSingleObject(proc.h,90000)!=WAIT_OBJECT_0) {
            TerminateProcess(proc.h,1);WaitForSingleObject(proc.h,5000);
            throw std::runtime_error("Synthetic tool timeout");
        }
        DWORD code=1;
        if (!GetExitCodeProcess(proc.h,&code) || code)
            throw std::runtime_error("Tool failed, see Work/"+std::to_string(runs)+".log");
        CloseHandle(output.h);output.h=nullptr;
        REQUIRE(fs::file_size(log)<4*1024*1024);
        std::ifstream read(log,binary?std::ios::binary:std::ios::in);
        REQUIRE(read.good());
        return {std::istreambuf_iterator<char>(read),{}};
    }
    std::string ff(const Text& args) {return run(L"FFmpeg",L"-v error -xerror -nostdin -n "+args);}
    // Area-average each frame into a small planar YUV grid. Read binary
    // bytes without Windows newline translation or Ctrl-Z truncation.
    std::string grid(const Copy& file) {
        return run(L"FFmpeg",L"-v error -xerror -nostdin -n -i "+quote(file.path)+
            L" -map 0:v:0 -vf scale=8:8:flags=area,format=yuv444p -fps_mode passthrough -f rawvideo -",true);
    }
    void preset(const fs::path& work,Text name,bool hd,bool subs,bool variable=false,bool surround=false) {
        auto file=work/(name+L".json");
        tree.destination(file);
        run(L"HandBrakeCLI",L"-Z "+quote(hd?L"Fast 1080p30":L"Fast 720p30")+
            L" -e x264 --encoder-level 4.1 --encoder-preset ultrafast -b 1200 --no-multi-pass "
            L"--crop-mode none -s none --subtitle-burned=none "
            L"-f "+(subs?L"av_mkv":L"av_mp4")+(surround?L" -E av_aac -6 5point1 -B 384":L"")+(variable?L" -r 20 --pfr":L"")+L" --preset-export "+name+L" --preset-export-file "+arg(file));
        // Some CLI exports retain the old auto-crop flag even with crop mode none.
        // Normalize only this newly generated fixture before importing it.
        std::ifstream json(file,std::ios::binary);
        std::string data{std::istreambuf_iterator<char>(json),{}};
        json.close();
        std::string flag="\"PictureAutoCrop\": true";
        auto pos=data.find(flag);
        if (pos!=std::string::npos) data.replace(pos,flag.size(),"\"PictureAutoCrop\": false");
        auto fixture=work/(name+L"-fixture.json");
        writeNew(fixture,data);
        settings.values[L"presetFile"]=fixture.wstring();
        settings.values[Text(hd?L"1080p":L"720p")+(subs?L"-Subs":L"")]=name;
    }
    static double number(const std::string& value) {
        size_t used=0;
        double parsed=std::stod(value,&used);
        REQUIRE(used==value.size() && std::isfinite(parsed) && std::abs(parsed)<1000000);
        return parsed;
    }
    static std::vector<double> measurements(const std::string& text,const std::string& key) {
        std::istringstream lines(text);
        std::vector<double> result;
        for (std::string line;std::getline(lines,line);)
            if (line.rfind(key,0)==0) result.push_back(number(line.substr(key.size())));
        return result;
    }
    DecodedOutput decode(const Copy& file,bool episode) {
        DecodedOutput data;
        std::istringstream frames(run(L"FFprobe",L"-v error -select_streams v:0 -show_entries "
            L"frame=best_effort_timestamp_time,duration_time -of compact "+quote(file.path)));
        for (std::string line;std::getline(frames,line);) {
            if (line.rfind("frame|",0)!=0) continue;
            auto ms=[&](const std::string& field) {
                auto pos=line.find(field);
                REQUIRE(pos!=std::string::npos);
                pos+=field.size();
                return std::llround(number(line.substr(pos,line.find('|',pos)-pos))*1000);
            };
            auto start=ms("|best_effort_timestamp_time=");
            data.frames.push_back({start,start+ms("|duration_time=")});
        }
        if (episode) {
            data.luma=measurements(readLuma(file,settings,{}),"lavfi.signalstats.YAVG=");
            auto tones=ff(L"-ss 1 -t 5 -i "+quote(file.path)+L" -vn -sn -af "
                L"aformat=channel_layouts=mono,aresample=48000,asetnsamples=n=48000:p=0,"
                L"astats=metadata=1:reset=1,ametadata=mode=print:key=lavfi.astats.1.Zero_crossings:file=- -f null -");
            data.zeroCrossings=measurements(tones,"lavfi.astats.1.Zero_crossings=");
        }
        return data;
    }
    void audioDuration(const fs::path& file,Clip& clip,size_t ordinal=0) {
        // Matroska frequently omits stream.duration. Require packet evidence
        // before accepting a generated soundtrack with that omission.
        auto& sound=clip.sound.at(ordinal);
        if (sound.durationMs) return;
        auto packets=run(L"FFprobe",L"-v error -select_streams a:"+std::to_wstring(ordinal)+
            L" -show_entries packet=stream_index,pts_time,duration_time -of csv=p=0 "+arg(file));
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

// Check both channels across the program, including intervals between flashes.
// A playable AAC stream can still contain silence or the wrong program.
inline bool stereoTone(Lab& lab,const Copy& file,int hz,int seconds=4) {
    auto pcm=lab.run(L"FFmpeg",L"-v error -xerror -nostdin -n -i "+quote(file.path)+
        L" -map 0:a:0 -ar 48000 -f s16le -",true);
    if (pcm.size()<size_t(seconds)*48000*4-4800 || pcm.size()%4) return false;
    for (int channel:{0,1}) for (int block=1;block<seconds*10-1;++block) {
        int peak=0,crossings=0,previous=0;
        for (int i=0;i<4800;++i) {
            auto offset=4*(block*4800+i)+2*channel;
            int sample=static_cast<unsigned char>(pcm[offset])+256*static_cast<unsigned char>(pcm[offset+1]);
            if (sample>=32768) sample-=65536;
            peak=std::max(peak,std::abs(sample));
            if (i && (sample<0)!=(previous<0)) ++crossings;
            previous=sample;
        }
        if (peak<500 || peak>12000 || std::abs(crossings-hz/5)>3) return false;
    }
    return true;
}

inline void publish(const FixtureTree& tree,const fs::path& candidate,const fs::path& target) {
    tree.destination(target);
    REQUIRE(plain(candidate) && !fs::exists(target));
    REQUIRE(MoveFileW(candidate.c_str(),target.c_str()));
}
}
