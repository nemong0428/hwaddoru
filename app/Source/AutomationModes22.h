#pragma once
#include "FxAutomation.h"

namespace hw::automation {
// A held Latch is a single horizontal segment, independent of playback length.
inline void holdUntil22(AutomationClip& c,double now){
    if(c.points.empty()||now<=c.start+c.length||now>65536.)return;
    c.length=now-c.start;
    auto& p=c.points;
    if(p.size()>1&&p.back().value==p[p.size()-2].value)p.back().beat=c.length;
    else p.push_back({c.length,p.back().value});
}

// Trim is a signed gesture in parameter units. Resolve against an immutable
// source only at commit, so we neither flatten the old curve at the GUI tick
// rate nor store an extra, version-dependent playback layer.
inline bool resolveTrim22(const Track& t,AutomationClip& delta,float manual){
    const auto& limit=spec(delta.target);
    const auto clamp=[&](float v){return juce::jlimit(limit.min,limit.max,v);};
    const double start=delta.start,end=start+delta.length;
    std::vector<double> knots;
    for(const auto& p:delta.points)knots.push_back(p.beat);
    for(const auto& c:t.automationClips){
        if(c.target!=delta.target||c.muted||c.start>=end||c.start+c.length<=start)continue;
        for(const auto& p:c.points){
            double x=c.start+p.beat-start;
            if(x>1.e-9&&x<delta.length-1.e-9)knots.push_back(x);
        }
    }
    std::sort(knots.begin(),knots.end());
    knots.erase(std::unique(knots.begin(),knots.end(),[](double a,double b){return b-a<1.e-10;}),knots.end());
    std::vector<AutomationPoint> out;
    const float tolerance=(limit.max-limit.min)*1.e-5f;
    for(size_t i=1;i<knots.size();++i){
        if(out.size()>=65536)return false;
        const auto a=knots[i-1],b=knots[i],mid=start+(a+b)*.5;
        const auto k=delta.target;
        const auto it=std::upper_bound(t.automationClips.begin(),t.automationClips.end(),mid,
            [k](double beat,const auto& c){return k<c.target||(k==c.target&&beat<c.start);});
        const auto* c=it==t.automationClips.begin()?nullptr:&*std::prev(it);
        if(c&&(c->target!=k||c->muted||mid>=c->start+c->length||c->points.size()<2))c=nullptr;
        float tension=0,initial=manual;
        bool step=false;
        if(c){
            auto right=std::upper_bound(c->points.begin(),c->points.end(),mid-c->start,
                [](double x,const auto& p){return x<p.beat;});
            if(right!=c->points.begin()&&right!=c->points.end()){
                const auto& p=*std::prev(right);
                if(p.shape==1){step=true;initial=p.value;}
                if(p.shape==2)tension=juce::jlimit(-1.f,1.f,(float)(p.curve*(b-a)/(right->beat-p.beat)));
            }
        }
        const auto raw=[&](double x){
            return (c&&!step?c->valueAt(start+x-c->start):initial)+delta.valueAt(x);
        };
        const float first=raw(a),last=raw(b);
        // Preserve actual discontinuities at clip edges and Step knots. A
        // changing offset over a Step may itself end in a jump.
        if(!out.empty()&&std::abs(out.back().value-clamp(first))>tolerance){
            auto& p=out[out.size()-2];
            if(p.value==out.back().value){p.shape=1;out.pop_back();}
            else {out.back().beat=a-juce::jmin(1.e-8,(a-p.beat)*.25);out.back().shape=1;}
        }else if(!out.empty())out.pop_back();
        out.push_back({a,clamp(first)});
        if(delta.valueAt(a)==delta.valueAt(b)&&first==clamp(first)&&last==clamp(last)){
            out.back().shape=step?1:tension!=0?2:0;out.back().curve=tension;
            out.push_back({b,last});
        }else{
            // Moving offset + curved source or saturation: recursively fit
            // only the parts that cannot be represented by one straight line.
            auto fit=[&](auto&& self,double l,double r,float v,float w,int depth)->bool{
                if(out.size()>=65536)return false;
                if(depth<18&&r-l>1.e-8){
                    for(float f:{.25f,.5f,.75f}){
                        if(std::abs(clamp(raw(l+f*(r-l)))-(v+f*(w-v)))<=tolerance)continue;
                        double m=(l+r)*.5;float y=clamp(raw(m));
                        return self(self,l,m,v,y,depth+1)&&self(self,m,r,y,w,depth+1);
                    }
                }
                out.push_back({r,w});return true;
            };
            if(!fit(fit,a,b,clamp(first),clamp(last),0))return false;
        }
    }
    delta.points.swap(out);return delta.points.size()>=2&&delta.points.size()<=65536;
}
} // namespace hw::automation
