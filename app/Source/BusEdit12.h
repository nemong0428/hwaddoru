#pragma once
#include "BusRouting.h"

namespace hw::busEdit {
using juce::String;
inline String ko(const char* s){return String::fromUTF8(s);}

// The controls of a strip write Level, Pan, Mute and Solo to the strip. The bus arrays are
// what the engine and the file use, so the change is taken over at once.
inline void store(Project& p,int bus){
    const auto* t=busOut::at(p,bus);
    if(!t)return;
    const auto k=(size_t)bus;
    p.busLevels[k]=t->gain;p.busPan[k]=t->pan;p.busMute[k]=t->mute;p.busSolo[k]=t->solo;
}

// The loop that an edit of outputs, sends or detectors would close, or nothing. The project
// is as before afterwards. The edit must not add or remove strips.
template<class Edit> String loopAfter(Project& p,Edit&& edit){
    const auto links=p.busOutput;const auto strips=p.master.channels;
    edit(p);
    const auto text=BusRouting(p).valid?String{}:BusRouting::loopText(p);
    p.busOutput=links;p.master.channels=strips;
    return text;
}
inline String refusal(const String& loop){return ko("순환 연결 차단 · ")+loop;}

// What still uses a bus. The bus itself is only counted where it is a source.
struct Impact {
    juce::StringArray outputs,sends,curves,keys;
    String route; // Where the sound goes instead.
    bool settings=false;
    bool empty()const{return outputs.isEmpty()&&sends.isEmpty()&&curves.isEmpty()&&keys.isEmpty();}
    String text()const{
        auto list=[](const char* title,const juce::StringArray& names){
            String line=ko(title)+" · ";
            if(names.isEmpty())return line+ko("없음");
            juce::StringArray some;
            for(int i=0;i<juce::jmin(6,names.size());++i)some.add(names[i]);
            line+=some.joinIntoString(", ");
            if(names.size()>6)line+=ko(" 외 ")+String(names.size()-6)+ko("개");
            return line;
        };
        juce::StringArray lines{list("출력",outputs)+(outputs.isEmpty()?String{}:ko(" → ")+route),
            list("해제할 Send",sends),list("삭제할 Automation",curves),list("해제할 Sidechain",keys)};
        if(settings)lines.add(ko("삭제할 설정 · 이 Bus의 EQ, FX, Level"));
        return lines.joinIntoString("\n");
    }
};
template<class F> void eachSource(Project& p,F&& f){
    for(auto& t:p.tracks){
        if(t.reference)continue;
        f(t,t.name);
        for(auto& c:t.channels)f(c,t.name+" / "+c.name);
    }
    for(int k=0;k<(int)p.master.channels.size();++k)f(p.master.channels[(size_t)k],busOut::name(p,k));
}
inline Impact impact(Project& p,int bus){
    Impact out;
    const auto k=(size_t)bus;
    out.route=p.busOutput[k]?busOut::name(p,p.busOutput[k]-1):String("Master");
    for(const auto& t:p.tracks)if(!t.reference&&t.bus==bus+1)out.outputs.add(t.name);
    for(int j=0;j<limits21::buses;++j)if(j!=bus&&p.busOutput[(size_t)j]==bus+1)out.outputs.add(busOut::name(p,j));
    const auto id=busOut::id(bus);
    eachSource(p,[&](Track& t,const String& name){
        if(t.id==id)return;
        if(t.busSends[k]>0)out.sends.add(name);
        if(std::any_of(t.automationClips.begin(),t.automationClips.end(),[&](auto& c){return targetBusIndex(c.target)==bus;}))out.curves.add(name);
        if(t.sidechainId==id||std::find(t.sidechainExtra.begin(),t.sidechainExtra.end(),id)!=t.sidechainExtra.end())out.keys.add(name);
    });
    const auto* t=busOut::at(p,bus);
    out.settings=(t&&!busOut::neutral(*t,bus))||p.busFx[k]||p.busLevels[k]!=1.f||p.busPan[k]!=0;
    return out;
}

// Every bus that something is connected to, or that has a setting of its own.
inline BusRouting::Mask inUse(Project& p){
    BusRouting::Mask mask=0;
    const auto add=[&](int k){if(juce::isPositiveAndBelow(k,limits21::buses))mask|=BusRouting::Mask(1)<<k;};
    for(const auto& t:p.tracks)if(!t.reference)add(t.bus-1);
    for(int k=0;k<limits21::buses;++k){
        const auto i=(size_t)k;
        add(p.busOutput[i]-1);
        const auto* t=busOut::at(p,k);
        if((t&&!busOut::neutral(*t,k))||p.busOutput[i]||p.busFx[i]||p.busLevels[i]!=1.f||p.busPan[i]!=0||p.busMute[i]||p.busSolo[i])add(k);
    }
    eachSource(p,[&](Track& t,const String&){
        for(int k=0;k<limits21::buses;++k)if(t.busSends[(size_t)k]>0)add(k);
        for(const auto& c:t.automationClips)add(targetBusIndex(c.target));
        add(busOut::index(t.sidechainId));
        for(const auto& extra:t.sidechainExtra)add(busOut::index(extra));
    });
    return p.busCount>=limits21::buses?mask:mask&((BusRouting::Mask(1)<<p.busCount)-1);
}

// Takes one bus out. Those behind it move up a letter with everything that points at them.
inline bool remove(Project& p,int bus){
    if(p.busCount<2||!juce::isPositiveAndBelow(bus,p.busCount))return false;
    constexpr int last=limits21::buses-1;
    const int through=p.busOutput[(size_t)bus];
    const auto output=[&](int n){
        if(n==bus+1)n=through;
        return n>bus+1?n-1:n;
    };
    const auto close=[&](auto& row,auto rest){
        for(int k=bus;k<last;++k)row[(size_t)k]=row[(size_t)k+1];
        row[(size_t)last]=rest;
    };
    const auto key=[&](const String& name)->String{
        const int n=busOut::index(name);
        return n<0||n<bus?name:n==bus?String{}:busOut::id(n-1);
    };
    eachSource(p,[&](Track& t,const String&){
        close(t.busSends,0.f);close(t.sendPre,false);close(t.sendMute,false);
        std::erase_if(t.automationClips,[&](const auto& c){return targetBusIndex(c.target)==bus;});
        for(auto& c:t.automationClips)if(const int n=targetBusIndex(c.target);n>bus)c.target=busSendTarget(n-1);
        automation::sort(t);
        for(auto& extra:t.sidechainExtra)extra=key(extra);
        std::erase(t.sidechainExtra,String{});
        t.sidechainId=key(t.sidechainId);
        if(t.sidechainId.isEmpty()&&!t.sidechainExtra.empty()){
            t.sidechainId=t.sidechainExtra.front();t.sidechainExtra.erase(t.sidechainExtra.begin());
        }
    });
    for(auto& t:p.tracks)t.bus=output(t.bus);
    for(auto& n:p.busOutput)n=output(n);
    close(p.busOutput,0);close(p.busFx,0);close(p.busLevels,1.f);close(p.busPan,0.f);
    close(p.busMute,false);close(p.busSolo,false);close(p.folded,false);
    auto& strips=p.master.channels;
    if(bus<(int)strips.size()){
        // A name that only repeats the letter follows the bus to its new letter.
        for(int k=bus+1;k<(int)strips.size();++k){
            auto& t=strips[(size_t)k];
            if(t.name==busOut::letter(k))t.name=busOut::letter(k-1);
            if(t.colour==busOut::colour(k))t.colour=busOut::colour(k-1);
            t.id=busOut::id(k-1);
        }
        strips.erase(strips.begin()+bus);
    }
    // Two sends into one bus may now meet its own output.
    for(int k=0;k<(int)strips.size();++k)strips[(size_t)k].busSends[(size_t)k]=0;
    --p.busCount;
    p.validateSidechains();
    return true;
}

// A free bus, or a new one at the end. -1 when all sixteen are in use.
inline int spare(Project& p){
    for(int k=0;k<p.busCount;++k){
        const auto i=impact(p,k);
        if(i.empty()&&!i.settings&&!p.busOutput[(size_t)k]&&!p.busMute[(size_t)k]&&!p.busSolo[(size_t)k]&&!p.folded[(size_t)k])
            return k;
    }
    return p.busCount<limits21::buses?p.busCount++:-1;
}
// kind as in Project::busFx. The send of every source is there, but still at zero.
inline int makeReturn(Project& p,const std::vector<Track*>& sources,int kind,const String& name){
    const int bus=spare(p);
    if(bus<0)return -1;
    // Only the strips move when one is added. Tracks and pads stay where they are.
    juce::StringArray ids;
    for(auto* t:sources)ids.add(t->id);
    auto& strip=busOut::strip(p,bus);
    strip.fxReturn=true;strip.name=name;
    p.busFx[(size_t)bus]=kind;
    eachSource(p,[&](Track& t,const String&){
        if(!ids.contains(t.id)||t.id==strip.id)return;
        t.busSends[(size_t)bus]=0;t.sendPre[(size_t)bus]=t.sendMute[(size_t)bus]=false;
    });
    return bus;
}
}
