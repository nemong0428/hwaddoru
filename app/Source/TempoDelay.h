#pragma once
#include "Model.h"

namespace hw::delay {
struct Division { const char* name; double beats; };
inline constexpr Division times[] {
    {"1/64", .0625}, {"1/32", .125}, {"1/16", .25}, {"1/8", .5}, {"1/4", 1.}, {"1/2", 2.}, {"1/1", 4.},
    {"1/32 Dotted", .1875}, {"1/16 Dotted", .375}, {"1/8 Dotted", .75}, {"1/4 Dotted", 1.5}, {"1/2 Dotted", 3.},
    {"1/32 Triplet", 1./12}, {"1/16 Triplet", 1./6}, {"1/8 Triplet", 1./3}, {"1/4 Triplet", 2./3},
    {"1/2 Triplet", 4./3}, {"1/1 Triplet", 8./3}
};
inline int division(double beats) {
    for (size_t i=0;i<std::size(times);++i)
        if (std::abs(times[i].beats-beats)<1.e-8) return (int)i+1;
    return 0;
}
inline juce::String description(double beats) {
    if (auto id=division(beats)) return times[id-1].name;
    return juce::String(beats,4)+" beat";
}

class StereoDelay {
    juce::AudioBuffer<float> line;
    int write=0, valid=0, distance=0, next=0, fade=0, fadeLength=1;
    float filtered[2]{};
    juce::SmoothedValue<float> tone, cross, feedback;
    double rate=0;
    juce::SmoothedValue<float> wet;
    bool following=false,closing=false;
    int pending=0;
    float lastInput=0;
    float read(int channel,int offset) const noexcept {
        // Old audio becomes inaccessible on seek without clearing up to eight
        // seconds of data in the audio callback.
        if (offset>valid) return 0;
        const int at=write-offset;
        return line.getSample(channel,at<0 ? at+line.getNumSamples() : at);
    }
public:
    bool fadingOut25()const noexcept{return closing;}
    void reset() noexcept {
        closing=false;pending=0;
        wet.setCurrentAndTargetValue(wet.getTargetValue());
        lastInput=wet.getTargetValue();
        write=valid=distance=next=fade=0;
        filtered[0]=filtered[1]=0.f;
        for (auto* v:{&tone,&cross,&feedback}) v->setCurrentAndTargetValue(v->getTargetValue());
    }
    void configure(const Track& t,double sr,bool automated) {
        // On a live manual switch-off, return the tail at decreasing
        // gain for 5 ms before retiring the history. Bypass and seeks reset
        // immediately. Repeated mixer updates must not restart this fade.
        if(sr==rate && sr>0 && valid && !t.fxBypass && !automated && t.delayMix<=0 &&
           wet.getCurrentValue()>0.f){
            wet.setTargetValue(0.f);following=false;closing=true;return;
        }
        closing=false;
        if (sr<=0 || t.fxBypass || (!automated && t.delayMix<=0)) {
            reset();
            return;
        }
        if (rate!=sr) {
            rate=sr;
            line.setSize(2,(int)(rate*8)+1);
            fadeLength=juce::jmax(1,(int)(rate*.01));
            for (auto* v:{&tone,&cross,&feedback}) v->reset(fadeLength);
            wet.reset(juce::jmax(1,(int)(rate*.005)));
            reset();
        }
        following=automated;
        if(!following||!valid)wet.setTargetValue(t.delayMix);
        float pole=1;
        if (t.delayHighCutHz>0.f) {
            const double w=juce::MathConstants<double>::twoPi*juce::jlimit(1.,sr*.49,(double)t.delayHighCutHz)/sr;
            const double b=1.-std::cos(w);
            pole=(float)(std::sqrt(b*(b+2.))-b);
        }
        tone.setTargetValue(pole);
        cross.setTargetValue(t.delayPingPong ? 1.f : 0.f);
        feedback.setTargetValue(juce::jlimit(0.f,.85f,t.delayFeedback));
        if (!valid) reset();
    }
    bool begin(double beats,double bpm) noexcept {
        if (line.getNumSamples()<2) return false;
        const double samples=juce::jlimit(1.,(double)(line.getNumSamples()-1),beats*60./juce::jmax(1.,bpm)*rate);
        // Keep legacy truncation but don't let a serialized triplet round
        // down one frame when the exact delay is an integer.
        const int target=(int)(samples+1.e-7);
        pending=target;
        if (!distance) distance=target;
        if (!fade && target!=distance) {
            next=target;
            fade=fadeLength;
        }
        return true;
    }
    void process(float& left,float& right,float mix) noexcept {
        if(!distance)return;
        if(following) {
            // Preserve continuous automation and the exact first value
            // after a seek. Only hard steps need a discontinuity ramp.
            if(valid && std::abs(mix-lastInput)>.05f)wet.setTargetValue(mix);
            else if(!wet.isSmoothing())wet.setCurrentAndTargetValue(mix);
            lastInput=mix;
        }
        mix=wet.getNextValue();
        float l=read(0,distance), r=read(1,distance);
        if (fade) {
            const float x=1.f-(float)fade/(float)fadeLength;
            const float alpha=x*x*(3.f-2.f*x);
            l+=(read(0,next)-l)*alpha;
            r+=(read(1,next)-r)*alpha;
            if (!--fade) {
                distance=next;
                if(pending!=distance){next=pending;fade=fadeLength;}
            }
        }
        const float cutoff=tone.getNextValue(), amount=feedback.getNextValue();
        if (cutoff==1.f) {
            filtered[0]=l; filtered[1]=r;
        } else {
            filtered[0]+=cutoff*(l-filtered[0]);
            filtered[1]+=cutoff*(r-filtered[1]);
        }
        const float ping=cross.getNextValue();
        float sendL=left+filtered[0]*amount, sendR=right+filtered[1]*amount;
        if (ping>0.f) {
            // Start with one centred feed on the left. Cross-feedback alone
            // would leave a centre-panned source in the middle forever.
            const float toL=.5f*(left+right)+filtered[1]*amount;
            const float toR=filtered[0]*amount;
            sendL=(1.f-ping)*sendL+ping*toL;
            sendR=(1.f-ping)*sendR+ping*toR;
        }
        line.setSample(0,write,sendL);
        line.setSample(1,write,sendR);
        if (++write==line.getNumSamples()) write=0;
        if (valid<line.getNumSamples()) ++valid;
        left+=l*mix;
        right+=r*mix;
        if(closing&&!wet.isSmoothing())reset();
    }
};
}
