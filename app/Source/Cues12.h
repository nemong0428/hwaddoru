#pragma once
#include "Latency.h"
#include "Outputs12.h"
#include <array>
#include <cmath>
#include <memory>
#include <vector>

namespace hw {
// Headphone mixes. They take the tracks after their FX and before the fader, and end at a
// jack of their own at the same time as Main. Only the device callback opens the jacks, so
// no export, bounce or preview can contain them.
struct Cues12 {
    static constexpr int size=2*pdc::limit,mask=size-1;
    struct Gain {pdc::Stereo now{0,0},to{0,0};};
    struct Mix {
        juce::String name;
        std::vector<Gain> rows;
        float level=0,clickLevel=0;
        bool click=false;
        out12::Route route;
        std::unique_ptr<pdc::Stereo[]> ring;
        int pending=0; // Frames after pos that may hold sound.
        float ramp=0;
        float *left=nullptr,*right=nullptr;
    };
    std::array<Mix,limits21::cues> mix;
    std::array<std::atomic<float>,limits21::cues> peaks{};
    int count=0,pos=0;
    bool open=false,clicks=false;
    // Survives a project change.
    out12::Map map;
    juce::String device;
    juce::BigInteger active;
    // Read by the callback without a lock: left in the high half, right in the low one.
    std::atomic<int> main{jacks(0,1)};
    static constexpr int jacks(int left,int right){return (left+1)*65536+right+1;}

