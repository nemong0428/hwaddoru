#include "Patterns.h"
#include <map>
namespace hw::patterns {
using namespace juce;
bool valid(const Project& p,Part key) {
    const auto [ti,i]=key;
    if(!isPositiveAndBelow(ti,(int)p.tracks.size()))return false;
    const auto& t=p.tracks[ti];
    return i>=0 ? i<(int)t.clips.size() : i<=-2&&-2-i<(int)t.audioClips.size();
}
double start(const Project& p,Part key) {
    const auto& t=p.tracks[key.first]; const int i=key.second;
    return i>=0?t.clips[i].start:t.audioClips[-2-i].start;
}
double length(const Project& p,Part key) {
    const auto& t=p.tracks[key.first]; const int i=key.second;
    return i>=0?t.clips[i].length:p.audioLength(t.audioClips[-2-i]);
}
size_t mpePoints(const Clip& c) {
    size_t n=0;
    for(const auto& note:c.notes)n+=note.expression.size();
    return n;
}
bool canRepeat(const Project& p,const Parts& selected,double offset,bool link) {
    if(selected.empty()||!std::isfinite(offset))return false;
    size_t notes=0,controls=0,points=0;
    for(const auto& lane:p.controlTracks)controls+=lane.controls.size();
    std::vector<int> midi,audio;
    for(auto& t:p.tracks) {
        midi.push_back((int)t.clips.size());audio.push_back((int)t.audioClips.size());
        for(auto& c:t.clips){notes+=c.notes.size();controls+=c.controls.size();points+=mpePoints(c);}
    }
    for(auto key:selected) {
        if(!valid(p,key))return false;
        double at=start(p,key)+offset;
        if(at<0||at>65532||at+length(p,key)>65536)return false;
        const auto [ti,i]=key;
        if(i<0){if(link||++audio[ti]>2048)return false;continue;}
        const auto& c=p.tracks[ti].clips[i];
        notes+=c.notes.size();controls+=c.controls.size();points+=mpePoints(c);
        if(++midi[ti]>2048||notes>limits21::events||controls>limits21::events||points>limits21::events)return false;
    }
    return true;
}
Parts repeat(Project& p,const Parts& selected,double offset,bool link) {
    if(!canRepeat(p,selected,offset,link))return {};
    Parts copies;
    for(auto [ti,i]:selected){
        auto& t=p.tracks[ti];
        if(i<0){
            auto copy=t.audioClips[-2-i];copy.start+=offset;
            copies.emplace(ti,-2-(int)t.audioClips.size());t.audioClips.push_back(std::move(copy));
        }else{
            auto& source=t.clips[i];
            if(link&&source.patternId.isEmpty())source.patternId=Uuid().toString();
            auto copy=source;copy.start+=offset;
            if(!link)copy.patternId.clear();
            copies.emplace(ti,(int)t.clips.size());t.clips.push_back(std::move(copy));
        }
    }
    return copies;
}
static bool sameContent(const Clip& a,const Clip& b) {
    return a.name==b.name && std::abs(a.length-b.length)<1e-9 &&
           a.notes==b.notes && a.controls==b.controls && a.linearLanes==b.linearLanes &&
           a.take==b.take && a.takes==b.takes;
}
void validateLinks(Track& t) {
    std::map<String,std::pair<Clip*,int>> groups;
    for(auto& c:t.clips) {
        if(c.patternId.isEmpty())continue;
        auto& [first,count]=groups[c.patternId];
        if(!first)first=&c;
        else if(!sameContent(*first,c)){c.patternId.clear();continue;}
        ++count;
    }
    for(auto& [id,g]:groups)if(g.second==1)g.first->patternId.clear();
}
void synchronise(Project& p,int track,int clip) {
    if(clip<0||!valid(p,{track,clip}))return;
    auto& t=p.tracks[track];
    auto& source=t.clips[clip];
    if(source.patternId.isEmpty())return;
    size_t notes=0,controls=0,points=0;
    for(const auto& lane:p.controlTracks)controls+=lane.controls.size();
    for(const auto& row:p.tracks)for(const auto& c:row.clips){
        notes+=c.notes.size();controls+=c.controls.size();points+=mpePoints(c);
        for(const auto& take:c.takes){notes+=take.notes.size();controls+=take.controls.size();}
    }
    const auto sourcePoints=mpePoints(source);
    for(auto& copy:t.clips) {
        if(&copy==&source||copy.patternId!=source.patternId||sameContent(copy,source))continue;
        if(copy.start+source.length>65536||notes-copy.notes.size()+source.notes.size()>limits21::events||
            controls-copy.controls.size()+source.controls.size()>limits21::events||
            points-mpePoints(copy)+sourcePoints>limits21::events){
            copy.patternId.clear();continue;
        }
        notes=notes-copy.notes.size()+source.notes.size();
        controls=controls-copy.controls.size()+source.controls.size();
        points=points-mpePoints(copy)+sourcePoints;
        const double at=copy.start;
        const bool silent=copy.muted;copy=source;copy.start=at;copy.muted=silent;
    }
}
Parts aligned(const Project& p,const Clip& source) {
    Parts result;
    for(int ti=0;ti<(int)p.tracks.size();++ti){
        auto& clips=p.tracks[ti].clips;
        for(int i=0;i<(int)clips.size();++i)
            if(std::abs(clips[i].start-source.start)<1.e-7 && std::abs(clips[i].length-source.length)<1.e-7)
                result.emplace(ti,i);
    }
    return result;
}
}
