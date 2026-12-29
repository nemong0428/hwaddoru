#pragma once
#include "AudioEdits.h"
#include "Patterns.h"
#include <algorithm>
#include <cmath>
#include <climits>
#include <map>

namespace hw {
// A gesture owns a snapshot of only its source parts. Preview changes stay out
// of the project and audio engine until mouse-up, including during scrolling.
struct PlaylistBatch {
    using Part = patterns::Part;
    using Parts = patterns::Parts;
    static constexpr double tolerance = 1.e-7;
    enum class Problem { none, type, outside, capacity, collision, source, protectedNotes };
    struct Item {
        Part source;
        int target;
        double at, length;
        Clip midi;
        AudioClip audio;
        bool sound() const { return source.second < 0; }
        double start() const { return sound() ? audio.start : midi.start; }
    };
    using Interval = std::pair<double,double>;
    std::vector<Item> items;
    std::vector<std::vector<Interval>> occupied;
    std::vector<int> countMidi, countAudio;
    double lo=65536,hi=0;
    int top=INT_MAX;
    juce::String clipboardTrack;
    int clipboardRow=0;
    Parts placeholders;
    size_t notes=0, controls=0, points=0;
    bool duplicate=false, resize=false;
    double edgeDelta=0;
    Problem problem=Problem::none;

    PlaylistBatch(const Project& p,const Parts& parts) {
        items.reserve(parts.size());
        for(auto [ti,i]:parts){
            if(!patterns::valid(p,{ti,i}))continue;
            const auto& t=p.tracks[ti];
            Item item;
            item.source={ti,i}; item.target=ti;
            if(i>=0)item.midi=t.clips[i];else item.audio=t.audioClips[-2-i];
            item.at=item.start();item.length=patterns::length(p,item.source);
            lo=std::min(lo,item.at);hi=std::max(hi,item.at+item.length);
            top=std::min(top,ti);
            items.push_back(std::move(item));
        }
    }

    void prepare(const Project& p,const Parts& originals,bool makeCopy){
        duplicate=makeCopy;
        countMidi.assign(p.tracks.size(),0);
        countAudio.assign(p.tracks.size(),0);
        occupied.clear();occupied.resize(p.tracks.size());
        notes=controls=points=0;
        for(const auto& lane:p.controlTracks)controls+=lane.controls.size();
        for(int ti=0;ti<(int)p.tracks.size();++ti){
            const auto& t=p.tracks[ti];
            auto& intervals=occupied[ti];
            for(int i=0;i<(int)t.clips.size();++i){
                if(!duplicate&&originals.count({ti,i}))continue;
                const auto& c=t.clips[i];
                ++countMidi[ti];notes+=c.notes.size();controls+=c.controls.size();points+=patterns::mpePoints(c);
                intervals.emplace_back(c.start,c.start+c.length);
            }
            for(int i=0;i<(int)t.audioClips.size();++i){
                if(!duplicate&&originals.count({ti,-2-i}))continue;
                const auto& c=t.audioClips[i];
                ++countAudio[ti];intervals.emplace_back(c.start,c.start+p.audioLength(c));
            }
            std::sort(intervals.begin(),intervals.end());
            // Merge existing overlaps so an older, longer part is never hidden
            // from a collision check by a short overlapping part.
            size_t write=0;
            for(auto region:intervals){
                if(write>0&&region.first<=intervals[write-1].second+tolerance)
                    intervals[write-1].second=std::max(intervals[write-1].second,region.second);
                else intervals[write++]=region;
            }
            intervals.resize(write);
        }
        for(auto& item:items)if(!item.sound()){
            notes+=item.midi.notes.size();controls+=item.midi.controls.size();points+=patterns::mpePoints(item.midi);
        }
    }
    double conflict(const Item& item) const {
        const auto& intervals=occupied[item.target];
        auto next=std::lower_bound(intervals.begin(),intervals.end(),item.at+item.length-tolerance,
            [](const auto& span,double x){return span.first<x;});
        if(next==intervals.begin())return 0;
        const auto& prev=*std::prev(next);
        return prev.second>item.at+tolerance ? prev.second-item.at : 0;
    }
    static double playbackLength(const Project& p,const Item& item,double at){
        if(!item.sound())return item.midi.length;
        auto c=item.audio;c.start=at;
        return p.audioLength(c);
    }
    bool place(const Project& p,double delta,int rowDelta,bool overlap,
               const std::vector<int>* visible=nullptr,bool findGap=false) {
        problem=Problem::none;placeholders.clear();
        auto midi=countMidi,audio=countAudio;
        if(items.empty()||!std::isfinite(delta))problem=Problem::outside;
        if(notes>limits21::events||controls>limits21::events||points>limits21::events)problem=Problem::capacity;
        std::vector<int> rowForTrack(p.tracks.size(),-1);
        if(visible)for(int i=0;i<(int)visible->size();++i)rowForTrack[(*visible)[i]]=i;
        for(auto& item:items){
            int ti=item.source.first;
            item.target=ti+rowDelta;
            if(visible&&rowDelta){
                const int row=rowForTrack[ti];
                item.target=row>=0&&juce::isPositiveAndBelow(row+rowDelta,(int)visible->size())?
                            (*visible)[row+rowDelta]:-1;
            }
            item.at=item.start()+delta;
            item.length=playbackLength(p,item,item.at);
            if(!juce::isPositiveAndBelow(item.target,(int)p.tracks.size())){problem=Problem::outside;continue;}
            if((duplicate||item.target!=ti)&&item.sound()!=(p.tracks[item.target].instrument=="audio"))
                problem=Problem::type;
            if(++(item.sound()?audio:midi)[item.target]>2048)problem=Problem::capacity;
        }
        if(problem!=Problem::none)return false;
        for(;;){
            double advance=0;
            for(auto& item:items){
                if(item.at<0||item.at>65532||item.at+item.length>65536+tolerance||item.length<=0){
                    problem=Problem::outside;return false;
                }
                if(!overlap){
                    const double collision=conflict(item);
                    if(collision>tolerance&&!findGap&&!item.sound()&&rowDelta!=0){
                        // A newly added instrument already contains an empty
                        // two-bar part. Fill only its exact original placeholder.
                        const auto& t=p.tracks[item.target];
                        if(t.clips.size()==1&&t.audioClips.empty()){
                            const auto& c=t.clips.front();
                            if(c.notes.empty()&&c.controls.empty()&&c.linearLanes.empty()&&!c.muted
                               &&c.patternId.isEmpty()&&c.name==t.name+" 01"
                               &&std::abs(item.at-c.start)<tolerance&&std::abs(item.length-c.length)<tolerance){
                                placeholders.insert({item.target,0});
                                continue;
                            }
                        }
                    }
                    advance=std::max(advance,collision);
                }
            }
            if(advance<=tolerance)break;
            if(!findGap){problem=Problem::collision;return false;}
            for(auto& item:items){
                item.at+=advance;
                item.length=playbackLength(p,item,item.at);
            }
        }
        return true;
    }

