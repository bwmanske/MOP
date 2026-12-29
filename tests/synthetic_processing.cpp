#include "synthetic_lab.h"
using namespace synthetic;
namespace {
enum class Case { Pass,Remux,SD,UHD,Episode };
struct Job {
    Case kind;
    Text title;
    fs::path relative;
    int width,height;
    int episode=0;
    int parts=2;
    bool brief=false;
};
Text seconds(long long ms) {
    REQUIRE(ms>=0);
    return std::to_wstring(ms/1000)+L"."+std::to_wstring(1000+ms%1000).substr(1);
}
// Reproduce the pre-merge failures with actual media. These files remain
// under Work. Keep the second episode's metadata and subtitle stream intact.
void rejectInvalidOutputs(Lab& lab,const fs::path& work,const fs::path& candidate,
                          const OutputExpectation& want) {
    auto make=[&](const Text& name,const Text& options) {
        auto path=work/(name+L".mkv");
        lab.tree.destination(path);
        lab.ff(options+L" -c copy "+arg(path));
        return fingerprint(path);
    };
    auto second=L" -i "+arg(candidate);
    auto shortVideo=make(L"short",L"-t 4"+second+second+L" -map 0:v -map 1:a -map 1:s");
    auto clip=probeVideo(shortVideo,lab.settings,{});
    REQUIRE(std::abs(clip.duration-7000)<250);
    auto shortFrames=lab.decode(shortVideo,true);
    REQUIRE(shortFrames.frames.size()==40);
    REQUIRE(decodedIssue(shortFrames,7000,2)==L"Incorrect decoded frame count");

    auto mislabeled=make(L"label",second+L" -map 0 -metadata:s:s:0 title=Forced -disposition:s:0 default");
    clip=probeVideo(mislabeled,lab.settings,{});
    lab.audioDuration(mislabeled.path,clip);
    REQUIRE(clip.captions.size()==1 && clip.captions[0].forced && !clip.captions[0].forcedDisposition);
    auto timing=analyzeTiming({},readCues(mislabeled,lab.settings,{},{}),clip);
    auto cues=timing.cues.at(clip.captions[0].index);
    REQUIRE(outputIssue(want,clip,lab.metadata(mislabeled.path),{cues},true,true)==
        L"Unexpected subtitle format, language or disposition");

    auto first=lab.root/L"Verified"/L"TV"/L"Harbor (2020)"/L"Season 01"/L"S01e01-First.mkv";
    REQUIRE(plain(first));
    auto inputs=second+L" -i "+arg(first);
    for (auto mask:{1,2,3}) {
        auto swapped=make(L"swap"+std::to_wstring(mask),inputs+(mask&1?L" -map 1:v":L" -map 0:v")+
            (mask&2?L" -map 1:a":L" -map 0:a")+L" -map 0:s -map_metadata 0");
        auto issue=decodedIssue(lab.decode(swapped,true),7000,2);
        REQUIRE(issue==(mask&1?L"Wrong episode picture":L"Wrong episode audio"));
    }
    std::cout<<"Rejected truncated video, false forced label and three episode swaps\n";
}
// Only the known generated lead-in and credits may be discarded. A plausible
// fade count alone cannot rule out a cold open or a scene in the credits.
bool safeSingle(Lab& lab,const Copy& input,const EncodePreview& plan,bool brief) {
    if (!plan.intervalKnown || std::abs(plan.startMs-1500)>50 ||
        std::abs(plan.endMs-8500)>50 || plan.review.find(L"cold openings")==Text::npos) return false;
    auto grid=lab.grid(input);
    if (grid.size()!=110*192) return false;
    for (int frame=0;frame<110;++frame) {
        if (frame>=15 && frame<85) continue;
        int y=frame<90?126:235;
        int distance=std::min(std::abs(frame-15),std::abs(frame-85));
        if (brief && distance<=1) y=distance?20:16;
        if (!brief && ((frame>=10 && frame<20) || (frame>=80 && frame<90))) y=16;
        for (int cell=0;cell<192;++cell) {
            auto value=static_cast<unsigned char>(grid[192*frame+cell]);
            if (std::abs(value-(cell<64?y:128))>4) return false;
        }
    }
    return true;
}

void storyHolds(Lab& lab,const Proposal& original,const fs::path& work) {
    for (auto& [name,interval]:std::map<Text,Text>{{L"cold",L"0,0.7"},{L"credits",L"9.2,9.6"},
                                                   {L"after",L"10.3,10.8"}}) {
        auto altered=work/(name+L".mkv");
        lab.tree.destination(altered);
        lab.ff(L"-i "+quote(original.source.path)+L" -map 0 -c copy -c:v mpeg4 -q:v 2 -vf "+
            quote(L"drawbox=c=magenta:t=fill:enable='between(t,"+interval+L")'")+L" "+arg(altered));
        Proposal p=original;
        p.source=fingerprint(altered);
        auto& s=lab.settings;
        auto source=probeVideo(p.source,s,{});
        auto timing=analyzeTiming(readLuma(p.source,s,{}),readCues(p.source,s,{},{}),source);
        auto plan=planEncode(p,source,s,{},false);
        validatePreview(p,source,s,readProfiles(s),timing,plan,{});
        REQUIRE(timing.fades.size()==2 && plan.intervalKnown && !plan.output.empty());
        REQUIRE(plan.review.find(L"cold openings")!=Text::npos);
        REQUIRE(std::abs(plan.startMs-1500)<=50 && std::abs(plan.endMs-8500)<=50);
        REQUIRE(!safeSingle(lab,p.source,plan,false));
        REQUIRE(!fs::exists(plan.output) && !fs::exists(work/L"encoded.mkv") && currentVideo(p.source));
    }
    std::cout<<"Held cold opening, mid-credit scene and post-credit scene before encoding\n";
}
void exercise(Lab& lab,const Job& job,bool grouped) {
    auto& s=lab.settings;
    auto id=job.title+(job.kind==Case::Remux?L"-Colorized":L"");
    if (job.episode) id+=L"-"+std::to_wstring(job.episode);
    auto work=lab.root/L"Work"/id;
    lab.tree.ensure(work);
    bool tv=job.kind==Case::Episode,hd=job.kind==Case::UHD;
    bool encode=tv || hd || job.kind==Case::SD;
    const auto input=lab.root/L"Inputs"/(tv?job.title+(job.parts==1?L"-S01e01.mkv":job.parts==2?L"-S01e01e02.mkv":L"-S01e01-e02-e03.mkv"):id+(job.kind==Case::Remux?L".mkv":L".mp4"));
    Proposal p;
    if (tv && job.episode>1) {
        p.source=lab.sharedSource;
        REQUIRE(input==p.source.path && currentVideo(p.source) && fingerprint(input).digest==p.source.digest);
    } else {
        auto length=std::to_wstring(4+7*job.parts);
        Text video=tv?L"color=white:s=320x180:r=10:d="+length+L",drawbox=c=gray:t=fill:enable='lt(t,8)',drawbox=c=yellow:t=fill:enable='gte(t,15)',"
            L"drawbox=c=red:t=fill:enable='between(mod(t,7),5,5.45)',"
            L"drawbox=c=blue:t=fill:enable='between(mod(t,7),6,6.45)',"
            L"drawbox=c=black:t=fill:enable='between(mod(t+6,7),0,0.95)'":
            hd?L"color=blue:s=3840x2160:r=10:d=3":L"testsrc2=size=320x180:rate=10:duration=3";
        if (tv && job.parts==1) {
            video=L"color=gray:s=320x180:r=10:d=11,drawbox=c=white:t=fill:enable='gte(t,9)',"
                L"drawbox=c=red:t=fill:enable='between(t,5,5.45)',drawbox=c=blue:t=fill:enable='between(t,6,6.45)'";
            video+=job.brief?
                L",drawbox=c=0x050505:t=fill:enable='between(mod(t,7),1.39,1.61)',"
                L"drawbox=c=black:t=fill:enable='between(mod(t,7),1.49,1.51)'":
                L",drawbox=c=black:t=fill:enable='between(mod(t,7),1,1.95)'";
        }
        Text audio=tv?L"aevalsrc=0.12*sin(2*PI*if(lt(t\\,8.5)\\,400\\,if(lt(t\\,15.5)\\,800\\,1200))*t):s=48000:d="+length:
            L"sine=frequency=400:sample_rate=48000:duration=3";
        Text generate=L"-f lavfi -i "+quote(video)+L" -f lavfi -i "+quote(audio);
        if (tv) {
            auto file=work/L"forced.srt";
            std::string cues="1\n00:00:03,000 --> 00:00:04,000\nFirst\n\n";
            if (job.parts>=2) cues+="2\n00:00:10,000 --> 00:00:11,000\nSecond\n\n";
            if (job.parts==3) cues+="3\n00:00:17,000 --> 00:00:18,000\nThird\n\n";
            lab.writeNew(file,cues);
            generate+=L" -i "+arg(file)+L" -map 0:v -map 1:a -map 2:s -c:s "+(job.parts==3?L"ass":L"srt")+L" -metadata:s:s:0 language=eng -disposition:s:0 default+forced";
        }
        generate+=encode?L" -c:v mpeg4 -q:v 3":L" -c:v libx264 -preset ultrafast -level:v 4.1";
        lab.tree.destination(input);
        lab.ff(generate+L" -pix_fmt yuv420p -ac 2 -c:a aac -metadata:s:a:0 language=eng -disposition:a:0 default "+arg(input));
        p.source=fingerprint(input);
        if (tv) lab.sharedSource=p.source;
    }
    p.seriesName=job.title;p.releaseYear=L"2020";
    if (tv) {
        p.interval=job.episode;p.parts=job.parts;p.number=L"S01e0"+std::to_wstring(job.episode);p.seasonFolder=L"Season 01";
        p.episodeName=job.episode==1?L"First":job.episode==2?L"Second":L"Third";p.airYear=L"2021";
    }
    if (job.kind==Case::Remux) p.editionName=L"Colorized";
    if (encode) lab.preset(work,tv?L"SyntheticSubs":hd?L"Synthetic1080":L"Synthetic720",hd,tv);
    auto source=probeVideo(p.source,s,{});
    REQUIRE(source.sound.size()==1 && source.duration>0);
    auto plan=planEncode(p,source,s,{},grouped);
    auto timing=tv?analyzeTiming(readLuma(p.source,s,{}),readCues(p.source,s,{},{}),source):Timing{};
    validatePreview(p,source,s,encode?readProfiles(s):Text{},timing,plan,{});
    Text operation=encode?L"Encode":job.kind==Case::Pass?L"Pass through":L"Remux";
    REQUIRE(plan.operation.rfind(operation,0)==0 && plan.encode==encode && plan.sound.index==1);
    auto target=lab.root/L"Verified"/job.relative;
    REQUIRE(target==fs::path(plan.output) && !fs::exists(target));
    if (tv && job.parts==1) {
        if (!job.brief) storyHolds(lab,p,work);
        REQUIRE(safeSingle(lab,p.source,plan,job.brief));
        if (job.brief) {
            REQUIRE(timing.fades.size()==2);
            for (auto& fade:timing.fades)
                REQUIRE(fade.end-fade.start<500 && fade.start<fade.darkest && fade.darkest<fade.end);
            REQUIRE(plan.startMs==timing.fades[0].darkest && plan.endMs==timing.fades[1].darkest);
        }
    }
    // Known generated fixtures have independent timing and stream expectations.
    // No saved preview is ever an execution approval.
    // Only the fixture's independently checked cuts and missing Matroska
    // duration may be resolved here. Any other review reason fails the run.
    if (!plan.review.empty()) {
        std::wistringstream issues(plan.review);
        for (Text line;std::getline(issues,line);) {
            if (!line.empty() && line.back()==L'\r') line.pop_back();
            if (tv && job.parts==1 && line==L"Check cold openings and scenes after credits before accepting cuts.") continue;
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
        auto start=1500+7000*(job.episode-1);
        REQUIRE(plan.captions.at(0).codec==(job.parts==3?L"ass":L"subrip"));
        REQUIRE(timing.fades.size()==size_t(job.parts+1));
        if (job.parts==1) REQUIRE(plan.review.find(L"cold openings")!=Text::npos);
        auto ambiguous=timing;
        ambiguous.fades.insert(ambiguous.fades.begin()+1,{3500,4000,3500});
        auto held=planEncode(p,source,s,{},false);
        validatePreview(p,source,s,readProfiles(s),ambiguous,held,{});
        REQUIRE(!held.intervalKnown && held.review.find(L"Unexpected number of fades")!=Text::npos);
        REQUIRE(std::abs(plan.startMs-start)<100 && std::abs(plan.endMs-start-7000)<100);
        REQUIRE(plan.captions[0].index==2 && plan.checks.find(L"1 cue within bounds")!=Text::npos);
    }
    const auto reserve=std::stoull(s.values.at(L"EncodeGB"))*1024*1024*1024;
    REQUIRE(fs::space(work).available>reserve+3*plan.estimate && currentVideo(p.source));
    auto intermediate=input;
    auto duration=plan.endMs-plan.startMs;
    if (encode) {
        intermediate=work/(tv?L"encoded.mkv":L"encoded.mp4");
        lab.tree.destination(intermediate);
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
        want.tags[L"show"]=p.seriesName;want.tags[L"season_number"]=L"1";want.tags[L"episode_sort"]=std::to_wstring(job.episode);
        want.captions.push_back({true,true,{{1500,2500}}});
        // Bound the subtitle output too. Input duration alone can leak later
        // episodes when FFmpeg converts ASS to SubRip.
        auto excerpt=work/L"episode.srt";
        lab.tree.destination(excerpt);
        lab.ff(L"-ss "+seconds(plan.startMs)+L" -i "+arg(input)+L" -map 0:2 -t "+
            seconds(duration)+L" -c:s srt "+arg(excerpt));
        mux+=L" -i "+arg(excerpt);
    }
    mux+=L" -map 0:v:0 -map 0:a:0 -map_metadata -1 -map_chapters -1 -c copy -disposition:a:0 default -metadata:s:a:0 language=eng";
    if (tv) mux+=L" -map 1:0 -c:s copy -disposition:s:0 default+forced -metadata:s:s:0 language=eng";
    for (auto& [key,value]:want.tags) mux+=L" -metadata "+quote(key+L"="+value);
    lab.tree.destination(candidate);
    lab.ff(mux+L" "+arg(candidate));
    auto file=fingerprint(candidate);
    auto evidence=lab.decode(file,tv);
    auto problem=decodedIssue(evidence,want.durationMs,job.episode,job.brief);
    if (!problem.empty()) std::wcerr<<problem<<std::endl;
    REQUIRE(problem.empty());
    auto gap=evidence;
    // A stretched first interval can leave the frame count unchanged.
    for (size_t i=1;i<gap.frames.size();++i) {
        gap.frames[i].start+=85;
        gap.frames[i].end+=85;
    }
    REQUIRE(decodedIssue(gap,want.durationMs,job.episode,job.brief)==L"Gap or unexpected duration in decoded video");
    gap=evidence;
    gap.frames[1].start+=50;
    REQUIRE(!decodedIssue(gap,want.durationMs,job.episode,job.brief).empty());
    gap=evidence;gap.frames.back().end-=50;
    REQUIRE(!decodedIssue(gap,want.durationMs,job.episode,job.brief).empty());
    auto clip=probeVideo(file,s,{});
    lab.audioDuration(candidate,clip);
    REQUIRE(clip.sound.size()==1 && clip.sound.front().layout==L"stereo");
    REQUIRE(stereoTone(lab,file,tv?400*job.episode:400,tv?7:3));
    auto tags=lab.metadata(candidate);
    CaptionTiming cues;
    if (!clip.captions.empty()) {
        auto result=analyzeTiming({},readCues(file,s,{},{}),clip);
        cues.push_back(result.cues.at(clip.captions.front().index));
    }
    lab.ff(L"-i "+arg(candidate)+L" -map 0:v:0 -map 0:a:0 -f null -");
    if (tv) {
        auto text=lab.ff(L"-i "+arg(candidate)+L" -map 0:s:0 -c:s srt -f srt -");
        const std::string labels[]{"First","Second","Third"};
        auto label=labels[job.episode-1];
        REQUIRE(orderedCues(text,cues.at(0),want.captions.front().cues,{label}));
        auto extra=text;
        extra.insert(extra.find(label),"Unexpected ");
        REQUIRE(!orderedCues(extra,cues.at(0),want.captions.front().cues,{label}));
        // The fixture is a solid color during this cue. A rendered subtitle
        // would change the luma range of the decoded video frame.
        auto luma=lab.ff(L"-ss 2 -i "+arg(candidate)+L" -frames:v 1 -an -sn -vf "
            L"signalstats,metadata=mode=print:key=lavfi.signalstats.YMIN:file=- -f null -");
        auto minimum=Lab::measurements(luma,"lavfi.signalstats.YMIN=");
        REQUIRE(!minimum.empty() && std::abs(minimum.front()-(job.episode==1?126:job.episode==2?235:210))<=3);
        auto reordered=evidence;
        std::swap(reordered.luma[36],reordered.luma[46]);
        REQUIRE(decodedIssue(reordered,7000,job.episode,job.brief)==L"Wrong episode picture");
        for (auto index:{job.brief?size_t(0):size_t(4),evidence.luma.size()-(job.brief?1:5)}) {
            auto shortened=evidence;
            shortened.luma[index]=126;
            REQUIRE(!decodedIssue(shortened,7000,job.episode,job.brief).empty());
        }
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
        REQUIRE(!outputIssue(want,clip,tags,{{{3000,4000}}},true,true).empty());
        bad=clip;bad.captions.front().preferred=false;
        REQUIRE(!outputIssue(want,bad,tags,cues,true,true).empty());
    }
    REQUIRE(currentVideo(p.source) && fingerprint(input).digest==p.source.digest && currentVideo(file));
    lab.tree.ensure(target.parent_path());
    publish(lab.tree,candidate,target);
    // Attempt a collision using a second disposable file. Neither file may change.
    auto other=work/L"occupied.bin";
    lab.writeNew(other,"collision");
    bool rejected=false;
    try {publish(lab.tree,other,target);} catch (const std::runtime_error&) {rejected=true;}
    REQUIRE(rejected && fs::file_size(other)==9 && fingerprint(target).digest==file.digest);
    std::wcout<<L"Verified "<<job.relative.wstring()<<std::endl;
    // Negative tests consume both completed episodes, never a pending job.
    if (job.episode==2 && job.parts==2) rejectInvalidOutputs(lab,work,target,want);
}
}
int wmain(int argc,wchar_t** argv) try {
    REQUIRE(argc==4);
    Lab lab(argv);
    int failures=0;
    const std::vector<Job> jobs{
        {Case::Pass,L"Sunrise",L"Movie/Sunrise (2020).mp4",320,180},
        {Case::Remux,L"Rain",L"Movie/Rain (2020).mp4",320,180},
        {Case::Pass,L"River",L"Movie/River (2020)/River (2020).mp4",320,180},
        {Case::Remux,L"River",L"Movie/River (2020)/Other/Colorized - River (2020).mp4",320,180},
        {Case::SD,L"Sea",L"Movie/Sea (2020).mp4",320,180},
        {Case::UHD,L"Sky",L"Movie/Sky (2020).mp4",1920,1080},
        {Case::Episode,L"Harbor",L"TV/Harbor (2020)/Season 01/S01e01-First.mkv",320,180,1},
        {Case::Episode,L"Harbor",L"TV/Harbor (2020)/Season 01/S01e02-Second.mkv",320,180,2},
        {Case::Episode,L"Solo",L"TV/Solo (2020)/Season 01/S01e01-First.mkv",320,180,1,1},
        {Case::Episode,L"Brief",L"TV/Brief (2020)/Season 01/S01e01-First.mkv",320,180,1,1,true},
        {Case::Episode,L"Beacon",L"TV/Beacon (2020)/Season 01/S01e01-First.mkv",320,180,1,3},
        {Case::Episode,L"Beacon",L"TV/Beacon (2020)/Season 01/S01e02-Second.mkv",320,180,2,3},
        {Case::Episode,L"Beacon",L"TV/Beacon (2020)/Season 01/S01e03-Third.mkv",320,180,3,3}};
    std::map<Text,std::set<Text>> editions;
    for (auto& job:jobs) if (!job.episode)
        editions[job.title].insert(job.kind==Case::Remux?L"Colorized":L"");
    for (auto& job:jobs) {
        try {exercise(lab,job,editions[job.title].size()>1);}
        catch (const std::exception& e) {++failures;std::cerr<<e.what()<<std::endl;}
    }
    return failures?1:0;
} catch (const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
