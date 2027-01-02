#pragma once
#include "BusStrips.h"
#include <numeric>
#include <bit>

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
    const auto sends=[&](const Track& track){
        for(int i=used;i<limits21::buses;++i)
            if(track.busSends[i]>0.f||track.sendPre[i]||track.sendMute[i])used=i+1;
        for(const auto& lane:track.automationClips)used=juce::jmax(used,targetBusIndex(lane.target)+1);
        used=juce::jmax(used,busOut::index(track.sidechainId)+1);
        for(const auto& key:track.sidechainExtra)used=juce::jmax(used,busOut::index(key)+1);
    };
    for(int i=0;i<limits21::buses;++i){
        used=juce::jmax(used,p.busOutput[i]);
        if(settings&&(p.busOutput[i]||p.busLevels[i]!=1.f||p.busPan[i]!=0||p.busMute[i]||
                      p.busSolo[i]||p.busFx[i]!=0||p.folded[i]))used=juce::jmax(used,i+1);
    }
    for(int i=0;i<(int)p.master.channels.size();++i){
        const auto& strip=p.master.channels[(size_t)i];
        if(settings&&!busOut::neutral(strip,i))used=juce::jmax(used,i+1);
        sends(strip);
    }
    for(const auto& track:p.tracks){
        used=juce::jmax(used,track.bus);
        sends(track);
        for(const auto& pad:track.channels)sends(pad);
    }
    return juce::jlimit(1,limits21::buses,used);
}
inline void resetBus(Project& p,int n) noexcept {
    const auto k=(size_t)n;
    p.busOutput[k]=p.busFx[k]=0;p.busLevels[k]=1;p.busPan[k]=0;
    p.busMute[k]=p.busSolo[k]=p.folded[k]=false;
    auto& strips=p.master.channels;
    if(n+1==(int)strips.size())strips.pop_back();
    else if(n<(int)strips.size())strips[k]=busOut::make(n);
}
inline bool changeBusCount22(Project& p,int step) noexcept {
    const int n=p.busCount+step;
    if((step!=1&&step!=-1)||n<1||n>limits21::buses)return false;
    if(step<0){
        if(n<minimumBusCount22(p,false))return false;
        resetBus(p,n);
    }
    p.busCount=n;
    return true;
}

// The order in which buses are summed and processed. An output and a send both carry
// sound. A detector only needs the sum of its source before that source's effects, so two
// buses may listen to each other as long as neither also feeds the other.
struct BusRouting {
    static constexpr int size=limits21::buses;
    static constexpr int sendsOnly=size+1;  // GUI Output selection. Not stored in Track::bus.
    static constexpr int reverbStem=size+1; // Direct is 0 and group stems are 1..size.
    static constexpr int tapStem=reverbStem+1; // Then one bus after its fader, wherever it goes.
    using Links=std::array<int,size>;
    using Mask=std::uint32_t;
    static_assert(size<=16);
    Links order{}, next{};
    std::array<Mask,size> sends{},keys{};
    std::array<std::uint8_t,size*2> steps{}; // k sums bus k. k+size processes it.
    std::array<bool,size> input{},pass{},down{};
    bool valid=true,solo=false;

