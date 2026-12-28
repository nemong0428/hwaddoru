#pragma once
#include "Model.h"
#include <numeric>

namespace hw {
// Keep the file IDs for the existing EQ, compressor and colour controls.
// The newer sends follow them in the model, but sit next to A-D in menus.
inline constexpr int busSendTarget(int index) noexcept {
    return index<4?automation::busA+index:automation::busE+(index-4);
}
inline constexpr int targetBusIndex(int target) noexcept {
    if(target>=automation::busA&&target<=automation::busD)return target-automation::busA;
    if(target>=automation::busE&&target<=automation::busP)return 4+target-automation::busE;
    return -1;
}
static_assert(busSendTarget(limits21::buses-1)==automation::busP);

// Follow all incoming references, including dormant sends and muted lanes.
// A/B recall and channel presets may need to expose more buses than the
// current view. Never discard a routing decision when resizing the bank.
inline int minimumBusCount22(const Project& p,bool settings=true) noexcept{
    int used=1;
    for(int i=0;i<limits21::buses;++i){
        used=juce::jmax(used,p.busOutput[i]);
        if(settings&&(p.busOutput[i]||p.busLevels[i]!=1.f||p.busPan[i]!=0||p.busMute[i]||
                      p.busSolo[i]||p.busFx[i]!=0||p.folded[i]))used=juce::jmax(used,i+1);
    }
    for(const auto& track:p.tracks){
        used=juce::jmax(used,track.bus);
        for(int i=used;i<limits21::buses;++i)
            if(track.busSends[i]>0.f||track.sendPre[i])used=i+1;
        for(const auto& lane:track.automationClips)used=juce::jmax(used,targetBusIndex(lane.target)+1);
    }
    return juce::jlimit(1,limits21::buses,used);
}
inline bool changeBusCount22(Project& p,int step) noexcept {
    const int n=p.busCount+step;
    if((step!=1&&step!=-1)||n<1||n>limits21::buses)return false;
    if(step<0){
        if(n<minimumBusCount22(p,false))return false;
        p.busOutput[n]=p.busFx[n]=0;p.busLevels[n]=1;p.busPan[n]=0;
        p.busMute[n]=p.busSolo[n]=p.folded[n]=false;
    }
    p.busCount=n;
    return true;
}

struct BusRouting {
    static constexpr int size=limits21::buses;
    static constexpr int sendsOnly=size+1;  // GUI Output selection. Not stored in Track::bus.
    static constexpr int reverbStem=size+1; // Direct is 0 and group stems are 1..size.
    using Links=std::array<int,size>;
    Links order{}, next{};
    std::array<bool,size> input{},pass{};
    bool valid=true,solo=false;

    explicit BusRouting(const Project& p) noexcept : next(p.busOutput) {
        input.fill(true);pass.fill(true);
        const auto invalid=[&]{
            valid=false;next.fill(0);
            std::iota(order.begin(),order.end(),0);
        };
        Links incoming{};
        for(auto output:next){
            if(output<0||output>size){invalid();return;}
            if(output)++incoming[output-1];
        }
        int total=0;
        for(int i=0;i<size;++i)if(!incoming[i])order[total++]=i;
        for(int i=0;i<total;++i){
            int output=next[order[i]];
            if(output&&!--incoming[output-1])order[total++]=output-1;
        }
        if(total!=size){invalid();return;}
        solo=std::any_of(p.busSolo.begin(),p.busSolo.end(),[](bool b){return b;});
        if(!solo)return;
        // Feed only paths entering a soloed bus. Downstream buses carry that
        // signal, but their unrelated tracks and parallel sends stay silent.
        input.fill(false);pass=p.busSolo;
        for(int i=size-1;i>=0;--i){
            const int k=order[i];
            input[k]=p.busSolo[k]||(next[k]&&input[next[k]-1]);
        }
        for(int k:order){
            pass[k]|=input[k];
            if(next[k]&&pass[k])pass[next[k]-1]=true;
        }
    }
    int finalOutput(int output) const noexcept {
        for(int n=0;n<size&&output>0&&output<=size&&next[output-1];++n)output=next[output-1];
        return output;
    }
    static bool accepts(const Links& links,int from,int to) noexcept {
        if(from<0||from>=size)return false;
        int walk=to;
        for(int i=0;i<=size;++i){
            if(walk==0)return true;
            if(walk<0||walk>size||walk==from+1)return false;
            walk=links[walk-1];
        }
        return false;
    }
};
}
