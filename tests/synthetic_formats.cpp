// Opt-in fixture tests. All evidence and simulated approvals belong to this run.
#include "synthetic_lab.h"
using namespace synthetic;

namespace {
struct Format {
    Text name,rate;
    int width,height,frames;
    double period;
};
const Format movie{L"Signal",L"24",1280,720,96,1000.0/24};

bool cadence(const DecodedOutput& video,const Format& format) {
    if (video.frames.size()!=size_t(format.frames)) return false;
    auto origin=video.frames.front().start;
    if (std::abs(origin)>60) return false;
    for (int i=0;i<format.frames;++i) {
        auto& f=video.frames[i];
        if (std::abs(f.start-origin-i*format.period)>3 ||
            std::abs(f.end-origin-(i+1)*format.period)>4) return false;
    }
    return true;
}

// Four flashes at the half-second marks. The donor has a smaller picture,
// a six-channel soundtrack with one tone per speaker and timed text.
Copy generate(Lab& lab,const Format& format,const Text& name,bool donor=false,
              bool drift=false,bool edit=false,bool forced=true) {
    auto path=lab.root/L"Inputs"/(name+L".mp4");
    auto size=donor?Text(L"320x180"):std::to_wstring(format.width)+L"x"+std::to_wstring(format.height);
    Text video=L"color=gray:s="+size+L":r="+format.rate+
        L":d=4,drawbox=x=0:y=0:w=iw/4:h=ih/4:c=white:t=fill:enable='lt(t,1)',"
        L"drawbox=x=iw/4:y=0:w=iw/4:h=ih/4:c=white:t=fill:enable='between(t,1,1.99)',"
        L"drawbox=x=iw/2:y=0:w=iw/4:h=ih/4:c=white:t=fill:enable='between(t,2,2.99)',"
        L"drawbox=x=3*iw/4:y=0:w=iw/4:h=ih/4:c=white:t=fill:enable='gte(t,3)',"
        L"drawbox=c=white:t=fill:enable='between(mod(t,1),0.5,0.74)'";
    if (edit) video+=L",drawbox=c=black:t=fill:enable='between(t,2,2.4)'";
    Text args=L"-f lavfi -i "+quote(video);
    if (donor) {
        Text sound=L"aevalsrc=";
        // Delay the first channel's four pulses. The other channels are continuous.
        sound+=drift?L"between(mod(t+0.55\\,1.1)\\,0\\,0.24)*":L"between(mod(t+0.3\\,1)\\,0\\,0.24)*";
        for (int hz:{400,500,600,80,700,800}) {
            if (hz!=400) sound+=L"|";
            sound+=L"gte(t\\,0.2)*0.15*sin(2*PI*"+std::to_wstring(hz)+L"*t)";
        }
        auto sub=lab.root/L"Inputs"/(name+L".srt");
        lab.writeNew(sub,"1\n00:00:00,500 --> 00:00:00,750\nOpening\n\n2\n00:00:03,500 --> 00:00:03,750\nClosing\n\n");
        args+=L" -f lavfi -i "+quote(sound+L":s=48000:d=4.2:c=5.1")+L" -i "+arg(sub)+
            L" -map 0:v -map 1:a -map 2:s -c:a alac -c:s mov_text -metadata:s:s:0 language=eng";
        if (forced) args+=L" -disposition:s:0 default+forced";
    } else {
        args+=L" -f lavfi -i sine=frequency=330:sample_rate=48000:duration=4 -ac 2 -c:a aac";
    }
    lab.tree.destination(path);
    lab.ff(args+L" -metadata:s:a:0 language=eng -c:v mpeg4 -q:v 2 -pix_fmt yuv420p "+arg(path));
    return fingerprint(path);
}

bool picture(Lab& lab,const Copy& source,const Format& format) {
    if (!cadence(lab.decode(source,false),format)) return false;
    auto pixels=lab.grid(source);
    if (pixels.size()!=size_t(format.frames)*192) return false;
    for (int i=0;i<format.frames;++i) {
        double time=i*format.period;
        auto part=int((time+0.01)/1000);
        auto at=time-1000*part;
        for (int cell=0;cell<64;++cell) {
            bool marker=cell<16 && (cell%8)/2==part;
            int y=marker || (at>=499.99 && at<=740.01)?235:126;
            auto offset=i*192+cell;
            auto sample=[&](int plane){return static_cast<unsigned char>(pixels[offset+64*plane]);};
            if (std::abs(sample(0)-y)>6 || std::abs(sample(1)-128)>6 || std::abs(sample(2)-128)>6)
                return false;
        }
    }
    return true;
}

std::vector<double> pulses(Lab& lab,const Copy& source) {
    auto output=lab.ff(L"-i "+quote(source.path)+L" -vn -sn -af "
        L"pan=mono|c0=FL,silencedetect=n=-32dB:d=0.1,ametadata=mode=print:key=lavfi.silence_end:file=- -f null -");
    return Lab::measurements(output,"lavfi.silence_end=");
}

// The fixtures have a known four-flash reference. Fail closed on inconsistent
// offsets instead of fitting a speed change or accepting a partial match.
std::optional<int> delayMs(const std::vector<double>& times) {
    if (times.size()!=4) return {};
    auto delay=int(std::lround(times[0]*1000))-500;
    if (delay<0 || delay>250) return {};
    for (int i=0;i<4;++i)
        if (std::abs(times[i]*1000-(500+1000*i+delay))>15) return {};
    return delay;
}

struct Approval {Text video,audio;};
enum class Decision { Approved, Review, DifferentEdition, DifferentScenes, Drift };
Decision checkPair(Lab& lab,const Copy& video,const Copy& donor,const Approval& approval,
                   const Text& videoEdition,const Text& donorEdition,int& delay) {
    if (approval.video!=video.digest || approval.audio!=donor.digest ||
        !currentVideo(video) || !currentVideo(donor)) return Decision::Review;
    if (videoEdition.empty() || donorEdition!=videoEdition) return Decision::DifferentEdition;
    if (!picture(lab,video,movie) || !picture(lab,donor,movie)) return Decision::DifferentScenes;
    // This English fixture requires translations. An unlabeled optional
    // track cannot be promoted to forced by the mux step.
    auto clip=probeVideo(donor,lab.settings,{});
    if (clip.captions.size()!=1 || clip.sound.size()!=1 || clip.sound.front().language!=L"eng" ||
        clip.captions.front().language!=L"eng" || !clip.captions.front().forcedDisposition ||
        clip.captions.front().ambiguous || clip.captions.front().excluded) return Decision::Review;
    Proposal p;
    p.source=donor;p.seriesName=L"Signal";p.releaseYear=L"2020";
    PreviewOptions options;options.foreign=true;
    auto plan=planEncode(p,clip,lab.settings,options,false);
    if (plan.captions.size()!=1 || plan.defaultCaption!=clip.captions.front().index ||
        !plan.captions.front().forced || plan.sound.index!=clip.sound.front().index) return Decision::Review;
    auto records=lab.ff(L"-i "+quote(donor.path)+L" -map 0:s -f srt -");
    // mov_text inserts two-byte empty packets between visible captions.
    std::istringstream packets(lab.run(L"FFprobe",L"-v error -select_streams s:0 -show_entries "
        L"packet=stream_index,pts_time,duration_time,size -of csv=p=0 "+quote(donor.path)));
    std::string visible;
    for (std::string line;std::getline(packets,line);) {
        auto end=line.rfind(',');
        if (end==std::string::npos) return Decision::Review;
        if (line.substr(end+1)!="2") visible+=line.substr(0,end)+"\n";
    }
    auto timing=analyzeTiming({},visible,clip);
    if (!orderedCues(records,timing.cues[clip.captions.front().index],{{500,750},{3500,3750}},{"Opening","Closing"}))
        return Decision::Review;
    auto offset=delayMs(pulses(lab,donor));
    if (!offset) return Decision::Drift;
    delay=*offset;
    return Decision::Approved;
}

Copy combine(Lab& lab,const Copy& primary,const Copy& donor,const fs::path& work) {
    int delay=0;
    const Text edition=L"Signal theatrical";
    auto check=[&](const Copy& other,Approval review,Text cut) {
        return checkPair(lab,primary,other,review,edition,cut,delay);
    };
    const Approval pair{primary.digest,donor.digest};
    auto drift=generate(lab,movie,L"Drift",true,true);
    auto edit=generate(lab,movie,L"Edit",true,false,true);
    auto output=work/L"selected.mkv";
    REQUIRE(check(donor,{},edition)==Decision::Review);
    REQUIRE(check(edit,pair,edition)==Decision::Review);
    REQUIRE(check(donor,pair,L"Extended")==Decision::DifferentEdition);
    REQUIRE(check(edit,{primary.digest,edit.digest},edition)==Decision::DifferentScenes);
    auto optional=generate(lab,movie,L"Optional",true,false,false,false);
    REQUIRE(!probeVideo(optional,lab.settings,{}).captions.at(0).forcedDisposition);
    REQUIRE(check(optional,{primary.digest,optional.digest},edition)==Decision::Review);
    auto badText=work/L"wrong.srt",badDonor=work/L"wrong.mp4";
    lab.writeNew(badText,"1\n00:00:00,500 --> 00:00:00,750\nOpening\nClosing\n\n"
                         "2\n00:00:03,500 --> 00:00:03,750\nUnrelated\n\n");
    lab.tree.destination(badDonor);
    lab.ff(L"-i "+quote(donor.path)+L" -i "+arg(badText)+
        L" -map 0:v -map 0:a -map 1:s -c copy -c:s mov_text -metadata:s:s:0 language=eng "
        L"-disposition:s:0 default+forced "+arg(badDonor));
    auto wrong=fingerprint(badDonor);
    REQUIRE(probeVideo(wrong,lab.settings,{}).captions.at(0).forcedDisposition);
    REQUIRE(check(wrong,{primary.digest,wrong.digest},edition)==Decision::Review);
    // Change only chroma or mirror the marker while preserving mean brightness.
    for (bool mirror:{false,true}) {
        auto altered=work/(mirror?L"mirrored.mp4":L"recolored.mp4");
        lab.tree.destination(altered);
        Text filter=mirror?L"hflip":L"lutyuv=u=40:v=200:enable='between(t,2,2.4)'";
        lab.ff(L"-i "+quote(donor.path)+L" -map 0 -vf "+quote(filter)+
            L" -c copy -c:v mpeg4 -q:v 2 "+arg(altered));
        auto changed=fingerprint(altered);
        REQUIRE(check(changed,{primary.digest,changed.digest},edition)==Decision::DifferentScenes);
    }
    auto markers=pulses(lab,drift);
    REQUIRE(markers.size()==4 && markers.back()-markers.front()>3.2);
    REQUIRE(check(drift,{primary.digest,drift.digest},edition)==Decision::Drift);
    REQUIRE(!fs::exists(output));
    REQUIRE(check(donor,pair,edition)==Decision::Approved && std::abs(delay-200)<=1);
    auto clip=probeVideo(donor,lab.settings,{});
    REQUIRE(clip.captions.size()==1 && clip.captions[0].codec==L"mov_text");
    REQUIRE(clip.sound.size()==1 && clip.sound[0].channels==6);
    REQUIRE(clip.captions.front().forcedDisposition);
    // Audio alone is delayed. The subtitle clock is already aligned with video.
    lab.tree.destination(output);
    lab.ff(L"-i "+quote(primary.path)+L" -i "+quote(donor.path)+
        L" -map 0:v -map 1:a -map 1:s -c:v copy -af atrim=start_sample="+std::to_wstring(delay*48)+
        L",asetpts=PTS-STARTPTS -c:a flac -c:s srt -disposition:s:0 +default "
        L"-metadata:s:s:0 language=eng -metadata:s:a:0 language=eng "+arg(output));
    std::cout<<"Held unapproved pairs, different editions, edited scenes and progressive drift\n";
    return fingerprint(output);
}

void speakers(Lab& lab,const Copy& file) {
    auto times=pulses(lab,file);
    REQUIRE(times.size()==4);
    for (int i=0;i<4;++i) REQUIRE(std::abs(times[i]-0.5-i)<0.06);
    auto stats=lab.ff(L"-i "+quote(file.path)+L" -vn -sn -af "
        L"atrim=start=0.58:end=3.68,asetnsamples=n=4800:p=0,astats=metadata=1:reset=1,"
        L"ametadata=mode=print:file=- -f null -");
    int index=0;
    for (int hz:{400,500,600,80,700,800}) {
        auto key="lavfi.astats."+std::to_string(++index)+".";
        auto counts=Lab::measurements(stats,key+"Zero_crossings=");
        // FL is deliberately silent between pulses and can report -inf.
        auto peaks=index==1?std::vector<double>{}:Lab::measurements(stats,key+"Peak_level=");
        REQUIRE(counts.size()==31 && (index==1 || peaks.size()==31));
        for (size_t marker:{0,10,20,30}) {
            REQUIRE(std::abs(counts[marker]-hz/5)<=4);
            if (index!=1) REQUIRE(peaks[marker]>-30 && peaks[marker]<-5);
        }
    }
}

void exercise(Lab& lab,const Format& format,bool pair) {
    auto work=lab.root/L"Work"/format.name;
    lab.tree.ensure(work);
    auto& s=lab.settings;
    auto reserve=std::stoull(s.values.at(L"EncodeGB"))*1024*1024*1024;
    REQUIRE(fs::space(work).available>reserve+128*1024*1024);
    auto original=generate(lab,format,format.name);
    Copy donor;
    Proposal p;
    p.source=original;
    p.seriesName=format.name;p.releaseYear=L"2020";
    if (pair) {
        donor=generate(lab,format,L"Sound",true);
        p.source=combine(lab,original,donor,work);
    }
    REQUIRE(picture(lab,p.source,format));
    lab.preset(work,L"Fixture"+format.name,format.height>720,pair,false,pair);
    auto source=probeVideo(p.source,s,{});
    REQUIRE(source.sound.size()==1);
    lab.audioDuration(p.source.path,source);
    PreviewOptions options;options.foreign=pair;
    auto plan=planEncode(p,source,s,options,false);
    auto timing=analyzeTiming({},pair?readCues(p.source,s,{},{}):std::string{},source);
    validatePreview(p,source,s,readProfiles(s),timing,plan,{});
    if (!plan.review.empty()) std::wcerr<<plan.review<<std::endl;
    REQUIRE(plan.review.empty() && plan.encode && plan.intervalKnown && plan.mkv==pair);
    REQUIRE(plan.captions.size()==size_t(pair) && (!pair || (plan.defaultCaption==2 && plan.captions.front().forcedDisposition)));
    REQUIRE(!plan.estimateIncomplete && plan.estimate>0 && fs::space(work).available>reserve+4*plan.estimate);
    auto target=lab.root/L"Verified"/L"Movie"/(format.name+(pair?L" (2020).mkv":L" (2020).mp4"));
    REQUIRE(target==fs::path(plan.output));
    auto raw=work/(pair?L"raw.mkv":L"raw.mp4");
    lab.tree.destination(raw);
    lab.run(L"HandBrakeCLI",L"--preset-import-file "+quote(s.values.at(L"presetFile"))+
        L" -Z "+quote(plan.preset)+L" -i "+quote(p.source.path)+L" -o "+arg(raw)+
        L" -s none --subtitle-burned=none --disable-hw-decoding --no-markers");
    OutputExpectation want;
    want.container=pair?L"mkv":L"mp4";want.language=L"eng";want.channels=pair?6:2;
    want.width=format.width;want.height=format.height;want.durationMs=4000;want.encoded=true;
    want.tags={{L"title",format.name},{L"date",p.releaseYear},{L"comment",
        L"Source="+fs::path(original.path).filename().wstring()+L"; Original="+std::to_wstring(format.width)+
        L"x"+std::to_wstring(format.height)+L"; Status=Encoded; Date="+date()+L"; Preset="+plan.preset}};
    Text mux=L"-i "+arg(raw);
    if (pair) mux+=L" -i "+quote(p.source.path);
    mux+=L" -map 0:v -map 0:a -map_metadata -1 -c copy -metadata:s:a:0 language=eng -disposition:a:0 default";
    if (pair) {
        mux+=L" -map 1:s -metadata:s:s:0 language=eng -disposition:s:0 +default";
        want.captions.push_back({true,true,{{500,750},{3500,3750}}});
    }
    for (auto& [k,v]:want.tags) mux+=L" -metadata "+quote(k+L"="+v);
    auto output=work/(pair?L"output.mkv":L"output.mp4");
    lab.tree.destination(output);
    lab.ff(mux+L" "+arg(output));
    auto file=fingerprint(output);
    auto clip=probeVideo(file,s,{});
    REQUIRE(clip.sound.size()==1);
    lab.audioDuration(output,clip);
    REQUIRE(picture(lab,file,format));
    auto damaged=lab.decode(file,false);
    damaged.frames[20].start+=12;
    REQUIRE(!cadence(damaged,format));
    lab.ff(L"-i "+arg(output)+L" -map 0:v -map 0:a -f null -");
    REQUIRE(lab.packets(raw)==lab.packets(output));
    CaptionTiming captions;
    if (pair) {
        REQUIRE(clip.sound[0].layout==L"5.1" && clip.captions.size()==1);
        speakers(lab,file);
        auto data=analyzeTiming({},readCues(file,s,{},{}),clip);
        captions.push_back(data.cues.at(clip.captions.front().index));
        auto text=lab.ff(L"-i "+arg(output)+L" -map 0:s -f srt -");
        auto valid=[&](const std::string& records) {
            return orderedCues(records,captions.front(),want.captions.front().cues,{"Opening","Closing"});
        };
        REQUIRE(valid(text));
        auto malformed=text;
        malformed.replace(malformed.find("Closing"),7,"Unrelated");
        malformed.replace(malformed.find("Opening"),7,"Opening\nClosing");
        REQUIRE(!valid(malformed));
        auto minima=Lab::measurements(lab.ff(L"-i "+arg(output)+L" -an -sn -vf "
            L"signalstats,metadata=mode=print:key=lavfi.signalstats.YMIN:file=- -f null -"),"lavfi.signalstats.YMIN=");
        REQUIRE(minima.size()==size_t(format.frames));
        for (auto level:minima) REQUIRE(level>=122);
        REQUIRE(currentVideo(donor) && fingerprint(donor.path).digest==donor.digest);
    }
    else {
        REQUIRE(clip.sound.front().layout==L"stereo" && stereoTone(lab,file,330));
        REQUIRE(!stereoTone(lab,file,440));
        auto silent=work/L"muted.mp4";
        lab.tree.destination(silent);
        lab.ff(L"-i "+arg(output)+L" -c:v copy -af volume=0 -c:a aac "+arg(silent));
        auto muted=fingerprint(silent);
        REQUIRE(probeVideo(muted,s,{}).sound.at(0).channels==2);
        REQUIRE(!stereoTone(lab,muted,330));
    }
    auto issue=outputIssue(want,clip,lab.metadata(output),captions,true,true);
    if (!issue.empty()) std::wcerr<<issue<<std::endl;
    REQUIRE(issue.empty());
    REQUIRE(currentVideo(original) && fingerprint(original.path).digest==original.digest);
    REQUIRE(currentVideo(p.source) && fingerprint(p.source.path).digest==p.source.digest && currentVideo(file));
    lab.tree.ensure(target.parent_path());
    publish(lab.tree,output,target);
    REQUIRE(fingerprint(target).digest==file.digest);
    std::wcout<<L"Verified "<<target.filename().wstring()<<std::endl;
}
}
int wmain(int argc,wchar_t** argv) try {
    REQUIRE(argc==4);
    Lab lab(argv);
    exercise(lab,{L"Standard",L"25",640,480,100,40},false);
    exercise(lab,{L"Wide",L"30000/1001",1920,1080,120,1001.0/30},false);
    exercise(lab,movie,true);
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
