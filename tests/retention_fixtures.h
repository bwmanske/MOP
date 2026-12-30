#pragma once
#include "sandbox_queue.h"

using namespace sandbox;
using namespace sandbox::retention;
namespace sandbox::retention {
struct MediaVerifier {
    static void verify(Lab& lab,Plan& plan,const fs::path& output,bool episode,Text key={}) {
        if (key.empty()) key=episode?L"E02":L"Film";
        REQUIRE(plan.required.count(key) && plan.sources.size()==(episode?1u:2u));
        REQUIRE(plan.produced.empty() || plan.receipt==plan.binding());
        for (auto& source:plan.sources) REQUIRE(fingerprint(source.stage).stamp()==source.stamp);
        auto file=fingerprint(output);
        auto clip=probeVideo(file,lab.settings,{});
        REQUIRE(clip.videos==1 && clip.codec==L"h264" && clip.quality.width==320 && clip.quality.height==180 &&
            clip.sound.size()==1 && clip.sound.front().channels==2 && clip.sound.front().codec==L"aac" &&
            clip.captions.empty() && std::abs(clip.duration-1000)<100);
        lab.ff(L"-i "+arg(output)+L" -map 0:v -map 0:a -f null -");
        REQUIRE(decodedIssue(lab.decode(file,false),1000,0).empty() && stereoTone(lab,file,400,1));
        auto pixels=lab.grid(file);
        REQUIRE(pixels.size()==10*192);
        for (size_t i=0;i<pixels.size();++i)
            REQUIRE(std::abs(int(static_cast<unsigned char>(pixels[i]))-(i%192<64?235:128))<=4);
        REQUIRE(currentVideo(file));
        for (auto& source:plan.sources) REQUIRE(fingerprint(source.stage).stamp()==source.stamp);
        plan.produced.push_back({key,output,file.digest});
        plan.certify();
    }
};
}
namespace {
Text writeSample(Queue& q,const fs::path& path,const std::string& data) {
    q.vault.folders(path,true);
    q.tree.destination(path);
    Handle file{CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr)};
    DWORD n=0;
    REQUIRE(file.h!=INVALID_HANDLE_VALUE && WriteFile(file.h,data.data(),DWORD(data.size()),&n,nullptr) && n==data.size());
    CloseHandle(file.h);file.h=nullptr;
    return fingerprint(path).stamp();
}
Original sample(Queue& q,int id,Text type,Text drive,Text name) {
    auto original=q.root/L"Source"/drive/L"Incoming"/name;
    auto stage=q.root/type;
    if (type==L"TV") stage/=L"North Pier (2020)/Season 01";
    stage/=name;
    if (type==L"Unidentified") stage=original;
    return {id,type,drive,original,stage,writeSample(q,stage,"disposable input "+std::to_string(id))};
}
Original generate(Queue& q,Lab& lab,int id,Text type,Text drive,Text name,Text video,Text sound) {
    auto original=q.root/L"Source"/drive/L"Incoming"/name;
    auto stage=q.root/type;
    if (type==L"TV") stage/=L"North Pier (2020)/Season 01";
    stage/=name;
    q.vault.folders(stage,true);
    q.tree.destination(stage);
    lab.ff(L"-f lavfi -i "+quote(video)+L" -f lavfi -i "+quote(sound)+
        L" -c:v libx264 -preset ultrafast -pix_fmt yuv420p -ac 2 -c:a pcm_s16le "+arg(stage));
    return {id,type,drive,original,stage,fingerprint(stage).stamp()};
}
}
