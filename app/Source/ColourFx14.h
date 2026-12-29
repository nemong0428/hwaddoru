#pragma once
#include <JuceHeader.h>
#include "ColourSettings14.h"
#include <array>
#include <cmath>
#include <limits>

namespace hw {

// Zero added through-path latency. All delay storage is reserved by prepare().
// The two channels share control ramps and a hold clock, never audio history.
class ColourFx {
    using Ramp=juce::SmoothedValue<float>;
    using LogRamp=juce::SmoothedValue<double,juce::ValueSmoothingTypes::Multiplicative>;
    double sampleRate=0;
    bool fresh=true;
    ColourSettings last;
    Ramp low, high, damping, amount, crush, wet, speed, depth;
    LogRamp tuning;
    double filterG=0, filterK=0, coefficient=0;
    struct State {double band=0,low=0;};
    std::array<State,2> state{};
    struct Hold {
        int bits=16, count=1, remaining=0;
        float left=0, right=0;
        void capture(float l,float r) noexcept {
            if(!remaining){
                const auto scale=(float)(1u<<(bits-1));
                // Two's complement quantization with an exact zero code.
                auto pcm=[scale](float x){
                    return std::round(juce::jlimit(-1.f,1.f-1.f/scale,x)*scale)/scale;
                };
                left=pcm(l);right=pcm(r);remaining=count;
            }
            --remaining;
        }
    };
    Hold current, previous;
    int switching=0, switchLength=1;
    juce::AudioBuffer<float> delay;
    int write=0, valid=0;
    int zeros=0; // Silent frames in a row at the newest end of the delay line.
    double phase=0;