    // Change boundaries without losing MIDI events. Left edits keep absolute
    // note and CC positions unchanged. A linked pattern gets one common delta.
    bool trimMidi(const Project&,bool left,double amount,bool overlap) {
        problem=Problem::none;resize=true;
        double lower=-65536.,upper=65536.;
        for(const auto& item:items) {
            const auto& c=item.midi;
            const double end=c.start+c.length;
            double minLength=.01,initial=c.length-minLength;
            for(auto& n:c.notes){
                minLength=std::max(minLength,n.start+n.length);initial=std::min(initial,n.start);
            }
            for(auto& e:c.controls){
                minLength=std::max(minLength,std::min(c.length,e.beat+1./960.));initial=std::min(initial,e.beat);
            }
            if(left){
                lower=std::max(lower,-c.start);upper=std::min({upper,initial,65532.-c.start});
            }else{
                lower=std::max(lower,std::min(0.,minLength-c.length));upper=std::min(upper,65536.-end);
            }
        }
        edgeDelta=juce::jlimit(lower,upper,amount);
        for(auto& item:items){
            item.at=item.midi.start+(left?edgeDelta:0.);
            item.length=item.midi.length+(left?-edgeDelta:edgeDelta);
            if(!overlap&&conflict(item)>0)problem=Problem::collision;
        }
        if(!overlap&&items.size()>1){
            std::vector<Interval> edges;
            for(auto& item:items)edges.emplace_back(item.at,item.at+item.length);
            std::sort(edges.begin(),edges.end());
            for(size_t i=1;i<edges.size();++i)
                if(edges[i].first<edges[i-1].second-tolerance)problem=Problem::collision;
        }
        if(std::abs(edgeDelta)<tolerance&&std::abs(amount)>tolerance)problem=Problem::protectedNotes;
        return problem==Problem::none;
    }
    // Widening a region restores the existing source at its current time ratio.
    // A reversed source uses the opposite file boundary.
    static bool audioRegion(const Project& p,AudioClip& c,double at,double end,double sourceLength){
        const double oldEnd=c.start+p.audioLength(c);
        if(at>=c.start-tolerance&&end<=oldEnd+tolerance)return trimAudio(p,c,at,end);
        const double full=p.secondsAt(oldEnd)-p.secondsAt(c.start);
        if(full<=0||sourceLength<=0||end<=at)return false;
        const double ratio=c.duration/full;
        const double expandStart=(p.secondsAt(c.start)-p.secondsAt(at))*ratio;
        const double expandEnd=(p.secondsAt(end)-p.secondsAt(oldEnd))*ratio;
        const double offset=c.sourceOffset-(c.reversed?expandEnd:expandStart);
        const double duration=c.duration+expandStart+expandEnd;
        if(offset< -tolerance||offset+duration>sourceLength+tolerance||duration<.001)return false;
        c.sourceOffset=std::max(0.,offset);
        c.duration=std::min(sourceLength-c.sourceOffset,duration);
        c.start=at;if(c.stretchBeats>0)c.stretchBeats=end-at;
        return true;
    }
    bool trimSound(const Project& p,bool left,double amount,bool overlap,double sourceLength){
        problem=Problem::none;resize=true;
        auto& item=items.front();
        const auto& c=item.audio;
        const double start=c.start,end=start+p.audioLength(c);
        const double first=p.secondsAt(start),last=p.secondsAt(end);
        if(c.duration<=0||last<=first){problem=Problem::source;return false;}
        const double ratio=(last-first)/c.duration;
        const double before=c.sourceOffset,after=std::max(0.,sourceLength-before-c.duration);
        const double minAt=std::max(0.,p.beatAtSeconds(first-(c.reversed?after:before)*ratio));
        const double maxEnd=std::min(65536.,p.beatAtSeconds(last+(c.reversed?before:after)*ratio));
        const double minSeconds=std::max(.001,.001*ratio);
        const double startMax=std::min(65532.,p.beatAtSeconds(last-minSeconds));
        const double endMin=p.beatAtSeconds(first+minSeconds);
        if(minAt>startMax||endMin>maxEnd){problem=Problem::source;return false;}
        const double at=left?juce::jlimit(minAt,startMax,start+amount):start;
        const double until=left?end:juce::jlimit(endMin,maxEnd,end+amount);
        item.at=at;item.length=until-at;edgeDelta=left?at-start:until-end;
        auto candidate=c;
        if(!audioRegion(p,candidate,at,until,sourceLength))problem=Problem::source;
        else if(!overlap&&conflict(item)>0)problem=Problem::collision;
        return problem==Problem::none;
    }

