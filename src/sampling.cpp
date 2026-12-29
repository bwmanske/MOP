#include "playback.h"
#include "preflight.h"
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
            if (!GetExitCodeProcess(proc.h,&code) || code || out.size()>limit) return {};
            return out;
        }
    }
}
Text value(const std::string& line,const std::string& name) {
    auto start=line.find("|"+name+"=");
    if (start==std::string::npos) {
        for (auto prefix:{"|tag:","|disposition:"}) {
            auto offset=line.find(prefix+name+"=");
            if (offset!=std::string::npos) {start=offset+std::char_traits<char>::length(prefix)-1;break;}
        }
    }
    if (start==std::string::npos) return {};
    start+=name.size()+2;
    auto field=line.substr(start,line.find_first_of("|\r\n",start)-start);
    if (field.size()>40 || field.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.()")!=std::string::npos)
        return {};
    return Text(field.begin(),field.end());
}
}
namespace {
int frameRate(const std::string& line) {
    constexpr char key[]="|avg_frame_rate=";
    auto pos=line.find(key);
    if (pos==std::string::npos) return 0;
    pos+=sizeof(key)-1;
    auto rate=line.substr(pos,line.find_first_of("|\r\n",pos)-pos);
    auto slash=rate.find('/');
    if (!slash || slash>10 || rate.size()<=slash+1 || rate.size()>slash+11 ||
        rate.find_first_not_of("0123456789/")!=std::string::npos ||
        rate.find('/',slash+1)!=std::string::npos) return 0;
    auto n=std::stoll(rate.substr(0,slash)), d=std::stoll(rate.substr(slash+1));
    if (!d || n<d || n>240*d) return 0;
    return int((1000*n+d/2)/d);
}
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
    if (inspectFile(c.path,o,{},false,0,0,[](unsigned){return true;})!=ERROR_SUCCESS) return false;
    auto id=locationIdentity(c.path);
    if (id.rfind(L"\\\\",0)==0 && id.rfind(L"\\\\?\\",0)!=0)
        o.physical=id.substr(2,id.find(L'\\',2)-2)+L"/"+o.physical;
    return o.physical==c.physical && o.changeTicks==c.changed && o.singleLink;
}
// Phase 10 uses fixed filters and stdout only. Decode every frame for VFR timing.
std::string readLuma(const Copy& c,const Settings& s,const Canceled& stop) {
    auto app=s.values.at(L"FFmpeg");
    if (!s.on(L"dry") || toolStatus(app,L"FFmpeg")!=L"Available" || !currentVideo(c)) return {};
    auto data=capture(app,L"-nostdin -xerror -threads 1"+inputFor(c)+
        L" -map 0:V:0 -an -sn -dn -vf scale=32:18,format=yuv420p,signalstats,"
        L"metadata=mode=print:key=lavfi.signalstats.YAVG:file=- -f null -",stop,64*1024*1024);
    return currentVideo(c)?data:std::string{};
}
std::string readCues(const Copy& c,const Settings& s,const Text& external,const Canceled& stop) {
    auto app=s.values.at(L"FFprobe");
    if (!s.on(L"dry") || toolStatus(app,L"FFprobe")!=L"Available" || !currentVideo(c)) return {};
    Text input=inputFor(c);
    if (!external.empty()) {
        auto path=fs::path(external);
        auto attr=GetFileAttributesW(external.c_str());
        if (path.parent_path()!=fs::path(c.path).parent_path() || external.find(L'"')!=Text::npos ||
            attr==INVALID_FILE_ATTRIBUTES || (attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))) return {};
        input=L" -protocol_whitelist file -format_whitelist srt,ass,webvtt,sup,microdvd -i \""+external+L"\"";
    }
    auto data=capture(app,L"-select_streams s -show_entries packet=stream_index,pts_time,duration_time -of csv=p=0"+input,
                      stop,8*1024*1024);
    return currentVideo(c)?data:std::string{};
}
Text probeArguments(const Copy& copy) {
    auto input=inputFor(copy);
    return L"-show_entries format=duration,start_time,format_name:format_tags=major_brand:stream=index,level,pix_fmt,duration,start_time,sample_rate,avg_frame_rate,codec_type,codec_name,width,height,channels,channel_layout,bit_rate:"
        L"stream_disposition=default,original,hearing_impaired,comment,visual_impaired,clean_effects,descriptions,forced,attached_pic:stream_tags=language,title,BPS,BPS-eng -of compact"+input;
}
Clip probeVideo(const Copy& copy,const Settings& settings,const Canceled& stop) {
    const auto& probe=settings.values.at(L"FFprobe");
    if (toolStatus(probe,L"FFprobe")!=L"Available" || !currentVideo(copy)) return {};
    auto data=capture(probe,probeArguments(copy),stop);
    if ((stop && stop()) || !currentVideo(copy)) return {};
    return streamDetails(data,copy.bytes);
}
static std::optional<long long> streamTime(const std::string& line,const char* field) {
    std::wistringstream input(value(line,field));
    input.imbue(std::locale::classic());
    double secondsValue=0;
    if (!(input>>secondsValue) || !input.eof() || !std::isfinite(secondsValue) ||
        std::abs(secondsValue)>=1000000) return {};
    return std::llround(secondsValue*1000);
}
Clip streamDetails(const std::string& data,long long bytes) {
    std::istringstream lines(data);
    Clip v;
    Text video,audio,subs;
    double videoDuration=0;
    auto& q=v.quality;
    for (std::string line;std::getline(lines,line);) {
        // Compact output escapes literal separators and backslashes. Keep escaped
        // pipes inside their field, even when followed by text resembling a tag.
        size_t out=0;
        for (size_t i=0;i<line.size();++i) {
            char ch=line[i];
            if (ch=='\\' && i+1<line.size()) {
                ch=line[++i];
                if (ch=='|') ch='\x1f';
                else if (ch!='\\') ch=' ';
            }
            line[out++]=ch;
        }
        line.resize(out);
        auto type=value(line,"codec_type"),codec=value(line,"codec_name"),lang=value(line,"language");
        if (!lang.empty()) CharLowerBuffW(lang.data(),DWORD(lang.size()));
        bool english=lang==L"eng" || lang==L"en";
        if (type==L"video" && value(line,"attached_pic")!=L"1") ++v.videos;
        if (type==L"video" && video.empty() && value(line,"attached_pic")!=L"1") {
            v.videoStartMs=streamTime(line,"start_time");
            v.pixels=value(line,"pix_fmt");
            v.codec=codec; v.level=_wtoi(value(line,"level").c_str());
            v.fpsMilli=frameRate(line);
            videoDuration=wcstod(value(line,"duration").c_str(),nullptr);
            q.width=_wtoi(value(line,"width").c_str()); q.height=_wtoi(value(line,"height").c_str());
            video=value(line,"width")+L"×"+value(line,"height")+L" "+codec;
            auto rate=_wtoi64(value(line,"bit_rate").c_str());
            if (rate<=0) rate=_wtoi64(value(line,"BPS").c_str());
            if (rate<=0) rate=_wtoi64(value(line,"BPS-eng").c_str());
            video+=rate>0?L" · video "+std::to_wstring(rate/1000+(rate%1000>=500))+L" kb/s":
                          L" · video bitrate unknown";
        }
        auto tag=line.find("|tag:title=");
        auto title=tag==std::string::npos?std::string{}:line.substr(tag+11);
        auto separator=title.find('|');
        if (separator!=std::string::npos) title.resize(separator);
        std::replace(title.begin(),title.end(),'\x1f','|');
        Text label;
        if (!title.empty()) {
            wchar_t text[128];
            int n=MultiByteToWideChar(CP_UTF8,0,title.data(),int(std::min<size_t>(title.size(),120)),text,128);
            for (int i=0;i<n;i++) if (text[i]<32) text[i]=L' ';
            if (n) label=L" ["+Text(text,n)+L"]";
        }
        for (char& ch:title) if (ch>='A' && ch<='Z') ch=char(ch+32);
        for (char& ch:title) if (ch<'a' || ch>'z') ch=' ';
        title=" "+title+" ";
        title.erase(std::unique(title.begin(),title.end(),[](char a,char b){return a==' ' && b==' ';}),title.end());
        auto has=[&](const char* term){return title.find(term)!=std::string::npos;};
        if (type==L"video" && (has("burned") || has("burnt") || has("hardsub") || has("hard sub")))
            v.burnInHint=true;
        StreamInfo stream;
        auto index=value(line,"index");
        if (!index.empty()) stream.index=_wtoi(index.c_str());
        stream.language=lang; stream.codec=codec;
        stream.preferred=value(line,"default")==L"1";
        stream.original=value(line,"original")==L"1";
        if (type==L"audio") {
            v.audio=true;
            bool special=value(line,"comment")==L"1" || value(line,"visual_impaired")==L"1" ||
                value(line,"clean_effects")==L"1" || value(line,"descriptions")==L"1" ||
                has("comment") || has("descriptive") || has("described") || has("audio description") ||
                has(" ad ") || has(" dvs ") || has("visual impaired") || has("visually impaired") ||
                has("effects only") || has("music and effects") || has("music effects") || has(" m e ");
            int channels=_wtoi(value(line,"channels").c_str());
            stream.channels=channels;
            stream.startMs=streamTime(line,"start_time");
            stream.sampleRate=_wtoi(value(line,"sample_rate").c_str());
            auto length=streamTime(line,"duration");
            if (length && *length>0 && *length<86400000) stream.durationMs=*length;
            stream.layout=value(line,"channel_layout");
            stream.bitrate=_wtoi64(value(line,"bit_rate").c_str());
            if (stream.bitrate<=0) stream.bitrate=_wtoi64(value(line,"BPS").c_str());
            if (stream.bitrate<=0) stream.bitrate=_wtoi64(value(line,"BPS-eng").c_str());
            stream.excluded=special;
            v.sound.push_back(stream);
            if (!special && (lang.empty() || lang==L"und" || !channels)) q.unknown=1;
            if (english && !special && channels) {
                int rank=channels==6?300:channels==2?200:100;
                if (codec==L"flac" || codec==L"truehd" || codec==L"alac") rank+=50;
                int rate=std::max(0,_wtoi(value(line,"bit_rate").c_str()));
                if (rank>q.audio || (rank==q.audio && codec==q.audioCodec && rate>q.bitrate)) {
                    q.audio=rank;
                    q.audioCodec=codec;
                    q.bitrate=rate;
                }
            }
            audio+=L" "+(lang.empty()?L"und":lang)+L" "+codec+L" "+value(line,"channels")+L"ch"+label+
                   (special?L" alternate":L"");
        }
        if (type==L"subtitle") {
            stream.forcedDisposition=value(line,"forced")==L"1";
            bool forced=stream.forcedDisposition || has(" forced ");
            bool signs=has(" signs ") || has(" songs ");
            stream.hearingImpairedDisposition=value(line,"hearing_impaired")==L"1";
            stream.sdh=has(" sdh ") || has("hearing impaired") || stream.hearingImpairedDisposition;
            bool dialogue=has(" dialogue ") || has(" dialog ");
            bool full=has(" full ") || dialogue || stream.sdh;
            bool limited=has("signs only") || has("songs only") || has("only signs") || has("only songs");
            stream.ambiguous=has(" no ") || has(" not ") || has(" non ") || has(" without ") ||
                has(" partial ") || has("incomplete") || (full && (limited || forced || (signs && !dialogue)));
            if (stream.ambiguous) {
                q.unknown=1;
                forced=full=signs=false;
            }
            stream.forced=forced;
            stream.signs=signs;
            stream.full=full;
            stream.excluded=has("comment") || value(line,"comment")==L"1";
            v.captions.push_back(stream);
            if (english) {
                if (forced) ++q.forced;
                else {
                    ++q.englishSubs;
                    if (full) ++q.full;
                    if (signs) ++q.signs;
                    if (has("comment")) q.unknown=1;
                }
            }
            if (lang.empty() || lang==L"und") q.unknown=1;
            subs+=L" "+(lang.empty()?L"und":lang)+L" "+codec+label+(forced?L" forced":L"")+
                (full?L" full dialogue":L"")+(signs?L" signs/songs":L"");
        }
        if (line.rfind("format|",0)!=0) continue;
        if (line.find("|format_name=matroska")!=std::string::npos) v.container=L"mkv";
        // FFprobe reports one demuxer family for QuickTime, MP4 and 3GP.
        if (line.find("|format_name=mov,mp4")!=std::string::npos) {
            auto brand=value(line,"major_brand");
            if (brand==L"isom" || brand==L"mp41" || brand==L"mp42" || brand==L"avc1" ||
                (brand.size()==4 && brand.substr(0,3)==L"iso" && brand[3]>=L'2' && brand[3]<=L'9'))
                v.container=L"mp4";
        }
        auto duration=value(line,"duration");
        double d=wcstod(duration.c_str(),nullptr);
        v.start=wcstod(value(line,"start_time").c_str(),nullptr);
        // Matroska often reports the absolute end timestamp as container duration.
        if (videoDuration>0) d=videoDuration;
        else if (line.find("format_name=matroska")!=std::string::npos && v.start>0) d-=v.start;
        if (d>0 && d<86400) v.duration=std::llround(d*1000);
    }
    if (!v.duration || video.empty()) return {};
    v.tracks=video+L" · "+std::to_wstring(v.duration/1000)+L" s · "+
        L"total "+std::to_wstring(static_cast<long long>(bytes*8.0/v.duration))+L" kb/s · Audio"+
        (audio.empty()?L" none":audio)+L" · Subtitles"+(subs.empty()?L" none":subs);
    return v;
}
namespace {
// A paused preview shows the frame covering the cursor. Step relative to
// that frame even when a percentage seek lands between presentation times.
long long frameAt(const Copy& c,const Settings& s,long long position,int direction,
                  const Canceled& stop,const Clip* info) {
    auto app=s.values.at(L"FFprobe");
    if (!currentVideo(c) || toolStatus(app,L"FFprobe")!=L"Available") return -1;
    auto clip=info?*info:probeVideo(c,s,stop);
    if (!clip.duration || !std::isfinite(clip.start)) return -1;
    double from=clip.start+std::max(0LL,position-2000)/1000.0;
    double until=clip.start+position/1000.0+3;
    auto data=capture(app,L"-select_streams V:0 -read_intervals "+std::to_wstring(from)+L"%"+std::to_wstring(until)+
        L" -show_entries frame=best_effort_timestamp_time -of compact"+inputFor(c),stop,2097152);
    std::istringstream lines(data);
    long long previous=-1,current=-1;
    for (std::string line;std::getline(lines,line);) {
        auto stamp=value(line,"best_effort_timestamp_time");
        if (stamp.empty() || stamp==L"N/A") continue;
        auto ms=static_cast<long long>(std::floor((wcstod(stamp.c_str(),nullptr)-clip.start)*1000+0.0001));
        if (ms<0 || ms<=current) continue;
        if (ms>position) {
            if (direction>0 || current<0) return ms;
            break;
        }
        previous=current;
        current=ms;
    }
    return direction<0 && previous>=0?previous:current;
}
}
long long stepVideo(const Copy& c,const Settings& s,long long position,bool forward,const Canceled& stop,const Clip* info) {
    auto target=frameAt(c,s,position,forward?1:-1,stop,info);
    return target<0?position:target;
}
Segment decode(const Copy& c,const Settings& s,long long position,int milliseconds,bool audio,const Canceled& stop,const Clip* info) {
    Segment output;
    auto app=s.values.at(L"FFmpeg");
    if (position<0 || milliseconds<0 || milliseconds>1000 || toolStatus(app,L"FFmpeg")!=L"Available") return {};
    Handle lock{CreateFileW(c.path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
    if (lock.h==INVALID_HANDLE_VALUE || !currentVideo(c) || (stop && stop())) return {};
    if (!milliseconds) {
        position=frameAt(c,s,position,0,stop,info);
        if (position<0) return {};
    }
    output.timestamp=position;
    // Give the fps filter a frame before the cursor, including for end-of-file
    // seeks. Audio starts directly at the requested time.
    auto args=[&](long long at){return L"-nostdin -threads 1 -ss "+seconds(at)+inputFor(c);};
    auto preroll=milliseconds?std::min(1000LL,position):0;
    int count=milliseconds?std::max(1,(milliseconds*previewRate+999)/1000):1;
    Text filter;
    if (milliseconds) filter=L"settb=AVTB,setpts=PTS-"+seconds(preroll)+L"/TB,fps=24:start_time=0:round=up,";
    filter+=
        L"scale=480:270:force_original_aspect_ratio=decrease,pad=480:270:(ow-iw)/2:(oh-ih)/2,format=bgr24";
    output.frames=capture(app,args(position-preroll)+L" -map 0:V:0 -an -sn -dn -vf "+filter+
        L" -frames:v "+std::to_wstring(count)+L" -threads 1 -f rawvideo pipe:1",stop,pictureBytes*count);
    if (output.frames.empty() || output.frames.size()%pictureBytes || (stop && stop())) return {};
    if (audio && milliseconds) output.pcm=capture(app,args(position)+L" -map 0:a:0 -t "+seconds(milliseconds)+
        L" -vn -sn -dn -ac 2 -ar 48000 -f s16le pipe:1",stop);
    return currentVideo(c)?output:Segment{};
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
    v.fpsMilli=clip.fpsMilli;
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
