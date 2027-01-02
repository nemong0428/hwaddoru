#pragma once
#include "BusEdit12.h"

namespace hw::path12 {
using juce::String;
// What a strip gets its sound from and where it goes, as shown in the mixer.
// The id is that of a track, a pad channel or a bus. The Master is empty.
enum class Kind {input,output,send,detector,listener};
struct Link {
    Kind kind;
    String id,name,detail;
    bool muted=false,jump=true;
};
inline String ko(const char* s){return String::fromUTF8(s);}
inline String title(Kind k){
    switch(k){
        case Kind::input:return ko("입력");
        case Kind::output:return ko("출력");
        case Kind::send:return "Send";
        case Kind::detector:return ko("Sidechain 입력");
        case Kind::listener:return ko("Sidechain 대상");
    }
    return {};
}
inline String nameOf(const Project& p,const String& id){
    if(id.isEmpty())return "Master";
    if(const int k=busOut::index(id);k>=0)return busOut::name(p,k);
    const auto at=drumOut::locate(p,id);
    if(at.track<0)return ko("없음");
    const auto& t=p.tracks[(size_t)at.track];
    return at.channel<0?t.name:t.name+" / "+t.channels[(size_t)at.channel].name;
}
inline String amount(const Track& t,int bus){
    const bool reverb=bus==limits21::buses;
    const float v=reverb?t.send:t.busSends[(size_t)bus];
    const bool pre=reverb?t.reverbPre:t.sendPre[(size_t)bus];
    return String(juce::roundToInt(v*100))+"%  "+(pre?"Pre":"Post");
}
inline std::vector<Link> links(Project& p,const String& id){
    std::vector<Link> in,out,sends,keys,ears;
    const int bus=busOut::index(id);
    const auto at=drumOut::locate(p,id);
    const Track* self=id.isEmpty()?nullptr:bus>=0?busOut::at(p,bus):at.track<0?nullptr:
        at.channel<0?&p.tracks[(size_t)at.track]:&p.tracks[(size_t)at.track].channels[(size_t)at.channel];
    // Into it.
    if(id.isEmpty()||bus>=0){
        for(const auto& t:p.tracks)if(t.reference?id.isEmpty():!t.sendsOnly&&t.bus==bus+1)
            in.push_back({Kind::input,t.id,t.name,{},t.mute});
        for(int k=0;k<p.busCount;++k)if(k!=bus&&p.busOutput[(size_t)k]==bus+1&&(bus>=0||(busEdit::inUse(p)>>k&1)))
            in.push_back({Kind::input,busOut::id(k),busOut::name(p,k),{},p.busMute[(size_t)k]});
    }
    if(bus>=0)busEdit::eachSource(p,[&](Track& t,const String& name){
        const int source=busOut::index(t.id);
        if(source==bus||!BusRouting::sending(t,bus)||(source>=0?p.busOutput[(size_t)source]:t.sendsOnly?0:t.bus)==bus+1)return;
        in.push_back({Kind::input,t.id,name,"Send  "+amount(t,bus),t.sendMute[(size_t)bus]});
    });
    if(at.track>=0&&at.channel<0)for(const auto& c:self->channels)in.push_back({Kind::input,c.id,c.name,{},c.mute});
    if(at.track>=0&&at.channel<0&&self->outputSourceId.isNotEmpty())
        in.push_back({Kind::input,self->outputSourceId,nameOf(p,self->outputSourceId),
            String(2*self->outputPair+1)+" / "+String(2*self->outputPair+2)});
    // Out of it.
    const auto output=[&](int n){
        out.push_back({Kind::output,n?busOut::id(n-1):String{},n?busOut::name(p,n-1):String("Master"),{},n>0&&p.busMute[(size_t)n-1]});
    };
    if(bus>=0)output(p.busOutput[(size_t)bus]);
    else if(at.channel>=0)out.push_back({Kind::output,p.tracks[(size_t)at.track].id,p.tracks[(size_t)at.track].name,{},p.tracks[(size_t)at.track].mute});
    else if(self&&self->reference)output(0);
    else if(self&&!self->sendsOnly)output(self->bus);
    if(self&&!self->reference){
        const int own=bus>=0?p.busOutput[(size_t)bus]:at.channel>=0||self->sendsOnly?0:self->bus;
        for(int k=0;k<limits21::buses;++k)if(k!=bus&&own!=k+1&&BusRouting::sending(*self,k))
            sends.push_back({Kind::send,busOut::id(k),busOut::name(p,k),amount(*self,k),self->sendMute[(size_t)k]||p.busMute[(size_t)k]});
        if(self->send>0||std::any_of(self->automationClips.begin(),self->automationClips.end(),[](auto& c){return c.target==automation::send&&!c.muted;}))
            sends.push_back({Kind::send,{},"Reverb",amount(*self,limits21::buses),self->reverbMute,false});
        const auto key=[&](const String& from){if(from.isNotEmpty())keys.push_back({Kind::detector,from,nameOf(p,from)});};
        key(self->sidechainId);
        for(const auto& extra:self->sidechainExtra)key(extra);
    }
    if(id.isNotEmpty())busEdit::eachSource(p,[&](Track& t,const String& name){
        if(t.sidechainId==id||std::find(t.sidechainExtra.begin(),t.sidechainExtra.end(),id)!=t.sidechainExtra.end())
            ears.push_back({Kind::listener,t.id,name});
    });
    for(auto* list:{&out,&sends,&keys,&ears})in.insert(in.end(),list->begin(),list->end());
    return in;
}
}