    static pdc::Stereo gains(float gain,float pan){return {gain*juce::jmin(1.f,1.f-pan),gain*juce::jmin(1.f,1.f+pan)};}
    // Allocates outside the audio lock. swap() then only exchanges.
    static std::array<Mix,limits21::cues> build(const Project& p,const std::vector<std::pair<const Track*,const Track*>>& rows){
        std::array<Mix,limits21::cues> next;
        for(size_t k=0;k<p.cues.size()&&k<next.size();++k){
            const auto& cue=p.cues[k];auto& m=next[k];
            m.name=cue.name;m.level=cue.mute?0:cue.level;m.click=cue.click;m.clickLevel=cue.clickLevel;
            m.rows.resize(rows.size());
            for(size_t i=0;i<rows.size();++i){
                const auto& t=rows[i].second?*rows[i].second:*rows[i].first; // A pad follows its kit.
                if(t.reference)continue;
                if(const auto it=cue.tracks.find(t.id);it!=cue.tracks.end())m.rows[i].now=m.rows[i].to=gains(it->second.gain,it->second.pan);
            }
        }
        return next;
    }
    bool needsRing(const Project& p)const{return (int)p.cues.size()>count;}
    void swap(std::array<Mix,limits21::cues>& next,int amount){
        bool same=amount==count;
        for(int k=0;k<amount&&same;++k)same=mix[(size_t)k].name==next[(size_t)k].name;
        for(size_t k=0;k<mix.size();++k){
            auto& m=mix[k];auto& n=next[k];
            if(m.rows.size()==n.rows.size())for(size_t i=0;i<m.rows.size();++i)n.rows[i].now=m.rows[i].now;
            m.rows.swap(n.rows);std::swap(m.name,n.name);
            m.level=n.level;m.click=n.click;m.clickLevel=n.clickLevel;
            if(!m.ring)m.ring.swap(n.ring);
        }
        count=amount;
        if(!same){clear();for(auto& m:mix)m.ramp=0;resolve();}
    }
    void resolve(){
        std::vector<juce::String> names;
        for(int k=0;k<count;++k)names.push_back(mix[(size_t)k].name);
        if(active.isZero()){for(auto& m:mix)m.route={};main=jacks(0,1);return;}
        const auto routes=map.resolve(device,active,names);
        main=jacks(routes[0].left,routes[0].right);
        for(int k=0;k<count;++k){
            auto& m=mix[(size_t)k];const auto& next=routes[(size_t)k+1];
            if(!(m.route==next))m.ramp=0;
            m.route=next;
        }
    }
    void clear()noexcept{
        for(auto& m:mix)if(m.ring){
            for(int j=0;j<m.pending;++j)m.ring[(size_t)((pos+j)&mask)]={0,0};
            m.pending=0;
        }
    }
    // The device callback lends its jacks for one block.
    void lend(float* const* outputs,int channels)noexcept{
        open=clicks=false;
        for(int k=0;k<count;++k){
            auto& m=mix[(size_t)k];
            const auto at=[&](int i){return m.route.state==out12::State::ok&&juce::isPositiveAndBelow(i,channels)?outputs[i]:nullptr;};
            m.left=m.ring?at(m.route.left):nullptr;m.right=m.left?at(m.route.right):nullptr;
            if(m.route.right>=0&&!m.right)m.left=nullptr;
            open|=m.left!=nullptr;clicks|=m.left&&m.click&&m.clickLevel>0;
            if(!m.left)peaks[(size_t)k]=0;
        }
    }
    void takeBack()noexcept{for(auto& m:mix)m.left=m.right=nullptr;open=clicks=false;}
    void add(size_t row,const juce::AudioBuffer<float>& from,int samples,int wait)noexcept{
        const auto* a=from.getReadPointer(0);const auto* b=from.getReadPointer(1);
        for(int k=0;k<count;++k){
            auto& m=mix[(size_t)k];
            if(!m.left||row>=m.rows.size())continue;
            auto& g=m.rows[row];
            if(g.now.left==0&&g.now.right==0&&g.to.left==0&&g.to.right==0)continue;
            const float dl=(g.to.left-g.now.left)/(float)samples,dr=(g.to.right-g.now.right)/(float)samples;
            for(int j=0;j<samples;++j){
                auto& v=m.ring[(size_t)((pos+wait+j)&mask)];
                v.left+=a[j]*(g.now.left+dl*(float)(j+1));v.right+=b[j]*(g.now.right+dr*(float)(j+1));
            }
            g.now=g.to;m.pending=juce::jmax(m.pending,wait+samples);
        }
    }
    void click(int at,float tick)noexcept{
        for(int k=0;k<count;++k){
            auto& m=mix[(size_t)k];
            if(!m.left||!m.click)continue;
            auto& v=m.ring[(size_t)((pos+at)&mask)];v.left+=tick*m.clickLevel;v.right+=tick*m.clickLevel;
            m.pending=juce::jmax(m.pending,at+1);
        }
    }
    // Sound that is on time already: the count-in, and later the live input of a performer.
    void feed(int k,int at,pdc::Stereo v)noexcept{
        auto& m=mix[(size_t)k];
        if(m.left)put(m,at,{v.left*m.ramp,v.right*m.ramp});
    }
    void render(int offset,int samples,double rate)noexcept{
        const float up=(float)(1/(.4*rate)),down=(float)(1/(.02*rate));
        for(int k=0;k<count;++k){
            auto& m=mix[(size_t)k];
            if(!m.left)continue;
            float top=0;
            for(int j=0;j<samples;++j){
                m.ramp=m.ramp<m.level?juce::jmin(m.level,m.ramp+up):juce::jmax(m.level,m.ramp-down);
                auto& v=m.ring[(size_t)((pos+j)&mask)];
                const pdc::Stereo s{v.left*m.ramp,v.right*m.ramp};v={0,0};
                put(m,offset+j,s);top=juce::jmax(top,std::abs(s.left),std::abs(s.right));
            }
            m.pending=juce::jmax(0,m.pending-samples);
            peaks[(size_t)k]=std::isfinite(top)?juce::jmax(top,peaks[(size_t)k].load()*.85f):0.f;
        }
        pos=(pos+samples)&mask;
    }
private:
    static void put(Mix& m,int at,pdc::Stereo v)noexcept{
        if(!std::isfinite(v.left)||!std::isfinite(v.right))return;
        if(m.right){
            m.left[at]=juce::jlimit(-1.f,1.f,m.left[at]+v.left);m.right[at]=juce::jlimit(-1.f,1.f,m.right[at]+v.right);
        }else m.left[at]=juce::jlimit(-1.f,1.f,m.left[at]+.5f*(v.left+v.right));
    }
};
}
