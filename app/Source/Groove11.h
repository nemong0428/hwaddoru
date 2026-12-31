#pragma once
#include "Model.h"
#include "Sound25.h"

// Swing, repeated hits and the turns of a round robin. The engine, MIDI export and
// "expand to notes" all read the same expansion, so that they play the same hits.
namespace hw::groove {
inline constexpr int turnCycle=15120; // Fits two MIDI bytes and divides by 2 to 8.
// The furthest a note is from a step and still belongs to it. A triplet is .33 away.
inline constexpr double reach=.28;

struct Place {double cell=0,delay=0;};
// Where a note belongs on the swing grid, and how much later it sounds.
inline Place place(const Project& p,const Groove& g,int pitch,double beat){
    const double step=g.eighths?.5:.25;
    const double bar=p.barStart(beat+step*reach);
    const double index=std::round((beat-bar)/step),cell=bar+index*step;
    if(std::abs(beat-cell)>step*reach+1.e-9)return {beat,0};
    int share=100;
    if(const auto it=g.rows.find(pitch);it!=g.rows.end())share=it->second;
    return {cell,std::fmod(index,2.)==0?0:step/3*g.swing/100.*share/100.};
}
// The beat at which to write a note so that it sounds at this one.
inline double written(const Project& p,const Groove& g,int pitch,double beat){
    if(g.swing<=0)return beat;
    int share=100;
    if(const auto it=g.rows.find(pitch);it!=g.rows.end())share=it->second;
    const double start=beat-(g.eighths?.5:.25)/3*g.swing/100.*share/100.;
    return start>=0&&start<beat&&place(p,g,pitch,start).delay>0?start:beat;
}
inline bool turns(const Track& t){
    return t.instrument=="drumsampler"&&std::any_of(t.drumPads.begin(),t.drumPads.end(),[](const auto& pad){
        return pad.second.robin&&!pad.second.more.empty();
    });
}
inline bool repeats(const Track& t){
    return std::any_of(t.clips.begin(),t.clips.end(),[](const Clip& c){
        return std::any_of(c.notes.begin(),c.notes.end(),[](const Note& n){return n.repeat>1;});
    });
}
inline bool needed(const Track& t){return t.groove.swing>0||turns(t)||repeats(t);}

// The hits of one note. The first starts late or early with the note, and the last
// ends with the cell the note belongs to.
template<class Visit> void hits(const Project& p,const Track& t,const Clip& c,const Note& n,Visit visit){
    const auto at=place(p,t.groove,n.pitch,c.start+n.start);
    double start=n.start+at.delay;
    if(start>=c.length-1.e-6||n.start>=c.length)start=n.start;
    auto hit=n;
    hit.cell=n.start;hit.repeat=1;hit.repeatEnd=0;
    const double limit=jmin(c.length,n.start+n.length);
    if(n.repeat<=1){
        hit.start=start;
        // The end stays, except that the note keeps some length.
        hit.length=start==n.start?n.length:jmax(n.start+n.length-start,jmin(n.length,.02));
        visit(hit);return;
    }
    // A nudge moves the hits but not the end of the cell.
    const double nudge=c.start+n.start-at.cell;
    const double end=jmax(start+.004*n.repeat,nudge>0&&nudge<n.length?limit-nudge:limit);
    hit.length=(end-start)/n.repeat;hit.expression.clear();
    for(int i=0;i<n.repeat;++i){
        hit.start=start+i*hit.length;
        if(hit.start>=c.length)break;
        if(n.repeatEnd>0)hit.velocity=n.velocity+(n.repeatEnd-n.velocity)*(float)i/(float)(n.repeat-1);
        visit(hit);
    }
}
inline void assignTurns(const Project& p,Track& t){
    struct Hit {double beat;Note* note;int group;};
    std::vector<Hit> all;
    for(auto& c:t.clips)if(!c.muted)for(auto& n:c.notes){
        const auto pad=t.drumPads.find(n.pitch);
        if(n.muted||pad==t.drumPads.end()||!pad->second.robin||pad->second.more.empty()||n.start>=c.length)continue;
        // Soft and hard hits take turns separately, by the velocity the pad receives.
        const int velocity=sound25::velocity(juce::MidiMessage::noteOn(1,n.pitch,n.velocity).getVelocity(),t.velocityCurve25);
        all.push_back({c.start+n.start,&n,n.pitch*256+pad->second.matching(velocity)});
    }
    std::stable_sort(all.begin(),all.end(),[](const Hit& a,const Hit& b){return a.beat<b.beat;});
    std::map<int,int> count,inLoop;
    for(auto& h:all){
        h.note->turn=count[h.group]++;
        if(h.beat>=p.loopStart-1.e-9&&h.beat<p.loopEnd-1.e-9)++inLoop[h.group];
    }
    for(auto& h:all)h.note->turnsInLoop=inLoop[h.group];
}
// Parts keep their order and number.
inline Track expand(const Project& p,const Track& source){
    auto t=source;
    for(size_t i=0;i<t.clips.size();++i){
        const auto& c=source.clips[i];
        std::vector<Note> notes;notes.reserve(c.notes.size());
        for(const auto& n:c.notes)hits(p,source,c,n,[&](const Note& hit){notes.push_back(hit);});
        t.clips[i].notes=std::move(notes);
    }
    t.groove={};
    if(turns(source))assignTurns(p,t);
    return t;
}
// Whether an engine copy made for one project is right for another.
inline bool same(const Project& a,const Track& x,const Project& b,const Track& y){
    if(!needed(x)&&!needed(y))return true;
    if(x.groove!=y.groove||x.velocityCurve25!=y.velocityCurve25||turns(x)!=turns(y))return false;
    if(turns(y)&&(x.drumPads!=y.drumPads||a.loopStart!=b.loopStart||a.loopEnd!=b.loopEnd))return false;
    return a.meters==b.meters&&a.beatsPerBar==b.beatsPerBar&&a.denominator==b.denominator;
}
inline int count(const Track& t){
    int extra=0;
    for(const auto& c:t.clips)for(const auto& n:c.notes)extra+=n.repeat-1;
    return extra;
}
// Turns the swing and the repeats of a track into notes that sound the same.
inline void flatten(const Project& p,Track& t){
    auto flat=expand(p,t);
    for(auto& c:flat.clips)for(auto& n:c.notes){n.cell=-1;n.turn=-1;n.turnsInLoop=0;}
    for(size_t i=0;i<t.clips.size();++i){
        auto& c=t.clips[i];
        c.notes=flat.clips[i].notes;
        for(auto& take:c.takes){
            auto other=c;other.notes=take.notes;take.notes.clear();
            for(const auto& n:other.notes)hits(p,t,other,n,[&](Note hit){hit.cell=-1;take.notes.push_back(hit);});
        }
    }
    // Swing can give two linked parts different notes. Those are no longer one part.
    std::map<juce::String,size_t> first;
    std::set<juce::String> apart;
    for(size_t i=0;i<t.clips.size();++i)if(const auto& id=t.clips[i].patternId;id.isNotEmpty()){
        const auto [it,fresh]=first.emplace(id,i);
        if(fresh)continue;
        const auto &a=t.clips[it->second].notes,&b=t.clips[i].notes;
        if(!std::equal(a.begin(),a.end(),b.begin(),b.end(),[](const Note& x,const Note& y){
            return x.pitch==y.pitch&&std::abs(x.start-y.start)<1.e-6&&std::abs(x.length-y.length)<1.e-6;}))apart.insert(id);
        else t.clips[i].notes=a;
    }
    for(auto& c:t.clips)if(apart.contains(c.patternId))c.patternId.clear();
    t.groove={};
}
}
