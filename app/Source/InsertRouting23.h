#pragma once
#include "Latency.h"

namespace hw {
// Prepared off the audio thread. Each slot keeps independent dry and branch
// histories. Both branches see the same input and the same time reference.
struct Blend23 {
    juce::AudioBuffer<float> dry,branch;
    pdc::Delay<pdc::Stereo> dryDelay,branchDelay;
    int priorDry=-1,priorBranch=-1;
    float priorWet=-1;
    explicit Blend23(int frames):dry(2,frames),branch(2,frames){}
    void clear() noexcept {dryDelay.clear();branchDelay.clear();priorDry=priorBranch=-1;priorWet=-1;}
};
inline void prepareBlend23(std::vector<RackEntry>& rack,const std::vector<EffectSlot>& slots,int size){
    for(size_t i=0;i<rack.size()&&i<slots.size();++i){
        auto& state=rack[i].blend;
        const bool pair=slots[i].parallelNext||(i&&slots[i-1].parallelNext);
        if(slots[i].wet==1.f&&!pair){state.reset();continue;}
        if(!state||state->dry.getNumSamples()<size)state=std::make_shared<Blend23>(size);
    }
}
inline void clearBlend23(std::vector<RackEntry>& rack)noexcept{
    for(auto& slot:rack)if(slot.blend)slot.blend->clear();
}
template<class Process>
void renderInserts23(std::vector<RackEntry>& rack,const std::vector<EffectSlot>& slots,
                     const pdc::Rack& timing,juce::AudioBuffer<float>& audio,int at,Process&& render){
    using namespace juce;
    const int n=audio.getNumSamples();
    auto run=[&](size_t k,AudioBuffer<float>& signal,int base){
        auto& entry=rack[k];auto* state=entry.blend.get();
        const bool active=!slots[k].bypass&&entry.healthy();
        if(!active){if(state)state->clear();if(entry.healthy())render(k,signal,base,true);return 0;}
        const int lag=jmin(pdc::limit,timing.at(k));
        const float wet=slots[k].wet;
        if(!state||state->dry.getNumSamples()<n){render(k,signal,base,false);return lag;}
        AudioBuffer<float> dry(state->dry.getArrayOfWritePointers(),2,n);
        for(int c=0;c<2;++c)dry.copyFrom(c,0,signal,c,0,n);
        if(lag!=state->priorDry){state->dryDelay.clear();state->priorDry=lag;}
        pdc::alignStereo(state->dryDelay,dry,lag);
        render(k,signal,base,false);
        if(state->priorWet<0)state->priorWet=wet;
        if(!entry.healthy()){
            for(int c=0;c<2;++c)signal.copyFrom(c,0,dry,c,0,n);
        }else if(wet<1||state->priorWet!=wet){
            for(int c=0;c<2;++c){
                signal.applyGainRamp(c,0,n,state->priorWet,wet);
                signal.addFromWithRamp(c,0,dry.getReadPointer(c),n,1-state->priorWet,1-wet);
            }
        }
        state->priorWet=wet;
        return lag;
    };
    auto align=[&](size_t k,AudioBuffer<float>& signal,int frames){
        if(auto* state=rack[k].blend.get()){
            if(state->priorBranch!=frames){state->branchDelay.clear();state->priorBranch=frames;}
            pdc::alignStereo(state->branchDelay,signal,frames);
        }
    };
    for(size_t i=0;i<rack.size()&&i<slots.size();++i){
        auto* state=rack[i].blend.get();
        if(!slots[i].parallelNext||i+1>=rack.size()||i+1>=slots.size()||!state||state->branch.getNumSamples()<n){
            at+=run(i,audio,at);
            continue;
        }
        AudioBuffer<float> second(state->branch.getArrayOfWritePointers(),2,n);
        for(int c=0;c<2;++c)second.copyFrom(c,0,audio,c,0,n);
        const int a=run(i,audio,at),b=run(i+1,second,at);
        const int longest=jmax(a,b);
        align(i,audio,longest-a);align(i+1,second,longest-b);
        const bool useA=!slots[i].bypass&&rack[i].healthy(),useB=!slots[i+1].bypass&&rack[i+1].healthy();
        if(useB)for(int c=0;c<2;++c){
            if(!useA)audio.copyFrom(c,0,second,c,0,n);
            else {audio.applyGain(c,0,n,.5f);audio.addFrom(c,0,second,c,0,n,.5f);}
        }
        at+=longest;++i;
    }
}
}