    static void remove(Project& p,const Parts& parts){
        // MIDI indices are ascending. Audio uses -2-index, so reverse the order.
        for(auto it=parts.rbegin();it!=parts.rend();++it)if(it->second>=0){
            auto& t=p.tracks[it->first];t.clips.erase(t.clips.begin()+it->second);
        }
        for(auto [ti,ci]:parts)if(ci<=-2){
            auto& t=p.tracks[ti];t.audioClips.erase(t.audioClips.begin()+(-2-ci));
        }
    }
    Parts commit(Project& p,bool left=false,double sourceLength=0) const {
        if(problem!=Problem::none||items.empty())return {};
        Parts result;
        if(resize){
            for(auto& item:items){
                auto [ti,i]=item.source;
                auto& t=p.tracks[ti];
                if(item.sound()){
                    auto c=item.audio;
                    if(!audioRegion(p,c,item.at,item.at+item.length,sourceLength))return {};
                    t.audioClips[-2-i]=std::move(c);
                }else{
                    auto& c=t.clips[i];
                    if(left){
                        for(auto& n:c.notes)n.start=std::max(0.,n.start-edgeDelta);
                        for(auto& e:c.controls)e.beat=std::max(0.,e.beat-edgeDelta);
                    }
                    c.start=item.at;c.length=item.length;
                }
                result.insert(item.source);
            }
            return result;
        }
        if(!duplicate&&std::all_of(items.begin(),items.end(),[](const auto& e){return e.target==e.source.first;})){
            for(auto& item:items){
                const auto [ti,i]=item.source;
                if(i>=0)p.tracks[ti].clips[i].start=item.at;
                else p.tracks[ti].audioClips[-2-i].start=item.at;
                result.insert(item.source);
            }
            return result;
        }
        Parts removed=placeholders;
        if(!duplicate)for(auto& item:items)removed.insert(item.source);
        remove(p,removed);
        for(auto& item:items){
            auto& t=p.tracks[item.target];
            if(item.sound()){
                auto c=item.audio;c.start=item.at;
                result.emplace(item.target,-2-(int)t.audioClips.size());
                t.audioClips.push_back(std::move(c));
            }else{
                auto c=item.midi;c.start=item.at;
                if(duplicate||item.target!=item.source.first)c.patternId.clear();
                result.emplace(item.target,(int)t.clips.size());
                t.clips.push_back(std::move(c));
            }
        }
        if(!duplicate)for(auto& t:p.tracks)patterns::validateLinks(t);
        return result;
    }
};
}
