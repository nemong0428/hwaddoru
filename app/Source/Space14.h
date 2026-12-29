#pragma once
#include <JuceHeader.h>
#include "SpaceSettings14.h"
#include "ReverbRest.h"
#include <cmath>
#include <vector>

namespace hw {

// The native track reverb has a mono exciter and a stereo return. Only the
// exciter passes through the pre-delay and rumble filter. Neither control
// delays the direct sound or changes the mixer latency.
class TrackSpace {
    RoomReverb tank;
    juce::AudioBuffer<float> wet;
    std::vector<float> history;
    juce::SmoothedValue<float> dry,cut,filterMix,collapse;
    SpaceSettings settings;
    double rate=0;
    float manual=0,last=-1,integrator=0;
    int head=0,valid=0,lag=0,destination=0,pending=0,transition=0,ramp=0,release=0;
    double quiet=0;
    bool active=false;

    void setAmount(float space,bool force=false) noexcept {
        if(!force&&space==last)return;
        juce::Reverb::Parameters p;
        p.roomSize=settings.roomSize;
        p.damping=settings.damping;
        p.width=settings.width;
        p.wetLevel=space*.38f;
        // Reproduce 0.13's dry level (JUCE multiplies dryLevel by two),
        // including the original ten millisecond automation ramp.
        p.dryLevel=0;
        dry.setTargetValue(1.f-space*.14f);
        tank.setParameters(p);
        if(space==0&&last>0)release=ramp;
        else if(space>0)release=0;
        last=space;
    }
    void flush() noexcept {
        if(active)tank.reset();
        active=false;
        head=valid=transition=release=0;quiet=0;
        lag=destination=pending;
        integrator=0;
        for(auto* v:{&dry,&cut,&filterMix,&collapse})v->setCurrentAndTargetValue(v->getTargetValue());
    }
    float delayed(float input) noexcept {
        if(!transition&&lag!=pending){destination=pending;transition=ramp;}
        const int capacity=(int)history.size();
        const auto tap=[&](int samples) noexcept {
            if(samples==0)return input;
            if(samples>valid)return 0.f;
            int i=head-samples;
            return history[(size_t)(i<0?i+capacity:i)];
        };
        float x=tap(lag);
        if(transition){
            // Crossfade two fixed taps rather than transposing a ringing tail.
            // Zero slope at both ends prevents a step in slope on
            // sustained tones when adjusting pre-delay repeatedly.
            const float t=1.f-(float)transition/(float)ramp;
            x+=(tap(destination)-x)*(t*t*(3.f-2.f*t));
            if(!--transition)lag=destination;
        }
        history[(size_t)head]=input;
        if(++head==capacity)head=0;
        if(valid<capacity)++valid;
        return x;
    }
    void run(float* left,float* right,int count) noexcept {
        auto* mono=wet.getWritePointer(0);
        auto* other=wet.getWritePointer(1);
        const bool filtering=filterMix.isSmoothing()||filterMix.getTargetValue()!=0;
        if(!transition&&lag==0&&pending==0){
            // Keep a rolling copy while the return is on, so increasing
            // pre-delay during playback can immediately access prior input.
            juce::FloatVectorOperations::add(mono,left,right,count);
            for(int i=0;i<count;){
                const int n=juce::jmin(count-i,(int)history.size()-head);
                juce::FloatVectorOperations::copy(history.data()+head,mono+i,n);
                head+=n;i+=n;
                if(head==(int)history.size())head=0;
                valid=juce::jmin(valid+n,(int)history.size());
            }
        }else{
            for(int i=0;i<count;++i)mono[i]=delayed(left[i]+right[i]);
        }
        if(filtering){
            // One-pole TPT high-pass. Fade around the filter when selecting
            // Off so its stored low-frequency state cannot leave a DC step.
            for(int i=0;i<count;++i){
                const float v=(mono[i]-integrator)*cut.getNextValue();
                mono[i]-=filterMix.getNextValue()*(integrator+v);
                integrator+=v+v;
            }
            if(!filterMix.isSmoothing()&&filterMix.getTargetValue()==0)integrator=0;
        }
        juce::FloatVectorOperations::clear(other,count);
        tank.processStereo(mono,other,count);
        // At Width 0, reversed operands in the two JUCE wet sums can round
        // differently under fused multiply-add. Drive both sides from one
        // mid sample, fading smoothly when entering or leaving exact mono.
        if(collapse.isSmoothing()||collapse.getTargetValue()!=0){
            for(int i=0;i<count;++i){
                const float m=(mono[i]+other[i])*.5f;
                const float a=collapse.getNextValue();
                if(a==1.f)mono[i]=other[i]=m;
                else{mono[i]+=(m-mono[i])*a;other[i]+=(m-other[i])*a;}
            }
        }
        if(dry.isSmoothing()){
            for(int i=0;i<count;++i){
                const float g=dry.getNextValue();
                left[i]=mono[i]+left[i]*g;
                right[i]=other[i]+right[i]*g;
            }
        }else{
            const auto g=dry.getCurrentValue();
            juce::FloatVectorOperations::multiply(left,g,count);
            juce::FloatVectorOperations::multiply(right,g,count);
            juce::FloatVectorOperations::add(left,mono,count);
            juce::FloatVectorOperations::add(right,other,count);
        }
        active=true;
    }
public:
    bool isPrepared() const noexcept{return rate>0;}
    void prepare(double sr,int maximumBlock,const SpaceSettings& shape,float space){
        rate=sr;
        ramp=juce::jmax(1,(int)std::floor(sr*.010));
        history.resize((size_t)juce::jmax(1,juce::roundToInt(sr*.25)));
        wet.setSize(2,juce::jmax(1,maximumBlock));
        for(auto* v:{&dry,&cut,&filterMix,&collapse})v->reset(ramp);
        last=-1;
        configure(shape,space,false);
        // Prime from the project rather than JUCE's factory wet level.
        tank.setSampleRate(rate);
        active=false;
        flush();
    }
    void configure(const SpaceSettings& shape,float space,bool automated) noexcept {
        manual=space;
        const bool changed=last<0||settings!=shape;
        if(changed){
            settings=shape;
            pending=juce::jlimit(0,(int)history.size(),juce::roundToInt(rate*(double)shape.preDelayMs*.001));
            if(shape.lowCutHz>0){
                const auto w=std::tan(juce::MathConstants<double>::pi*juce::jmin(.45,(double)shape.lowCutHz/rate));
                const auto pole=(float)(w/(1.+w));
                if(!filterMix.isSmoothing()&&filterMix.getTargetValue()==0)
                    cut.setCurrentAndTargetValue(pole);
                else cut.setTargetValue(pole);
            }
            filterMix.setTargetValue(shape.lowCutHz>0?1.f:0.f);
            collapse.setTargetValue(shape.width==0.f?1.f:0.f);
            if(!active)flush();
        }
        setAmount(automated&&last>=0?last:manual,changed);
    }
    void reset() noexcept {
        // After automation has faded to silence the tank may already be
        // asleep. A seek still has to restore the manual dry gain.
        if(!active&&!release&&last==manual&&!dry.isSmoothing())return;
        setAmount(manual);
        flush();
    }
    void process(juce::AudioBuffer<float>& block,float amount) noexcept {
        setAmount(amount);
        if((!release&&last==0)||!isPrepared()||block.getNumChannels()<2)return;
        // Stop at the exact end of the ramp. The dry samples beyond that
        // point must not be fed into the tank in a larger device buffer.
        const auto n=release?juce::jmin(release,block.getNumSamples()):block.getNumSamples();
        const auto level=[&]{return juce::jmax(block.getMagnitude(0,0,n),block.getMagnitude(1,0,n));};
        const bool silent=!release&&level()==0;
        if(silent&&quiet>=rate){
            // The tail is over. Only let the controls reach their targets.
            lag=destination=pending;transition=0;
            for(auto* v:{&dry,&cut,&filterMix,&collapse})v->skip(n);
            return;
        }
        for(int start=0;start<n;){
            const int count=juce::jmin(wet.getNumSamples(),n-start);
            run(block.getWritePointer(0,start),block.getWritePointer(1,start),count);
            start+=count;
        }
        if(release&&(release-=n)<=0)flush();
        // A second is longer than the pre-delay and every comb together.
        if(!silent||level()>reverbFloor)quiet=0;
        else if((quiet+=n)>=rate){tank.reset();integrator=0;}
    }
};

inline bool verifySpace14(){
    using namespace juce;
    // Compare the unmodified 0.13 JUCE path using asymmetric impulses and
    // automated amount changes. The processing stride intentionally differs
    // from the allocated wet scratch block.
    for(int rate:{44100,48000,96000}){
        TrackSpace space;
        space.prepare(rate,117,{},.15f);
        Reverb ref;
        Reverb::Parameters p;
        p.roomSize=.78f;p.damping=.48f;p.width=.85f;
        AudioBuffer<float> a(2,233),b(2,233);
        for(int k=0;k<64;++k){
            const float mix=k<8?.15f:k<24?.81f:k<39?.22f:.45f;
            p.wetLevel=mix*.38f;p.dryLevel=.5f*(1.f-mix*.14f);
            ref.setParameters(p);
            if(!k)ref.setSampleRate(rate);
            a.clear();
            if(!(k%5)){a.setSample(0,3,.42f);a.setSample(1,57,-.21f);}
            b.makeCopyOf(a);
            ref.processStereo(a.getWritePointer(0),a.getWritePointer(1),233);
            space.process(b,mix);
            for(int ch=0;ch<2;++ch)for(int n=0;n<233;++n)
                if(!(std::abs(a.getSample(ch,n)-b.getSample(ch,n))<1.e-6f))return false;
        }
        // Turning the amount all the way down sleeps the tank after its
        // automation ramp. Waking it must not replay the previous tail.
        a.clear();
        for(int k=0;k<8;++k){b.clear();space.process(b,0);}
        b.clear();b.setSample(0,1,-.4f);b.setSample(1,2,.3f);a.makeCopyOf(b);
        space.process(b,0);
        for(int ch=0;ch<2;++ch)for(int n=0;n<233;++n)
            if(a.getSample(ch,n)!=b.getSample(ch,n))return false;
        for(int k=0;k<32;++k){
            b.clear();space.process(b,.9f);
            if(b.getMagnitude(0,233)!=0)return false;
        }
        space.configure({},1.f,true);
        for(int k=0;k<8;++k){b.clear();space.process(b,0);}
        space.reset();
        b.clear();b.setSample(0,0,.5f);space.process(b,1.f);
        if(std::abs(b.getSample(0,0)-.43f)>1.e-6f)return false;
        // Delay moves only the return. A zero width wet path is mono.
        SpaceSettings shape;shape.width=0;shape.preDelayMs=250;
        const int lag=roundToInt(rate*.25);
        const int first=rate*1116/44100+lag;
        AudioBuffer<float> impulse(2,first+rate/8);
        impulse.clear();impulse.setSample(0,0,.5f);
        space.prepare(rate,151,shape,1.f);space.process(impulse,1.f);
        if(std::abs(impulse.getSample(0,0)-.43f)>1.e-6f||impulse.getSample(1,0)!=0||
           impulse.getMagnitude(1,first-1)!=0||std::abs(impulse.getSample(0,first))<.0001f)return false;
        for(int n=first;n<impulse.getNumSamples();++n)
            if(impulse.getSample(0,n)!=impulse.getSample(1,n))return false;
        space.reset();impulse.clear();space.process(impulse,1.f);
        if(impulse.getMagnitude(0,impulse.getNumSamples())!=0)return false;
        // The low cut attenuates a held DC step before it enters the tank.
        // The right channel contains exclusively the wet path in this test.
        shape.preDelayMs=0;
        auto tail=[&](float cutoff){
            shape.lowCutHz=cutoff;
            space.prepare(rate,256,shape,1.f);
            impulse.clear();FloatVectorOperations::fill(impulse.getWritePointer(0),.1f,impulse.getNumSamples());
            space.process(impulse,1.f);
            return impulse.getRMSLevel(1,rate/4,rate/8);
        };
        const auto raw=tail(0);
        if(!(raw>1.e-4f&&tail(700)<raw*.35f))return false;
        for(int k=0;k<60;++k){
            shape.preDelayMs=k%2?250.f:3.f;
            shape.lowCutHz=k%3?1500.f:0.f;
            shape.roomSize=k%2?1.f:0.f;
            shape.damping=k%4?0.f:1.f;
            space.configure(shape,.5f,true);
            b.clear();b.setSample(0,0,.2f);space.process(b,.35f);
            for(int ch=0;ch<2;++ch)for(int n=0;n<233;++n)
                if(!std::isfinite(b.getSample(ch,n)))return false;
        }
    }
    return true;
}
}
