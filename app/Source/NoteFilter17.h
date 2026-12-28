#pragma once
#include "EditOps.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <numeric>
#include <tuple>

namespace hw::notefilter {

enum class Combine { replace, add, subtract, intersect };
enum class Duration { any, shorter, equal, longer };

enum class Relation { any, offGrid, onGrid, overlap, stacked, mpe, expression };
struct Query {
    Relation relation=Relation::any;
    double grid=.25;
    int pitchMin=0, pitchMax=127, velocityMin=1, velocityMax=127;
    Duration duration=Duration::any;
    double beats=.25;
    int muted=-1; // -1 either, 0 unmuted, 1 muted
    int chanceMin=1,chanceMax=100;
    int owner=-1; // Index in PianoLayers::rows, or all editable rows.
    bool withinLoop=false;
    double loopStart=0, loopEnd=0; // Relative to the start of the part.
};

// Use the keyboard's spelling and octave convention, including C-1 and G9.
using ::hw::pitchName;

inline std::optional<int> parsePitch(juce::String text) {
    text=text.trim().toLowerCase().replaceCharacter(0x266f,'#').replaceCharacter(0x266d,'b');
    if (text.isEmpty() || text.length()>4) return {};
    if (text.containsOnly("0123456789")) {
        if (text.length()>3 || text.getIntValue()>127) return {};
        return text.getIntValue();
    }

    constexpr int semitones[]{0,2,4,5,7,9,11};
    const int letter=juce::String("cdefgab").indexOfChar(text[0]);
    if (letter<0) return {};
    auto octave=text.substring(1);
    const int accidental=octave.startsWithChar('#')?1:octave.startsWithChar('b')?-1:0;
    if (accidental) octave=octave.substring(1);
    if (octave!="-1" && !(octave.length()==1 && octave.containsOnly("0123456789"))) return {};
    const int pitch=12*(octave.getIntValue()+1)+semitones[letter]+accidental;
    if (pitch<0 || pitch>127) return {};
    return pitch;
}

// Compare notes in the same source part only. Keep the original flat
// ordering so that the editor can always recover owner-local indices.
inline std::vector<bool> collisions(const edit::PianoLayers& layers,Relation relation){
    const auto& notes=layers.flat.notes;
    std::vector<bool> hits(notes.size(),false);
    if(notes.empty()||layers.owners.size()!=notes.size())return hits;
    std::vector<int> order(notes.size());
    std::iota(order.begin(),order.end(),0);
    auto key=[&](int i){return std::tie(layers.owners[i],notes[i].pitch,notes[i].start);};
    std::sort(order.begin(),order.end(),[&](int a,int b){return key(a)<key(b);});
    int previous=-1;
    for(int i:order){
        const auto& n=notes[i];
        if(previous<0||layers.owners[i]!=layers.owners[previous]||n.pitch!=notes[previous].pitch){
            previous=i;continue;
        }
        const auto& last=notes[previous];
        if(relation==Relation::stacked){
            if(std::llround(960*n.start)==std::llround(960*last.start))hits[i]=hits[previous]=true;
            previous=i;
        }else{
            const auto end=last.start+last.length;
            if(n.start<end-1.e-9)hits[i]=hits[previous]=true;
            if(n.start+n.length>end)previous=i;
        }
    }
    return hits;
}

// Update a packed preview mask without allocating a tree node per hit.
// Only promote it to the editor's set of indices once the user commits.
struct Summary {int matched=0, selected=0;};
inline Summary preview(const edit::PianoLayers& layers,const Query& q,
                       const edit::Selection& base,Combine op,std::vector<bool>& mask,
                       const std::vector<bool>* cached=nullptr) {
    Summary result;
    const auto& notes=layers.flat.notes;
    mask.assign(notes.size(),false);
    if (q.owner < -1 || (q.owner>=0 && ((size_t)q.owner>=layers.rows.size() || layers.owners.size()!=notes.size())))
        return result;
    if (q.withinLoop && (!std::isfinite(q.loopStart) || !std::isfinite(q.loopEnd) || q.loopEnd<=q.loopStart))
        return result;
    if (q.duration!=Duration::any && (!std::isfinite(q.beats) || q.beats<=0)) return result;
    std::vector<bool> computed;
    if(q.relation==Relation::overlap||q.relation==Relation::stacked){
        if(!cached||cached->size()!=notes.size()){computed=collisions(layers,q.relation);cached=&computed;}
    }else cached=nullptr;
    if((q.relation==Relation::onGrid||q.relation==Relation::offGrid)&&(!std::isfinite(q.grid)||q.grid<=0))return result;
    auto accepts=[&](size_t i){
        const auto& n=notes[i];
        if (q.owner>=0 && layers.owners[i]!=q.owner) return false;
        if (cached&&!(*cached)[i])return false;
        if(q.relation==Relation::mpe&&!n.mpe)return false;
        if(q.relation==Relation::expression&&n.expression.empty())return false;
        if(q.relation==Relation::onGrid||q.relation==Relation::offGrid){
            const bool aligned=std::abs(n.start-q.grid*std::round(n.start/q.grid))<=.5/960.+1.e-9;
            if(aligned!=(q.relation==Relation::onGrid))return false;
        }
        if (q.muted>=0 && n.muted!=(q.muted!=0)) return false;
        if (n.probability<q.chanceMin || n.probability>q.chanceMax) return false;
        if (n.pitch<q.pitchMin || n.pitch>q.pitchMax) return false;
        if (q.withinLoop && !(n.start>=q.loopStart && n.start<q.loopEnd)) return false;
        const auto velocity=juce::roundToInt(n.velocity*127);
        if (velocity<q.velocityMin || velocity>q.velocityMax) return false;
        if (q.duration==Duration::any) return true;
        constexpr double halfTick=.5/960.;
        const auto length=n.length<q.beats-halfTick ? Duration::shorter :
                          n.length>q.beats+halfTick ? Duration::longer : Duration::equal;
        return q.duration==length;
    };
    auto it=base.begin();
    for(size_t i=0;i<notes.size();++i) {
        while(it!=base.end()&&*it<(int)i)++it;
        const bool picked=it!=base.end()&&*it==(int)i;
        const bool hit=accepts(i);
        result.matched+=hit;
        const bool next=op==Combine::replace?hit:op==Combine::add?(picked||hit):
                        op==Combine::subtract?(picked&&!hit):(picked&&hit);
        mask[i]=next;
        result.selected+=next;
    }
    return result;
}
inline edit::Selection indices(const std::vector<bool>& mask){
    edit::Selection selected;
    for(size_t i=0;i<mask.size();++i)if(mask[i])selected.insert(selected.end(),(int)i);
    return selected;
}

inline bool verify() {
    for (int i=0;i<128;++i)
        if (parsePitch(pitchName(i))!=i || parsePitch(juce::String(i))!=i) return false;
    if (parsePitch(" C4 ")!=60 || parsePitch("db4")!=61 || parsePitch("Bb-1")!=10 ||
        parsePitch("B#3")!=60 || parsePitch("Cb4")!=59 ||
        parsePitch(juce::String::fromUTF8("F♯4"))!=66 || parsePitch(juce::String::fromUTF8("G♭4"))!=66) return false;
    for (auto invalid:{""," ","C","H4","4C","C--1","C-2","C#b4","Cb-1","G#9","C10","60.0","-1","128","999999"})
        if (parsePitch(invalid)) return false;

    // Unordered synthetic index fixture, including both loop boundaries.
    using edit::Selection;
    constexpr double tick=1./960.;
    edit::PianoLayers layers;
    layers.rows={{7,2,"a",false},{2,0,"b",true}};
    layers.owners={0,0,1,1};
    layers.flat.notes={{1,.25-tick,0,1.f/127}, {0,.25+.4*tick,60,63.9f/127},
                       {0,.25-.4*tick,60,64.1f/127}, {.5,.25+tick,127,1}};
    std::vector<bool> mask;
    auto find=[&](const edit::PianoLayers& pool, const Query& query) {
        const auto count=preview(pool,query,{},Combine::replace,mask);
        auto found=indices(mask);
        if(count.matched!=(int)found.size()||count.selected!=count.matched) return Selection{-1};
        return found;
    };
    Query q;
    layers.flat.notes[0].muted=true;
    layers.flat.notes[1].probability=50;
    layers.flat.notes[2].probability=99;
    q.muted=1;if(find(layers,q)!=Selection{0})return false;
    q.muted=0;q.chanceMax=99;if(find(layers,q)!=Selection{1,2})return false;
    q.chanceMax=50;if(find(layers,q)!=Selection{1})return false;
    q.chanceMin=q.chanceMax=100;if(find(layers,q)!=Selection{3})return false;
    q={};
    if (find(layers,q)!=Selection{0,1,2,3}) return false;
    q.pitchMin=60;
    if (find(layers,q)!=Selection{1,2,3}) return false;
    q.velocityMax=64;
    if (find(layers,q)!=Selection{1,2}) return false;
    q.velocityMin=65;
    if (!find(layers,q).empty()) return false;
    q={};
    q.withinLoop=true; q.loopStart=-1; q.loopEnd=1;
    if (find(layers,q)!=Selection{1,2,3}) return false;
    q.loopStart=0; q.loopEnd=.5;
    if (find(layers,q)!=Selection{1,2}) return false;
    q.pitchMin=q.pitchMax=60; q.velocityMin=q.velocityMax=64; q.owner=1;
    if (find(layers,q)!=Selection{2}) return false;
    q.owner=2;
    if (!find(layers,q).empty()) return false;
    q={}; q.duration=Duration::shorter;
    if (find(layers,q)!=Selection{0}) return false;
    q.duration=Duration::longer;
    if (find(layers,q)!=Selection{3}) return false;
    q.duration=Duration::equal;
    const Selection base{0,1}, hits=find(layers,q);
    auto combined=[&](Combine mode) {
        preview(layers,q,base,mode,mask);return indices(mask);
    };
    if(hits!=Selection{1,2}||combined(Combine::replace)!=hits||
       combined(Combine::add)!=Selection{0,1,2}||combined(Combine::subtract)!=Selection{0}||
       combined(Combine::intersect)!=Selection{1})return false;
    q.velocityMin=126;
    if(!combined(Combine::intersect).empty()||combined(Combine::subtract)!=base)return false;
    layers.flat.notes.assign(200000,{0,1,60,.5f});
    const auto stats=preview(layers,{},base,Combine::subtract,mask);
    if(stats.matched!=200000||stats.selected||mask.size()!=200000)return false;
    layers.flat.notes={{.2,.2,60},{0.,1.,60},{.5,.25,60},{1.,.5,60},{1.,.3,60}};
    layers.owners={0,0,0,0,1};
    q={};q.relation=Relation::overlap;
    if(find(layers,q)!=Selection{0,1,2})return false;
    q.relation=Relation::stacked;
    if(!find(layers,q).empty())return false;
    layers.owners[4]=0;
    if(find(layers,q)!=Selection{3,4})return false;
    q.relation=Relation::offGrid;
    return find(layers,q)==Selection{0};
}
} // namespace hw::notefilter
