#pragma once
#include "BusRouting.h"
#include "Model.h"
#include "DrumOutputs.h"
#include <map>
#include <optional>

namespace hw::mix18 {
using juce::String;

// Deliberately exclude routing, insert state, MIDI and sample data. A/B recall
// should never rebuild a plug-in, disconnect a sidechain or invalidate a freeze.
struct StripFx {
    float low, mid, high, highPass;
    float threshold, ratio, attack, release, makeup;
    float wet, delayMix, feedback, highCut;
    double beats;
    bool pingPong;
    ColourSettings colour;
    SpaceSettings reverb;
    StereoSettings stereo;
    EqSettings eq;
    bool operator==(const StripFx&) const=default;
    static StripFx read(const Track& t) {
        return {t.eqLow,t.eqMid,t.eqHigh,t.highPassHz,
            t.compressorThreshold,t.compressorRatio,t.compressorAttack,t.compressorRelease,t.makeupDb,
            t.space,t.delayMix,t.delayFeedback,t.delayHighCutHz,t.delayBeats,t.delayPingPong,
            t.colourFx,t.reverb,t.stereo,t.parametricEq};
    }
    void put(Track& t) const {
        t.eqLow=low;t.eqMid=mid;t.eqHigh=high;t.highPassHz=highPass;
        t.compressorThreshold=threshold;t.compressorRatio=ratio;t.compressorAttack=attack;
        t.compressorRelease=release;t.makeupDb=makeup;
        t.space=wet;t.delayMix=delayMix;t.delayFeedback=feedback;t.delayHighCutHz=highCut;
        t.delayBeats=beats;t.delayPingPong=pingPong;
        t.colourFx=colour;t.reverb=reverb;t.stereo=stereo;t.parametricEq=eq;
    }
};
struct Channel {
    StripFx fx;
    float gain,pan,send;
    std::array<float,limits21::buses> sends;
    std::array<bool,limits21::buses> pre;
    std::array<bool,limits21::buses> off;
    bool reverbPre,reverbOff,mute,solo,bypass;
    bool operator==(const Channel&) const=default;
    static Channel read(const Track& t){
        return {StripFx::read(t),t.gain,t.pan,t.send,t.busSends,t.sendPre,t.sendMute,t.reverbPre,t.reverbMute,t.mute,t.solo,t.fxBypass};
    }
    void put(Track& t) const {
        fx.put(t);
        t.gain=gain;t.pan=pan;t.send=send;t.busSends=sends;t.sendPre=pre;t.sendMute=off;
        t.reverbPre=reverbPre;t.reverbMute=reverbOff;t.mute=mute;t.solo=solo;t.fxBypass=bypass;
    }
};
struct Master {
    float gain;
    EqSettings eq;
    std::array<float,limits21::buses> levels,pans;
    std::array<bool,limits21::buses> mute,solo;
    std::array<int,limits21::buses> fx;
    static Master read(const Project& p){
        return {p.master.gain,p.masterEq,p.busLevels,p.busPan,p.busMute,p.busSolo,p.busFx};
    }
    void put(Project& p)const{
        p.master.gain=gain;p.masterEq=eq;p.busLevels=levels;p.busPan=pans;
        p.busMute=mute;p.busSolo=solo;p.busFx=fx;
    }
    bool operator==(const Master&)const=default;
};
struct Snapshot {
    Master master;
    std::map<String,Channel> channels;
    std::vector<Channel> buses; // The strips, by position. Level and Pan are in Master.
    static Snapshot read(const Project& p) {
        Snapshot out{Master::read(p),{}};
        drumOut::each(p.tracks,[&](const Track& t){if(!t.reference)out.channels.emplace(t.id,Channel::read(t));});
        for(const auto& t:p.master.channels)out.buses.push_back(Channel::read(t));
        return out;
    }
    struct Diff {int found=0,edits=0;};
    Diff compare(const Project& p)const{
        Diff d;
        drumOut::each(p.tracks,[&](const Track& t){
            if(t.reference)return;
            if(auto it=channels.find(t.id);it!=channels.end()){
                ++d.found;
                d.edits+=Channel::read(t)!=it->second;
            }
        });
        d.edits+=Master::read(p)!=master;
        for(size_t k=0;k<limits21::buses;++k)d.edits+=bus(p,k)!=(k<buses.size()?buses[k]:Channel::read(busOut::make((int)k)));
        return d;
    }
    // Level, Pan, Mute and Solo are compared with the Master.
    Channel bus(const Project& p,size_t k)const{
        auto out=Channel::read(k<p.master.channels.size()?p.master.channels[k]:busOut::make((int)k));
        if(k<buses.size()){out.gain=buses[k].gain;out.pan=buses[k].pan;out.mute=buses[k].mute;out.solo=buses[k].solo;}
        else{out.gain=1;out.pan=0;out.mute=out.solo=false;}
        return out;
    }
    // Sends that would now close a loop, because an output was changed meanwhile, stay as they are.
    void put(Project& p)const {
        drumOut::each(p.tracks,[&](Track& t){
            if(auto it=channels.find(t.id);!t.reference&&it!=channels.end())it->second.put(t);
        });
        master.put(p);
        if(!buses.empty())busOut::strip(p,(int)buses.size()-1);
        for(size_t k=0;k<p.master.channels.size();++k){
            auto& t=p.master.channels[k];
            const auto before=t;
            (k<buses.size()?buses[k]:Channel::read(busOut::make((int)k))).put(t);
            if(!BusRouting(p).valid){t.busSends=before.busSends;t.sendPre=before.sendPre;t.sendMute=before.sendMute;}
        }
        busOut::mirror(p);
        p.busCount=juce::jmax(p.busCount,minimumBusCount22(p));
    }
};

// Relative changes are based on the start of the gesture, so a neighbour
// hitting the top of a fader doesn't lose its headroom on the way back.
struct GroupGesture {
    std::map<String,float> start;
    void begin(const Project& p,const std::set<String>& ids,bool pan){
        start.clear();
        for(const auto& t:p.tracks)
            if(ids.contains(t.id)&&!t.reference)start.emplace(t.id,pan?t.pan:t.gain);
    }
    void apply(Project& p,const String& anchor,bool pan,float value)const {
        auto found=start.find(anchor);
        if(found==start.end())return;
        const float from=found->second;
        for(auto& t:p.tracks)if(!t.reference){
            const auto it=start.find(t.id);
            if(it==start.end())continue;
            const float source=it->second;
            if(pan)t.pan=juce::jlimit(-1.f,1.f,t.id==anchor?value:source+(value-from));
            else if(t.id==anchor)t.gain=value;
            else if(from>0.f)t.gain=juce::jlimit(0.f,1.5f,source*(value/from));
            // A ratio from -inf is undefined. Never turn silent peers up.
        }
    }
};
inline bool verify(){
    Project p;
    p.tracks.resize(3);
    auto& a=p.tracks[0];auto& b=p.tracks[1];auto& ref=p.tracks[2];
    ref.reference=true;
    a.gain=.5f;b.gain=1.f;ref.gain=.2f;
    a.pan=.3f;b.pan=.7f;
    a.delayBeats=1.5;a.delayPingPong=true;a.space=.67f;a.stereo.width=1.4f;
    a.busSends[0]=.37f;a.sendPre[1]=true;
    a.busSends.back()=.17f;a.sendPre.back()=true;p.busFx.back()=2;
    a.makeupDb=3.f;
    auto original=Snapshot::read(p);
    if(original.channels.size()!=2||original.compare(p).edits)return false;
    std::set<String> ids{a.id,b.id,ref.id};
    GroupGesture changes;
    changes.begin(p,ids,false);changes.apply(p,a.id,false,1.f);
    if(b.gain!=1.5f||ref.gain!=.2f)return false;
    changes.apply(p,a.id,false,.25f);
    if(b.gain!=.5f)return false;
    changes.begin(p,ids,true);changes.apply(p,a.id,true,.8f);
    if(b.pan!=1.f||ref.pan!=0)return false;
    changes.apply(p,a.id,true,.3f);
    if(std::abs(b.pan-.7f)>.00001f)return false;
    StripFx::read(a).put(b);
    if(b.space!=a.space||b.delayBeats!=1.5||b.makeupDb!=3||b.busSends[0]!=0||b.gain!=.5f)return false;
    ref.gain=.4f;a.inserts.emplace_back().state="retained";a.bus=3;
    a.busSends[0]=0;a.sendPre[1]=false;a.mute=true;
    a.busSends.back()=0;a.sendPre.back()=false;p.busFx.back()=0;
    p.busLevels[0]=.1f;p.master.gain=.45f;
    auto source=a.id;
    std::swap(a,b);
    if(original.compare(p).edits!=3)return false;
    original.put(p);
    if(b.id!=source||b.gain!=.5f||b.bus!=3||b.inserts[0].state!="retained"||ref.gain!=.4f||
        b.busSends.back()!=.17f||!b.sendPre.back()||p.busFx.back()!=2||
        original.compare(p).edits||p.busLevels[0]!=1.f||p.master.gain!=1.f)return false;
    a.id="another";a.gain=.9f;
    original.put(p);
    return original.compare(p).found==1&&a.gain==.9f;
}
} // namespace hw::mix18
