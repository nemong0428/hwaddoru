#pragma once
#include "Audio.h"
#include "FxAutomation.h"
namespace hw {
// Only explicit plug-in gestures count. Host playback and unsolicited changes
// from LFOs/meters must not create envelopes or take over the selected lane.
struct FxGestures final : private juce::AudioProcessorListener {
    enum Phase { begin, value, end };
    struct Event{ Phase phase;int parameter;float amount;double beat; };
    std::shared_ptr<juce::AudioPluginInstance> plugin;
    juce::String slot;
    AudioEngine& engine;
    FxGestures(AudioEngine& e,const juce::String& id,std::shared_ptr<juce::AudioPluginInstance> p)
        :plugin(std::move(p)),slot(id),engine(e){plugin->addListener(this);}
    ~FxGestures()override{plugin->removeListener(this);}
    template<class Fn>bool consume(Fn fn){
        std::array<Event,512> batch;
        int n=0;bool idle=false;
        {
            const juce::SpinLock::ScopedLockType lock(guard);
            idle=moving.load()<0;
            n=used;std::copy_n(events.begin(),n,batch.begin());used=0;
        }
        for(int i=0;i<n;++i)fn(batch[i]);
        return idle;
    }
private:
    juce::SpinLock guard;
    std::array<Event,512> events;
    int used=0;
    std::atomic<int> moving{-1};
    void send(Phase kind,int index,float v){
        if(!engine.isPlaying()||engine.offline||!std::isfinite(v))return;
        const juce::SpinLock::ScopedTryLockType lock(guard);
        if(!lock.isLocked())return;
        Event event{kind,index,juce::jlimit(0.f,1.f,v),engine.position()};
        if(used&&kind==value&&events[used-1].phase==value&&events[used-1].parameter==index
           &&(used>=511||events[used-1].beat==event.beat))events[used-1]=event;
        else if(used<512)events[used++]=event;
        else if(kind==end)events[511]=event;
    }
    void audioProcessorChanged(juce::AudioProcessor*,const ChangeDetails&)override{}
    void audioProcessorParameterChanged(juce::AudioProcessor*,int i,float v)override{
        if(moving.load()==i)send(value,i,v);
    }
    void audioProcessorParameterChangeGestureBegin(juce::AudioProcessor* p,int i)override{
        if(!juce::isPositiveAndBelow(i,p->getParameters().size()))return;
        auto* knob=p->getParameters()[i];
        if(!knob||!knob->isAutomatable()||knob==p->getBypassParameter())return;
        if(!engine.isPlaying()||engine.offline)return;
        int idle=-1;if(!moving.compare_exchange_strong(idle,i))return;
        send(begin,i,knob->getValue());
    }
    void audioProcessorParameterChangeGestureEnd(juce::AudioProcessor* p,int i)override{
        if(moving.load()!=i||!juce::isPositiveAndBelow(i,p->getParameters().size()))return;
        send(end,i,p->getParameters()[i]->getValue());moving=-1;
    }
};
}
