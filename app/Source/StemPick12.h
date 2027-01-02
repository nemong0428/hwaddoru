#pragma once
#include "BusEdit12.h"
#include "BusRouting.h"
#include "DrumOutputs.h"
#include "SignalPath12.h"
#include <set>

// The files a stem export can write, with what each contains and where it is taken.
namespace hw::stem12 {
using juce::String;
struct Item {
    enum Kind {final,tap,pad} kind=final;
    int output=0;       // For AudioEngine::setStemOutput. A pad uses `part` instead.
    drumOut::Stem part;
    String name,fx,place;
    BusRouting::Mask into=0; // The buses that carry this sound on.
    bool direct=false;       // It also is in the Direct file.
    String key()const{return kind==pad?"pad "+String(part.track)+" "+String(part.channel):String(output);}
};
inline String ko(const char* s){return String::fromUTF8(s);}
// Direct (0), the buses and the reverb that a track, a pad or another bus puts sound into.
using Routes=std::array<bool,BusRouting::reverbStem+1>;
inline void collect(const Track& t,int main,Routes& routes){
    if(main>=0)routes[(size_t)juce::jlimit(0,limits21::buses,main)]=true;
    for(int k=0;k<limits21::buses;++k)if(!t.sendMute[(size_t)k]&&BusRouting::sending(t,k))routes[(size_t)k+1]=true;
    if(t.reverbMute)return;
    if(t.send>0)routes[BusRouting::reverbStem]=true;
    for(const auto& c:t.automationClips)if(!c.muted&&!c.points.empty()&&c.target==automation::send)routes[BusRouting::reverbStem]=true;
}
inline Routes reached(const Project& p){
    Routes routes{};
    for(const auto& t:p.tracks)if(!t.reference){
        collect(t,t.sendsOnly?-1:t.bus,routes);
        for(const auto& c:t.channels)collect(c,-1,routes); // Its Output is the kit.
    }
    const BusRouting routing(p);
    for(const int k:routing.order)if(routes[(size_t)k+1])if(const auto* strip=busOut::at(p,k))
        collect(*strip,p.busOutput[(size_t)k]?p.busOutput[(size_t)k]:-1,routes);
    // Without a strip a bus only has its Output.
    for(const int k:routing.order)if(routes[(size_t)k+1]&&p.busOutput[(size_t)k])routes[(size_t)p.busOutput[(size_t)k]]=true;
    return routes;
}
// The separate ways into the Master. Their files add up to the mix before the Master.
inline std::vector<int> finals(const Project& p){
    const auto routes=reached(p);
    std::vector<int> out;
    for(int k=0;k<=BusRouting::reverbStem;++k)
        if(routes[(size_t)k]&&(k<1||k>limits21::buses||!p.busOutput[(size_t)k-1]))out.push_back(k);
    return out;
}
inline String label(const Project& p,int output){
    return output==0?String("Direct"):output==BusRouting::reverbStem?String("Reverb"):busOut::name(p,output-1);
}
inline String fxNames(const Track& t){
    juce::StringArray names;
    if(t.fxBypass)return ko("FX 없음");
    if(t.eqLow!=0||t.eqMid!=0||t.eqHigh!=0||t.highPassHz>0||(!t.parametricEq.bypass&&!(t.parametricEq==EqSettings{})))names.add("EQ");
    if(t.compressorThreshold<0)names.add("Comp");
    if(t.colourFx.active())names.add("Sound FX");
    if(t.delayMix>0)names.add("Delay");
    if(t.space>0)names.add("Space");
    for(const auto& fx:t.inserts)if(!fx.bypass&&fx.xml.isNotEmpty()){
        juce::PluginDescription d;
        if(auto xml=juce::parseXML(fx.xml);xml&&d.loadFromXml(*xml)&&d.name.isNotEmpty())names.add(d.name);
        else names.add("Insert");
    }
    return names.isEmpty()?ko("FX 없음"):names.joinIntoString(", ");
}
inline std::vector<Item> items(const Project& p){
    std::vector<Item> out;
    const auto routes=reached(p);
    const BusRouting routing(p);
    static constexpr const char* modes[]{"","Reverb","Delay","Comp"};
    const auto bus=[&](int k,Item::Kind kind){
        Item i;i.kind=kind;i.output=kind==Item::tap?BusRouting::tapStem+k:k+1;i.name=busOut::name(p,k);
        const auto* strip=busOut::at(p,k);
        i.fx=strip?fxNames(*strip):ko("FX 없음");
        if(const int m=p.busFx[(size_t)k];m>0){
            const String name=m<4?String(modes[m]):String("Bus FX");
            i.fx=i.fx==ko("FX 없음")?name:name+", "+i.fx;
        }
        i.place=kind==Item::tap?ko("Bus 페이더 뒤 · ")+busOut::name(p,p.busOutput[(size_t)k]-1)+ko(" 앞"):ko("Bus 페이더 뒤 · Master 앞");
        BusRouting::Mask seen=BusRouting::Mask(1)<<k;
        for(int round=0;round<limits21::buses;++round)for(int j=0;j<limits21::buses;++j)if(seen>>j&1)seen|=routing.outputs(j);
        i.into=seen;
        return i;
    };
    for(const int k:finals(p)){
        if(k>=1&&k<=limits21::buses){out.push_back(bus(k-1,Item::final));continue;}
        Item i;i.output=k;i.name=label(p,k);
        i.fx=k?String("Reverb"):ko("각 트랙의 FX");
        i.place=k?ko("Reverb 뒤 · Master 앞"):ko("트랙 페이더 뒤 · Master 앞");
        i.direct=k==0;
        out.push_back(i);
    }
    for(int k=0;k<limits21::buses;++k)if(routes[(size_t)k+1]&&p.busOutput[(size_t)k])out.push_back(bus(k,Item::tap));
    for(const auto& part:drumOut::stems(p)){
        const auto& kit=p.tracks[(size_t)part.track];
        const auto& row=part.channel<0?kit:kit.channels[(size_t)part.channel];
        Item i;i.kind=Item::pad;i.part=part;
        i.name=kit.name+" - "+(part.channel<0?ko("기본 출력"):row.name);
        i.fx=part.channel<0?ko("FX 없음"):fxNames(row);
        i.place=part.channel<0?ko("키트 FX 앞"):ko("채널 페이더 뒤 · 키트 FX 앞");
        Routes to{};
        collect(kit,kit.sendsOnly?-1:kit.bus,to);
        if(part.channel>=0)collect(row,-1,to);
        i.direct=to[0];
        for(int k=0;k<limits21::buses;++k)if(to[(size_t)k+1])i.into|=bus(k,Item::tap).into;
        out.push_back(i);
    }
    return out;
}
// Names of the other chosen files with the same sound in them.
inline juce::StringArray overlaps(const std::vector<Item>& chosen,size_t index){
    juce::StringArray names;
    const auto holds=[](const Item& outer,const Item& inner){
        // Final files never repeat each other: they add up to the mix.
        if(outer.kind==Item::pad||(outer.kind==Item::final&&inner.kind==Item::final))return false;
        if(outer.direct)return inner.direct&&inner.kind==Item::pad;
        if(outer.output==BusRouting::reverbStem)return false;
        const int k=outer.kind==Item::tap?outer.output-BusRouting::tapStem:outer.output-1;
        return k>=0&&k<limits21::buses&&(inner.into>>k&1)!=0;
    };
    for(size_t j=0;j<chosen.size();++j)if(j!=index&&(holds(chosen[j],chosen[index])||holds(chosen[index],chosen[j])))
        names.addIfNotAlreadyThere(chosen[j].name);
    return names;
}
}