    static float finite(float sample) noexcept {
        return std::isfinite(sample)?juce::jlimit(-1.e6f,1.e6f,sample):0.f;
    }
    static float mix(float a,float b,float w) noexcept {
        return w>=1.f?b:a+(b-a)*w;
    }
    template<class R,class V>
    void target(R& r,V value) noexcept {
        if(fresh)r.setCurrentAndTargetValue(value);
        else r.setTargetValue(value);
    }
    void update(const ColourSettings& t) noexcept {
        const bool filter=t.filter&&!t.bypass;
        const float gain=t.bypass?0.f:t.drive;
        if(!fresh&&t==last)return;
        target(low,filter&&t.filter==1?1.f:0.f);
        target(high,filter&&t.filter==2?1.f:0.f);
        if(fresh||t.cutoff!=last.cutoff){
            const double cutoff=juce::jmin((double)t.cutoff,.475*sampleRate);
            target(tuning,std::tan(juce::MathConstants<double>::pi*cutoff/sampleRate));
        }
        target(damping,1.f/t.resonance);
        if(fresh||gain!=(last.bypass?0.f:last.drive))
            target(amount,std::pow(10.f,.1f*gain)-1.f);
        target(crush,t.bypass?0.f:t.crushMix);
        target(wet,t.bypass?0.f:t.chorusMix);
        target(speed,t.chorusRate);
        target(depth,t.chorusDepth);
        last=t;fresh=false;
    }
    float filter(float x,State& s,float lp,float hp) const noexcept {
        // Topology-preserving state variable filter. Both outputs use the
        // same integrators, including during a live low/high-pass switch.
        const double hi=(x-(filterK+filterG)*s.band-s.low)*coefficient;
        const double band=filterG*hi+s.band;
        const double lo=filterG*band+s.low;
        s.band=filterG*hi+band;s.low=filterG*band+lo;
        return (float)(x+(lo-x)*lp+(hi-x)*hp);
    }
    static float saturate(float x,float strength,float makeup) noexcept {
        // Symmetric, smooth transfer. Preserve the level at +/- 0.25,
        // limit large transients, and converge to identity at zero drive.
        return x*makeup/std::sqrt(1.f+strength*x*x);
    }
    void crushFrame(float& l,float& r,float blend) noexcept {
        if(!switching&&(current.bits!=last.bits||current.count!=last.hold)){
            previous=current;
            current={last.bits,last.hold};
            switching=switchLength;
        }
        current.capture(l,r);
        float a=current.left,b=current.right;
        if(switching){
            previous.capture(l,r);
            const float ratio=1.f-(float)--switching/(float)switchLength;
            a=mix(previous.left,a,ratio);
            b=mix(previous.right,b,ratio);
        }
        l=mix(l,a,blend);r=mix(r,b,blend);
    }
    float tap(int channel,double lag) const noexcept {
        const int n=(int)lag;
        const float t=(float)(lag-n);
        const float* data=delay.getReadPointer(channel);
        auto at=[&](int k){
            if(k>valid)return 0.f;
            const int i=write-k;
            return data[i<0?i+delay.getNumSamples():i];
        };
        // Four-point cubic interpolation keeps moving taps continuous.
        const float a=at(n-1),b=at(n),c=at(n+1),d=at(n+2);
        return b+.5f*t*((c-a)+t*((2*a-5*b+4*c-d)+t*(3*(b-c)+d-a)));
    }
    void chorusFrame(float& l,float& r,float blend,float hz,float ms) noexcept {
        ms=juce::jlimit(0.f,12.f,ms);
        const double frames=sampleRate*.001;
        const double angle=phase*juce::MathConstants<double>::twoPi;
        const auto a=tap(0,frames*(15.+ms*std::sin(angle)));
        const auto b=tap(1,frames*(15.+ms*std::cos(angle)));
        phase+=hz/sampleRate;
        if(phase>=1.)phase-=1.;
        delay.setSample(0,write,l);delay.setSample(1,write,r);
        if(++write==delay.getNumSamples())write=0;
        if(valid<delay.getNumSamples())++valid;
        zeros=l==0&&r==0?juce::jmin(zeros+1,delay.getNumSamples()):0; // As written, before the mix.
        l=mix(l,a,blend);r=mix(r,b,blend);
    }
    // Silence in and nothing left inside. Only the chorus clock and the write position
    // move on, one step per frame, so that the next sound meets the same modulation.
    bool rest(const ColourSettings& t,int samples) noexcept {
        for(const auto* v:{&low,&high,&damping,&amount,&crush,&wet,&speed,&depth})if(v->isSmoothing())return false;
        if(tuning.isSmoothing()||crush.getCurrentValue()>0)return false;
        const bool chorus=wet.getCurrentValue()>0;
        if(chorus&&zeros<delay.getNumSamples())return false;
        switching=0;current={t.bits,t.hold};
        if(!chorus){if(valid){phase=0;write=valid=zeros=0;}return true;}
        const double step=speed.getCurrentValue()/sampleRate;
        for(int i=0;i<samples;++i){phase+=step;if(phase>=1.)phase-=1.;}
        write=(write+samples)%delay.getNumSamples();
        return true;
    }
    bool live() const noexcept {
        return low.getCurrentValue()>0 || high.getCurrentValue()>0 ||
            amount.getCurrentValue()>0 || crush.getCurrentValue()>0 || wet.getCurrentValue()>0;
    }
public:
    void prepare(double sr){
        if(!std::isfinite(sr)||sr<8000||sr>768000)sr=48000;
        if(sr==sampleRate)return;
        sampleRate=sr;
        delay.setSize(2,(int)std::ceil(.027*sr)+4);
        switchLength=juce::jmax(1,juce::roundToInt(sr*.004));
        for(auto* r:{&low,&high,&damping,&amount,&crush,&wet,&speed})r->reset(sr,.008);
        depth.reset(sr,.045);
        tuning.reset(sr,.008);
        reset();
    }
    void reset() noexcept {
        fresh=true;state={};filterG=filterK=coefficient=0;
        phase=0;write=valid=zeros=0;switching=0;
        current={};previous={};
    }
    void process(juce::AudioBuffer<float>& stereo,const ColourSettings& settings) noexcept {
        if(!sampleRate||stereo.getNumChannels()<2||stereo.getNumSamples()==0)return;
        const ColourSettings t=settings.valid()?settings:ColourSettings{};
        if(fresh)current={t.bits,t.hold};
        update(t);
        if(!t.active()&&!live()){
            const int n=stereo.getNumSamples();
            if(tuning.isSmoothing())tuning.skip(n);
            if(damping.isSmoothing())damping.skip(n);
            if(depth.isSmoothing())depth.skip(n);
            if(speed.isSmoothing())speed.skip(n);
            current.bits=t.bits;current.count=t.hold;
            return;
        }
        const int samples=stereo.getNumSamples();
        const bool quiet=stereo.getMagnitude(0,0,samples)==0&&stereo.getMagnitude(1,0,samples)==0;
        const bool still=quiet&&state[0].band==0&&state[0].low==0&&state[1].band==0&&state[1].low==0;
        if(still&&rest(t,samples))return;
        auto* l=stereo.getWritePointer(0);
        auto* r=stereo.getWritePointer(1);
        for(int i=0;i<samples;++i){
            float a=finite(l[i]),b=finite(r[i]);
            const float lp=low.getNextValue(),hp=high.getNextValue();
            const double g=tuning.getNextValue(),k=damping.getNextValue();
            if(lp>0||hp>0){
                if(g!=filterG||k!=filterK){
                    filterG=g;filterK=k;
                    coefficient=1./(1.+g*(g+k));
                }
                a=filter(a,state[0],lp,hp);b=filter(b,state[1],lp,hp);
            }else if(filterG){
                state={};filterG=0;
            }
            const float d=amount.getNextValue();
            if(d>0){
                const float makeup=std::sqrt(1.f+d*.0625f);
                a=saturate(a,d,makeup);b=saturate(b,d,makeup);
            }
            const float c=crush.getNextValue();
            if(c>0)crushFrame(a,b,c);
            else {switching=0;current={t.bits,t.hold};}
            const float w=wet.getNextValue(),hz=speed.getNextValue(),ms=depth.getNextValue();
            if(w>0)chorusFrame(a,b,w,hz,ms);
            else if(valid){phase=0;write=valid=zeros=0;}
            l[i]=finite(a);r[i]=finite(b);
        }
        // Drop the rest of a filter tail that is far below any audio.
        if(quiet&&!still){
            bool faint=true;
            for(const auto& s:state)faint&=std::abs(s.band)<1.e-30&&std::abs(s.low)<1.e-30;
            if(faint)state={};
        }
    }
};

// In-memory impulses, DC steps and bounded test data only.
inline bool verifyColour14() {
    using Buffer=juce::AudioBuffer<float>;
    auto fixture=[](Buffer& block){
        for(int ch=0;ch<2;++ch)for(int i=0;i<block.getNumSamples();++i)
            block.setSample(ch,i,(float)((i*(ch?71:37)+15)%193-96)/128.f);
    };
    auto equals=[](const Buffer& a,const Buffer& b){
        for(int ch=0;ch<2;++ch)for(int i=0;i<a.getNumSamples();++i)
            if(a.getSample(ch,i)!=b.getSample(ch,i))return false;
        return true;
    };
    ColourFx fx;
    ColourSettings s;
    if(!s.valid()||s.active())return false;
    fx.prepare(48000);
    Buffer input(2,4099);fixture(input);
    auto out=input;
    fx.process(out,s);
    if(!equals(input,out))return false;
    s.filter=1;s.cutoff=500;
    out.clear();
    std::fill_n(out.getWritePointer(0),4099,.5f);
    fx.reset();fx.process(out,s);
    if(out.getMagnitude(1,0,4099)!=0||std::abs(out.getSample(0,4098)-.5f)>.0001f)return false;
    s.filter=2;
    std::fill_n(out.getWritePointer(0),4099,.5f);fx.process(out,s);
    if(std::abs(out.getSample(0,0)-.5f)>.01f||std::abs(out.getSample(0,4098))>.0001f)return false;
    s={};s.drive=18;
    out.clear();out.setSample(0,0,.25f);out.setSample(1,0,-.25f);
    out.setSample(0,1,1);out.setSample(1,1,-1);
    fx.reset();fx.process(out,s);
    if(std::abs(out.getSample(0,0)-.25f)>1.e-6f||out.getSample(0,1)>.4f||
       out.getSample(0,1)<.25f||out.getSample(0,1)!=-out.getSample(1,1))return false;
    s={};s.bits=3;s.hold=5;s.crushMix=1;
    Buffer held(2,13);held.clear();held.setSample(0,0,.61f);held.setSample(1,5,-.43f);
    fx.reset();
    for(int i=0;i<13;i+=3){
        Buffer part(held.getArrayOfWritePointers(),2,i,juce::jmin(3,13-i));
        fx.process(part,s);
    }
    for(int i=0;i<13;++i)
        if(held.getSample(0,i)!=(i<5?.5f:0.f)||held.getSample(1,i)!=(i>=5&&i<10?-.5f:0.f))return false;
    s.crushMix=.25f;fx.reset();held.clear();held.setSample(0,0,.61f);fx.process(held,s);
    if(held.getSample(0,1)!=.125f||std::abs(held.getSample(0,0)-.5825f)>1.e-6f)return false;
    s={};s.chorusMix=1;s.chorusDepth=0;
    out.clear();out.setSample(0,0,1);out.setSample(1,7,-1);
    fx.reset();fx.process(out,s);
    if(out.getSample(0,720)!=1.f||out.getSample(1,727)!=-1.f||out.getMagnitude(0,720)!=0)return false;
    s.chorusDepth=7;out.clear();out.setSample(0,0,1);out.setSample(1,0,1);
    fx.reset();fx.process(out,s);
    if(out.getMagnitude(0,650,180)<.4f||out.getMagnitude(1,650,180)!=0||out.getMagnitude(1,950,160)<.4f)return false;

    // The same render must not depend on buffer boundaries, seek history or
    // a harmless prepare call made by an unrelated mixer change.
    s.filter=1;s.cutoff=3800;s.resonance=3;s.drive=15;
    s.bits=9;s.hold=7;s.crushMix=.43f;s.chorusMix=.38f;
    for(double rate:{44100.,48000.,96000.,192000.}){
        fx.prepare(rate);fx.reset();out=input;fx.process(out,s);
        Buffer parts=input;fx.reset();
        for(int n=0;n<4099;n+=73){
            fx.prepare(rate);
            Buffer part(parts.getArrayOfWritePointers(),2,n,juce::jmin(73,4099-n));
            fx.process(part,s);
        }
        if(!equals(out,parts)||equals(out,input))return false;
        auto off=s;off.bypass=true;fx.process(parts,off);
        parts=input;fx.process(parts,off);
        if(!equals(input,parts))return false;
    }
    fx.prepare(8000);fx.reset();
    s.chorusDepth=12;s.chorusRate=8;s.resonance=8;
    for(int n=0;n<90;++n){
        s.filter=1+n%2;s.cutoff=n%2?20.f:20000.f;s.bits=2+n%15;s.hold=1+n%64;
        Buffer part(input.getArrayOfWritePointers(),2,n*37,37);
        part.setSample(0,0,std::numeric_limits<float>::quiet_NaN());
        part.setSample(1,0,std::numeric_limits<float>::infinity());
        fx.process(part,s);
        for(int ch=0;ch<2;++ch)for(int i=0;i<37;++i)
            if(!std::isfinite(part.getSample(ch,i)))return false;
    }
    s.cutoff=std::numeric_limits<float>::quiet_NaN();
    if(s.valid())return false;
    return true;
}
}
