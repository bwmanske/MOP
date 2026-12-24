#include "compare.h"
#include <cmath>
#include <sstream>

namespace mop {
namespace {
struct Handle {
    HANDLE h=nullptr;
    ~Handle(){ if (h && h!=INVALID_HANDLE_VALUE) CloseHandle(h); }
};

// Launch only the configured local executable. No shell, media outputs,
// interactive input, playlist demuxers or network protocols.
std::string capture(const Text& app,const Text& args,const Canceled& stop) {
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle reader,writer,sink;
    if (!CreatePipe(&reader.h,&writer.h,&sa,0) ||
        !SetHandleInformation(reader.h,HANDLE_FLAG_INHERIT,0)) return {};
    sink.h=CreateFileW(L"NUL",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                       &sa,OPEN_EXISTING,0,nullptr);
    if (sink.h==INVALID_HANDLE_VALUE) return {};
    STARTUPINFOW si{};
    si.cb=sizeof(si); si.dwFlags=STARTF_USESTDHANDLES;
    si.hStdInput=si.hStdError=sink.h; si.hStdOutput=writer.h;
    PROCESS_INFORMATION pi{};
    Text command=L"\""+app+L"\" -v error "+args;
    // The decoder needs no provider credentials or inherited reporting
    // settings. Keep its environment local and prevent FFREPORT files.
    wchar_t windows[MAX_PATH]{};
    auto length=GetWindowsDirectoryW(windows,MAX_PATH);
    if (!length || length>=MAX_PATH) return {};
    Text environment=Text(L"SystemRoot=")+windows;
    environment.push_back(0);
    if (!CreateProcessW(app.c_str(),command.data(),nullptr,nullptr,TRUE,
        CREATE_NO_WINDOW|BELOW_NORMAL_PRIORITY_CLASS|CREATE_UNICODE_ENVIRONMENT,
        environment.data(),nullptr,&si,&pi)) return {};
    Handle proc{pi.hProcess},thread{pi.hThread};
    CloseHandle(writer.h); writer.h=nullptr;
    std::string out;
    auto until=GetTickCount64()+3600000;
    for (;;) {
        DWORD bytes=0;
        if ((stop && stop()) || GetTickCount64()>=until || out.size()>262144) {
            TerminateProcess(proc.h,1);
            WaitForSingleObject(proc.h,5000);
            return {};
        }
        if (PeekNamedPipe(reader.h,nullptr,0,nullptr,&bytes,nullptr) && bytes) {
            char buf[4096];
            DWORD n=0;
            if (ReadFile(reader.h,buf,sizeof(buf),&n,nullptr) && n) out.append(buf,n);
        } else if (WaitForSingleObject(proc.h,40)==WAIT_OBJECT_0) {
            if (PeekNamedPipe(reader.h,nullptr,0,nullptr,&bytes,nullptr) && bytes) continue;
            DWORD code=1;
            return GetExitCodeProcess(proc.h,&code) && !code?out:std::string{};
        }
    }
}
Text value(const std::string& line,const std::string& name) {
    auto start=line.find(name+"=");
    if (start==std::string::npos) return {};
    start+=name.size()+1;
    auto field=line.substr(start,line.find_first_of("|\r\n",start)-start);
    if (field.size()>40 || field.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.")!=std::string::npos)
        return {};
    return Text(field.begin(),field.end());
}
}
Visual sampleVideo(const Copy& copy,const Settings& settings,const Canceled& stop) {
    const auto& probe=settings.values.at(L"FFprobe");
    const auto& ffmpeg=settings.values.at(L"FFmpeg");
    if (toolStatus(probe,L"FFprobe")!=L"Available" || toolStatus(ffmpeg,L"FFmpeg")!=L"Available" ||
        !fs::path(copy.path).is_absolute() || copy.path.find(L'"')!=Text::npos) return {};
    Handle lock{CreateFileW(copy.path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
    if (lock.h==INVALID_HANDLE_VALUE) return {};
    auto current=[&] {
        Observation o{};
        o.size=copy.bytes; o.modifiedTicks=copy.modified;
        return inspectFile(copy.path,o,{},false,0,0,[](unsigned){return true;})==ERROR_SUCCESS &&
            o.physical==copy.physical && o.changeTicks==copy.changed && o.singleLink;
    };
    if (!current()) return {};
    Text input=L" -protocol_whitelist file -format_whitelist mov,matroska,webm,avi,mpeg,mpegts,asf,flv,ogg,hevc,h264 "
               L"-i \""+copy.path+L"\"";
    auto data=capture(probe,L"-show_entries format=duration:stream=codec_type,codec_name,width,height,channels:stream_tags=language -of compact"+input,stop);
    std::istringstream lines(data);
    Text video,audio,subs;
    Visual v;
    for (std::string line;std::getline(lines,line);) {
        auto type=value(line,"codec_type"),codec=value(line,"codec_name");
        if (type==L"video" && video.empty()) video=value(line,"width")+L"×"+value(line,"height")+L" "+codec;
        if (type==L"audio") audio+=L" "+value(line,"language")+L" "+codec+L" "+value(line,"channels")+L"ch";
        if (type==L"subtitle") subs+=L" "+value(line,"language")+L" "+codec;
        auto duration=value(line,"duration");
        if (!duration.empty()) {
            double seconds=wcstod(duration.c_str(),nullptr);
            if (seconds>0 && seconds<86400) v.milliseconds=std::llround(seconds*1000);
        }
    }
    if (!v.milliseconds || video.empty() || (stop && stop())) return {};
    v.technical=video+L" · "+std::to_wstring(v.milliseconds/1000)+L" s · "+
        std::to_wstring(static_cast<long long>(copy.bytes*8.0/v.milliseconds))+L" kb/s · Audio"+
        (audio.empty()?L" none":audio)+L" · Subtitles"+(subs.empty()?L" none":subs);
    Text filter=L"fps=32000/"+std::to_wstring(v.milliseconds)+L":round=near,scale=12:12:flags=area,format=yuv444p";
    auto pixels=capture(ffmpeg,L"-nostdin -threads 1"+input+L" -map 0:V:0 -an -sn -dn -vf "+filter+
        L" -frames:v 32 -threads 1 -f rawvideo pipe:1",stop);
    if (pixels.size()!=frameCount*frameSize || !current()) return {};
    for (unsigned char c:pixels) v.frames.push_back(wchar_t(256+c));
    // A second pass has independent positions between the retrieval
    // samples. A short decode can never supply high-confidence evidence.
    if (stop && stop()) return {};
    auto count=std::to_wstring(denseCount(v.milliseconds));
    filter=L"fps="+count+L"000/"+std::to_wstring(v.milliseconds)+L":round=near,scale=4:4:flags=area,format=yuv444p";
    auto dense=capture(ffmpeg,L"-nostdin -threads 1 -xerror"+input+L" -map 0:V:0 -an -sn -dn -vf "+filter+
        L" -frames:v "+count+L" -threads 1 -f rawvideo pipe:1",stop);
    if (!current()) return {};
    for (unsigned char c:dense) v.dense.push_back(wchar_t(256+c));
    return v;
}
}
