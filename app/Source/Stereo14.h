#pragma once
#include "Model.h"

namespace hw {
// Final track utility before the channel fader and sends. Mono Below rolls
// the side signal off at 6 dB/oct while leaving the mid signal untouched.
class StereoStage {
    juce::SmoothedValue<float> width,trim,left,right,swap,pole,blend;
    float sideMemory=0;
    double rate=0;
    bool first=true;
    StereoSettings previous;
public:
    void reset() noexcept {first=true;sideMemory=0;}
    void prepare(double sr)noexcept{
        if(rate==sr)return;
        rate=sr;
        for(auto* s:{&width,&trim,&left,&right,&swap,&pole,&blend})s->reset(sr,.008);
        reset();
    }
    void process(juce::AudioBuffer<float>& buffer,const StereoSettings& s)noexcept{
        using namespace juce;
        if(first||previous!=s){
            auto set=[this](auto& ramp,float value){
                if(first)ramp.setCurrentAndTargetValue(value);
                else ramp.setTargetValue(value);
            };
            set(trim,Decibels::decibelsToGain(s.trimDb));set(width,s.width);
            set(left,s.invertLeft?-1.f:1.f);set(right,s.invertRight?-1.f:1.f);
            set(swap,s.swap?-1.f:1.f);
            set(blend,s.monoBelowHz>0?1.f:0.f);
            if(first||s.monoBelowHz>0)set(pole,(float)(1.-std::exp(-MathConstants<double>::twoPi*s.monoBelowHz/jmax(8000.,rate))));
            previous=s;first=false;
        }
        if(s==StereoSettings{}&&!trim.isSmoothing()&&!width.isSmoothing()&&!left.isSmoothing()
             &&!right.isSmoothing()&&!swap.isSmoothing()&&!blend.isSmoothing()){sideMemory=0;return;}
        auto* l=buffer.getWritePointer(0);auto* r=buffer.getWritePointer(1);
        if(!trim.isSmoothing()&&!width.isSmoothing()&&!left.isSmoothing()&&!right.isSmoothing()
           &&!swap.isSmoothing()&&!blend.isSmoothing()&&blend.getCurrentValue()==0){
            // Settled controls and no low band to fold. The same sums without the ramps.
            sideMemory=0;pole.skip(buffer.getNumSamples());
            const float turnL=left.getCurrentValue(),turnR=right.getCurrentValue();
            const float wide=width.getCurrentValue()*swap.getCurrentValue(),gain=trim.getCurrentValue();
            for(int i=0;i<buffer.getNumSamples();++i){
                const float x=l[i]*turnL,y=r[i]*turnR;
                const float mid=.5f*(x+y);
                float side=.5f*(x-y);
                side*=wide;
                l[i]=(mid+side)*gain;r[i]=(mid-side)*gain;
            }
            return;
        }
        for(int i=0;i<buffer.getNumSamples();++i){
            const float x=l[i]*left.getNextValue(),y=r[i]*right.getNextValue();
            const float mid=.5f*(x+y);
            float side=.5f*(x-y);
            const float a=pole.getNextValue();
            const float wet=blend.getNextValue();
            if(wet>0){
                sideMemory+=a*(side-sideMemory);
                side-=wet*sideMemory;
            }else sideMemory=0;
            side*=width.getNextValue()*swap.getNextValue();
            const auto gain=trim.getNextValue();
            l[i]=(mid+side)*gain;r[i]=(mid-side)*gain;
        }
    }
};
}
