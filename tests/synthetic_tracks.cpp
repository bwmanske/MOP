// Generated sources only. No settings import, database access or live queue.
#include "synthetic_lab.h"
using namespace synthetic;

namespace {
struct Sound {
    Text language;
    int frequency,channels;
    Text disposition;
    int ac3Kbps=0;
};
struct Subtitle {
    Text title;
    std::string marker;
    bool forced=false;
};
struct Scenario {
    Text title;
    std::vector<Sound> sounds;
    int chosen; // Expected one-based audio index, independent of the planner.
    std::vector<Subtitle> embedded;
    std::vector<int> retained; // Zero-based embedded ordinals, -1 for the external file.
    int preferred; // Output ordinal or -1 for all off.
    bool anime=false,foreign=false,sidecar=false,variable=false;
};
const Subtitle signs{L"Signs and Songs","SIGNS"},dialogue{L"Full Dialogue","DIALOGUE"},
    combined{L"Full Dialogue Signs and Songs","COMBINED"},forced{L"Forced","FORCED",true},
    sdh{L"Full Dialogue SDH","SDH"};
const Sound commentary{L"eng",220,6,L"comment"},description{L"eng",330,6,L"visual_impaired"},
    stereo{L"eng",440,2,L"0"},surround{L"eng",550,6,L"0"},original{L"jpn",660,2,L"original"},
    dub{L"fra",770,2,L"default"};
std::string subtitles(const std::string& marker) {
    return "1\n00:00:01,000 --> 00:00:02,000\n"+marker+" A\n\n2\n00:00:04,000 --> 00:00:05,000\n"+marker+" B\n\n";
}
void generate(Lab& lab,const Scenario& sc,const fs::path& work,const fs::path& input) {
    Text command=L"-f lavfi -i color=white:s=320x180:r="+Text(sc.variable?L"20":L"10")+L":d=6";
    Text maps=L" -map 0:v -c:a aac";
    for (size_t i=0;i<sc.sounds.size();++i) {
        const auto& a=sc.sounds[i];
        auto index=std::to_wstring(i);
        command+=L" -f lavfi -i sine=frequency="+std::to_wstring(a.frequency)+L":sample_rate=48000:duration=6";
        maps+=L" -map "+std::to_wstring(i+1)+L":a -ac:a:"+index+L" "+std::to_wstring(a.channels)+
            L" -metadata:s:a:"+index+L" language="+a.language+L" -disposition:a:"+index+L" "+a.disposition;
        if (a.ac3Kbps) maps+=L" -c:a:"+index+L" ac3 -b:a:"+index+L" "+std::to_wstring(a.ac3Kbps)+L"k";
    }
    for (size_t i=0;i<sc.embedded.size();++i) {
        auto index=std::to_wstring(i);
        auto path=work/(index+L".srt");
        const auto& sub=sc.embedded[i];
        lab.writeNew(path,subtitles(sub.marker));
        command+=L" -i "+arg(path);
        maps+=L" -map "+std::to_wstring(1+sc.sounds.size()+i)+L":s -metadata:s:s:"+index+
            L" language=eng -metadata:s:s:"+index+L" "+quote(L"title="+sub.title)+
            L" -disposition:s:"+index+L" "+(sub.forced?L"forced":i==0?L"default":L"0");
    }
    if (sc.variable) maps+=L" -vf select='gte(t,3)+not(mod(n,2))' -fps_mode vfr";
    lab.tree.destination(input);
    lab.ff(command+maps+L" -c:v mpeg4 -q:v 3 -c:s srt "+arg(input));
}

bool expectedCadence(const DecodedOutput& data) {
    // Three seconds at 10 fps followed by three seconds at 20 fps.
    if (data.frames.size()!=90) return false;
    auto origin=data.frames[0].start;
    if (std::abs(origin)>100) return false;
    for (int i=0;i<90;++i) {
        auto target=i<30?100*i:3000+50*(i-30);
        const auto& frame=data.frames[i];
        if (std::abs(frame.start-origin-target)>3 || frame.end<=frame.start) return false;
    }
    return std::abs(data.frames.back().end-origin-6000)<=5;
}
bool correctTone(Lab& lab,const fs::path& file,int hz) {
    auto result=lab.ff(L"-ss 1 -t 4 -i "+arg(file)+L" -vn -sn -af "
        L"aformat=channel_layouts=mono,aresample=48000,asetnsamples=n=48000:p=0,"
        L"astats=metadata=1:reset=1,ametadata=mode=print:key=lavfi.astats.1.Zero_crossings:file=- -f null -");
    auto counts=Lab::measurements(result,"lavfi.astats.1.Zero_crossings=");
    return counts.size()==4 && std::all_of(counts.begin(),counts.end(),
        [hz](double n){return std::abs(n-2*hz)<=20;});
}
// Compare complete, ordered SRT records from the generated single-line
// fixtures. Each marker must belong to its own independently probed interval.
bool matchesCues(const std::string& text,const std::vector<Cue>& packets,const std::string& marker) {
    if (packets.size()!=2) return false;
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
    for (int i=0;i<2;++i) {
        if (!next() || line!=std::to_string(i+1) || !next() || line.size()!=29 ||
            line.compare(12,5," --> ")!=0) return false;
        auto start=timestamp(line.substr(0,12)),end=timestamp(line.substr(17));
        auto expected=1000+3000*i;
        if (std::abs(start-expected)>100 || std::abs(end-expected-1000)>100 ||
            std::abs(start-packets[i].start)>100 || std::abs(end-packets[i].end)>100 ||
            std::abs(packets[i].start-expected)>100 || std::abs(packets[i].end-expected-1000)>100)
            return false;
        if (!next() || line!=marker+(i?" B":" A") || !next() || !line.empty()) return false;
    }
    return !next();
}
bool knownExternal(Lab& lab,const Proposal& p,const EncodePreview& plan,const Copy& saved,bool foreign) {
    Text required=foreign?L"Verify external forced translations and sync.":L"Verify external full English dialogue and sync.";
    if (plan.external.empty() || plan.external!=saved.path || plan.review!=required ||
        fingerprint(plan.external).digest!=saved.digest) return false;
    auto data=readCues(p.source,lab.settings,plan.external,{});
    auto cues=analyzeTiming({},data,Clip{});
    auto text=lab.ff(L"-protocol_whitelist file -format_whitelist srt,webvtt -i "+
        quote(plan.external)+L" -map 0:s:0 -c:s srt -f srt -");
    return matchesCues(text,cues.cues[0],"EXTERNAL");
}

void checkSidecarFailures(Lab& lab,const Proposal& p,const Clip& clip,const PreviewOptions& options,
                          Timing& timing,const Text& profile) {
    auto& s=lab.settings;
    auto missing=planEncode(p,clip,s,options,false);
    REQUIRE(missing.external.empty() && missing.review.find(L"Need ")!=Text::npos);
    auto file=fs::path(p.source.path).replace_extension(L".en.srt");
    lab.writeNew(file,"1\n00:00:08,000 --> 00:00:10,000\nToo late\n\n");
    auto late=planEncode(p,clip,s,options,false);
    validatePreview(p,clip,s,profile,timing,late,{});
    REQUIRE(late.external==file.wstring() && late.review.find(L"out-of-range")!=Text::npos);
    REQUIRE(!knownExternal(lab,p,late,fingerprint(file),false));
    auto second=fs::path(p.source.path).replace_extension(L".eng.srt");
    lab.writeNew(second,subtitles("OTHER"));
    auto ambiguous=planEncode(p,clip,s,options,false);
    REQUIRE(ambiguous.external.empty() && ambiguous.subtitles.find(L"Choose one")!=Text::npos);
    REQUIRE(!knownExternal(lab,p,ambiguous,fingerprint(second),false));
}

void rejectMalformedSubtitles(Lab& lab,const fs::path& work,const fs::path& output,const OutputExpectation& want) {
    auto srt=work/L"swapped.srt";
    lab.writeNew(srt,"1\n00:00:01,000 --> 00:00:02,000\nSDH B\n\n2\n00:00:04,000 --> 00:00:05,000\nSDH A\n\n");
    for (bool swapped:{false,true}) {
        auto candidate=work/(swapped?L"swapped.mkv":L"missing-flag.mkv");
        lab.tree.destination(candidate);
        Text inputs=L"-i "+arg(output);
        if (swapped) inputs+=L" -i "+arg(srt);
        lab.ff(inputs+L" -map 0:v -map 0:a -map "+(swapped?L"1:s":L"0:s")+
            L" -c copy -metadata:s:s:0 language=eng -metadata:s:s:0 "+quote(L"title=Full Dialogue SDH")+
            L" -disposition:s:0 "+(swapped?L"default+hearing_impaired":L"default")+L" "+arg(candidate));
        auto file=fingerprint(candidate);
        auto clip=probeVideo(file,lab.settings,{});
        lab.audioDuration(candidate,clip);
        REQUIRE(clip.captions.size()==1 && clip.captions[0].sdh);
        REQUIRE(clip.captions[0].hearingImpairedDisposition==swapped);
        auto timing=analyzeTiming({},readCues(file,lab.settings,{},{}),clip);
        auto& packets=timing.cues.at(clip.captions[0].index);
        auto text=lab.ff(L"-i "+arg(candidate)+L" -map 0:s:0 -c:s srt -f srt -");
        auto issue=outputIssue(want,clip,lab.metadata(candidate),{packets},true,true);
        if (swapped) {
            REQUIRE(issue.empty() && !matchesCues(text,packets,"SDH"));
        } else {
            REQUIRE(matchesCues(text,packets,"SDH"));
            REQUIRE(issue==L"Unexpected subtitle format, language or disposition");
        }
    }
    std::cout<<"Rejected reversed cues and missing hearing-impaired disposition\n";
}

void exerciseTracks(Lab& lab,const Scenario& sc) {
    auto& s=lab.settings;
    auto work=lab.root/L"Work"/sc.title;
    lab.tree.ensure(work);
    auto input=lab.root/L"Inputs"/(sc.title+L".mkv");
    generate(lab,sc,work,input);
    Proposal p;
    p.seriesName=sc.title;p.releaseYear=L"2020";p.source=fingerprint(input);
    PreviewOptions options;
    options.original=L"jpn";options.anime=sc.anime;options.foreign=sc.foreign;
    const auto& sound=sc.sounds.at(sc.chosen-1);
    bool mkv=!sc.retained.empty();
    bool useExternal=std::find(sc.retained.begin(),sc.retained.end(),-1)!=sc.retained.end();
    lab.preset(work,mkv?L"TracksSubs":L"Tracks",false,mkv,sc.variable);
    auto profile=readProfiles(s);
    auto clip=probeVideo(p.source,s,{});
    REQUIRE(clip.sound.size()==sc.sounds.size() && clip.captions.size()==sc.embedded.size());
    for (size_t i=0;i<clip.sound.size();++i) lab.audioDuration(input,clip,i);
    auto timing=analyzeTiming({},sc.embedded.empty()?std::string{}:readCues(p.source,s,{},{}),clip);
    if (sc.variable) REQUIRE(expectedCadence(lab.decode(p.source,false)));
    if (sc.title==L"Missing") {
        checkSidecarFailures(lab,p,clip,options,timing,profile);
        REQUIRE(currentVideo(p.source) && fingerprint(input).digest==p.source.digest);
        std::cout<<"Held missing, out-of-range and ambiguous external subtitles\n";
        return;
    }
    bool web=sc.title==L"Foreign";
    bool shifted=sc.title==L"Shifted";
    auto sidecar=lab.root/L"Inputs"/(sc.title+(web?L".eng.full.vtt":sc.foreign?L".eng.forced.srt":L".eng.full.srt"));
    Copy saved;
    if (sc.sidecar) {
        lab.writeNew(sidecar,shifted?"1\n00:00:02,000 --> 00:00:03,000\nEXTERNAL A\n\n"
            "2\n00:00:04,000 --> 00:00:05,000\nEXTERNAL B\n\n":web?"WEBVTT\n\n00:00:01.000 --> 00:00:02.000\nEXTERNAL A\n\n"
            "00:00:04.000 --> 00:00:05.000\nEXTERNAL B\n\n":subtitles("EXTERNAL"));
        saved=fingerprint(sidecar);
    }
    auto plan=planEncode(p,clip,s,options,false);
    validatePreview(p,clip,s,profile,timing,plan,{});
    if (sound.ac3Kbps) REQUIRE(plan.sound.bitrate==sound.ac3Kbps*1000);
    REQUIRE(plan.sound.index==sc.chosen && plan.sound.channels==sound.channels && plan.sound.language==sound.language);
    REQUIRE(plan.encode && plan.mkv==mkv && !plan.estimateIncomplete && plan.intervalKnown);
    REQUIRE(plan.captions.size()+size_t(useExternal)==sc.retained.size());
    REQUIRE(plan.external==(useExternal?sidecar.wstring():Text{}));
    // Resolve only a known generated sidecar with independently verified cues.
    if (useExternal) {
        bool accepted=knownExternal(lab,p,plan,saved,sc.foreign);
        if (shifted) {
            REQUIRE(plan.checks.find(L"2 cues within bounds")!=Text::npos && !accepted);
            REQUIRE(!fs::exists(work/L"selected.mkv") && !fs::exists(work/L"encode.mkv") &&
                !fs::exists(work/L"candidate.mkv") && !fs::exists(plan.output));
            REQUIRE(fingerprint(input).digest==p.source.digest && fingerprint(sidecar).digest==saved.digest);
            std::cout<<"Held shifted in-range sidecar before encoding\n";
            return;
        }
        REQUIRE(accepted);
    } else REQUIRE(plan.review.empty());
    auto target=lab.root/L"Verified"/L"Movie"/(sc.title+(mkv?L" (2020).mkv":L" (2020).mp4"));
    REQUIRE(fs::path(plan.output)==target && currentVideo(p.source));
    REQUIRE(fs::space(work).available>std::stoull(s.values.at(L"EncodeGB"))*1024*1024*1024+4*plan.estimate);

    // Select by absolute FFprobe index first. HandBrake receives exactly one
    // audio stream so its preset controls codec and mixdown without -a overrides.
    auto selected=work/L"selected.mkv";
    lab.tree.destination(selected);
    lab.ff(L"-i "+arg(input)+L" -map 0:v:0 -map 0:"+std::to_wstring(plan.sound.index)+
        L" -c copy -disposition:a:0 default "+arg(selected));
    REQUIRE(correctTone(lab,selected,sound.frequency));
    auto encoded=work/(mkv?L"encode.mkv":L"encode.mp4");
    lab.tree.destination(encoded);
    lab.run(L"HandBrakeCLI",L"--preset-import-file "+quote(s.values.at(L"presetFile"))+L" -Z "+quote(plan.preset)+
        L" -i "+arg(selected)+L" -o "+arg(encoded)+L" -s none --subtitle-burned=none --disable-hw-decoding --no-markers");
    auto raw=probeVideo(fingerprint(encoded),s,{});
    REQUIRE(raw.sound.size()==1 && raw.sound.front().codec==L"aac" && raw.sound.front().channels==2);
    REQUIRE(raw.sound.front().language==plan.sound.language);
    REQUIRE(raw.captions.empty() && correctTone(lab,encoded,sound.frequency));

    auto output=work/(mkv?L"candidate.mkv":L"candidate.mp4");
    Text mux=L"-i "+arg(encoded);
    if (!plan.captions.empty()) mux+=L" -i "+arg(input);
    const int externalInput=plan.captions.empty()?1:2;
    if (useExternal) {
        REQUIRE(fingerprint(sidecar).digest==saved.digest);
        mux+=L" -i "+quote(plan.external);
    }
    mux+=L" -map 0:v:0 -map 0:a:0 -map_metadata -1 -map_chapters -1 -c copy -disposition:a:0 default";
    mux+=L" -metadata:s:a:0 language="+plan.sound.language;
    if (web) mux+=L" -c:s srt";
    OutputExpectation want;
    want.durationMs=6000;want.encoded=true;want.container=mkv?L"mkv":L"mp4";
    want.width=320;want.height=180;want.channels=2;want.language=sound.language;
    want.tags={{L"title",sc.title},{L"date",p.releaseYear},{L"comment",L"Source="+input.filename().wstring()+
        L"; Original=320x180; Status=Encoded; Date="+date()+L"; Preset="+plan.preset}};
    for (auto& [key,value]:want.tags) mux+=L" -metadata "+quote(key+L"="+value);
    size_t embeddedIndex=0;
    int defaults=0;
    for (size_t i=0;i<sc.retained.size();++i) {
        auto ordinal=sc.retained[i];
        auto idx=std::to_wstring(i);
        bool external=ordinal<0;
        const auto* track=external?nullptr:&plan.captions.at(embeddedIndex++);
        int source=external?0:track->index;
        REQUIRE(external || source==int(sc.sounds.size())+1+ordinal);
        bool preferred=external || (!useExternal && plan.defaultCaption==source);
        defaults+=int(preferred);
        bool force=external?options.foreign:track->forced;
        Text disposition=preferred?(force?L"default+forced":L"default"):(force?L"forced":L"0");
        if (track && track->sdh) disposition+=L"+hearing_impaired";
        Text title=external?(force?L"Forced":L"Full Dialogue"):sc.embedded.at(ordinal).title;
        mux+=L" -map "+std::to_wstring(external?externalInput:1)+L":"+std::to_wstring(source)+L" -metadata:s:s:"+idx+L" language=eng -metadata:s:s:"+idx+
            L" "+quote(L"title="+title)+L" -disposition:s:"+idx+L" "+disposition;
        want.captions.push_back({int(i)==sc.preferred,ordinal<0?sc.foreign:sc.embedded.at(ordinal).forced,
            {{1000,2000},{4000,5000}},ordinal>=0 && sc.embedded.at(ordinal).marker=="SDH"});
    }
    REQUIRE(embeddedIndex==plan.captions.size() && defaults==int(sc.preferred>=0));
    lab.tree.destination(output);
    lab.ff(mux+L" "+arg(output));
    auto file=fingerprint(output);
    auto result=probeVideo(file,s,{});
    lab.audioDuration(output,result);
    REQUIRE(correctTone(lab,output,sound.frequency));
    REQUIRE(!correctTone(lab,output,sc.sounds.front().frequency));
    auto decoded=lab.decode(file,false);
    if (sc.variable) {
        REQUIRE(expectedCadence(decoded));
        auto bad=decoded;
        bad.frames[44].start+=25;
        REQUIRE(!expectedCadence(bad));
        bad.frames.pop_back();
        REQUIRE(!expectedCadence(bad));
    } else REQUIRE(decodedIssue(decoded,6000,0).empty());
    lab.ff(L"-i "+arg(output)+L" -map 0:v:0 -map 0:a:0 -f null -");
    auto minima=Lab::measurements(lab.ff(L"-i "+arg(output)+L" -an -sn -vf "
        L"signalstats,metadata=mode=print:key=lavfi.signalstats.YMIN:file=- -f null -"),"lavfi.signalstats.YMIN=");
    REQUIRE(minima.size()==decoded.frames.size());
    for (auto level:minima) REQUIRE(std::abs(level-235)<=3);
    auto cues=analyzeTiming({},mkv?readCues(file,s,{},{}):std::string{},result);
    CaptionTiming times;
    REQUIRE(result.captions.size()==sc.retained.size());
    for (size_t i=0;i<result.captions.size();++i) {
        auto ordinal=sc.retained[i];
        std::string marker=ordinal<0?"EXTERNAL":sc.embedded.at(ordinal).marker;
        if (ordinal>=0) REQUIRE(result.captions[i].sdh==(sc.embedded.at(ordinal).marker=="SDH"));
        auto text=lab.ff(L"-i "+arg(output)+L" -map 0:s:"+std::to_wstring(i)+L" -c:s srt -f srt -");
        times.push_back(cues.cues.at(result.captions[i].index));
        REQUIRE(matchesCues(text,times.back(),marker));
    }
    REQUIRE(lab.packets(encoded)==lab.packets(output));
    auto tags=lab.metadata(output);
    auto issue=outputIssue(want,result,tags,times,true,true);
    if (!issue.empty()) std::wcerr<<issue<<std::endl;
    REQUIRE(issue.empty());
    if (sc.title==L"Accessible") rejectMalformedSubtitles(lab,work,output,want);
    if (mkv) {
        auto wrong=result;
        wrong.captions.front().preferred=!wrong.captions.front().preferred;
        REQUIRE(!outputIssue(want,wrong,tags,times,true,true).empty());
        times.front().front().start+=500;
        REQUIRE(!outputIssue(want,result,tags,times,true,true).empty());
    }
    REQUIRE(currentVideo(p.source) && fingerprint(input).digest==p.source.digest);
    if (sc.sidecar) REQUIRE(fingerprint(sidecar).digest==saved.digest);
    REQUIRE(currentVideo(file));
    lab.tree.ensure(target.parent_path());
    publish(lab.tree,output,target);
    REQUIRE(fingerprint(target).digest==file.digest);
    std::wcout<<L"Verified "<<target.filename().wstring()<<std::endl;
}
}

