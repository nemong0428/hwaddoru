#pragma once
#include "Model.h"
namespace hw {
inline double audioSourceFrame(const AudioClip& c,double elapsed,double rate) {
    const auto relative=c.reversed?juce::jmax(0.,(c.duration-elapsed)*rate-1.):elapsed*rate;
    return c.sourceOffset*rate+relative;
}
inline float audioFade(const AudioClip& c,double elapsed) {
    const auto shape=[&](double progress) {
        const auto x=(float)juce::jlimit(0.,1.,progress);
        return c.fadeShape==1?std::sin(x*juce::MathConstants<float>::halfPi):c.fadeShape==2?x*x:x;
    };
    float fade=1;
    if(c.fadeIn>0&&elapsed<c.fadeIn)fade=shape(elapsed/c.fadeIn);
    if(c.fadeOut>0&&elapsed>c.duration-c.fadeOut)fade=juce::jmin(fade,shape((c.duration-elapsed)/c.fadeOut));
    return fade;
}
// Linearly map elapsed playback time to the selected source region. The
// timeline may contain tempo changes, so a ratio of beats is insufficient.
inline bool trimAudio(const Project& p,AudioClip& c,double start,double end) {
    const double oldEnd=c.start+p.audioLength(c);
    if(!std::isfinite(start)||!std::isfinite(end)||start<c.start-1.e-7||end>oldEnd+1.e-7||end<=start)return false;
    const double t=p.secondsAt(c.start),full=p.secondsAt(oldEnd)-t;
    if(full<=0)return false;
    const double left=juce::jlimit(0.,1.,(p.secondsAt(start)-t)/full);
    const double right=juce::jlimit(0.,1.,(p.secondsAt(end)-t)/full);
    const double length=(right-left)*c.duration;
    if(length<.001||p.secondsAt(end)-p.secondsAt(start)<.001)return false;
    c.sourceOffset+=(c.reversed?1.-right:left)*c.duration;
    c.start=start;c.duration=length;
    if(c.stretchBeats>0)c.stretchBeats=end-start;
    c.fadeIn=juce::jmin(c.fadeIn,length);c.fadeOut=juce::jmin(c.fadeOut,length);
    return true;
}
inline bool splitAudio(const Project& p,Track& t,int index,double at) {
    if(!juce::isPositiveAndBelow(index,(int)t.audioClips.size())||t.audioClips.size()>=2048)return false;
    auto left=t.audioClips[index],right=left;
    if(!trimAudio(p,left,left.start,at)||!trimAudio(p,right,at,right.start+p.audioLength(right)))return false;
    // A cut must not introduce two dips in an otherwise continuous sound.
    left.fadeOut=0;right.fadeIn=0;
    t.audioClips[index]=left;t.audioClips.insert(t.audioClips.begin()+index+1,right);
    return true;
}
}

namespace hw {
// Find a true overlap with a single, unambiguous neighbour. Nesting and
// three-way intersections cannot be represented by a pair of edge fades.
inline int crossfadePartner(const Project& p,const Track& t,int index){
    if(!juce::isPositiveAndBelow(index,(int)t.audioClips.size()))return -1;
    const auto& c=t.audioClips[index];
    const double end=c.start+p.audioLength(c);
    int hit=-1;
    for(int i=0;i<(int)t.audioClips.size();++i){
        const auto& other=t.audioClips[i];
        if(i==index||other.muted)continue;
        const double stop=other.start+p.audioLength(other);
        if(stop<=c.start+1.e-8||other.start>=end-1.e-8)continue;
        if(hit>=0||!((other.start<c.start&&stop<end)||(other.start>c.start&&stop>end)))return -1;
        hit=i;
    }
    return c.muted?-1:hit;
}
// Fades are saved in source seconds. Convert each edge separately because
// the two clips may have different stretch ratios or span tempo changes.
struct CrossfadePlan {
    int left=-1,right=-1;
    double overlap=0,fullOut=0,fullIn=0;
    AudioClip before,after;

    bool valid()const{return left>=0&&right>=0&&overlap>=.001;}
    bool adjust(int curve,double outPercent,double inPercent){
        if(!valid()||curve<0||curve>2||
           !std::isfinite(outPercent)||outPercent<1||outPercent>100||
           !std::isfinite(inPercent)||inPercent<1||inPercent>100)return false;
        before.fadeOut=fullOut*(outPercent/100.);
        after.fadeIn=fullIn*(inPercent/100.);
        before.fadeShape=after.fadeShape=curve;
        return true;
    }
    bool differs(const Track& t)const{
        if(!valid()||!juce::isPositiveAndBelow(left,(int)t.audioClips.size())||
           !juce::isPositiveAndBelow(right,(int)t.audioClips.size()))return false;
        const auto& a=t.audioClips[(size_t)left];
        const auto& b=t.audioClips[(size_t)right];
        return a.fadeShape!=before.fadeShape||b.fadeShape!=after.fadeShape||
               std::abs(a.fadeOut-before.fadeOut)>1.e-9||std::abs(b.fadeIn-after.fadeIn)>1.e-9;
    }
    void write(Track& t)const{
        if(!differs(t))return;
        auto& a=t.audioClips[(size_t)left];
        auto& b=t.audioClips[(size_t)right];
        a.fadeOut=before.fadeOut;
        b.fadeIn=after.fadeIn;
        a.fadeShape=before.fadeShape;
        b.fadeShape=after.fadeShape;
    }
};
inline CrossfadePlan planCrossfade(const Project& p,const Track& t,int index){
    const int partner=crossfadePartner(p,t,index);
    if(partner<0||t.frozenFile.isNotEmpty()||t.reference)return {};
    CrossfadePlan plan;
    plan.left=index;plan.right=partner;
    if(t.audioClips[index].start>t.audioClips[partner].start)std::swap(plan.left,plan.right);
    const auto& a=t.audioClips[plan.left];const auto& b=t.audioClips[plan.right];
    const double stop=p.secondsAt(a.start+p.audioLength(a)),start=p.secondsAt(b.start);
    const double A=stop-p.secondsAt(a.start),B=p.secondsAt(b.start+p.audioLength(b))-start;
    const double overlap=stop-start;
    if(!(overlap>=.001&&overlap<A&&overlap<B&&a.duration>0&&b.duration>0))return {};
    plan.overlap=overlap;
    plan.before=a;plan.after=b;
    plan.fullOut=juce::jmin(a.duration,overlap*a.duration/A);
    plan.fullIn=juce::jmin(b.duration,overlap*b.duration/B);
    plan.adjust(1,100.,100.);
    return plan;
}
inline bool crossfadeAudio(const Project& p,Track& t,int index){
    const auto plan=planCrossfade(p,t,index);
    if(!plan.valid())return false;
    plan.write(t);
    return true;
}
}
