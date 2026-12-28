#pragma once
#include <algorithm>
#include <array>
#include <cmath>
namespace hw {
// Stereo-linked sample-peak protection. Threshold is relative to the ceiling:
// turning it down raises the input, so 0 dB preserves the former gain stage.
class MixOutput {
public:
    void prepare(double sampleRate) noexcept {
        rate=sampleRate>0?sampleRate:48000;
        release=std::exp(-1.0/(rate*.080));
        releaseMs=80;gain=drive=targetDrive=1;
        thresholdDb=0;ceilingDb=-.17547849f;ceiling=.98f;
        rampLeft=0;fresh=true;
    }
    void reset() noexcept {gain=1;fresh=true;rampLeft=0;drive=targetDrive;}
    void configure(float threshold,float limit,float ms) noexcept {
        if(!std::isfinite(threshold))threshold=0;
        if(!std::isfinite(limit))limit=-.17547849f;
        if(!std::isfinite(ms))ms=80;
        if(ms!=releaseMs){
            releaseMs=std::clamp(ms,5.f,1000.f);
            release=std::exp(-1.0/(rate*releaseMs*.001));
        }
        if(limit!=ceilingDb){
            ceilingDb=std::clamp(limit,-12.f,0.f);
            ceiling=ceilingDb==-.17547849f?.98f:std::pow(10.f,ceilingDb*.05f);
        }
        if(threshold!=thresholdDb){
            thresholdDb=std::clamp(threshold,-24.f,0.f);
            targetDrive=std::pow(10.f,-thresholdDb*.05f);
            if(fresh)drive=targetDrive;
            else{
                rampLeft=std::max(1,(int)(rate*.008));
                step=(targetDrive-drive)/rampLeft;
            }
        }
        fresh=false;
    }
    float process(float& left,float& right,float master) noexcept {
        if(rampLeft)drive=--rampLeft?drive+step:targetDrive;
        if(drive!=1)master*=drive;
        left=std::isfinite(left)?left*master:0;right=std::isfinite(right)?right*master:0;
        if(!std::isfinite(left))left=0;
        if(!std::isfinite(right))right=0;
        const float peak=std::max(std::abs(left),std::abs(right));
        const float needed=peak>ceiling?ceiling/peak:1.f;
        gain=std::min(needed,(float)(1-(1-gain)*release));
        left*=gain;right*=gain;
        return gain;
    }
private:
    float gain=1,drive=1,targetDrive=1,step=0;
    double rate=48000,release=0;
    float thresholdDb=0,ceilingDb=-.17547849f,releaseMs=80,ceiling=.98f;
    int rampLeft=0;
    bool fresh=true;
};

// The monitor is downstream of the mix, output meter and loudness tap.
// Crossfade coefficient matrices rather than the transport or the dry signal.
class MasterListen {
    using Matrix=std::array<float,4>;
    static constexpr Matrix matrix[]={
        {{1,0,0,1}}, {{.5f,.5f,.5f,.5f}}, {{.5f,-.5f,.5f,-.5f}},
        {{1,0,1,0}}, {{0,1,0,1}}
    };
    Matrix current=matrix[0],increment{};
    int selected=0,length=240,remaining=0;
public:
    void prepare(double sr) noexcept {
        selected=remaining=0;current=matrix[0];length=std::max(1,(int)(sr*.005));
    }
    void process(float* l,float* r,int count,int mode) noexcept {
        if(mode<0||mode>4)mode=0;
        if(mode!=selected){
            selected=mode;remaining=length;
            for(int i=0;i<4;++i)increment[i]=(matrix[selected][i]-current[i])/length;
        }
        if(!remaining&&!selected)return;
        for(int n=0;n<count;++n){
            if(remaining){
                if(!--remaining)current=matrix[selected];
                else for(int i=0;i<4;++i)current[i]+=increment[i];
            }
            const float a=l[n],b=r[n];
            l[n]=a*current[0]+b*current[1];
            r[n]=a*current[2]+b*current[3];
        }
    }
};
}
