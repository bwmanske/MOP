#include "playback.h"
#include <algorithm>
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
std::string capture(const Text& app,const Text& args,const Canceled& stop,size_t limit=262144) {
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle reader,writer,sink;
    if (!CreatePipe(&reader.h,&writer.h,&sa,1024*1024) ||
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
        if ((stop && stop()) || GetTickCount64()>=until || out.size()>limit) {
            TerminateProcess(proc.h,1);
            WaitForSingleObject(proc.h,5000);
            return {};
        }
        if (PeekNamedPipe(reader.h,nullptr,0,nullptr,&bytes,nullptr) && bytes) {
            char buf[65536];
            DWORD n=0;
            if (ReadFile(reader.h,buf,sizeof(buf),&n,nullptr) && n) out.append(buf,n);
        } else if (WaitForSingleObject(proc.h,limit>262144?1:15)==WAIT_OBJECT_0) {
            if (PeekNamedPipe(reader.h,nullptr,0,nullptr,&bytes,nullptr) && bytes) continue;
            DWORD code=1;
            return GetExitCodeProcess(proc.h,&code) && !code?out:std::string{};
        }
    }
}
Text value(const std::string& line,const std::string& name) {
    auto start=line.find("|"+name+"=");
    if (start==std::string::npos) start=line.find(":"+name+"=");
    if (start==std::string::npos) return {};
    start+=name.size()+2;
    auto field=line.substr(start,line.find_first_of("|\r\n",start)-start);
    if (field.size()>40 || field.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.")!=std::string::npos)
        return {};
    return Text(field.begin(),field.end());
}
}
namespace {
Text inputFor(const Copy& c) {
    return L" -protocol_whitelist file -format_whitelist mov,matroska,webm,avi,mpeg,mpegts,asf,flv,ogg,hevc,h264 "
           L"-i \""+c.path+L"\"";
}
Text seconds(long long ms) {
    return std::to_wstring(ms/1000)+L"."+std::to_wstring(1000+ms%1000).substr(1);
}
}
bool currentVideo(const Copy& c) {
    if (!videoName(c.path) || !fs::path(c.path).is_absolute() || c.path.find(L'"')!=Text::npos ||
        c.physical.empty() || c.digest.size()!=64 || c.bytes<=0) return false;
    Observation o{};
    o.size=c.bytes; o.modifiedTicks=c.modified;
    return inspectFile(c.path,o,{},false,0,0,[](unsigned){return true;})==ERROR_SUCCESS &&
        o.physical==c.physical && o.changeTicks==c.changed && o.singleLink;
}
Clip probeVideo(const Copy& copy,const Settings& settings,const Canceled& stop) {
    const auto& probe=settings.values.at(L"FFprobe");
    if (toolStatus(probe,L"FFprobe")!=L"Available" || !currentVideo(copy)) return {};
    auto input=inputFor(copy);
    auto data=capture(probe,L"-show_entries format=duration:stream=codec_type,codec_name,width,height,channels,bit_rate:"
        L"stream_disposition=comment,visual_impaired,forced,attached_pic:stream_tags=language,title -of compact"+input,stop);
    if ((stop && stop()) || !currentVideo(copy)) return {};
    return streamDetails(data,copy.bytes);
}
Clip streamDetails(const std::string& data,long long bytes) {
    std::istringstream lines(data);
    Clip v;
    Text video,audio,subs;
    auto& q=v.quality;
    for (std::string line;std::getline(lines,line);) {
        auto type=value(line,"codec_type"),codec=value(line,"codec_name"),lang=value(line,"language");
        bool english=lang==L"eng" || lang==L"en";
        if (type==L"video" && video.empty() && value(line,"attached_pic")!=L"1") {
            q.width=_wtoi(value(line,"width").c_str()); q.height=_wtoi(value(line,"height").c_str());
            video=value(line,"width")+L"×"+value(line,"height")+L" "+codec;
        }
        if (type==L"audio") {
            v.audio=true;
            auto title=line;
            for (char& ch:title) if (ch>='A' && ch<='Z') ch=char(ch+32);
            bool special=value(line,"comment")==L"1" || value(line,"visual_impaired")==L"1" ||
                title.find("commentary")!=std::string::npos || title.find("descriptive")!=std::string::npos ||
                title.find("audio description")!=std::string::npos;
            int channels=_wtoi(value(line,"channels").c_str());
            if (!special && (lang.empty() || lang==L"und" || !channels)) q.unknown=1;
            if (english && !special && channels) {
                int rank=channels==6?300:channels==2?200:100;
                if (codec==L"flac" || codec==L"truehd" || codec==L"alac") rank+=50;
                rank+=std::clamp(_wtoi(value(line,"bit_rate").c_str())/64000,0,40);
                q.audio=std::max(q.audio,rank);
            }
            audio+=L" "+lang+L" "+codec+L" "+value(line,"channels")+L"ch"+(special?L" alternate":L"");
        }
        if (type==L"subtitle") {
            bool forced=value(line,"forced")==L"1";
            if (english) { if (forced) ++q.forced; else ++q.englishSubs; }
            if (lang.empty() || lang==L"und") q.unknown=1;
            subs+=L" "+lang+L" "+codec+(forced?L" forced":L"");
        }
        if (line.rfind("format|",0)!=0) continue;
        auto duration=value(line,"duration");
        double d=wcstod(duration.c_str(),nullptr);
        if (d>0 && d<86400) v.duration=std::llround(d*1000);
    }
    if (!v.duration || video.empty()) return {};
    v.tracks=video+L" · "+std::to_wstring(v.duration/1000)+L" s · "+
        std::to_wstring(static_cast<long long>(bytes*8.0/v.duration))+L" kb/s · Audio"+
        (audio.empty()?L" none":audio)+L" · Subtitles"+(subs.empty()?L" none":subs);
    return v;
}
Segment decode(const Copy& c,const Settings& s,long long position,int milliseconds,bool audio,const Canceled& stop) {
    Segment output;
    auto app=s.values.at(L"FFmpeg");
    if (position<0 || milliseconds<0 || milliseconds>1000 || toolStatus(app,L"FFmpeg")!=L"Available") return {};
    Handle lock{CreateFileW(c.path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
    if (lock.h==INVALID_HANDLE_VALUE || !currentVideo(c) || (stop && stop())) return {};
    auto args=L"-nostdin -threads 1 -ss "+seconds(position)+inputFor(c);
    int count=milliseconds?std::max(1,(milliseconds*previewRate+999)/1000):1;
    auto filter=Text(milliseconds?L"fps=24:round=up,":L"")+
        L"scale=480:270:force_original_aspect_ratio=decrease,pad=480:270:(ow-iw)/2:(oh-ih)/2,format=bgr24";
    output.frames=capture(app,args+L" -map 0:V:0 -an -sn -dn -vf "+filter+
        L" -frames:v "+std::to_wstring(count)+L" -threads 1 -f rawvideo pipe:1",stop,pictureBytes*count);
    if (output.frames.empty() || output.frames.size()%pictureBytes || (stop && stop())) return {};
    if (audio && milliseconds) output.pcm=capture(app,args+L" -map 0:a:0 -t "+seconds(milliseconds)+
        L" -vn -sn -dn -ac 2 -ar 48000 -f s16le pipe:1",stop);
    return currentVideo(c)?output:Segment{};
}
long long stepVideo(const Copy& c,const Settings& s,long long position,bool forward,const Canceled& stop) {
    auto app=s.values.at(L"FFprobe");
    if (!currentVideo(c) || toolStatus(app,L"FFprobe")!=L"Available") return position;
    auto from=std::max(0LL,position-2000);
    auto data=capture(app,L"-select_streams V:0 -read_intervals "+seconds(from)+L"%"+seconds(position+3000)+
        L" -show_entries frame=best_effort_timestamp_time:format=start_time -of compact"+inputFor(c),stop);
    std::istringstream lines(data);
    std::vector<double> times;
    double base=0;
    for (std::string line;std::getline(lines,line);) {
        auto stamp=value(line,"best_effort_timestamp_time");
        if (!stamp.empty() && stamp!=L"N/A") times.push_back(wcstod(stamp.c_str(),nullptr));
        if (line.find("format|")==0) base=wcstod(value(line,"start_time").c_str(),nullptr);
    }
    long long previous=position;
    for (auto stamp:times) {
        // Seek just before the target PTS so accurate seeking retains the frame.
        auto ms=static_cast<long long>(std::floor((stamp-base)*1000+0.0001));
        if (forward && ms>position) return ms;
        if (ms>=0 && ms<position) previous=ms;
    }
    return forward?position:previous;
}
Visual sampleVideo(const Copy& copy,const Settings& settings,const Canceled& stop) {
    const auto& ffmpeg=settings.values.at(L"FFmpeg");
    if (toolStatus(ffmpeg,L"FFmpeg")!=L"Available" || !currentVideo(copy)) return {};
    Handle lock{CreateFileW(copy.path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
    if (lock.h==INVALID_HANDLE_VALUE) return {};
    auto clip=probeVideo(copy,settings,stop);
    if (!clip.duration) return {};
    auto input=inputFor(copy);
    Visual v;
    v.milliseconds=clip.duration; v.technical=clip.tracks; v.quality=clip.quality;
    Text filter=L"fps=32000/"+std::to_wstring(v.milliseconds)+L":round=near,scale=12:12:flags=area,format=yuv444p";
    auto pixels=capture(ffmpeg,L"-nostdin -threads 1"+input+L" -map 0:V:0 -an -sn -dn -vf "+filter+
        L" -frames:v 32 -threads 1 -f rawvideo pipe:1",stop);
    if (pixels.size()!=frameCount*frameSize || !currentVideo(copy)) return {};
    for (unsigned char c:pixels) v.frames.push_back(wchar_t(256+c));
    // A second pass has independent positions between the retrieval
    // samples. A short decode can never supply high-confidence evidence.
    if (stop && stop()) return {};
    auto count=std::to_wstring(denseCount(v.milliseconds));
    filter=L"fps="+count+L"000/"+std::to_wstring(v.milliseconds)+L":round=near,scale=4:4:flags=area,format=yuv444p";
    auto dense=capture(ffmpeg,L"-nostdin -threads 1 -xerror"+input+L" -map 0:V:0 -an -sn -dn -vf "+filter+
        L" -frames:v "+count+L" -threads 1 -f rawvideo pipe:1",stop);
    if (!currentVideo(copy)) return {};
    for (unsigned char c:dense) v.dense.push_back(wchar_t(256+c));
    if (v.quality.width>=128 && v.quality.height>=96) for (int pct:{15,32,50,68,85}) {
        if (stop && stop()) return {};
        auto crop=capture(ffmpeg,L"-nostdin -threads 1 -ss "+seconds(v.milliseconds*pct/100)+input+
            L" -map 0:V:0 -an -sn -dn -vf crop=128:96:trunc((iw-128)/16)*8:trunc((ih-96)/16)*8,format=gray"
            L" -frames:v 1 -threads 1 -f rawvideo pipe:1",stop);
        measurePicture(v.quality,crop);
    }
    return currentVideo(copy)?v:Visual{};
}
}
