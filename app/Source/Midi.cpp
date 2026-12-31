#include "Groove11.h"
#include "Model.h"
#include "ProjectFile27.h"
#include "Mpe22.h"
#include "GUI/ColourPalette.h"
#include <array>
#include <deque>
#include <map>
#include <set>

namespace hw {
using namespace juce;
namespace {
String ko(const char* text) { return String::fromUTF8(text); }
constexpr int maxNotes=limits21::events;
constexpr double lastBeat=65536;
size_t noteCount(const Project& p) {
    size_t count=0;
    for(const auto& t:p.tracks) for(const auto& c:t.clips) {
        count+=c.notes.size();
        for(const auto& take:c.takes)count+=take.notes.size();
    }
    return count;
}

// SMF provides channels, but no standard way to disambiguate the destination
// among several instrument tracks on the same channel. Keep real messages on
// their routed channel and add a small optional sequencer-specific hint. Index
// zero is always our conductor track and means explicitly unassigned.
// Only collapse MIDI channels when a lower-zone declaration is present.
// Ordinary multichannel GM files (even with CC74 or pitch bend) stay split.
enum class MpeImport22 {none,grouped,separate};
MpeImport22 importLowerZone22(std::array<std::vector<Note>,16>& notes,
                            std::array<std::vector<MidiControl>,16>& controls){
    int amount=0;
    auto& master=controls[0];
    size_t config=0;
    for(size_t i=0;i+2<master.size()&&master[i].beat==0;++i){
        const auto& a=master[i];const auto& b=master[i+1];const auto& d=master[i+2];
        if(a.controller==101&&a.value==0&&b.controller==100&&b.value==6&&
           d.beat==0&&d.controller==6&&d.value>0&&d.value<=15){
            config=i;amount=d.value;break;
        }
    }
    if(!amount)return MpeImport22::none;
    bool any=false;
    for(int channel=1;channel<=amount;++channel){
        auto& ns=notes[channel];
        const auto& cc=controls[channel];
        if(ns.empty()){
            if(!cc.empty())return MpeImport22::separate;
            continue;
        }
        std::stable_sort(ns.begin(),ns.end(),[](const auto& a,const auto& b){return a.start<b.start;});
        any=true;
        double previous=-1;
        for(const auto& n:ns){
            if(n.start<previous-1.e-8)return MpeImport22::separate;
            previous=n.start+n.length;
        }
        for(const auto& e:cc)if(mpe22::lane(e.controller)<0)return MpeImport22::separate;
    }
    if(!any)return MpeImport22::none;
    // Build in temporary storage. Unrepresentable input (e.g. overlapping
    // voices on one member) must never consume the original messages.
    std::vector<Note> collapsed;
    for(int channel=1;channel<=amount;++channel){
        const auto& cc=controls[channel];size_t j=0;
        int state[]{8192,64,0};
        for(auto n:notes[channel]){
            n.mpe=channel+1;
            while(j<cc.size()&&cc[j].beat<=n.start+1.e-9){
                state[mpe22::lane(cc[j].controller)]=cc[j].value;++j;
            }
            for(int d=0;d<3;++d)if(state[d]!=mpe22::defaults[d])
                mpe22::insert(n,{0,(uint8_t)mpe22::controllers[d],(uint16_t)state[d]});
            while(j<cc.size()&&cc[j].beat<n.start+n.length-1.e-9){
                const auto& e=cc[j++];
                state[mpe22::lane(e.controller)]=e.value;
                auto pos=mpe22::position((e.beat-n.start)/n.length);
                if(!mpe22::insert(n,{pos,(uint8_t)e.controller,(uint16_t)e.value}))return MpeImport22::separate;
            }
            collapsed.push_back(std::move(n));
        }
    }
    size_t count=3;
    if(config+4<master.size()&&master[config+3].controller==101&&master[config+3].value==127&&
       master[config+4].controller==100&&master[config+4].value==127&&master[config+4].beat==0)count=5;
    master.erase(master.begin()+config,master.begin()+config+count);
    for(int ch=1;ch<=amount;++ch){notes[ch].clear();controls[ch].clear();}
    for(auto& n:collapsed)notes[0].push_back(std::move(n));
    return MpeImport22::grouped;
}

struct Route {
    int channel=0, track=0;
    MidiMessage marker()const{
        if(track>limits21::legacyTracks){
            const uint8 extended[]{0xff,0x7f,9,0x7d,'H','W','C','C',2,(uint8)channel,(uint8)(track>>7),(uint8)(track&127)};
            return MidiMessage(extended,(int)sizeof(extended));
        }
        const uint8 raw[]{0xff,0x7f,8,0x7d,'H','W','C','C',1,(uint8)channel,(uint8)track};
        return MidiMessage(raw,(int)sizeof(raw));
    }
    void read(const MidiMessage& m){
        if(!m.isMetaEvent()||m.getMetaEventType()!=0x7f)return;
        const int length=m.getMetaEventLength();
        if((length!=8&&length!=9))return;
        const auto* data=m.getMetaEventData();
        if(data[0]!=0x7d||data[1]!='H'||data[2]!='W'||data[3]!='C'||data[4]!='C'||
           data[6]<1||data[6]>16)return;
        int index=-1;
        if(length==8&&data[5]==1&&data[7]<=limits21::legacyTracks)index=data[7];
        if(length==9&&data[5]==2&&data[7]<128&&data[8]<128)index=data[7]*128+data[8];
        if(index>=0&&index<=limits21::tracks){channel=data[6];track=index;}
    }
};

struct Routed {
    MidiControl event;
    // 1..512 for independent tracks, negative for parts, 0 for implicit pedal-up.
    int source;
};

// A later lane wins at the same position/CC. Within one lane retain the
// original order of bank selection, RPN and mode changes on the same tick.
void combineMessages(std::vector<Routed>& messages,Clip& dest,std::set<int>* lifted=nullptr){
    std::stable_sort(messages.begin(),messages.end(),[](const auto& a,const auto& b){return a.event.beat<b.event.beat;});
    std::array<int,259> winner{};
    int pedal=0;
    for(size_t i=0;i<messages.size();){
        size_t j=i;
        while(j<messages.size()&&messages[j].event.beat-messages[i].event.beat<1.e-9){
            const auto& msg=messages[j++];
            winner[(size_t)msg.event.controller]=jmax(winner[(size_t)msg.event.controller],msg.source);
        }
        for(size_t k=i;k<j;++k){
            const auto& [e,source]=messages[k];
            if(auto w=winner[(size_t)e.controller];w>0&&w!=source)continue;
            if(!source){
                // A clip's implicit pedal-up is valid only while the last
                // pedal-down is still owned by that clip, not a routed lane.
                if(pedal!=-e.value)continue;
                dest.controls.push_back({e.beat,64,0});pedal=0;
                if(lifted)lifted->insert(e.value);
            }else{
                dest.controls.push_back(e);
                dest.controls.back().routed=source>0;
                if(e.controller==64)pedal=e.value>=64?source:0;
            }
        }
        for(size_t k=i;k<j;++k)winner[(size_t)messages[k].event.controller]=0;
        i=j;
    }
}
// Parts, numbered from 1, whose pedal is still down at their end. Playback lifts it there.
std::set<int> liftedPedals(const Project& p,const Track& t,const std::vector<const Clip*>& parts){
    std::set<int> lifted;
    if(t.gatePedal)return lifted;
    std::vector<Routed> events;
    for(size_t i=0;i<parts.size();++i){
        const auto& c=*parts[i];
        bool down=false;
        if(!c.muted)for(auto e:c.controls)if(e.controller==64&&e.beat>=0&&e.beat<c.length){
            down=e.value>=64;e.beat+=c.start;events.push_back({e,-(int)i-1});
        }
        if(down)events.push_back({{c.start+c.length,64,(int)i+1},0});
    }
    for(size_t i=0;i<p.controlTracks.size();++i){
        const auto& lane=p.controlTracks[i];
        if(!lane.muted&&lane.targetId==t.id)for(const auto& e:lane.controls)if(e.controller==64)events.push_back({e,(int)i+1});
    }
    Clip merged;combineMessages(events,merged,&lifted);
    return lifted;
}
}

void applyControlTracks(Project& playback){
    if(playback.controlTracks.empty())return;
    for(auto& t:playback.tracks){
        if(t.reference||t.instrument=="audio")continue;
        std::vector<Routed> native,mix;
        double end=0;
        for(size_t i=0;i<playback.controlTracks.size();++i){
            const auto& lane=playback.controlTracks[i];
            if(lane.muted||lane.targetId!=t.id)continue;
            for(const auto& e:lane.controls){
                if(e.controller<0||e.controller>258)continue;
                (isMixController(e.controller)?mix:native).push_back({e,(int)i+1});
                end=jmax(end,jmin(lastBeat,e.beat+1./960.));
            }
        }
        if(native.empty()&&mix.empty())continue;
        std::erase_if(t.clips,[](const auto& c){return c.muted;});
        if(!native.empty()){
            // Build a single event stream for seeks, including gaps between
            // parts. Do not duplicate messages across overlapping parts.
            // Keep mix and plug-in automation in their original local clips.
            Clip events;
            std::vector<Clip> curves;
            for(size_t i=0;i<t.clips.size();++i){
                auto& c=t.clips[i];
                end=jmax(end,c.start+c.length);
                for(auto n:c.notes){
                    if(n.muted||n.start>=c.length)continue;
                    n.length=jmin(n.length,c.length-n.start);
                    n.start+=c.start;events.notes.push_back(n);
                }
                bool needsRelease=false;
                for(auto e:c.controls){
                    if(e.controller<0||e.controller>258||isMixController(e.controller)||e.beat>=c.length)continue;
                    e.beat+=c.start;
                    native.push_back({e,-(int)i-1});
                    needsRelease|=e.controller==64&&e.value>=64;
                }
                if(needsRelease)native.push_back({{c.start+c.length,64,(int)i+1},0});
                std::erase_if(c.controls,[](const auto& e){return e.controller<1024&&!isMixController(e.controller);});
                if(!c.controls.empty()){
                    c.notes.clear();c.curvesOnly=true;
                    curves.push_back(std::move(c));
                }
            }
            events.length=end;combineMessages(native,events);
            t.clips.clear();t.clips.push_back(std::move(events));
            for(auto& c:curves)t.clips.push_back(std::move(c));
        }
        if(!mix.empty()){
            auto& overlay=t.clips.emplace_back();
            overlay.length=end;overlay.curvesOnly=true;
            combineMessages(mix,overlay);
        }
    }
    playback.controlTracks.clear(); // This copy must never route the same data twice.
}

MidiMessage controlMessage(const MidiControl& e,int channel){
    if(e.controller<128)return MidiMessage::controllerEvent(channel,e.controller,e.value);
    if(e.controller==128)return MidiMessage::pitchWheel(channel,e.value);
    if(e.controller==129)return MidiMessage::channelPressureChange(channel,e.value);
    if(e.controller==130)return MidiMessage::programChange(channel,e.value);
    return MidiMessage::aftertouchChange(channel,e.controller-131,e.value);
}

Track sustainedTrack(const Track& source){
    auto result=source;
    for(auto& c:result.clips){
        std::vector<MidiControl> pedal;std::vector<double> releases;
        for(const auto& e:c.controls)if(e.controller==64){pedal.push_back(e);if(e.value<64)releases.push_back(e.beat);}
        if(pedal.empty())continue;
        std::stable_sort(pedal.begin(),pedal.end(),[](const auto&a,const auto&b){return a.beat<b.beat;});std::sort(releases.begin(),releases.end());
        std::array<std::vector<double>,128> starts;
        for(const auto& n:c.notes)starts[(size_t)n.pitch].push_back(n.start);
        for(auto& notes:starts)std::sort(notes.begin(),notes.end());
        for(auto& n:c.notes){
            const double end=n.start+n.length;
            auto state=std::upper_bound(pedal.begin(),pedal.end(),end,[](double b,const auto&e){return b<e.beat;});
            if(state==pedal.begin()||std::prev(state)->value<64)continue;
            auto release=std::upper_bound(releases.begin(),releases.end(),end);
            double heldEnd=release==releases.end()?c.length:jmin(c.length,*release);
            const auto& notes=starts[(size_t)n.pitch];auto retrigger=std::lower_bound(notes.begin(),notes.end(),end);
            if(retrigger!=notes.end())heldEnd=jmin(heldEnd,*retrigger);
            n.length=jmax(n.length,heldEnd-n.start);
        }
    }
    return result;
}

std::vector<MidiMixPoint> buildMidiMix(const Track& track){
    std::vector<MidiControl> events;
    for(const auto& c:track.clips)for(auto event:c.controls)if(isMixController(event.controller)&&event.beat>=0&&event.beat<c.length){event.beat+=c.start;events.push_back(event);}
    std::stable_sort(events.begin(),events.end(),[](const auto&a,const auto&b){return a.beat<b.beat;});
    std::vector<MidiMixPoint> points;float volume=1,expression=1,pan=0;
    for(const auto& event:events){
        const int value=jlimit(0,127,event.value);
        if(event.controller==7)volume=value/127.f;
        if(event.controller==11)expression=value/127.f;
        if(event.controller==10)pan=value<64?(value-64)/64.f:(value-64)/63.f;
        // MIDI recommended volume/expression curve: 40*log10(value/127) dB.
        MidiMixPoint point{event.beat,std::pow(volume*expression,2.f),pan,volume,expression};
        if(!points.empty()&&points.back().beat==point.beat)points.back()=point;else points.push_back(point);
    }
    return points;
}

Result importMidi(const File& file, Project& destination, MidiImportInfo* details) {
    if(file.getSize()>64*1024*1024) return Result::fail(ko("MIDI 파일은 64 MiB까지 불러올 수 있습니다."));
    auto input=file.createInputStream();
    if(!input) return Result::fail(tr("Cannot read the MIDI file."));
    MidiFile midi; int type=0;
    if(!midi.readFrom(*input,false,&type)) return Result::fail(tr("Invalid MIDI file."));
    if(type!=0 && type!=1) return Result::fail(ko("독립 시퀀스 형식의 MIDI는 지원하지 않습니다. Type 0 또는 Type 1로 저장하세요."));
    if(midi.getTimeFormat()<=0) return Result::fail(tr("SMPTE MIDI is not supported yet. Export a beat-based MIDI file."));
    const double ppq=midi.getTimeFormat();
    Project result; result.title=file.getFileNameWithoutExtension(); result.bpm=120;
    MidiImportInfo info;
    bool unsupportedMeter=false,clampedTempo=false;
    bool programs=false,unpaired=false;
    int noteOns=0,controlCount=0;
    size_t expressionCount=0;bool grouped22=false,separate22=false;
    std::vector<std::array<std::vector<MidiControl>,16>> trackMix((size_t)midi.getNumTracks());
    // Only events at the beginning describe the initial tempo/meter. Later changes
    // must not accidentally become the starting tempo just because of track order.
    for(int i=0;i<midi.getNumTracks();++i) for(const auto* event:*midi.getTrack(i)) {
        const auto& m=event->message;
        if(m.isNoteOn() && ++noteOns>maxNotes) return Result::fail(tr("MIDI exceeds 1,000,000 notes."));
        const double at=m.getTimeStamp()/ppq;
        if(!std::isfinite(at)||at<0||at>lastBeat)return Result::fail(tr("MIDI is too long."));
        if(m.isTempoMetaEvent()) {
            double value=60/m.getTempoSecondsPerQuarterNote();
            if(!std::isfinite(value)||value<=0)return Result::fail(ko("잘못된 BPM"));
            result.tempos.push_back({at,jlimit(30.,300.,value)});
            clampedTempo|=value<30||value>300;
        } else if(m.isTimeSignatureMetaEvent()) {
            int n,d;m.getTimeSignatureInfo(n,d);
            if(n>0&&n<=64&&d>0&&d<=64)result.meters.push_back({at,n,d});
            else unsupportedMeter=true;
        } else if(m.isTextMetaEvent() && m.getMetaEventType()==6) {
            result.markers.push_back({at,m.getTextFromTextMetaEvent()});
        }
        int key=-1,value=0;
        if(m.isController()){key=m.getControllerNumber();value=m.getControllerValue();}
        else if(m.isPitchWheel()){key=128;value=m.getPitchWheelValue();}
        else if(m.isChannelPressure()){key=129;value=m.getChannelPressureValue();}
        else if(m.isProgramChange()){key=130;value=m.getProgramChangeNumber();}
        else if(m.isAftertouch()){key=131+m.getNoteNumber();value=m.getAfterTouchValue();}
        if(key>=0){
            if(++controlCount>limits21::events)return Result::fail(ko("MIDI 컨트롤 이벤트는 100만 개까지 지원합니다."));
            if(at>=lastBeat)return Result::fail(tr("MIDI is too long."));
            trackMix[(size_t)i][(size_t)(m.getChannel()-1)].push_back({at,key,value});
        }
        if(m.isSysEx())programs=true;
    }
    std::stable_sort(result.markers.begin(),result.markers.end(),[](const auto& a,const auto& b){return a.beat<b.beat;});
    result.rebuildTimeline();
    int storedControls=controlCount;
    const bool tight=controlCount>limits21::events-4*limits21::tracks;
    bool suppressedNeutralDefaults=false;
    std::vector<int> noteFileTracks;
    std::vector<Route> routes;
    for(int i=0;i<midi.getNumTracks();++i) {
        const auto& seq=*midi.getTrack(i);
        String name="MIDI "+String(i+1);
        Route hint;
        std::array<std::vector<Note>,16> channels;
        struct Pending { double tick; float velocity; };
        std::array<std::deque<Pending>,16*128> pending;
        double endOfTrack=0;
        for(const auto* event:seq) {
            const auto& m=event->message;
            if(type==1)hint.read(m);
            if(m.isTrackNameEvent() && m.getTextFromTextMetaEvent().trim().isNotEmpty()) name=m.getTextFromTextMetaEvent().substring(0,4096);
            if(m.isEndOfTrackMetaEvent()) endOfTrack=m.getTimeStamp()/ppq;
            if(!m.isNoteOnOrOff()) continue;
            const int channel=m.getChannel()-1,pitch=m.getNoteNumber();
            auto& queue=pending[(size_t)(channel*128+pitch)];
            if(m.isNoteOn()) queue.push_back({m.getTimeStamp(),m.getFloatVelocity()});
            else if(!queue.empty()) {
                const auto on=queue.front();queue.pop_front();
                const double start=on.tick/ppq, length=jmax(1.,m.getTimeStamp()-on.tick)/ppq;
                if(!std::isfinite(start) || start<0 || start+length>lastBeat) return Result::fail(tr("MIDI is too long."));
                if(++info.noteCount>maxNotes) return Result::fail(tr("MIDI exceeds 1,000,000 notes."));
                channels[(size_t)channel].push_back({start,length,pitch,on.velocity});
            } else unpaired=true;
        }
        for(const auto& q:pending) unpaired|=!q.empty();
        auto grouping=importLowerZone22(channels,trackMix[(size_t)i]);
        if(grouping==MpeImport22::grouped){
            grouped22=true;
            for(const auto& n:channels[0])if((expressionCount+=n.expression.size())>limits21::events)
                return Result::fail(ko("MPE 표현점은 프로젝트당 100만 개까지 지원합니다."));
        }
        if(grouping==MpeImport22::separate)separate22=true;
        int used=0;
        for(size_t ch=0;ch<16;ch++)used+=!channels[ch].empty()||!trackMix[(size_t)i][ch].empty();
        for(int channel=0;channel<16;++channel) {
            auto& notes=channels[(size_t)channel];
            auto& cc=trackMix[(size_t)i][(size_t)channel];
            const auto channelName=(name+(used>1?ko(" · Ch ")+String(channel+1):String())).substring(0,4096);
            if(notes.empty()){
                if(cc.empty())continue;
                if(result.controlTracks.size()>=limits21::tracks)return Result::fail(ko("MIDI 컨트롤 트랙은 512개까지 지원합니다."));
                auto& lane=result.controlTracks.emplace_back();
                lane.name=channelName;lane.channel=channel+1;lane.controls=std::move(cc);
                routes.push_back(used==1?hint:Route{});
                continue;
            }
            if(result.tracks.size()>=limits21::tracks) return Result::fail(tr("MIDI exceeds 512 tracks."));
            Track t; t.name=channelName;
            t.instrument="gm";
            t.gain=.5f;t.space=0;t.midiChannel=channel+1;
            Clip c; c.name=t.name;
            // The program heard by the first note is the sound of the track.
            const auto firstNote=std::min_element(notes.begin(),notes.end(),[](const Note& a,const Note& b){return a.start<b.start;})->start;
            for(const auto& e:cc)if(e.controller==130&&e.beat<=firstNote)t.gmProgram=e.value;
            std::stable_sort(notes.begin(),notes.end(),[](const Note& a,const Note& b){return a.start<b.start;});
            c.notes=std::move(notes);
            double end=0;for(const auto& n:c.notes) end=jmax(end,n.start+n.length);
            if(endOfTrack<=lastBeat) end=jmax(end,endOfTrack);
            c.length=jmin(lastBeat,result.barStart(end)+(std::abs(result.barStart(end)-end)<1.e-8?0:result.barLength(end)));
            if(!cc.empty()&&cc.back().beat>=c.length)
                c.length=jmin(lastBeat,result.barStart(cc.back().beat)+result.barLength(cc.back().beat));
            // Do not grow a duplicate bank of defaults on every MIDI round-trip.
            for(auto initial:std::array<MidiControl,4>{{{0,7,100},{0,10,64},{0,11,127},{0,64,0}}}){
                if(std::none_of(cc.begin(),cc.end(),[&](const auto& e){return e.beat==0&&e.controller==initial.controller;})){
                    // Budget real messages first, followed by volume (CC7 =
                    // 100). Pan centre, full expression and pedal up are
                    // already the playback defaults; they can be omitted.
                    if(tight&&initial.controller!=7){suppressedNeutralDefaults=true;continue;}
                    c.controls.push_back(initial);++storedControls;
                }
            }
            c.controls.insert(c.controls.end(),cc.begin(),cc.end());
            std::stable_sort(c.controls.begin(),c.controls.end(),[](const auto&a,const auto&b){return a.beat<b.beat;});
            if(storedControls>limits21::events)
                return Result::fail(ko("트랙의 초기 Volume을 포함하면 MIDI 컨트롤 이벤트 한도인 100만 개를 넘습니다."));
            t.clips.push_back(std::move(c));
            noteFileTracks.push_back(i);
            t.colour=studio_ui::trackColour((int)result.tracks.size()); result.tracks.push_back(std::move(t));
        }
    }
    if(result.tracks.empty()&&result.controlTracks.empty()) return Result::fail(tr("The MIDI file contains no paired notes."));
    int connected=0;
    for(size_t i=0;i<result.controlTracks.size();++i){
        auto& lane=result.controlTracks[i];const auto& route=routes[i];
        const Track* match=nullptr;
        for(size_t j=0;j<result.tracks.size();++j){
            const auto& candidate=result.tracks[j];
            if(candidate.midiChannel!=lane.channel)continue;
            if(route.channel&&(!route.track||route.track!=noteFileTracks[j]))continue;
            if(match){match=nullptr;break;}
            match=&candidate;
        }
        if(match){lane.targetId=match->id;++connected;}
        if(route.channel)lane.channel=route.channel;
    }
    if(suppressedNeutralDefaults)info.notices.add(ko("원본 이벤트를 모두 유지하고 기본 Pan, Expression, 페달 초기값은 재생 시 적용합니다."));
    if(grouped22)info.notices.add(ko("MPE Lower Zone을 한 트랙에 불러왔습니다. 표현을 재생하려면 MPE 지원 VST3를 연결하세요."));
    if(separate22)info.notices.add(ko("중첩 음표나 별도 CC가 있는 MPE 트랙은 채널별로 불러왔습니다."));
    if(unsupportedMeter)info.notices.add(ko("범위를 벗어난 박자 이벤트를 제외했습니다."));
    if(clampedTempo)info.notices.add(ko("BPM을 30~300 범위로 조정했습니다."));
    if(connected)info.notices.add(ko("MIDI 컨트롤 트랙 ")+String(connected)+ko("개 연결됨"));
    if(auto count=(int)result.controlTracks.size()-connected;count)
        info.notices.add(ko("미연결 MIDI 컨트롤 트랙 ")+String(count)+ko("개 · MIDI 컨트롤 트랙 창에서 대상을 선택하세요."));
    if(programs)info.notices.add(ko("SysEx 이벤트 제외"));
    if(unpaired)info.notices.add(ko("시작 또는 끝이 없는 음표 이벤트 제외"));
    // Apply one common import trim, preserving relative velocities and track CC settings.
    const float trim=.7f*std::sqrt(4.f/jmax(4.f,(float)result.tracks.size()));
    for(auto& t:result.tracks)t.gain=trim;
    result.loopEnd=jmax(1.,result.endBeat());
    destination=std::move(result); if(details) *details=std::move(info);
    return Result::ok();
}

Result appendMidi(Project& destination, const Project& imported, double atBeat) {
    if(!std::isfinite(atBeat) || atBeat<0) return Result::fail(ko("MIDI를 추가할 위치가 올바르지 않습니다."));
    if(&destination==&imported)return appendMidi(destination,Project(imported),atBeat);
    if(destination.controlTracks.size()+imported.controlTracks.size()>limits21::tracks)
        return Result::fail(ko("MIDI 컨트롤 트랙은 512개까지 지원합니다."));
    size_t controls=0,expression=0;
    for(const auto* p:std::array<const Project*,2>{&destination,&imported}){
        for(const auto&t:p->tracks)for(const auto&c:t.clips){
            controls+=c.controls.size();
            for(const auto& take:c.takes)controls+=take.controls.size();
            for(const auto& n:c.notes)if((expression+=n.expression.size())>limits21::events)
                return Result::fail(ko("MPE 표현점은 프로젝트당 100만 개까지 지원합니다."));
        }
        for(const auto& lane:p->controlTracks)controls+=lane.controls.size();
    }
    if(controls>limits21::events)return Result::fail(ko("MIDI 컨트롤 이벤트는 프로젝트당 100만 개까지 지원합니다."));
    if(destination.tracks.size()+imported.tracks.size()>limits21::tracks) return Result::fail(tr("MIDI exceeds 512 tracks."));
    if(noteCount(destination)+noteCount(imported)>maxNotes) return Result::fail(tr("Project exceeds 1,000,000 notes."));
    for(const auto& t:imported.tracks) for(const auto& c:t.clips)
        if(c.start+atBeat>65532 || c.start+c.length+atBeat>lastBeat) return Result::fail(tr("MIDI is too long."));
    for(const auto& lane:imported.controlTracks)for(const auto& e:lane.controls)
        if(!std::isfinite(e.beat)||e.beat<0||e.beat+atBeat>=lastBeat)return Result::fail(tr("MIDI is too long."));
    // Validate before touching the destination so a failed import leaves it intact.
    std::map<String,String> remap;
    for(auto t:imported.tracks) {
        const auto old=t.id;t.id=Uuid().toString();remap[old]=t.id;
        t.colour=studio_ui::trackColour((int)destination.tracks.size());
        for(auto& c:t.clips) c.start+=atBeat;
        destination.tracks.push_back(std::move(t));
    }
    for(auto lane:imported.controlTracks){
        lane.id=Uuid().toString();
        auto target=remap.find(lane.targetId);
        lane.targetId=target==remap.end()?String{}:target->second;
        for(auto& e:lane.controls)e.beat+=atBeat;
        destination.controlTracks.push_back(std::move(lane));
    }
    return Result::ok();
}

Result writeMidi(const File& target, const Project& project) {
    MidiFile midi; midi.setTicksPerQuarterNote(960);
    MidiMessageSequence meta;
    meta.addEvent(MidiMessage::textMetaEvent(3,project.title));
    meta.addEvent(MidiMessage::tempoMetaEvent((int)std::llround(60000000/jlimit(30.,300.,project.bpm))));
    meta.addEvent(MidiMessage::timeSignatureMetaEvent(project.beatsPerBar,project.denominator));
    for(auto e:project.tempos)meta.addEvent(MidiMessage::tempoMetaEvent((int)std::lround(60000000/e.bpm)),std::round(e.beat*960));
    for(auto e:project.meters)meta.addEvent(MidiMessage::timeSignatureMetaEvent(e.numerator,e.denominator),std::round(e.beat*960));
    for(const auto& m:project.markers)meta.addEvent(MidiMessage::textMetaEvent(6,m.name),std::round(m.beat*960));
    midi.addTrack(meta);
    int melodic=0,total=0,controls=0;
    // Reserve the last representable tick for a release. The reader rejects
    // controllers at the exclusive end of the project.
    const auto lastOn=(long long)(lastBeat*960)-1;
    auto eventTick=[lastOn](double beat){return jmin(lastOn,std::llround(beat*960));};
    std::map<String,Route> exported;
    for(const auto& source:project.tracks) {
        if(source.instrument=="audio")continue;
        const bool expressive=mpe22::any(source);
        const bool grooved=groove::needed(source);
        std::optional<Track> prepared;
        mpe22::Allocation zone;
        if(expressive){
            prepared=source;zone=mpe22::allocate(*prepared);
            if(zone.overflow)return Result::fail(ko("MPE 음표가 한 트랙에서 15개를 초과해 겹칩니다. 트랙을 나눈 뒤 다시 내보내세요."));
        }
        // The file holds what is heard: swung times, and one note for every hit.
        if(grooved){prepared=groove::expand(project,prepared?*prepared:source);if(expressive)zone=mpe22::allocate(*prepared);}
        const auto& track=prepared?*prepared:source;
        int channel=10;
        // Keep the user's explicit channel. New sampled kits use percussion
        // channel 10 when the track is set to automatic routing.
        if(track.midiChannel!=10 && track.instrument!="drumsampler") {channel=melodic++%15+1;if(channel>=10)++channel;}
        if(track.midiChannel>0)channel=track.midiChannel;
        std::vector<MidiMessage> events;
        if(expressive){
            channel=1;
            mpe22::configure(zone.members,[&](const auto& m){events.push_back(m);++controls;});
        }
        // A part that begins the song with its own program needs no second one.
        const bool ownProgram=std::any_of(track.clips.begin(),track.clips.end(),[](const Clip& c){
            return !c.muted&&c.start==0&&std::any_of(c.controls.begin(),c.controls.end(),[](const auto& e){return e.beat==0&&e.controller==130;});});
        if(track.instrument=="gm" && track.gmProgram>0 && !ownProgram)
            events.push_back(MidiMessage::programChange(channel,track.gmProgram));
        double trackEnd=0;
        // In time order, so that a release stays ahead of the next part's press on the same tick.
        std::vector<const Clip*> parts;
        for(const auto& c:track.clips)parts.push_back(&c);
        std::stable_sort(parts.begin(),parts.end(),[](auto* a,auto* b){return a->start<b->start;});
        const auto lifted=liftedPedals(project,track,parts);
        for(size_t part=0;part<parts.size();++part) {
            const auto& c=*parts[part];
            if(c.muted)continue;
            trackEnd=jmax(trackEnd,c.start+c.length);
            std::map<int,MidiControl> previous;
            for(const auto& mix:c.controls){
                if(mix.beat<0||mix.beat>=c.length||mix.controller<0||mix.controller>258)continue;
                const double at=c.start+mix.beat;
                if(!std::isfinite(at)||at<0||at>lastBeat||++controls>limits21::events)return Result::fail(ko("MIDI 컨트롤 데이터 범위 오류"));
                if(auto found=previous.find(mix.controller);c.linearLanes.count(mix.controller)&&found!=previous.end()){
                    auto a=found->second;int steps=std::abs(mix.value-a.value);
                    for(int i=1;i<steps;++i){
                        if(++controls>limits21::events)return Result::fail(ko("MIDI 컨트롤 이벤트 한도 초과"));
                        double f=(double)i/steps;auto mid=controlMessage({0,mix.controller,a.value+(mix.value>a.value?i:-i)},channel);
                        mid.setTimeStamp(eventTick(c.start+a.beat+f*(mix.beat-a.beat)));events.push_back(mid);
                    }
                }
                previous[mix.controller]=mix;
                auto cc=controlMessage(mix,channel);cc.setTimeStamp(eventTick(at));events.push_back(cc);
            }
            if(lifted.contains((int)part+1)){
                if(++controls>limits21::events)return Result::fail(ko("MIDI 컨트롤 이벤트 한도 초과"));
                auto up=controlMessage({0,64,0},channel);up.setTimeStamp(eventTick(c.start+c.length));events.push_back(up);
            }
            for(const auto& n:c.notes) {
                if(!playsNote(track,c,n))continue;
                const double start=c.start+jmax(0.,n.start),end=c.start+jmin(c.length,n.start+n.length);
                if(!std::isfinite(start) || !std::isfinite(end) || start<0 || end>lastBeat)
                    return Result::fail(tr("MIDI is too long."));
                if(end<=start || n.start>=c.length) continue;
                const auto tick=eventTick(start),offTick=jmax(tick+1,std::llround(end*960));
                const int velocity=jlimit(1,127,(int)std::lround(n.velocity*127));
                const int noteChannel=mpe22::member(n.mpe)?n.mpe:channel;
                if(mpe22::member(n.mpe)){
                    mpe22::chase(n,0.,[&](MidiMessage m){m.setTimeStamp((double)tick);events.push_back(m);++controls;});
                    for(const auto& e:n.expression){
                        if(!e.position)continue;
                        auto m=mpe22::message(noteChannel,e.controller,e.value);
                        const auto at=std::llround((start+mpe22::fraction(e.position)*n.length)*960);
                        m.setTimeStamp((double)jlimit(tick,offTick-1,at));events.push_back(m);++controls;
                    }
                    if(controls>limits21::events)return Result::fail(ko("MPE를 포함한 MIDI 이벤트 한도 초과"));
                }
                auto on=MidiMessage::noteOn(noteChannel,jlimit(0,127,n.pitch),(uint8)velocity);
                auto off=MidiMessage::noteOff(noteChannel,jlimit(0,127,n.pitch));
                on.setTimeStamp((double)tick);off.setTimeStamp((double)offTick);
                events.push_back(on);events.push_back(off);
                if(++total>maxNotes) return Result::fail(tr("MIDI exceeds 1,000,000 notes."));
            }
        }
        if(events.empty()) continue;
        std::stable_sort(events.begin(),events.end(),[expressive](const MidiMessage& a,const MidiMessage& b){
            if(a.getTimeStamp()!=b.getTimeStamp()) return a.getTimeStamp()<b.getTimeStamp();
            const auto order=[expressive](const MidiMessage&m){
                if(m.isNoteOff())return 0;
                if(m.isController()||(expressive&&(m.isPitchWheel()||m.isChannelPressure())))return 1;
                return 2;
            };
            return order(a)<order(b);
        });
        MidiMessageSequence sequence;
        sequence.addEvent(MidiMessage::textMetaEvent(3,track.name));
        for(const auto& event:events) sequence.addEvent(event);
        auto end=MidiMessage::endOfTrack();end.setTimeStamp(jmax(trackEnd*960,events.back().getTimeStamp()));sequence.addEvent(end);
        exported[track.id]={channel,midi.getNumTracks()};
        midi.addTrack(sequence);
    }
    int lanes=0;
    for(const auto& lane:project.controlTracks){
        if(lane.muted||lane.controls.empty())continue;
        if(++lanes>limits21::tracks||lane.channel<1||lane.channel>16)return Result::fail(ko("MIDI 컨트롤 트랙 설정을 확인하세요."));
        auto where=exported.find(lane.targetId);
        const Route out=where==exported.end()?Route{lane.channel,0}:where->second;
        MidiMessageSequence events;
        events.addEvent(MidiMessage::textMetaEvent(3,lane.name));
        events.addEvent(Route{lane.channel,out.track}.marker());
        for(const auto& e:lane.controls){
            if(++controls>limits21::events||!std::isfinite(e.beat)||e.beat<0||e.beat>=lastBeat||
               e.controller<0||e.controller>258||e.value<0||e.value>(e.controller==128?16383:127))
                return Result::fail(ko("MIDI 컨트롤 데이터 범위 오류"));
            const double tick=jmin(lastBeat*960-1,std::round(e.beat*960));
            events.addEvent(controlMessage(e,out.channel),tick);
        }
        midi.addTrack(events);
    }
    if(total==0&&!lanes) return Result::fail(ko("내보낼 MIDI 음표나 컨트롤 이벤트가 없습니다."));
    if(target==File()||target.isDirectory()||project25::linked(target))
        return Result::fail(ko("MIDI 파일을 저장할 위치를 확인하세요."));
    const auto draft=target.getParentDirectory().getChildFile(".hw-midi-"+Uuid().toString()+".tmp");
    if(draft.exists()||project25::linked(draft))return Result::fail(ko("MIDI 파일을 저장하지 못했습니다."));
    TemporaryFile temporary(target,draft);
    {
        auto stream=temporary.getFile().createOutputStream();
        if(!stream || !midi.writeTo(*stream,1)) return Result::fail(ko("MIDI 파일을 저장하지 못했습니다."));
        stream->flush(); if(stream->getStatus().failed()) return stream->getStatus();
    }
    return project25::publishDocument27(draft,target)?Result::ok():Result::fail(ko("MIDI 파일을 교체하지 못했습니다."));
}

bool verifyControlTracks19(const File& dir){
    // Protocol-level fixtures only; no instrument, device or user project.
    const File smf=dir.getChildFile(Uuid().toString()+".mid");
    const File session=smf.withFileExtension(".hwaddoru");
    const ScopeGuard cleanup{[&]{smf.deleteFile();session.deleteFile();}};
    auto source=emptyProject("gm");
    source.tracks.resize(2);
    auto& t=source.tracks[0];
    t.midiChannel=3;t.name="A";t.instrument="gm";
    auto& clip=t.clips.front();
    clip.start=2;clip.length=1;
    clip.notes={{.125,.25,60,.5f}};
    clip.controls={{0,7,80},{0,64,0},{0,128,8192},{.25,1024,8000}};
    clip.linearLanes={7,1024};
    auto& b=source.tracks[1];
    b.name="B";b.instrument="gm";b.midiChannel=3;b.clips={clip};
    source.controlTracks.resize(4);
    auto& x=source.controlTracks[0];
    x.targetId=t.id;x.name=ko("페달");x.channel=9;
    x.controls={{1,129,64},{2,64,127},{2,7,50},{2,128,15001},{4,64,0}};
    auto& y=source.controlTracks[1];
    y.targetId=t.id;y.name="Level";y.channel=3;y.controls={{2,7,30},{2,128,12500}};
    auto& z=source.controlTracks[2];
    z.name="Unassigned";z.channel=3;z.controls={{2,7,100}};
    auto& m=source.controlTracks[3];
    m.name="Muted";m.targetId=t.id;m.channel=3;m.muted=true;m.controls={{2,7,123}};
    if(source.endBeat()<=4||source.endBeat()>4.01)return false;
    auto live=source;applyControlTracks(live);
    const auto& voice=live.tracks[0];
    if(!live.controlTracks.empty()||voice.clips.size()!=3||live.tracks[1].clips!=b.clips||
       voice.clips.front().notes.size()!=1||voice.clips.front().notes.front().start!=2.125||
       voice.clips.front().notes.front().length!=.25||!voice.clips[1].curvesOnly||
       voice.clips[1].start!=2||voice.clips[1].linearLanes!=clip.linearLanes||
       voice.clips[1].controls.size()!=2||voice.clips[1].controls.back().controller!=1024)return false;
    if(voice.clips.front().controls!=std::vector<MidiControl>{{1,129,64,true},{2,64,127,true},{2,128,12500,true},{4,64,0,true}})
        return false;
    auto mix=buildMidiMix(voice);
    if(mix.size()!=1||std::abs(mix[0].volume-30.f/127)>1.e-6||
       sustainedTrack(voice).clips.front().notes.front().length!=1.875)return false;
    auto unchanged=live;applyControlTracks(live);
    if(live.tracks[0].clips!=unchanged.tracks[0].clips||clip.notes[0].length!=.25)return false;
    auto prior=freezeSignature(source,t);y.controls[0].value=31;
    if(prior!=freezeSignature(source,t))return false;
    y.controls[1].value=12501;
    if(prior==freezeSignature(source,t))return false;
    Project loaded;
    if((int)encode(source)["version"]!=16||writeProjectSnapshot(session,source).failed()||
       readProject(session,loaded).failed()||loaded.controlTracks!=source.controlTracks)return false;
    std::swap(loaded.tracks[0],loaded.tracks[1]);loaded.tracks[1].name="Renamed";
    auto reordered=loaded;applyControlTracks(reordered);
    if(reordered.tracks[1].clips.size()!=3||reordered.tracks[0].clips!=b.clips)return false;
    auto missing=source;missing.tracks.erase(missing.tracks.begin());
    if(decode(encode(missing),loaded).failed()||!loaded.controlTracks[0].targetId.isEmpty()||
       loaded.controlTracks[0].controls!=x.controls)return false;
    auto broken=source;broken.controlTracks.front().controls.front().value=128;
    if(decode(encode(broken),loaded).wasOk()||writeProjectSnapshot(session,broken).wasOk()||
       readProject(session,loaded).failed()||loaded.controlTracks!=source.controlTracks)return false;
    auto pasted=source;
    if(appendMidi(pasted,source,5).failed()||pasted.controlTracks.size()!=8||pasted.controlTracks[4].id==x.id||
       pasted.controlTracks[4].targetId!=pasted.tracks[2].id||pasted.controlTracks[4].controls[0].beat!=6||
       !pasted.controlTracks[6].targetId.isEmpty())return false;
    auto count=pasted.tracks.size();
    auto late=source;late.controlTracks[0].controls.back().beat=65535;
    if(appendMidi(pasted,late,4).wasOk()||pasted.tracks.size()!=count||pasted.controlTracks.size()!=8)return false;
    if(writeMidi(smf,source).failed()||importMidi(smf,loaded).failed()||loaded.tracks.size()!=2||
       loaded.controlTracks.size()!=3||loaded.controlTracks[0].targetId!=loaded.tracks[0].id||
       loaded.controlTracks[1].targetId!=loaded.tracks[0].id||loaded.controlTracks[2].targetId.isNotEmpty()||
       loaded.controlTracks[0].channel!=9||loaded.controlTracks[0].name!=x.name||
       loaded.controlTracks[0].controls!=x.controls||loaded.controlTracks[1].controls!=y.controls)return false;
    {
        MidiFile raw;auto file=smf.createInputStream();
        if(!file||!raw.readFrom(*file,false)||raw.getNumTracks()!=6)return false;
        int events=0;
        for(auto* msg:*raw.getTrack(3))if(!msg->message.isMetaEvent()){
            if(msg->message.getChannel()!=3)return false;
            ++events;
        }
        if(events!=(int)x.controls.size())return false;
    }
    // A disconnected lane sharing an otherwise unique destination channel
    // stays disconnected on reimport. A CC-only file needs no dummy note.
    auto isolated=source;isolated.controlTracks={z};isolated.tracks.resize(1);
    if(writeMidi(smf,isolated).failed()||importMidi(smf,loaded).failed()||loaded.controlTracks.size()!=1||
       loaded.controlTracks.front().targetId.isNotEmpty())return false;
    isolated.tracks.clear();
    return writeMidi(smf,isolated).wasOk()&&importMidi(smf,loaded).wasOk()&&loaded.tracks.empty()&&
           loaded.controlTracks.size()==1&&loaded.controlTracks.front().controls==z.controls;
}
}
