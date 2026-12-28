#pragma once
#include "Model.h"
namespace hw::automation {
// Preserve IDs in saved clips and plug-in bindings. Only the menu and lane
// display order put E-P immediately after D.
inline constexpr int displayIndex(int target) noexcept {
    if(target<=busD||target>=count)return target;
    return target>=busE ? busD+1+(target-busE) : target+(busP-busE+1);
}
inline constexpr int menuTarget(int index) noexcept {
    if(index<=busD||index>=count)return index;
    return index<=busD+(busP-busE+1) ? busE+(index-busD-1) : index-(busP-busE+1);
}
inline juce::String parameterKey(juce::AudioProcessorParameter* p) {
    if(auto* hosted=dynamic_cast<juce::HostedAudioProcessorParameter*>(p))return hosted->getParameterID();
    return {};
}
inline int resolve(const FxBinding& link,const juce::AudioProcessor& processor){
    const auto& params=processor.getParameters();
    auto match=[&](int i){
        if(!juce::isPositiveAndBelow(i,params.size()))return false;
        auto* p=params[i];
        if(!p||!p->isAutomatable())return false;
        return link.parameterId.isNotEmpty()?parameterKey(p)==link.parameterId:
            (i==link.parameterIndex&&p->getName(128)==link.name);
    };
    if(match(link.parameterIndex))return link.parameterIndex;
    if(link.parameterId.isNotEmpty())
        for(int j=0;j<params.size();++j)if(match(j))return j;
    return -1;
}
inline int slotOf(const Track& t,int target){
    if(!juce::isPositiveAndBelow(target-count,(int)t.fxBindings.size()))return -1;
    const auto& id=t.fxBindings[target-count].slot;
    for(int i=0;i<(int)t.inserts.size();++i)if(id==t.inserts[i].uid)return i;
    return -1;
}
inline juce::String label(const Track& t,int target){
    if(target<count)return spec(target).name;
    if(!juce::isPositiveAndBelow(target-count,(int)t.fxBindings.size()))return "FX";
    const int slot=slotOf(t,target);
    return (slot<0?juce::String::fromUTF8("미연결"):("FX "+juce::String(slot+1)))+
        juce::String::fromUTF8(" · ")+t.fxBindings[target-count].name;
}
// Replace only the written time interval. Curve fragments keep the same
// tension and boundary values as the original, even across a muted clip.
inline bool writeTake(Track& t, AutomationClip take){
    if(take.points.size()<2 || take.length<1./960.-1.e-9)return false;
    const auto a=take.start,b=a+take.length;
    std::vector<AutomationClip> out;
    out.reserve(t.automationClips.size()+2);
    for(const auto& c:t.automationClips){
        const auto end=c.start+c.length;
        if(c.target!=take.target||end<=a||c.start>=b){out.push_back(c);continue;}
        if(a-c.start>=1./960.)out.push_back(slice(c,0,a-c.start));
        if(end-b>=1./960.)out.push_back(slice(c,b-c.start,c.length));
    }
    out.push_back(std::move(take));
    t.automationClips.swap(out);
    sort(t);
    if(valid(t))return true;
    t.automationClips.swap(out);
    return false;
}
bool verifyWriting();
} // namespace hw::automation
