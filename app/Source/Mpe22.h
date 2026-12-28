#pragma once
#include "Model.h"

// MIDI 1.0 lower zone. The project keeps the preferred member with each
// note, while the prepared playback copy resolves overlapping edits.
namespace hw::mpe22 {
using namespace juce;
inline bool member(int channel) noexcept{return channel>=2&&channel<=16;}
inline int lane(int cc) noexcept{return cc==128?0:cc==74?1:cc==129?2:-1;}
constexpr int controllers[]{128,74,129};
constexpr int defaults[]{8192,64,0};
inline int high(int cc){return cc==128?16383:127;}
inline int key(const Expression22& e){return int(e.position)*256+e.controller;}
inline bool insert(Note& n,Expression22 e){
    if(lane(e.controller)<0||e.value>high(e.controller))return false;
    auto& points=n.expression;
    auto it=std::lower_bound(points.begin(),points.end(),key(e),[](const auto& p,int x){return key(p)<x;});
    if(it!=points.end()&&key(*it)==key(e)){*it=e;return true;}
    if(points.size()>=256)return false;
    points.insert(it,e);return true;
}
inline double fraction(uint16_t p){return double(p)/65536.;}
inline uint16_t position(double f){return (uint16_t)jlimit(0,65535,roundToInt(f*65536.));}
// Remap a cut without stretching its original expression points.
inline void divide(Note& left,Note& right,double beat){
    if(!member(left.mpe)||left.expression.empty()||!(beat>0&&beat<left.length))return;
    const double ratio=beat/left.length;
    auto original=std::move(left.expression);
    left.expression.clear();right.expression.clear();
    int previous[]{-1,-1,-1};
    for(const auto& e:original){
        auto f=fraction(e.position);
        if(f<ratio){
            previous[lane(e.controller)]=e.value;
            insert(left,{position(f/ratio),e.controller,e.value});
        }else insert(right,{position((f-ratio)/(1.-ratio)),e.controller,e.value});
    }
    for(int d=0;d<3;++d)if(previous[d]>=0&&!std::any_of(right.expression.begin(),right.expression.end(),
        [d](const Expression22& e){return !e.position&&e.controller==controllers[d];}))
            insert(right,{0,(uint8_t)controllers[d],(uint16_t)previous[d]});
}
inline bool any(const Track& t){
    for(const auto& c:t.clips)if(!c.muted)
        for(const auto& n:c.notes)if(!n.muted&&member(n.mpe))return true;
    return false;
}
struct Allocation {int members=0;int overflow=0;};
inline Allocation allocate(Track& t){
    struct Span{Note* note;double start,end;};
    std::vector<Span> queue;
    for(auto& c:t.clips)if(!c.muted)for(auto& n:c.notes)if(!n.muted&&member(n.mpe))
        queue.push_back({&n,c.start+n.start,c.start+jmin(c.length,n.start+n.length)});
    std::stable_sort(queue.begin(),queue.end(),[](const auto& a,const auto& b){return a.start<b.start;});
    std::array<double,17> next{};
    Allocation result;
    for(auto s:queue){
        int& id=s.note->mpe;
        if(next[id]>s.start+1.e-9){
            for(id=2;id<=16;++id)if(next[id]<=s.start+1.e-9)break;
            if(id>16){id=0;s.note->expression.clear();++result.overflow;continue;}
        }
        next[id]=s.end;result.members=jmax(result.members,id-1);
    }
    return result;
}
// RPN 6 sets the member count. Null RPN prevents following CC6 edits from
// inadvertently resizing the zone. No global bend range is overridden.
template<class Send> inline void configure(int members,Send&& send){
    for(const auto [cc,v]:std::array<std::pair<int,int>,5>{{{101,0},{100,6},{6,members},{101,127},{100,127}}})
        send(MidiMessage::controllerEvent(1,cc,v));
}
inline void reset(MidiBuffer& out,int members,bool hard){
    for(int ch=2;ch<=1+members;++ch){
        out.addEvent(MidiMessage::controllerEvent(ch,64,0),0);
        out.addEvent(MidiMessage::allNotesOff(ch),0);
        if(hard)out.addEvent(MidiMessage::allSoundOff(ch),0);
    }
}
inline MidiMessage message(int channel,int cc,int value){
    if(cc==128)return MidiMessage::pitchWheel(channel,value);
    if(cc==129)return MidiMessage::channelPressureChange(channel,value);
    return MidiMessage::controllerEvent(channel,74,value);
}
// Send the correct value before Note On even after seeking, and reset
// unspecified dimensions when a new note takes over a member.
template<class Send> inline void chase(const Note& n,double local,Send&& send){
    int values[]{defaults[0],defaults[1],defaults[2]};
    for(const auto& e:n.expression){
        if(fraction(e.position)*n.length>local+1.e-9)break;
        if(auto index=lane(e.controller);index>=0)values[index]=e.value;
    }
    for(int i=0;i<3;++i)send(message(n.mpe,controllers[i],values[i]));
}
inline void render(const Note& n,double on,double off,double start,double end,double bps,
                   int samples,bool seeking,MidiBuffer& midi){
    const bool trigger=on>=start-1.e-9&&on<end-1.e-9;
    const bool held=seeking&&on<start-1.e-9&&off>start;
    auto at=[&](double t){return jlimit(0,samples-1,roundToInt((t-start)/bps));};
    if(trigger||held){
        const auto sample=trigger?at(on):0;
        chase(n,held?start-on:0.,[&](const auto& msg){midi.addEvent(msg,sample);});
    }
    for(const auto& e:n.expression){
        const double beat=on+fraction(e.position)*n.length;
        if(beat>=end-1.e-9||beat>=off-1.e-9)break;
        if(!e.position||beat<start-1.e-9||(held&&beat<=start+1.e-9))continue;
        const int sample=at(beat);
        // Releases are sorted ahead of attacks. Do not place a dimension
        // change after a possible new owner's initial values at the same sample.
        if(off<end-1.e-9&&at(off)==sample)continue;
        midi.addEvent(message(n.mpe,e.controller,e.value),sample);
    }
}
}
