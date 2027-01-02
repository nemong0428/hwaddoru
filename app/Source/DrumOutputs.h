#pragma once
#include "Model.h"

namespace hw::drumOut {
// A kit owns its mixer channels. They are never rows of the Playlist: the engine
// appends them to its own copy of the track list, after all the real tracks.
constexpr int perKit=32;

inline bool kit(const Track& t){return t.instrument=="drumsampler";}
inline int count(const Project& p){
    int n=0;
    for(const auto& t:p.tracks)n+=(int)t.channels.size();
    return n;
}
inline bool room(const Project& p,const Track& t,int extra=1){
    return (int)t.channels.size()+extra<=perKit&&(int)p.tracks.size()+count(p)+extra<=limits21::tracks;
}
inline int find(const Track& t,const juce::String& id){
    if(id.isNotEmpty())for(size_t i=0;i<t.channels.size();++i)if(t.channels[i].id==id)return (int)i;
    return -1;
}
inline bool sameChannels(const Track& a,const Track& b){
    return std::equal(a.channels.begin(),a.channels.end(),b.channels.begin(),b.channels.end(),
                      [](const auto& x,const auto& y){return x.id==y.id;});
}
// The row of a channel in the engine, for meters, scopes and plug-in windows.
inline int engineIndex(const Project& p,int track,int channel){
    // The channels of the Master are the strips of the buses. They follow those of the kits.
    if(channel<0||track>=(int)p.tracks.size())return track;
    int n=(int)p.tracks.size();
    if(track<0)track=n;
    for(int i=0;i<track;++i)n+=(int)p.tracks[(size_t)i].channels.size();
    return n+channel;
}
struct Place {int track=-1,channel=-1;};
inline Place locate(const Project& p,const juce::String& id){
    if(id.isNotEmpty())for(size_t i=0;i<p.tracks.size();++i){
        if(p.tracks[i].id==id)return {(int)i,-1};
        if(const int n=find(p.tracks[i],id);n>=0)return {(int)i,n};
    }
    return {};
}
inline Track make(const juce::String& name,juce::Colour colour){
    Track c;
    c.instrument="audio";c.name=name;c.colour=colour;
    c.gain=1;c.pan=0;c.space=0;
    return c;
}
// Fields that belong to an arranged track have no meaning in a kit channel.
inline void normalise(Track& c){
    c.instrument="audio";c.clips.clear();c.audioClips.clear();c.channels.clear();c.drumPads.clear();
    c.automationClips.clear();c.fxBindings.clear();c.layers.clear();c.tone={};c.grid={};
    c.pluginXml.clear();c.pluginState.clear();c.samplePatch.clear();
    c.frozenFile.clear();c.freezeStamp.clear();c.folder.clear();
    c.sidechainId.clear();c.sidechainExtra.clear();c.outputSourceId.clear();c.outputPair=0;
    c.bus=0;c.sendsOnly=false;c.reference=false;
    for(auto& fx:c.inserts)fx.sidechain=false;
}
// Pads that lost their channel return to the kit output. Nothing goes silent.
inline int validate(Track& t){
    int lost=0;
    if(!kit(t)){lost=(int)t.channels.size();t.channels.clear();}
    for(auto& [key,pad]:t.drumPads)if(pad.output.isNotEmpty()&&find(t,pad.output)<0){pad.output.clear();++lost;}
    return lost;
}
// Every strip of the mixer: a track, then its channels.
template<class Tracks,class Visit> void each(Tracks& tracks,Visit&& visit){
    for(auto& t:tracks){visit(t);for(auto& c:t.channels)visit(c);}
}
// A copy of a kit must not feed, or be keyed by, the channels of the original.
inline void renew(Track& t){
    std::map<juce::String,juce::String> ids;
    for(auto& c:t.channels){const auto old=c.id;c.id=juce::Uuid().toString();ids[old]=c.id;}
    for(auto& [key,pad]:t.drumPads)if(auto it=ids.find(pad.output);it!=ids.end())pad.output=it->second;else pad.output.clear();
    if(auto it=ids.find(t.sidechainId);it!=ids.end())t.sidechainId=it->second;
    for(auto& id:t.sidechainExtra)if(auto it=ids.find(id);it!=ids.end())id=it->second;
}
inline std::vector<int> padsOf(const Track& t,const juce::String& id){
    std::vector<int> keys;
    for(const auto& [key,pad]:t.drumPads)if(pad.output==id)keys.push_back(key);
    return keys;
}
inline juce::StringArray listeners(const Project& p,const juce::String& id){
    juce::StringArray names;
    for(const auto& t:p.tracks)
        if(t.sidechainId==id||std::find(t.sidechainExtra.begin(),t.sidechainExtra.end(),id)!=t.sidechainExtra.end())names.add(t.name);
    return names;
}
// Pads return to the kit output, and keys that listened to the channel are released.
inline void remove(Project& p,Track& t,int channel){
    if(!juce::isPositiveAndBelow(channel,(int)t.channels.size()))return;
    t.channels.erase(t.channels.begin()+channel);
    validate(t);
    p.validateSidechains();
}
// Files of ‘드럼 개별 채널’. The last file of a kit holds the pads that stay in its sum.
struct Stem {int track=-1,channel=-1;};
inline std::vector<Stem> stems(const Project& p){
    std::vector<Stem> out;
    for(int i=0;i<(int)p.tracks.size();++i){
        const auto& t=p.tracks[(size_t)i];
        if(t.reference||t.channels.empty())continue;
        for(int k=0;k<(int)t.channels.size();++k)if(!padsOf(t,t.channels[(size_t)k].id).empty())out.push_back({i,k});
        if(!t.layers.empty()||std::any_of(t.drumPads.begin(),t.drumPads.end(),
            [](const auto& pad){return pad.second.output.isEmpty()&&pad.second.file.isNotEmpty();}))out.push_back({i,-1});
    }
    return out;
}
// The mix that plays one of them: after the channel, before everything the kit adds.
inline Project stemMix(Project p,const Stem& stem){
    p.panLaw=0;p.protectOutput=false;p.listenReference=false;
    for(int i=0;i<(int)p.tracks.size();++i){
        auto& t=p.tracks[(size_t)i];
        t.solo=i==stem.track;
        for(auto& c:t.channels)c.solo=false;
    }
    auto& t=p.tracks[(size_t)stem.track];
    auto dry=[](Track& s){s.send=0;s.busSends.fill(0);s.sendsOnly=false;s.bus=0;};
    dry(t);
    t.mute=false;t.fxBypass=true;t.gain=1;t.pan=0;t.automationClips.clear();
    if(stem.channel>=0){t.tone={};for(auto& l:t.layers)l.mix.mute=true;}
    else {t.tone.brightness=t.tone.texture=0;t.tone.main={};}
    for(int k=0;k<(int)t.channels.size();++k){
        auto& c=t.channels[(size_t)k];
        dry(c);c.solo=k==stem.channel;c.mute=!c.solo; // Solo also silences the kit output.
    }
    return p;
}
// Engine copy only.
inline void expand(Project& p){
    const auto rows=p.tracks.size();
    for(size_t i=0;i<rows;++i)for(size_t k=0;k<p.tracks[i].channels.size();++k){
        Track c=p.tracks[i].channels[k];
        c.kitParent=(int)i;c.kitPair=(int)k+1;c.reference=p.tracks[i].reference;
        p.tracks.push_back(std::move(c));
    }
}
}
