#pragma once
#include "Studio.h"
#include "DrumOutputs.h"
#include "BusEdit12.h"
#include "Latency.h"
#include "FxAutomation.h"

namespace hw {
std::uint64_t memoryInUse12();
std::uint64_t memoryInstalled12();
}
namespace hw::insert23 {
using Rack=std::vector<EffectSlot>;
enum class Edit {wet,pair,move,remove,duplicate,appendSlot,appendChain};

inline bool canPair(const Rack& r,int i){
    return i>=0&&i+1<(int)r.size()&&!(i&&r[(size_t)i-1].parallelNext)&&!r[(size_t)i+1].parallelNext;
}
inline bool copying(Edit e){return e==Edit::appendSlot||e==Edit::appendChain;}
inline bool structural(Edit e){return e==Edit::move||e==Edit::remove||e==Edit::duplicate;}

// Remember both UIDs, not just the preceding position. Only an intact,
// ordered pair survives a reorder. No orphan may attach to a new neighbour.
inline void keepPairs(Rack& after,const Rack& before){
    for(size_t i=0;i<after.size();++i){
        auto& fx=after[i];
        if(!fx.parallelNext)continue;
        bool found=false;
        if(i+1<after.size())for(size_t j=0;j+1<before.size();++j)
            if(before[j].parallelNext&&before[j].uid==fx.uid&&before[j+1].uid==after[i+1].uid)found=true;
        fx.parallelNext=found;
    }
}

inline bool build(Rack& next,const Track& source,int index,Edit action,int value,const Track* dest){
    const auto& old=source.inserts;
    if(index<0||index>=(int)old.size()||old.size()>limits21::inserts)return false;
    if(copying(action)){
        if(!dest||dest->reference||source.id==dest->id)return false;
        const bool chain=action==Edit::appendChain;
        const size_t n=chain?old.size():1;
        if(dest->inserts.size()+n>limits21::inserts)return false;
        next=dest->inserts;
        for(size_t k=0;k<n;++k){
            auto copy=old[chain?k:(size_t)index];
            copy.uid=juce::Uuid().toString();
            copy.sidechain=false;
            if(!chain)copy.parallelNext=false;
            next.push_back(std::move(copy));
        }
        return true;
    }
    next=old;
    auto& slot=next[(size_t)index];
    switch(action){
        case Edit::wet:
            if(value<0||value>100||std::abs(slot.wet-value/100.f)<.00001f)return false;
            slot.wet=value/100.f;return true;
        case Edit::pair:
            if(!slot.parallelNext&&!canPair(next,index))return false;
            slot.parallelNext=!slot.parallelNext;return true;
        case Edit::move:{
            if(value<0||value>=(int)next.size()||value==index)return false;
            auto saved=slot;
            next.erase(next.begin()+index);next.insert(next.begin()+value,std::move(saved));
            break;
        }
        case Edit::remove:next.erase(next.begin()+index);break;
        case Edit::duplicate:{
            if(next.size()>=limits21::inserts)return false;
            auto copy=slot;
            copy.uid=juce::Uuid().toString();copy.parallelNext=false;
            // Duplicating A must not break an existing A/B pair.
            next.insert(next.begin()+index+(slot.parallelNext?2:1),std::move(copy));
            break;
        }
        default:return false;
    }
    keepPairs(next,old);
    return true;
}

inline Track* track(Project& p,const juce::String& id){
    if(id.isEmpty())return &p.master;
    if(const int k=busOut::index(id);k>=0)return k<p.busCount?&busOut::strip(p,k):nullptr;
    const auto at=drumOut::locate(p,id);
    if(at.track<0)return nullptr;
    auto& t=p.tracks[(size_t)at.track];
    return at.channel<0?&t:&t.channels[(size_t)at.channel];
}
// The row of a strip in the engine. -1 is the Master, as for effect().
inline int row(const Project& p,const juce::String& id){
    if(id.isEmpty())return -1;
    if(const int k=busOut::index(id);k>=0)return busOut::engineRow(p,k);
    const auto at=drumOut::locate(p,id);
    return at.track<0?-2:drumOut::engineIndex(p,at.track,at.channel);
}
// Why nothing more can be added, before anything is loaded or changed.
inline juce::String crowded(){
    const auto all=memoryInstalled12(),used=memoryInUse12();
    if(all&&used>all/10*9)return juce::String::fromUTF8("메모리 부족 · FX를 추가할 수 없음");
    return {};
}
// The delay of effects that are already open, as they would add up in one chain.
inline int delayOf(Studio& s,const juce::String& id,int only=-1){
    int sum=0;
    if(auto* t=track(s.project,id))for(int i=0;i<(int)t->inserts.size();++i)
        if(only<0||only==i)if(auto* fx=s.audio.effect(row(s.project,id),i))sum+=juce::jmax(0,fx->getLatencySamples());
    return sum;
}
// Curves of one effect. Their targets are positions in the list of bindings.
inline int curvesOf(const Track& t,const juce::String& uid){
    return (int)std::count_if(t.automationClips.begin(),t.automationClips.end(),[&](const auto& c){
        const int i=c.target-automation::count;
        return juce::isPositiveAndBelow(i,(int)t.fxBindings.size())&&t.fxBindings[(size_t)i].slot==uid;
    });
}
inline void dropCurves(Track& t,const juce::String& uid){
    std::vector<int> place;
    std::vector<FxBinding> kept;
    for(const auto& b:t.fxBindings){
        place.push_back(b.slot==uid?-1:(int)kept.size());
        if(b.slot!=uid)kept.push_back(b);
    }
    const auto moved=[&](int target){
        const int i=target-automation::count;
        return i<0||i>=(int)place.size()?target:place[(size_t)i]<0?-1:automation::count+place[(size_t)i];
    };
    std::erase_if(t.automationClips,[&](const auto& c){return moved(c.target)<0;});
    for(auto& c:t.automationClips)c.target=moved(c.target);
    t.fxBindings=std::move(kept);
    automation::sort(t);
}
// For remove, value 1 takes the curves of the effect along.
inline bool apply(Studio& s,const juce::String& id,int i,const juce::String& uid,Edit action,int value=0,
                  const juce::String& destId={}){
    if(s.busy()||s.audio.isRecording()||s.audio.midiRecording())return false;
    s.finishAutomation();
    auto* src=track(s.project,id);
    auto* dest=copying(action)?track(s.project,destId):src;
    if(!src||!dest||i<0||i>=(int)src->inserts.size()||src->inserts[(size_t)i].uid!=uid)return false;
    if(copying(action)||action==Edit::duplicate){
        auto reason=crowded();
        const int added=delayOf(s,id,action==Edit::appendChain?-1:i);
        if(reason.isEmpty()&&added&&delayOf(s,copying(action)?destId:id)+added>pdc::limit)
            reason=juce::String::fromUTF8("지연 한도 초과 · 채널마다 65,536샘플까지");
        if(reason.isNotEmpty()){s.showStatus(reason);return false;}
    }
    if(structural(action)||copying(action))s.audio.captureStates(s.project);
    Rack next;
    if(!build(next,*src,i,action,value,dest))return false;
    s.checkpoint();
    if(action==Edit::wet||action==Edit::pair){
        // Do not overwrite newly captured state when changing wet or routing.
        auto& live=src->inserts[(size_t)i];live.wet=next[(size_t)i].wet;live.parallelNext=next[(size_t)i].parallelNext;
        s.changed(true);
    }else{
        dest->inserts=std::move(next);
        if(action==Edit::remove&&value==1)dropCurves(*dest,uid);
        // Restoring is important when two identical plug-ins have distinct state.
        // Existing FX automation still addresses the same UIDs. Removed slots
        // leave dormant bindings, never remapped to their successors.
        auto error=s.audio.setProject(s.project,true);
        s.mixerChanged();
        if(error.isNotEmpty())s.showStatus(error);
        else if(copying(action))s.showStatus(dest->name+tr("에 FX 추가됨 · Sidechain 입력은 별도 연결"));
    }
    return true;
}
} // namespace hw::insert23
