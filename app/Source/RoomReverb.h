#pragma once
#include <JuceHeader.h>
#include <array>
#include <vector>

namespace hw {
// juce::Reverb with the same arithmetic in the same order, so its output is the same to
// the last bit (see verifyRoomReverb). JUCE divides integers 24 times per sample to wrap
// its delay lines and runs the 16 combs one after another. A project with a reverb on
// every track spent more time there than in any other effect. The freeze mode is left out.
class RoomReverb {
    static constexpr int combs=8, passes=4;
    struct Line {
        int start=0,size=0,at=0;
    };
    std::array<Line,2*combs> comb;
    std::array<Line,2*passes> pass;
    std::array<float,2*combs> last{};
    std::vector<float> memory;
    juce::SmoothedValue<float> damping,feedback,dryGain,wetGain1,wetGain2;
    float gain=.015f;

    // As long as no line wraps, every index is a plain offset.
    void run(float* left,float* right,int count,float damp,float feed,float dry,float wet1,float wet2) noexcept {
        std::array<float*,2*combs> c;
        std::array<float*,2*passes> a;
        for(size_t j=0;j<c.size();++j)c[j]=memory.data()+comb[j].start+comb[j].at;
        for(size_t j=0;j<a.size();++j)a[j]=memory.data()+pass[j].start+pass[j].at;
        const float open=1.f-damp;
        float held[2*combs],out[2*combs],next[2*combs];
        std::copy(last.begin(),last.end(),held);
        for(int i=0;i<count;++i){
            const float input=(left[i]+right[i])*gain;
            for(int j=0;j<2*combs;++j)out[j]=c[(size_t)j][i];
            for(int j=0;j<2*combs;++j){
                held[j]=(out[j]*open)+(held[j]*damp);
                JUCE_UNDENORMALISE(held[j]);
                next[j]=input+(held[j]*feed);
                JUCE_UNDENORMALISE(next[j]);
            }
            for(int j=0;j<2*combs;++j)c[(size_t)j][i]=next[j];
            float l=0,r=0;
            for(int j=0;j<combs;++j){l+=out[j];r+=out[combs+j];}
            for(int j=0;j<passes;++j){
                auto& x=a[(size_t)j][i];
                auto& y=a[(size_t)(passes+j)][i];
                const float bufferedL=x,bufferedR=y;
                float toL=l+(bufferedL*.5f),toR=r+(bufferedR*.5f);
                JUCE_UNDENORMALISE(toL);
                JUCE_UNDENORMALISE(toR);
                x=toL;y=toR;
                l=bufferedL-l;r=bufferedR-r;
            }
            left[i]=l*wet1+r*wet2+left[i]*dry;
            right[i]=r*wet1+l*wet2+right[i]*dry;
        }
        std::copy(std::begin(held),std::end(held),last.begin());
        const auto advance=[count](Line& line){if((line.at+=count)==line.size)line.at=0;};
        for(auto& line:comb)advance(line);
        for(auto& line:pass)advance(line);
    }
public:
    using Parameters=juce::Reverb::Parameters;
    RoomReverb(){setParameters({});setSampleRate(44100.);}
    void setParameters(const Parameters& p) noexcept {
        const float wet=p.wetLevel*3.f;
        dryGain.setTargetValue(p.dryLevel*2.f);
        wetGain1.setTargetValue(.5f*wet*(1.f+p.width));
        wetGain2.setTargetValue(.5f*wet*(1.f-p.width));
        damping.setTargetValue(p.damping*.4f);
        feedback.setTargetValue(p.roomSize*.28f+.7f);
    }
    void setSampleRate(double sampleRate){
        constexpr int combTunings[]{1116,1188,1277,1356,1422,1491,1557,1617}; // at 44100 Hz
        constexpr int passTunings[]{556,441,341,225};
        const int rate=(int)sampleRate;
        int total=0;
        const auto place=[&](Line& line,int tuning){line={total,(rate*tuning)/44100,0};total+=line.size;};
        for(int j=0;j<combs;++j)for(int ch=0;ch<2;++ch)place(comb[(size_t)(ch*combs+j)],combTunings[j]+ch*23);
        for(int j=0;j<passes;++j)for(int ch=0;ch<2;++ch)place(pass[(size_t)(ch*passes+j)],passTunings[j]+ch*23);
        memory.resize((size_t)total);
        reset();
        for(auto* v:{&damping,&feedback,&dryGain,&wetGain1,&wetGain2})v->reset(sampleRate,.01);
    }
    void reset() noexcept {
        std::fill(memory.begin(),memory.end(),0.f);
        last.fill(0.f);
    }
    void processStereo(float* left,float* right,int count) noexcept {
        while(count>0){
            int n=count;
            for(auto* v:{&damping,&feedback,&dryGain,&wetGain1,&wetGain2})if(v->isSmoothing())n=1;
            for(const auto& line:comb)n=juce::jmin(n,line.size-line.at);
            for(const auto& line:pass)n=juce::jmin(n,line.size-line.at);
            const float damp=damping.getNextValue(),feed=feedback.getNextValue();
            const float dry=dryGain.getNextValue(),wet1=wetGain1.getNextValue(),wet2=wetGain2.getNextValue();
            run(left,right,n,damp,feed,dry,wet1,wet2);
            left+=n;right+=n;count-=n;
        }
    }
};

inline bool verifyRoomReverb(){
    juce::Random random(29);
    for(const int rate:{44100,48000,96000}){
        juce::Reverb plain;RoomReverb room;
        juce::Reverb::Parameters p;
        p.roomSize=.8f;p.damping=.3f;p.width=.6f;p.wetLevel=.3f;p.dryLevel=.4f;
        plain.setParameters(p);room.setParameters(p);
        plain.setSampleRate(rate);room.setSampleRate(rate);
        juce::AudioBuffer<float> a(2,700),b(2,700);
        for(int k=0;k<120;++k){
            const int n=1+random.nextInt(700);
            for(int ch=0;ch<2;++ch)for(int i=0;i<n;++i)a.setSample(ch,i,k<70?random.nextFloat()-.5f:0.f);
            b.makeCopyOf(a);
            if(k%9==4){
                p.roomSize=random.nextFloat();p.damping=random.nextFloat();
                p.width=random.nextFloat();p.wetLevel=random.nextFloat();
                plain.setParameters(p);room.setParameters(p);
            }
            if(k==60){plain.reset();room.reset();}
            plain.processStereo(a.getWritePointer(0),a.getWritePointer(1),n);
            room.processStereo(b.getWritePointer(0),b.getWritePointer(1),n);
            for(int ch=0;ch<2;++ch)for(int i=0;i<n;++i)
                if(a.getSample(ch,i)!=b.getSample(ch,i))return false;
        }
    }
    return true;
}
}
