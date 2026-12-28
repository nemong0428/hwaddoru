#pragma once
#include "Model.h"
namespace hw::loudness23 {
struct Suggestion {
    float gain=0,change=0;
    bool byPeak=false,byFader=false,valid=false;
};
inline Suggestion target(float gain,float integrated,float peak,float goal,float ceiling){
    if(!std::isfinite(integrated)||!std::isfinite(peak)||peak<=0||!std::isfinite(goal)||!std::isfinite(ceiling)||
       !std::isfinite(gain)||gain<=0||gain>1.5f||goal< -36||goal> -5||ceiling>0||ceiling< -12)return {};
    const float need=goal-integrated,room=ceiling-juce::Decibels::gainToDecibels(peak,-160.f);
    const float limit=juce::Decibels::gainToDecibels(1.5f/gain);
    const float next=juce::jmin(need,room,limit);
    auto fader=juce::jmin(1.5f,gain*juce::Decibels::decibelsToGain(next,-180.f));
    return {fader,next,room<need&&room<=limit,limit<need&&limit<room,fader>0&&std::isfinite(fader)};
}
inline bool automated(const Track& master){
    return master.touchTarget==automation::level||std::any_of(master.automationClips.begin(),master.automationClips.end(),
        [](const auto& c){return !c.muted&&c.target==automation::level&&!c.points.empty();});
}
}
