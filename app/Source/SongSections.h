#pragma once
#include "AudioEdits.h"
#include "Mpe22.h"
#include "Patterns.h"
#include "Folders21.h"
#include "BusStrips.h"
#include <map>
#include <optional>

namespace hw {
// Clipboard beats are relative to the left locator. Immutable track IDs keep
// the material attached to its original instrument after a track reorder.
struct SongClipboard {
    struct Row {
        std::vector<Clip> midi;
        std::vector<AudioClip> audio;
        std::vector<AutomationClip> automation;
        bool empty() const {return midi.empty()&&audio.empty()&&automation.empty();}
    };
    std::map<juce::String,Row> rows;
    // Independent controller lanes have their own identity and may be muted
    // or deliberately disconnected. Never use the instrument as their key.
    std::map<juce::String,std::vector<MidiControl>> controllerEvents;
    std::vector<TempoChange> tempos;
    std::vector<MeterChange> meters;
    std::vector<Marker> markers;
    double length=0;
};

namespace sections {
constexpr double eps=1.e-7;
using Range=juce::Range<double>;
enum class Error { ok,range,shortPart,missing,capacity };
inline bool before(double x,double y){return x<y-eps;}

// At a cut, preserve held controllers and interpolate active linear ramps.
// In particular, a paste must not restart a pedal or velocity ramp at zero.
inline void controls(const Clip& src,Clip& dst,double a,double b) {
    using Pair=std::pair<const MidiControl*,const MidiControl*>;
    std::map<int,Pair> atStart,atEnd;
    const bool left=before(0,a),right=before(b,src.length);
    auto remember=[](Pair& values,const MidiControl& e,double at) {
        auto& choice=e.beat<=at+eps?values.first:values.second;
        if(!choice||(e.beat<=at+eps?e.beat>=choice->beat:e.beat<choice->beat))choice=&e;
    };
    for(const auto& e:src.controls){
        if(left)remember(atStart[e.controller],e,a);
        if(right&&src.linearLanes.count(e.controller))remember(atEnd[e.controller],e,b);
        if(before(e.beat,a)||(right&&!before(e.beat,b)))continue;
        dst.controls.push_back({juce::jlimit(0.,b-a,e.beat-a),e.controller,e.value});
    }
    const auto boundary=[&](const std::map<int,Pair>& at,double beat,bool ending){
        for(auto& [cc,values]:at){
            auto [prev,next]=values;
            if(!prev)continue;
            const bool exact=!before(prev->beat,beat);
            if(!ending&&exact)continue; // a real point is already present
            int value=prev->value;
            if(!exact&&next&&src.linearLanes.count(cc))
                value=juce::roundToInt(prev->value+(beat-prev->beat)*(next->value-prev->value)/(next->beat-prev->beat));
            dst.controls.push_back({ending?b-a:0.,cc,value});
        }
    };
    boundary(atStart,a,false);boundary(atEnd,b,true);
    std::stable_sort(dst.controls.begin(),dst.controls.end(),[](auto& x,auto& y){return x.beat<y.beat;});
}

// Keep expression points at their original time when clipping a note.
// A retained tail needs the last known value of each expression lane.
inline void sliceNote(Note& note,double left,double right) {
    if(left>note.start){
        const auto elapsed=left-note.start;
        if(!note.expression.empty()){
            Note head=note;
            mpe22::divide(head,note,elapsed);
        }
        note.start=left;note.length-=elapsed;
    }
    if(right<note.start+note.length){
        const auto duration=right-note.start;
        if(!note.expression.empty()){
            Note tail=note;
            mpe22::divide(note,tail,duration);
        }
        note.length=duration;
    }
    note.start=std::max(0.,note.start-left);
}

// The takes that are not heard follow every cut of their part.
inline void takes(const Clip& c,Clip& out,double left,double right){
    out.takes.clear();out.take=c.take;
    for(const auto& take:c.takes){
        Clip source,cut;
        source.length=c.length;source.controls=take.controls;
        controls(source,cut,left,right);
        for(auto n:take.notes){
            if(std::min(n.start+n.length,right)-std::max(n.start,left)<eps*.999)continue;
            sliceNote(n,left,right);cut.notes.push_back(std::move(n));
        }
        out.takes.push_back({take.pass,std::move(cut.notes),std::move(cut.controls)});
    }
}

inline bool append(const Project&,const Clip& c,double a,double b,double shift,bool copy,std::vector<Clip>& dst){
    if(b-a<.01-eps)return false;
    const bool whole=!before(c.start,a)&&!before(b,c.start+c.length);
    if(whole){
        dst.push_back(c);
        dst.back().start+=shift;
        if(copy)dst.back().patternId.clear();
        return true;
    }
    Clip out;
    out.name=c.name;out.start=a+shift;out.length=b-a;out.muted=c.muted;out.linearLanes=c.linearLanes;
    const double left=a-c.start,right=b-c.start;
    for(auto n:c.notes){
        const double begin=std::max(n.start,left),end=std::min(n.start+n.length,right);
        if(end<=begin)continue;
        // Do not reject an existing short import inside a section. Retain the
        // previous guard against introducing uneditable fragments at a cut.
        if(end-begin<std::min(.01,n.length)-eps || end-begin<eps*.999)return false;
        sliceNote(n,left,right);
        out.notes.push_back(std::move(n));
    }
    controls(c,out,left,right);
    takes(c,out,left,right);
    dst.push_back(std::move(out));return true;
}

inline bool append(const Project& p,const AudioClip& c,double a,double b,double shift,bool,std::vector<AudioClip>& dst){
    auto out=c;
    const bool left=before(c.start,a),right=before(b,c.start+p.audioLength(c));
    if((left||right)&&!trimAudio(p,out,a,b))return false;
    // Splitting does not add an extra fade at either interior edge.
    if(left)out.fadeIn=0;
    if(right)out.fadeOut=0;
    out.start+=shift;
    dst.push_back(std::move(out));return true;
}

inline bool append(const Project&,const AutomationClip& c,double a,double b,double shift,bool,
                   std::vector<AutomationClip>& dst){
    if(b-a<1./960.-eps)return false;
    auto out=!before(c.start,a)&&!before(b,c.start+c.length)
        ?c:automation::slice(c,std::max(0.,a-c.start),std::min(c.length,b-c.start));
    out.start=a+shift;
    dst.push_back(std::move(out));return true;
}
inline double stop(const Project&,const Clip& c){return c.start+c.length;}
inline double stop(const Project&,const AutomationClip& c){return c.start+c.length;}
inline double stop(const Project& p,const AudioClip& c){return c.start+p.audioLength(c);}

// The tracks, then the Master, then the strips of the buses.
inline size_t rows(const Project& p){return p.tracks.size()+1+p.master.channels.size();}
template<class P> auto& rowAt(P& p,size_t i){
    return i<p.tracks.size()?p.tracks[i]:i==p.tracks.size()?p.master:p.master.channels[i-p.tracks.size()-1];
}
inline Error copy(const Project& p,Range r,SongClipboard& result,bool moving=false){
    const double a=r.getStart(),b=r.getEnd();
    if(a<0||b>65536+eps||!before(a,b))return Error::range;
    SongClipboard block;block.length=b-a;
    for(size_t i=0;i<rows(p);++i){
        const auto& t=rowAt(p,i);
        SongClipboard::Row row;
        auto slice=[&](const auto& src,auto& dst){
            for(const auto& c:src){
                const double l=std::max(a,c.start),h=std::min(b,stop(p,c));
                if(before(l,h)&&!append(p,c,l,h,-a,!moving,dst))return false;
            }
            return true;
        };
        if(!slice(t.clips,row.midi)||!slice(t.audioClips,row.audio)||!slice(t.automationClips,row.automation))
            return Error::shortPart;
        if(!row.empty())block.rows.emplace(t.id,std::move(row));
    }
    for(const auto& lane:p.controlTracks){
        std::vector<MidiControl> points;
        for(auto e:lane.controls){
            if(before(e.beat,a))continue;
            if(!before(e.beat,b))break;
            e.beat=std::max(0.,e.beat-a);points.push_back(e);
        }
        if(!points.empty())block.controllerEvents.emplace(lane.id,std::move(points));
    }
    block.tempos.push_back({0,p.tempoAt(a)});
    const auto m=p.meterAt(a);
    block.meters.push_back({0,m.numerator,m.denominator});
    for(const auto& e:p.tempos)if(before(a,e.beat)&&before(e.beat,b))block.tempos.push_back({e.beat-a,e.bpm});
    for(const auto& e:p.meters)if(before(a,e.beat)&&before(e.beat,b))block.meters.push_back({e.beat-a,e.numerator,e.denominator});
    for(auto e:p.markers)if(!before(e.beat,a)&&before(e.beat,b)){
        e.beat=std::max(0.,e.beat-a);
        block.markers.push_back(std::move(e));
    }
    result=std::move(block);
    return Error::ok;
}

inline void remapTimeline(const Project& p,Project& out,double a,double b,double delta,const SongClipboard* in){
    const auto shift=[&](auto& events){
        std::erase_if(events,[&](const auto& e){return !before(e.beat,a)&&before(e.beat,b);});
        for(auto& e:events)if(!before(e.beat,b))e.beat=std::max(a,e.beat+delta);
    };
    const auto add=[&](auto& events,const auto& src){
        for(auto e:src){e.beat+=a;events.push_back(e);}
    };
    shift(out.markers);shift(out.tempos);shift(out.meters);
    if(in){
        add(out.markers,in->markers);add(out.tempos,in->tempos);add(out.meters,in->meters);
    }
    if(in||before(a,b)){
        // Re-establish state at the far boundary even if the original
        // tempo/meter was set long before the removed or copied interval.
        out.tempos.push_back({b+delta,p.tempoAt(b)});
        auto m=p.meterAt(b);
        out.meters.push_back({b+delta,m.numerator,m.denominator});
    }
    out.rebuildTimeline();
    std::stable_sort(out.markers.begin(),out.markers.end(),[](auto& x,auto& y){return x.beat<y.beat;});
    if(delta>0){
        if(before(a,p.loopStart))out.loopStart+=delta;
        if(!before(p.loopEnd,a))out.loopEnd+=delta;
    }else{
        const auto move=[&](double x){return x<=a?x:std::max(a,x+delta);};
        out.loopStart=move(p.loopStart);out.loopEnd=move(p.loopEnd);
        if(out.loopEnd-out.loopStart<1.){
            out.loopEnd=out.loopStart+1.;
            if(p.loopStart>=a&&p.loopEnd<=b)out.loop=false;
        }
    }
}

inline Error check(const Project& p){
    const auto checkEvents=[](const auto& events){
        return events.size()<=65536&&(events.empty()||events.back().beat<=65536.);
    };
    if(p.loopEnd>65536||p.loopStart>65532||!checkEvents(p.tempos)||!checkEvents(p.meters)||!checkEvents(p.markers))
        return Error::range;
    if(!automation::valid(p.master)||!std::all_of(p.master.channels.begin(),p.master.channels.end(),[](auto& t){return automation::valid(t);}))return Error::capacity;
    size_t notes=0,events=0,expressions=0;
    if(p.tracks.size()>limits21::tracks||p.controlTracks.size()>limits21::tracks)return Error::capacity;
    for(const auto& lane:p.controlTracks){
        events+=lane.controls.size();
        if(events>limits21::events)return Error::capacity;
        double previous=0.;
        for(const auto& e:lane.controls){
            if(!std::isfinite(e.beat)||e.beat<previous||e.beat>=65536.)return Error::range;
            previous=e.beat;
        }
    }
    for(const auto& t:p.tracks){
        if(t.clips.size()>2048||t.audioClips.size()>2048||!automation::valid(t))return Error::capacity;
        for(const auto& c:t.clips){
            if(c.start<0||c.start>65532||stop(p,c)>65536+eps)return Error::range;
            notes+=c.notes.size();events+=c.controls.size();
            for(const auto& n:c.notes)expressions+=n.expression.size();
            if(notes>limits21::events||events>limits21::events||expressions>limits21::events)return Error::capacity;
        }
        for(const auto& c:t.audioClips)
            if(c.start<0||c.start>65532||stop(p,c)>65536+eps)return Error::range;
    }
    return Error::ok;
}

// All splice operations populate a private candidate first. No track, link,
// tempo event or locator is modified if an edge or limit check fails.
inline Error splice(const Project& p,Project& out,Range remove,double insert,
                    const SongClipboard* in=nullptr,bool clearOnly=false){
    const double a=remove.getStart(),b=remove.getEnd();
    if(a<0||b>65536+eps||a+insert>65536+eps||insert<0||(!before(a,b)&&insert==0))return Error::range;
    if(in)for(const auto& pair:in->rows)
        if(pair.first!=p.master.id&&!busOut::at(p,busOut::index(pair.first))&&std::none_of(p.tracks.begin(),p.tracks.end(),[&](auto& t){return t.id==pair.first;}))
            return Error::missing;
    if(in)for(const auto& pair:in->controllerEvents)
        if(std::none_of(p.controlTracks.begin(),p.controlTracks.end(),[&](const auto& lane){return lane.id==pair.first;}))
            return Error::missing;
    const double shift=clearOnly?0.:insert-remove.getLength();
    out=p;
    if(!clearOnly)remapTimeline(p,out,a,b,shift,in);
    // Consecutive [a,b) splices must keep exact same-beat ordering, e.g.
    // Bank Select followed by Program Change. Work on the candidate only.
    for(size_t i=0;i<p.controlTracks.size();++i){
        const auto& lane=p.controlTracks[i];
        auto& dst=out.controlTracks[i].controls;
        dst.clear();
        auto it=lane.controls.begin();
        for(;it!=lane.controls.end()&&before(it->beat,a);++it)dst.push_back(*it);
        for(;it!=lane.controls.end()&&before(it->beat,b);++it){}
        if(in){
            auto pos=in->controllerEvents.find(lane.id);
            if(pos!=in->controllerEvents.end())
                for(auto e:pos->second){e.beat+=a;dst.push_back(e);}
        }
        for(;it!=lane.controls.end();++it){
            auto e=*it;
            if(!clearOnly)e.beat=std::max(a+insert,e.beat+shift);
            dst.push_back(e);
        }
    }
    for(size_t index=0;index<rows(p);++index){
        const auto& src=rowAt(p,index);
        auto& t=rowAt(out,index);
        const SongClipboard::Row* row=nullptr;
        if(in){
            auto it=in->rows.find(src.id);
            if(it!=in->rows.end())row=&it->second;
        }
        auto split=[&](const auto& parts,auto& dst,const auto* gap){
            dst.clear();
            for(auto& c:parts){
                const auto end=stop(p,c);
                if(!before(a,end))dst.push_back(c);
                else if(!before(c.start,b)){
                    dst.push_back(c);dst.back().start+=shift;
                }else{
                    if(before(c.start,a)&&!append(p,c,c.start,a,0.,false,dst))return false;
                    if(before(b,end)&&!append(p,c,b,end,shift,false,dst))return false;
                }
            }
            if(gap)for(auto c:*gap){
                c.start+=a;dst.push_back(std::move(c));
            }
            return true;
        };
        if(!split(src.clips,t.clips,row?&row->midi:nullptr)
           ||!split(src.audioClips,t.audioClips,row?&row->audio:nullptr)
           ||!split(src.automationClips,t.automationClips,row?&row->automation:nullptr))
            return Error::shortPart;
        // Put inserted regions between their cut neighbours in the editor.
        // Stable ordering also preserves the stack of intentionally overlapping parts.
        auto byTime=[](auto& x,auto& y){return x.start<y.start;};
        std::stable_sort(t.clips.begin(),t.clips.end(),byTime);
        std::stable_sort(t.audioClips.begin(),t.audioClips.end(),byTime);
        automation::sort(t);
        patterns::validateLinks(t);
    }
    return check(out);
}

// Replacing the combined interval in one splice avoids temporarily invalid
// projects (particularly at the end of the timeline) and one extra undo step.
inline Error exchange(const Project& p,Project& out,double a,double b,double c){
    if(!before(a,b)||!before(b,c))return Error::range;
    SongClipboard left,right;
    if(const auto err=copy(p,{a,b},left,true);err!=Error::ok)return err;
    if(const auto err=copy(p,{b,c},right,true);err!=Error::ok)return err;
    auto transfer=[&](auto& dst,auto& src,auto shift){
        dst.reserve(dst.size()+src.size());
        for(auto& item:src){shift(item,right.length);dst.push_back(std::move(item));}
    };
    auto moveTime=[](auto& item,double delta){item.beat+=delta;};
    auto movePart=[](auto& item,double delta){item.start+=delta;};
    transfer(right.tempos,left.tempos,moveTime);
    transfer(right.meters,left.meters,moveTime);
    transfer(right.markers,left.markers,moveTime);
    for(auto& [id,points]:left.controllerEvents)transfer(right.controllerEvents[id],points,moveTime);
    for(auto& [key,row]:left.rows){
        auto& dst=right.rows[key];
        transfer(dst.midi,row.midi,movePart);
        transfer(dst.audio,row.audio,movePart);
        transfer(dst.automation,row.automation,movePart);
    }
    right.length=c-a;
    if(auto err=splice(p,out,{a,c},c-a,&right);err!=Error::ok)return err;
    // Keep loops contained in a single section attached to that section;
    // loops spanning multiple sections retain their absolute locators.
    const double delta=p.loopStart>=a&&p.loopEnd<=b?c-b:
                       p.loopStart>=b&&p.loopEnd<=c?a-b:0.;
    out.loopStart=p.loopStart+delta;
    out.loopEnd=p.loopEnd+delta;
    return check(out);
}

inline std::vector<int> visibleTracks(const Project& p){
    std::array<bool,limits21::buses> buses{};
    std::set<juce::String> folders;
    std::vector<int> rows;
    rows.reserve(p.tracks.size());
    for(int i=0;i<(int)p.tracks.size();++i){
        const auto& t=p.tracks[i];
        auto branch=folders21::collapsed(p,t.folder);
        const bool folder=branch.isNotEmpty();
        const bool bus=t.bus>0&&t.bus<=limits21::buses&&p.folded[(size_t)t.bus-1];
        // A collapsed folder must retain a clickable representative even
        // when its leading channel is in a separate folded bus.
        if(folder&&!folders.insert(std::move(branch)).second)continue;
        if(!folder&&bus&&std::exchange(buses[(size_t)t.bus-1],true))continue;
        rows.push_back(i);
    }
    return rows;
}
using Ids=std::set<juce::String>;
inline int moveTracks(Project& p,const Ids& selected,int beforeIndex,const juce::String& active){
    if(selected.empty()||beforeIndex<0||beforeIndex>(int)p.tracks.size())return -1;
    auto& tracks=p.tracks;
    int position=0;
    for(int i=0;i<beforeIndex;++i)if(!selected.count(tracks[i].id))++position;
    auto middle=std::stable_partition(tracks.begin(),tracks.end(),[&](auto& t){return !selected.count(t.id);});
    std::rotate(tracks.begin()+position,middle,tracks.end());
    const auto it=std::find_if(tracks.begin(),tracks.end(),[&](auto& t){return t.id==active;});
    return it==tracks.end()?-1:(int)(it-tracks.begin());
}
}
}
