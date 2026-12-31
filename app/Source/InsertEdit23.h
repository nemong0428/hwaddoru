#pragma once
#include "Studio.h"
#include "DrumOutputs.h"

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
    if(index<0||index>=(int)old.size()||old.size()>8)return false;
    if(copying(action)){
        if(!dest||dest->reference||source.id==dest->id)return false;
        const bool chain=action==Edit::appendChain;
        const size_t n=chain?old.size():1;
        if(dest->inserts.size()+n>8)return false;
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
            if(next.size()>=8)return false;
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
    const auto at=drumOut::locate(p,id);
    if(at.track<0)return nullptr;
    auto& t=p.tracks[(size_t)at.track];
    return at.channel<0?&t:&t.channels[(size_t)at.channel];
}
inline bool apply(Studio& s,const juce::String& id,int i,const juce::String& uid,Edit action,int value=0,
                  const juce::String& destId={}){
    if(s.busy()||s.audio.isRecording()||s.audio.midiRecording())return false;
    s.finishAutomation();
    auto* src=track(s.project,id);
    auto* dest=copying(action)?track(s.project,destId):src;
    if(!src||!dest||i<0||i>=(int)src->inserts.size()||src->inserts[(size_t)i].uid!=uid)return false;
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
