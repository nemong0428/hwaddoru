#pragma once
#include "Model.h"
#include <HwaddoruGuide.h>

namespace hw::guide {
inline juce::var lesson(){
    static const auto lab=juce::JSON::parse(juce::String::fromUTF8(HwaddoruGuide::lab_json,HwaddoruGuide::lab_jsonSize));
    return lab.isArray()&&lab.size()==1?lab[0]:juce::var{};
}

// Public-domain K.265 theme, simplified upper voice. The lesson and both
// variants share one data file. No automatic playback or filesystem writes.
inline Project exercise(bool completed){
    auto data=lesson();
    auto p=emptyProject();
    p.title=juce::String::fromUTF8(completed?"작은별 · 완성 예시":"작은별 · 내 연습");
    p.bpm=(double)data["bpm"];
    p.beatsPerBar=2;p.denominator=4;p.loopStart=0;p.loopEnd=16;p.loop=false;
    auto& c=p.tracks.front().clips.front();
    c.start=0;c.length=16;
    if(completed){
        const auto pitches=data["pitches"],lengths=data["lengths"];
        double beat=0;
        for(int i=0;i<pitches.size();++i){
            Note n;
            n.start=beat;n.length=(double)lengths[i];n.pitch=(int)pitches[i];n.velocity=.64f;
            c.notes.push_back(n);
            beat+=n.length;
        }
        jassert(beat==c.length);
    }
    p.rebuildTimeline();
    return p;
}
}