int wmain(int argc,wchar_t** argv) try {
    REQUIRE(argc==4);
    Lab lab(argv);
    int failures=0;
    for (const auto& sc:std::vector<Scenario>{
        {L"Surround",{commentary,description,original,stereo,surround},5,{dialogue},{},-1},
        {L"Quality",{{L"eng",320,2,L"default",192},{L"eng",640,2,L"0",384}},2,{}, {},-1},
        {L"Foreign",{dub,commentary,original},3,{}, {-1},0,false,false,true},
        {L"Variable",{description,stereo},2,{}, {-1},0,false,true,true,true},
        {L"Embedded",{description,stereo},2,{dialogue,forced},{1},0,false,true,true},
        {L"Signs",{original,stereo},2,{dialogue,signs,combined,sdh},{0,1,2},1,true},
        {L"Quiet",{original,stereo},2,{dialogue,combined},{0,1},-1,true},
        {L"Original",{dub,original},2,{signs,dialogue,combined,sdh},{0,1,2},2,true},
        {L"Fallback",{dub,original},2,{signs,dialogue},{0,1},1,true},
        {L"Accessible",{dub,original},2,{sdh},{0},0,true},
        {L"Mixed",{dub,original},2,{signs},{0,-1},1,true,false,true},
        {L"Shifted",{dub,original},2,{}, {-1},0,false,false,true},
        {L"Missing",{dub,original},2,{}, {-1},0}}) {
        try {exerciseTracks(lab,sc);}
        catch (const std::exception& e) {++failures;std::wcerr<<sc.title<<L": "<<e.what()<<std::endl;}
    }
    return failures?1:0;
} catch (const std::exception& e) {std::cerr<<e.what();return 1;}
