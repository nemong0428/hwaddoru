#pragma once
#include "SongSections.h"
#include <deque>
#include <functional>

// Loop recording of a MIDI keyboard. The engine only stamps each event with its beat and
// pass. Everything below runs on the message thread and edits an ordinary part.
namespace hw::loopTake {
enum class Mode{overdub=1,replace,takes};
constexpr int mostTakes=64,mostSteps=32;
constexpr double tick=1./960.;

// The first take keeps the whole part. A part without takes is an ordinary part.
inline bool choose(Clip& c,int index){
    if(!juce::isPositiveAndBelow(index,(int)c.takes.size())||index==c.take||!juce::isPositiveAndBelow(c.take,(int)c.takes.size()))return false;
    auto& old=c.takes[(size_t)c.take];auto& next=c.takes[(size_t)index];
    old.notes=std::move(c.notes);old.controls=std::move(c.controls);
    c.notes=std::move(next.notes);c.controls=std::move(next.controls);
    next.notes.clear();next.controls.clear();c.take=index;
    return true;
}
inline void flatten(Clip& c){c.takes.clear();c.take=0;}
inline int size(const Clip& c,int index){
    return index==c.take?(int)c.notes.size():(int)c.takes[(size_t)index].notes.size();
}
struct Content {
    std::vector<Note> notes;
    std::vector<MidiControl> controls;
    std::vector<ClipTake> takes;
    int take=0;
    bool operator==(const Content&) const=default;
    static Content read(const Clip& c){return {c.notes,c.controls,c.takes,c.take};}
    void put(Clip& c)const{c.notes=notes;c.controls=controls;c.takes=takes;c.take=take;}
};
class Recorder {
    struct Step{Content before,after;};
    std::vector<Step> done,undone;
    std::array<std::deque<std::pair<double,float>>,128> held;
    std::map<int,int> state,carried;  // Pedals, bend and pressure away from rest.
    std::vector<MidiControl> lead;    // Pedals and knobs before the first note of a pass, at song beats.
    std::map<int,double> last;        // Beat of the last event of each controller in this pass.
    Content before;
    bool active=false;
    int pass=0,ignored=-1,pending=0;
    static int rest(int cc){return cc==128?8192:cc==64||cc==66||cc==67||cc==69||(cc>=129&&cc!=130&&cc<=258)?0:-1;}
    static std::pair<int,int> control(const juce::MidiMessage& m){
        if(m.isController())return {m.getControllerNumber()<120?m.getControllerNumber():-1,m.getControllerValue()};
        if(m.isPitchWheel())return {128,m.getPitchWheelValue()};
        if(m.isChannelPressure())return {129,m.getChannelPressureValue()};
        if(m.isProgramChange())return {130,m.getProgramChangeNumber()};
        if(m.isAftertouch())return {131+m.getNoteNumber(),m.getAfterTouchValue()};
        return {-1,0};
    }
    void put(Clip& c,int cc,int value,double at){
        // An earlier layer must not fight with the pedal of this one.
        const auto it=last.find(cc);
        const double after=it==last.end()?at:it->second;
        std::erase_if(c.controls,[&](const MidiControl& e){return e.controller==cc&&(e.beat==at||(e.beat>after&&e.beat<at));});
        const auto place=std::upper_bound(c.controls.begin(),c.controls.end(),at,[](double b,const MidiControl& e){return b<e.beat;});
        c.controls.insert(place,{at,cc,value});last[cc]=at;
    }
    static void note(Clip& c,double from,double to,int pitch,float velocity){
        c.notes.push_back({from,juce::jmax(.01,to-from),pitch,velocity});
    }
    void clearRange(Clip& c)const{
        const double a=from-c.start,b=to-c.start;
        std::erase_if(c.notes,[&](const Note& n){return n.start>=a-1.e-9&&n.start<b-1.e-9;});
        for(auto& n:c.notes)if(n.start<a&&n.start+n.length>a)sections::sliceNote(n,0,a);
        // Drawn automation is not part of a performance.
        std::map<int,int> ends;
        std::erase_if(c.controls,[&](const MidiControl& e){
            if(isMixController(e.controller)||e.controller>=1024||e.beat<a-1.e-9||e.beat>=b-1.e-9)return false;
            ends[e.controller]=e.value;return true;
        });
        if(b<c.length-1.e-9)for(auto [cc,value]:ends){
            const auto place=std::lower_bound(c.controls.begin(),c.controls.end(),b,[](const MidiControl& e,double x){return e.beat<x;});
            if(std::none_of(place,c.controls.end(),[cc=cc,b](const MidiControl& e){return e.controller==cc&&e.beat<=b+1.e-9;}))
                c.controls.insert(place,{b,cc,value});
        }
    }
    Clip* begin(){
        if(active)return target(false);
        if(full)return nullptr;
        auto* c=target(true);
        if(!c)return nullptr;
        if(mode==Mode::takes&&(int)c->takes.size()>=mostTakes){full=true;return nullptr;}
        active=true;last.clear();undone.clear();pending=juce::jmax(0,pending);
        before=Content::read(*c);
        if(mode==Mode::replace)clearRange(*c);
        if(mode==Mode::takes){
            if(!c->takes.empty()){
                auto& old=c->takes[(size_t)c->take];
                old.notes=std::move(c->notes);old.controls=std::move(c->controls);
            }
            c->notes.clear();c->controls.clear();
            c->takes.push_back({pass+1,{},{}});c->take=(int)c->takes.size()-1;
        }
        for(auto [cc,value]:carried)put(*c,cc,value,from-c->start);
        for(const auto& e:lead)put(*c,e.controller,e.value,e.beat-c->start);
        lead.clear();
        return c;
    }
    void close(double at){
        if(active){
            if(auto* c=target(false)){
                const double end=at-c->start;
                for(int k=0;k<128;++k)for(auto [start,velocity]:held[(size_t)k])note(*c,start,end,k,velocity);
                // Nothing recorded may hang after the edge. A pedal that is still down
                // starts the next pass again.
                for(auto [cc,value]:state)put(*c,cc,rest(cc),juce::jmax(from-c->start,last.count(cc)?last[cc]:0.,end-tick));
                done.push_back({std::move(before),Content::read(*c)});
                if(done.size()>(size_t)mostSteps)done.erase(done.begin());
                edited=true;
            }
        }
        for(auto& k:held)k.clear();
        lead.clear();
        carried=state;active=false;
    }
    void apply(){
        for(;pending>0&&!done.empty();--pending){
            auto* c=target(true);if(!c)break;
            done.back().before.put(*c);undone.push_back(std::move(done.back()));done.pop_back();edited=true;
        }
        for(;pending<0&&!undone.empty();++pending){
            auto* c=target(true);if(!c)break;
            undone.back().after.put(*c);done.push_back(std::move(undone.back()));undone.pop_back();edited=true;
        }
        pending=0;
    }
public:
    Mode mode=Mode::overdub;
    double from=0,to=4;
    // The part that receives the notes. true: an edit begins, so the caller stores an
    // undo step and creates a missing part.
    std::function<Clip*(bool)> target;
    // Where a note has to be written so that a swung track plays it when it was played.
    std::function<double(double,int)> written;
    bool edited=false,full=false;
    int currentPass()const{return pass;}
    bool canCancel()const{return (int)done.size()+(active?1:0)>pending;}
    bool canRestore()const{return (int)undone.size()+pending>0;}
    bool waiting()const{return pending!=0;}
    void event(double beat,int at,const juce::MidiMessage& m){
        if(at>=0){advance(at);if(at<pass)return;}
        const auto [cc,value]=control(m);
        const bool neutral=cc>=0&&rest(cc)>=0&&value==rest(cc);
        if(cc>=0&&rest(cc)>=0){if(neutral)state.erase(cc);else state[cc]=value;}
        if(at<0){carried=state;return;} // Held since the count-in.
        if(ignored==pass)return;
        if(m.isNoteOn()){
            if(auto* c=begin()){
                const double played=juce::jlimit(from,to-.01,beat);
                held[(size_t)m.getNoteNumber()].push_back({juce::jlimit(from,to-.01,written?written(played,m.getNoteNumber()):played)-c->start,m.getFloatVelocity()});
            }
        }else if(m.isNoteOff()){
            auto& keys=held[(size_t)m.getNoteNumber()];
            if(keys.empty())return;
            const auto [start,velocity]=keys.front();keys.pop_front();
            if(auto* c=target(false)){note(*c,start,juce::jmin(beat,to)-c->start,m.getNoteNumber(),velocity);edited=true;}
        }else if(cc>=0){
            // Letting go of a pedal from the last pass is not a performance yet.
            if(!active&&neutral&&std::none_of(lead.begin(),lead.end(),[cc=cc](const MidiControl& e){return e.controller==cc;})){carried.erase(cc);return;}
            // A touched pedal or a noisy knob alone must not replace a part or make a take.
            if(!active&&mode!=Mode::overdub){lead.push_back({juce::jlimit(from,to-tick,beat),cc,value});return;}
            if(auto* c=begin()){put(*c,cc,value,juce::jlimit(from,to-tick,beat)-c->start);edited=true;}
        }
    }
    // The transport passed the edge. Close the notes of the old pass first.
    void advance(int now){
        while(pass<now){
            if(ignored!=pass)close(to);else carried=state;
            ++pass;ignored=-1;
            apply();
        }
    }
    // Shortly before the edge, so that the next pass already plays the result.
    void beforeEdge(){
        if(!pending)return;
        if(ignored!=pass)close(to);
        ignored=pass;apply();
    }
    void cancel(){if(canCancel())++pending;}
    void restore(){if(canRestore())--pending;}
    // The last, unfinished pass stays, and can be cancelled like the others.
    void stop(double at){
        if(ignored!=pass)close(juce::jlimit(from+tick,to,at));
        state.clear();carried.clear();apply();
    }
    // After the recording, for as long as nobody else edited the part.
    bool fits(const Clip& c,bool forward)const{
        const auto& list=forward?undone:done;
        return !list.empty()&&(forward?list.back().before:list.back().after)==Content::read(c);
    }
    void step(bool forward){pending=forward?-1:1;apply();}
};
}
