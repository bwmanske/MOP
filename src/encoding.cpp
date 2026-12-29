#include "encoding.h"
#include <algorithm>
#include <tuple>

namespace mop {
void EncodePreview::hold(const Text& message) {
    if (message.empty()) return;
    if (!review.empty()) review+=L"\r\n";
    review+=message;
}
namespace {
BOOL CALLBACK collectLanguages(LPWSTR locale,DWORD,LPARAM context) {
    auto& languages=*reinterpret_cast<std::set<Text>*>(context);
    for (auto field:{LOCALE_SISO639LANGNAME,LOCALE_SISO639LANGNAME2}) {
        wchar_t code[8]{};
        if (GetLocaleInfoEx(locale,field,code,8)>1) languages.emplace(code);
    }
    return TRUE;
}
}
bool recognizedLanguage(const Text& value) {
    if (value.size()<2 || value.size()>3 || value==L"und" || value==L"mul" || value==L"zxx" ||
        value.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz")!=Text::npos) return false;
    // Supplement Windows locale codes with common bibliographic aliases.
    static const auto languages=[] {
        std::set<Text> codes{L"en",L"eng",L"jpn",L"fra",L"fre",L"ger",L"dut",L"chi",L"cze",L"gre",
            L"rum",L"wel",L"per",L"ice",L"slo",L"alb",L"arm",L"baq",L"bur",L"geo",L"mac",L"may",L"tib"};
        EnumSystemLocalesEx(collectLanguages,LOCALE_WINDOWS,reinterpret_cast<LPARAM>(&codes),nullptr);
        return codes;
    }();
    return languages.count(value)!=0;
}
namespace {
bool english(const Text& value) { return value==L"eng" || value==L"en"; }
bool year(const Text& value) {
    return value.size()==4 && value.find_first_not_of(L"0123456789")==Text::npos;
}
Text describe(const StreamInfo& t) {
    return L"#"+std::to_wstring(t.index)+L" "+t.language+L" "+t.codec;
}
const StreamInfo* audio(const Clip& clip,const PreviewOptions& opt,EncodePreview& plan) {
    const StreamInfo* best=nullptr;
    auto rank=[&](const StreamInfo& t) {
        int language=t.original?2:1;
        if (!opt.original.empty()) language=t.language==opt.original?2:0;
        if (!recognizedLanguage(t.language)) language=-1;
        if (english(t.language)) language=3;
        bool surround=t.channels==6 && (t.layout.empty() || t.layout.rfind(L"5.1",0)==0);
        int layout=surround?3:t.channels==2?2:1;
        bool lossless=t.codec==L"flac" || t.codec==L"truehd" || t.codec==L"alac" || t.codec.rfind(L"pcm_",0)==0;
        return std::make_tuple(language,layout,lossless,t.bitrate,t.channels);
    };
    std::set<Text> languages;
    for (auto& t:clip.sound) if (!t.excluded) {
        if (!opt.silent && !recognizedLanguage(t.language)) plan.hold(L"Confirm audio language.");
        if (t.channels<=0 || t.index<0) plan.hold(L"Check audio layout and stream index.");
        languages.insert(t.language);
        if (!best || rank(t)>rank(*best)) best=&t;
    }
    if (!best) {
        if (!opt.silent) plan.hold(L"No normal soundtrack. Confirm a silent exception or review audio.");
        plan.audio=L"None";
    } else {
        plan.audio=describe(*best)+L" "+(best->layout.empty()?std::to_wstring(best->channels)+L"ch":best->layout);
        if (best->channels==6 && best->layout.empty()) plan.hold(L"Confirm six-channel layout is 5.1.");
        if (!english(best->language) && !opt.silent &&
            (opt.original.empty()?languages.size()>1 && !best->original:best->language!=opt.original))
            plan.hold(L"Check original production language.");
    }
    return best;
}
void externalTrack(const Proposal& p,bool dialogue,EncodePreview& plan) {
    auto file=fs::path(p.source.path);
    std::vector<Text> matches;
    for (auto suffix:{L".en",L".eng",L".english",L"",L".en.forced",L".eng.forced",L".forced",
                      L".en.sdh",L".eng.sdh",L".en.full",L".eng.full"}) {
        Text label=suffix;
        if (dialogue && label.find(L"forced")!=Text::npos) continue;
        if (!dialogue && (label.find(L"sdh")!=Text::npos || label.find(L"full")!=Text::npos)) continue;
        for (auto ext:{L".srt",L".ass",L".ssa",L".vtt",L".sup",L".sub",L".idx"}) {
            auto sidecar=file.parent_path()/(file.stem().wstring()+suffix+ext);
            auto attrs=GetFileAttributesW(sidecar.c_str());
            if (attrs!=INVALID_FILE_ATTRIBUTES && !(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))
                matches.push_back(sidecar.filename().wstring());
        }
    }
    if (matches.empty()) {
        plan.hold(dialogue?L"Need full English dialogue subtitles.":L"Need English translations for foreign passages.");
        plan.subtitles=L"Required English track missing";
    } else {
        if (matches.size()==1) plan.external=(file.parent_path()/matches.front()).wstring();
        plan.subtitles=matches.size()==1?L"External candidate (default) "+matches.front():L"Choose one external track";
        plan.hold(dialogue?L"Verify external full English dialogue and sync.":L"Verify external forced translations and sync.");
        if (matches.size()>1) for (auto& name:matches) plan.hold(name);
    }
}
bool subtitles(const Proposal& p,const Clip& clip,const PreviewOptions& opt,bool dialogue,EncodePreview& plan) {
    const StreamInfo *standard=nullptr,*sdh=nullptr,*forced=nullptr,*signs=nullptr;
    std::vector<const StreamInfo*> choices;
    for (auto& t:clip.captions) if (!t.excluded) {
        if (!recognizedLanguage(t.language)) plan.hold(L"Review unknown subtitle language.");
        if (!english(t.language)) continue;
        if (t.ambiguous || (t.forced && t.full)) {
            plan.hold(L"Conflicting subtitle labels. Confirm English coverage.");
            continue;
        }
        if (t.index<0 || (!t.full && !t.signs && !t.forced))
            plan.hold(L"Check English subtitle labels and coverage.");
        if (t.forced && !t.full) forced=&t;
        if (t.signs && !t.full) signs=&t;
        if (t.full && !t.forced) {
            auto& slot=t.sdh?sdh:standard;
            if (!slot || (opt.anime && t.signs)) slot=&t;
        }
        choices.push_back(&t);
    }
    auto full=standard?standard:sdh;
    auto primary=dialogue?full:opt.anime?signs:forced;
    // With English anime audio, only Signs and Songs defaults on. A separate
    // forced track remains selectable even when that default is unavailable.
    bool missing=dialogue ? !full : opt.foreign && !primary && !forced;
    if (opt.anime && !dialogue && opt.foreign && !signs && forced)
        plan.hold(L"Confirm forced translation coverage. Anime subtitles default off without Signs and Songs.");
    if (missing) externalTrack(p,dialogue,plan);
    size_t retained=0;
    bool unchanged=true;
    for (auto t:choices) {
        bool keep=t==primary || (opt.anime && (dialogue || t->full || t->signs || t->forced));
        if (!keep || (t->sdh && (!dialogue || standard))) continue;
        if (!plan.subtitles.empty()) plan.subtitles+=L", ";
        plan.subtitles+=describe(*t)+(t->full?L" dialogue":L"")+(t->signs?L" signs/songs":L"")+
            (t->sdh?L" SDH":L"")+(t->forced?L" forced":L"")+(t==primary?L" (default)":L"");
        if (t==primary) plan.defaultCaption=t->index;
        plan.captions.push_back(*t);
        ++retained;
        if ((t==primary)!=t->preferred) unchanged=false;
    }
    return unchanged && !missing && retained==clip.captions.size();
}
void destination(const Proposal& p,const Settings& settings,bool grouped,bool mkv,EncodePreview& plan) {
    auto root=fs::path(settings.values.at(L"Encode"));
    auto name=cleanMediaName(p.seriesName);
    if (root.empty() || name.empty() || !year(p.releaseYear)) {
        plan.hold(L"Check Encode Destination, English title and release year.");return;
    }
    auto base=name+L" ("+p.releaseYear+L")";
    Text ext=mkv?L".mkv":L".mp4";
    fs::path relative;
    if (p.parts) {
        auto title=cleanMediaName(p.episodeName);
        if (title.empty() || !year(p.airYear)) plan.hold(L"Check English episode name and air year.");
        relative=fs::path(L"TV")/base/p.seasonFolder/(p.number+L"-"+title+ext);
        plan.metadata=p.episodeName+L" ("+p.airYear+L") · "+p.seriesName+L" "+p.number;
    } else {
        relative=L"Movie";
        if (grouped) {
            relative/=base;
            if (!p.editionName.empty()) {
                relative/=L"Other";
                base=cleanMediaName(p.editionName)+L" - "+base;
            }
        }
        relative/=base+ext;
        plan.metadata=p.seriesName+L" ("+p.releaseYear+L")";
        if (!p.editionName.empty()) plan.metadata+=L" · Edition "+p.editionName;
    }
    plan.output=(root/relative).wstring();
    if (spelling(relative.wstring())!=relative.wstring())
        plan.hold(L"Confirm accented spelling or review "+spelling(relative.wstring()));
    auto issue=destinationIssue(plan.output);
    if (!issue.empty()) {plan.hold(issue);return;}
    std::error_code ec;
    if (fs::exists(plan.output,ec) || ec) plan.hold(L"Output exists or cannot be checked.");
    auto parent=fs::path(plan.output).parent_path();
    while (!fs::exists(parent,ec) && !ec && parent.has_relative_path()) parent=parent.parent_path();
    if (ec || !fs::is_directory(parent,ec)) {plan.hold(L"Destination unavailable.");return;}
    auto space=fs::space(parent,ec);
    auto reserve=_wtoi64(settings.values.at(L"EncodeGB").c_str())*1024ULL*1024*1024;
    if (ec || space.available<=reserve) plan.hold(L"Check Encode Destination free space and reserve.");
}
}
EncodePreview planEncode(const Proposal& p,const Clip& clip,const Settings& settings,const PreviewOptions& opt,bool grouped) {
    EncodePreview plan;
    if (!settings.on(L"dry")) { plan.hold(L"Dry Run only.");return plan; }
    if (p.parts) {
        plan.timeline=p.parts==1?L"Review intro/outro, cold opening and credit scenes":
            L"Fade "+std::to_wstring(p.interval)+L" to "+std::to_wstring(p.interval+1)+L" · retain 0.5 s black or darkest frame";
        plan.hold(L"Confirm cut points and story continuity before splitting or trimming.");
    } else plan.timeline=L"Whole movie";
    int width=clip.quality.width,height=clip.quality.height;
    if (clip.duration<=0 || clip.videos!=1 || width<=0 || height<=0) {
        plan.hold(L"Check FFprobe, duration, dimensions and video streams. No output selected.");return plan;
    }
    if (clip.burnInHint) plan.hold(L"Review possible burned-in subtitles.");
    auto selected=audio(clip,opt,plan);
    if (selected) plan.sound=*selected;
    bool dialogue=selected && !english(selected->language) && !opt.silent;
    bool unchanged=subtitles(p,clip,opt,dialogue,plan);
    bool mkv=plan.mkv=!plan.subtitles.empty();
    destination(p,settings,grouped,mkv,plan);
    bool small=plan.limit720=opt.cartoon || (height<=720 && width<=1280);
    bool shrink=height>(small?720:1080) || width>(small?1280:1920);
    bool compatible=!selected || selected->codec==L"aac" || selected->codec==L"ac3" ||
        selected->codec==L"eac3" || selected->codec==L"mp3" ||
        (mkv && (selected->codec==L"flac" || selected->codec==L"dts" || selected->codec==L"opus"));
    if (!compatible) plan.hold(L"Audio stream copy unverified for this container. Check the preset audio conversion.");
    bool pixelCopy=clip.pixels.empty() || clip.pixels==L"yuv420p" || clip.pixels==L"yuvj420p";
    if (clip.codec==L"h264" && !pixelCopy) plan.hold(L"Check pixel format and bit depth before copying H.264.");
    bool copy=pixelCopy && compatible && !p.parts && !shrink && clip.codec==L"h264" && clip.level>0 && clip.level<=41;
    plan.encode=!copy;
    auto ext=fs::path(p.source.path).extension().wstring();
    bool wrapperMatches=_wcsicmp(ext.c_str(),mkv?L".mkv":L".mp4")==0 && clip.container==(mkv?L"mkv":L"mp4");
    bool same=wrapperMatches && unchanged &&
        clip.sound.size()==size_t(selected!=nullptr);
    if (clip.codec==L"h264" && clip.level<=0) plan.hold(L"Confirm H.264 level before choosing stream copy.");
    if (clip.codec.empty()) plan.hold(L"Unknown video codec.");
    if (copy) {
        plan.operation=same?L"Pass through":L"Remux";
        if (mkv && plan.subtitles.find(L"mov_text")!=Text::npos) plan.hold(L"Check subtitle conversion for selectable MKV playback.");
        if (!same && toolStatus(settings.values.at(L"FFmpeg"),L"FFmpeg")!=L"Available")
            plan.hold(L"FFmpeg unavailable for remux.");
        if (clip.pixels.empty()) plan.hold(L"Confirm source pixel format before stream copy.");
        plan.preset=L"No video encode";
    } else {
        plan.operation=L"Encode H.264 Level 4.1";
        auto key=Text(small?L"720p":L"1080p")+(mkv?L"-Subs":L"");
        plan.preset=settings.values.at(key);
        if (plan.preset.empty()) {plan.preset=L"Configure "+key;plan.hold(plan.preset+L" in Settings.");}
        if (toolStatus(settings.values.at(L"HandBrakeCLI"),L"HandBrakeCLI")!=L"Available")
            plan.hold(L"HandBrakeCLI unavailable.");
        if (settings.values.at(L"presetFile").empty()) plan.hold(L"Choose an exported preset file in Encoding settings.");
    }
    plan.operation+=shrink?(small?L" · fit 720p":L" · fit 1080p"):L" · preserve "+std::to_wstring(width)+L"×"+std::to_wstring(height);
    if (!mkv) plan.subtitles=L"None";
    else plan.subtitles+=L" · selectable only";
    return plan;
}
}