    static bool sending(const Track& t,int bus) noexcept {
        if(t.busSends[(size_t)bus]>0.f)return true;
        const int target=busSendTarget(bus);
        if(t.touchTarget==target)return true;
        for(const auto& c:t.automationClips)if(c.target==target&&!c.muted&&!c.points.empty())return true;
        return false;
    }
    explicit BusRouting(const Project& p) noexcept
        : BusRouting(p,[&p](int k)->const Track*{return busOut::at(p,k);}) {}
    template<class Strip> BusRouting(const Project& p,Strip&& strip) noexcept : next(p.busOutput) {
        input.fill(true);pass.fill(true);down.fill(true);
        for(auto output:next)if(output<0||output>size){fail();return;}
        for(int k=0;k<size;++k)if(const Track* t=strip(k)){
            for(int d=0;d<size;++d)if(d!=k&&next[(size_t)k]!=d+1&&sending(*t,d))sends[(size_t)k]|=Mask(1)<<d;
            const auto listen=[&](const juce::String& id){
                if(const int source=busOut::index(id);source>=0&&source!=k)keys[(size_t)k]|=Mask(1)<<source;
            };
            listen(t->sidechainId);
            for(const auto& id:t->sidechainExtra)listen(id);
        }
        if(!sort()){fail();return;}
        solo=std::any_of(p.busSolo.begin(),p.busSolo.end(),[](bool b){return b;});
        if(!solo)return;
        // Feed only paths entering a soloed bus. Downstream buses and returns carry that
        // signal, but their unrelated tracks and parallel sends stay silent.
        input.fill(false);down=p.busSolo;
        for(int i=size-1;i>=0;--i){
            const int k=order[(size_t)i];
            input[(size_t)k]=p.busSolo[(size_t)k]||leads(k);
        }
        for(int k:order)if(down[(size_t)k])for(auto m=outputs(k);m;m&=m-1)down[(size_t)std::countr_zero(m)]=true;
        // What a detector needs is summed too. carries() keeps it out of the mix.
        for(int round=0;round<size;++round){
            bool more=false;
            for(int k=0;k<size;++k){
                if(input[(size_t)k]||down[(size_t)k])for(auto m=keys[(size_t)k];m;m&=m-1){
                    const auto j=(size_t)std::countr_zero(m);
                    if(!input[j]&&!down[j])input[j]=more=true;
                }
                if(!input[(size_t)k]&&!down[(size_t)k]&&leads(k))input[(size_t)k]=more=true;
            }
            if(!more)break;
        }
        for(size_t k=0;k<(size_t)size;++k)pass[k]=input[k]||down[k];
    }
    Mask outputs(int k) const noexcept {
        return sends[(size_t)k]|(next[(size_t)k]?Mask(1)<<(next[(size_t)k]-1):0u);
    }
    // Under Solo a bus passes its sound on only toward, or away from, a soloed bus.
    bool carries(int from,int to) const noexcept {return !solo||down[(size_t)from]||input[(size_t)to];}
    bool audible(int k) const noexcept {return !solo||down[(size_t)k];}
    int finalOutput(int output) const noexcept {
        for(int n=0;n<size&&output>0&&output<=size&&next[output-1];++n)output=next[output-1];
        return output;
    }
    // Every bus that ends in the Master and gets sound from this one.
    Mask finals(int output) const noexcept {
        if(output<1||output>size)return 0;
        Mask seen=Mask(1)<<(output-1),result=0;
        for(int round=0;round<size;++round)for(int k=0;k<size;++k)if(seen>>k&1)seen|=outputs(k);
        for(int k=0;k<size;++k)if((seen>>k&1)&&!next[(size_t)k])result|=Mask(1)<<k;
        return result;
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
    // The buses of a loop in order, with the first repeated at the end. Empty when there is none.
    static std::vector<int> loop(const Project& p){
        BusRouting r(p);
        if(r.valid)return {};
        BusRouting raw;raw.next=p.busOutput;
        for(int k=0;k<size;++k){
            if(raw.next[(size_t)k]<0||raw.next[(size_t)k]>size)raw.next[(size_t)k]=0;
            if(const auto* t=busOut::at(p,k)){
                for(int d=0;d<size;++d)if(d!=k&&raw.next[(size_t)k]!=d+1&&sending(*t,d))raw.sends[(size_t)k]|=Mask(1)<<d;
                if(const int s=busOut::index(t->sidechainId);s>=0&&s!=k)raw.keys[(size_t)k]|=Mask(1)<<s;
                for(const auto& id:t->sidechainExtra)if(const int s=busOut::index(id);s>=0&&s!=k)raw.keys[(size_t)k]|=Mask(1)<<s;
            }
        }
        // Nodes as in steps. Depth first from every bus, shortest name path wins.
        std::vector<int> best;
        for(int start=0;start<size;++start){
            std::array<int,size*2> from;from.fill(-1);
            std::vector<int> queue{start};
            bool closed=false;
            for(size_t i=0;i<queue.size()&&!closed;++i){
                const int node=queue[i];
                const auto visit=[&](int to){
                    if(closed)return;
                    if(to==start){from[(size_t)start]=node;closed=true;return;}
                    if(from[(size_t)to]<0){from[(size_t)to]=node;queue.push_back(to);}
                };
                if(node<size){
                    visit(node+size);
                    for(int k=0;k<size;++k)if(raw.keys[(size_t)k]>>node&1)visit(k+size);
                }else for(auto m=raw.outputs(node-size);m;m&=m-1)visit(std::countr_zero(m));
            }
            if(!closed)continue;
            std::vector<int> path{start};
            for(int node=from[(size_t)start];node!=start;node=from[(size_t)node])
                if(node%size!=path.back())path.push_back(node%size);
            if(path.back()!=start||path.size()==1)path.push_back(start);
            std::reverse(path.begin(),path.end());
            if(best.empty()||path.size()<best.size())best=path;
        }
        return best;
    }
    static juce::String loopText(const Project& p){
        juce::StringArray names;
        for(int k:loop(p))names.add(busOut::name(p,k));
        return names.joinIntoString(juce::String::fromUTF8(" → "));
    }
private:
    BusRouting()=default;
    bool leads(int k) const noexcept {
        for(auto m=outputs(k);m;m&=m-1)if(input[(size_t)std::countr_zero(m)])return true;
        return false;
    }
    void fail() noexcept {
        valid=solo=false;next.fill(0);sends.fill(0);keys.fill(0);
        std::iota(order.begin(),order.end(),0);
        for(int k=0;k<size;++k){steps[(size_t)k]=(std::uint8_t)k;steps[(size_t)(k+size)]=(std::uint8_t)(k+size);}
    }
    bool sort() noexcept {
        std::array<int,size*2> waiting{};
        for(int k=0;k<size;++k){
            waiting[(size_t)(k+size)]=1+std::popcount(keys[(size_t)k]);
            for(auto m=outputs(k);m;m&=m-1)++waiting[(size_t)std::countr_zero(m)];
        }
        int total=0,processed=0;
        const auto add=[&](int node){steps[(size_t)total++]=(std::uint8_t)node;};
        const auto done=[&](int node){if(!--waiting[(size_t)node])add(node);};
        for(int k=0;k<size;++k)if(!waiting[(size_t)k])add(k);
        for(int i=0;i<total;++i){
            const int node=steps[(size_t)i];
            if(node<size){
                done(node+size);
                for(int k=0;k<size;++k)if(keys[(size_t)k]>>node&1)done(k+size);
            }else{
                order[(size_t)processed++]=node-size;
                for(auto m=outputs(node-size);m;m&=m-1)done(std::countr_zero(m));
            }
        }
        return total==size*2;
    }
};
}
