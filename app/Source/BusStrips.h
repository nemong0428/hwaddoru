#pragma once
#include "DrumOutputs.h"

namespace hw::busOut {
// A bus is a mixer strip like any other. The strips live in Project::master.channels,
// so undo, recovery and plug-in state handling treat them like the channels of a kit.
// The list is only as long as it has to be: an old song has none and keeps its old path.
//
// Level, Pan, Mute, Solo, Output and the old effect stay in the bus arrays of Project.
// A strip only mirrors them for the controls and the curves. Call mirror() after a change.
inline juce::String id(int bus){return "@bus"+juce::String(bus+1);}
inline int index(const juce::String& name) noexcept {
    auto c=name.getCharPointer();
    for(auto wanted:{'@','b','u','s'})if(c.getAndAdvance()!=(juce::juce_wchar)wanted)return -1;
    int n=0,digits=0;
    while(!c.isEmpty()){
        const auto d=c.getAndAdvance();
        if(d<'0'||d>'9'||++digits>2)return -1;
        n=n*10+(int)(d-'0');
    }
    return digits&&n>=1&&n<=limits21::buses?n-1:-1;
}
inline juce::String letter(int bus){return "Bus "+juce::String::charToString((juce::juce_wchar)('A'+bus));}
inline juce::Colour colour(int bus){
    return juce::Colour::fromHSV((float)((bus*5)%16)/16.f,.42f,.86f,1.f);
}
inline Track make(int bus){
    auto t=drumOut::make(letter(bus),colour(bus));
    t.id=id(bus);
    return t;
}
inline const Track* at(const Project& p,int bus){
    return juce::isPositiveAndBelow(bus,(int)p.master.channels.size())?&p.master.channels[(size_t)bus]:nullptr;
}
// The name on the strip. A bus keeps its letter until it is given another name.
inline juce::String name(const Project& p,int bus){
    const auto* t=at(p,bus);
    return t&&t->name.isNotEmpty()?t->name:letter(bus);
}
inline bool named(const Project& p,int bus){return name(p,bus)!=letter(bus);}
// For lists of destinations: "Bus D", or "D · Reverb" once it has a name. The letter keeps
// a return called Reverb apart from the built-in Reverb.
inline juce::String title(const Project& p,int bus){
    return named(p,bus)?letter(bus).getLastCharacters(1)+juce::String::fromUTF8(" · ")+name(p,bus):letter(bus);
}
// Destination numbers as in Track::bus and Project::busOutput. 0 is the Master.
inline juce::String destination(const Project& p,int bus){return bus>0?title(p,bus-1):juce::String("Master");}
inline juce::String allTitles(const Project& p){
    juce::StringArray names;
    for(int k=0;k<p.busCount;++k)names.add(title(p,k));
    return names.joinIntoString("\n");
}
inline void mirror(Project& p){
    for(int k=0;k<(int)p.master.channels.size();++k){
        auto& t=p.master.channels[(size_t)k];
        t.gain=p.busLevels[(size_t)k];t.pan=p.busPan[(size_t)k];
        t.mute=p.busMute[(size_t)k];t.solo=p.busSolo[(size_t)k];
    }
}
inline Track& strip(Project& p,int bus){
    jassert(juce::isPositiveAndBelow(bus,limits21::buses));
    auto& all=p.master.channels;
    if((int)all.size()<=bus){
        all.reserve(limits21::buses); // A pointer to a strip stays valid when others are added.
        while((int)all.size()<=bus)all.push_back(make((int)all.size()));
        mirror(p);
    }
    return all[(size_t)bus];
}
// What a strip can hold. Everything about an arranged track has no meaning here.
inline void normalise(Track& t,int bus){
    auto lanes=std::move(t.automationClips);auto links=std::move(t.fxBindings);
    auto key=t.sidechainId;auto extra=std::move(t.sidechainExtra);
    std::vector<bool> keyed;
    for(const auto& fx:t.inserts)keyed.push_back(fx.sidechain);
    drumOut::normalise(t);
    t.automationClips=std::move(lanes);t.fxBindings=std::move(links);
    t.sidechainId=key;t.sidechainExtra=std::move(extra);
    for(size_t i=0;i<keyed.size();++i)t.inserts[i].sidechain=keyed[i];
    t.id=id(bus);
    if(t.name.isEmpty())t.name=letter(bus);
}
// True while the strip only repeats what the bus arrays already say.
inline bool neutral(const Track& t,int bus){
    return t.name==letter(bus)&&t.colour==colour(bus)&&!t.fxReturn&&t.inserts.empty()&&t.automationClips.empty()&&t.fxBindings.empty()&&
        t.send==0&&!t.reverbPre&&!t.reverbMute&&t.space==0&&t.delayMix==0&&!t.fxBypass&&
        std::all_of(t.busSends.begin(),t.busSends.end(),[](float v){return v==0;})&&
        std::none_of(t.sendPre.begin(),t.sendPre.end(),[](bool v){return v;})&&
        std::none_of(t.sendMute.begin(),t.sendMute.end(),[](bool v){return v;})&&
        t.sidechainId.isEmpty()&&t.sidechainExtra.empty()&&
        t.eqLow==0&&t.eqMid==0&&t.eqHigh==0&&t.highPassHz==0&&t.compressorThreshold==0&&t.makeupDb==0&&
        t.compressorRatio==4&&t.compressorAttack==10&&t.compressorRelease==120&&t.sidechainComp&&!t.sidechainPost&&t.sidechainDb==0&&
        t.delayFeedback==.3f&&t.delayBeats==.5&&t.delayHighCutHz==0&&!t.delayPingPong&&
        t.colourFx==ColourSettings{}&&t.reverb==SpaceSettings{}&&t.stereo==StereoSettings{}&&t.parametricEq==EqSettings{};
}
inline bool used(const Project& p){
    for(size_t k=0;k<p.master.channels.size();++k)if(!neutral(p.master.channels[k],(int)k))return true;
    return false;
}
// The row of a strip in the engine: after all tracks and the channels of all kits.
inline int engineRow(const Project& p,int bus){return (int)p.tracks.size()+drumOut::count(p)+bus;}
// Either no bus has a strip in the engine or all of them do, so that delays can be matched.
// Strips that only repeat the bus arrays stay out of it: the old path does the same.
inline int rows(const Project& p){
    const int n=(int)p.master.channels.size();
    return n?juce::jlimit(n,limits21::buses,p.busCount):0;
}
inline int engineRows(const Project& p){return engineRow(p,rows(p));}
// Solo of a bus is resolved with the routes. A soloed row would silence the tracks.
inline void mirrorRow(Track& t,const Project& p){
    const auto k=(size_t)t.busIndex;
    t.gain=p.busLevels[k];t.pan=p.busPan[k];t.mute=p.busMute[k];t.solo=false;
}
// Engine copy only.
inline void expand(Project& p){
    if(!used(p))p.master.channels.clear();
    const int n=rows(p);
    for(int k=0;k<n;++k){
        Track t=k<(int)p.master.channels.size()?p.master.channels[(size_t)k]:make(k);
        t.busIndex=k;mirrorRow(t,p);
        p.tracks.push_back(std::move(t));
    }
}
// The tracks, pads and buses a strip may listen to.
inline bool keySource(const Project& p,int bus,const juce::String& source){
    if(const int other=index(source);other>=0)return other!=bus&&other<limits21::buses;
    const auto place=drumOut::locate(p,source);
    return place.track>=0&&!p.tracks[(size_t)place.track].reference;
}
}
