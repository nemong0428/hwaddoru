#include "Folders21.h"
#include "BusRouting.h"
#include "Patterns.h"
#include "Model.h"
#include "LoopTake11.h"
#include "DrumOutputs.h"
#include "NotePan.h"
#include "Mpe22.h"
#include "TempoWindow27.h"
#include "SampleLibrary.h"
#include "SetupScan.h"
#include "GUI/ColourPalette.h"
#include <map>
#include "ProjectFile27.h"
namespace hw {
using namespace juce;
namespace {
constexpr size_t maxProjectBytes=256*1024*1024;
constexpr int maxStateLength=32*1024*1024;
var object() { return var(new DynamicObject()); }
void put(var& v, const Identifier& k, const var& x) { v.getDynamicObject()->setProperty(k, x); }
double num(const var& v, const char* k, double fallback, double lo, double hi) {
    const auto a = v.getProperty(k, fallback); const double n = (double)a;
    return std::isfinite(n) ? jlimit(lo, hi, n) : fallback;
}
String str(const var& v, const char* k, const String& d) { return v.getProperty(k, d).toString().substring(0, 4096); }
var writeStack(const Track& t){
    auto putMix=[](var& v,const LayerMix& m){
        put(v,"db",m.db);put(v,"pan",m.pan);put(v,"mute",m.mute);put(v,"solo",m.solo);
    };
    auto v=object();
    putMix(v,t.tone.main);
    put(v,"brightness",t.tone.brightness);put(v,"texture",t.tone.texture);
    put(v,"length",t.tone.length);put(v,"headroom",t.tone.headroom);
    Array<var> layers;
    for(const auto& l:t.layers){
        auto row=object();putMix(row,l.mix);
        put(row,"instrument",l.instrument);put(row,"samplePatch",l.samplePatch);
        put(row,"state",l.state);put(row,"sampleSwitch",l.sampleSwitch);
        put(row,"gmProgram",l.gmProgram);put(row,"drums",l.drums);
        put(row,"transpose",l.transpose);put(row,"low",l.low);put(row,"high",l.high);
        // Keep serialized stacks and the corresponding Freeze hashes byte-for-byte
        // stable when opening an older project without any new mappings.
        if(l.velocityLow!=1)put(row,"velocityLow",l.velocityLow);
        if(l.velocityHigh!=127)put(row,"velocityHigh",l.velocityHigh);
        if(l.velocityFade)put(row,"velocityFade",l.velocityFade);
        if(l.velocityCurve)put(row,"velocityCurve",l.velocityCurve);
        if(l.delayMs)put(row,"delayMs",l.delayMs);
        layers.add(row);
    }
    put(v,"layers",layers);return v;
}
bool readStack(const var& v,Track& t,bool response){
    if(v.isVoid())return true;
    if(!v.isObject())return false;
    auto getMix=[](const var& row){
        return LayerMix{(float)num(row,"db",0,-48,12),(float)num(row,"pan",0,-1,1),
                        (bool)row["mute"],(bool)row["solo"]};
    };
    auto* list=v["layers"].getArray();
    if(!list||list->size()>3)return false;
    t.tone.main=getMix(v);
    t.tone.brightness=(float)num(v,"brightness",0,-1,1);
    t.tone.texture=(float)num(v,"texture",0,0,1);
    t.tone.length=(float)num(v,"length",1,.1,2);
    t.tone.headroom=(bool)v.getProperty("headroom",true);
    for(const auto& row:*list){
        if(!row.isObject())return false;
        InstrumentLayer l;l.mix=getMix(row);
        l.instrument=str(row,"instrument",{});
        if(!isSampleLibrary(l.instrument)&&l.instrument!="sana"&&l.instrument!="gm"&&l.instrument!="vial"&&l.instrument!="monginst")return false;
        l.samplePatch=str(row,"samplePatch",{});l.state=row["state"].toString();
        if(l.state.isNotEmpty()){
            // JUCE's packed states start with the decoded byte count. Check
            // the count against the actual payload before loading an instrument.
            const int dot=l.state.indexOfChar('.');
            if((l.instrument!="sana"&&l.instrument!="vial"&&l.instrument!="monginst")||l.state.length()>maxStateLength||dot<1||dot>8)return false;
            const auto size=l.state.substring(0,dot);
            if(!size.containsOnly("0123456789")||(size.getIntValue()*8+5)/6!=l.state.length()-dot-1)return false;
            if(!l.state.containsOnly(".ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+"))return false;
        }
        l.sampleSwitch=(int)num(row,"sampleSwitch",-1,-1,127);l.gmProgram=(int)num(row,"gmProgram",0,0,127);
        l.drums=(bool)row["drums"];l.transpose=(int)num(row,"transpose",0,-24,24);
        l.low=(int)num(row,"low",0,0,127);l.high=(int)num(row,"high",127,0,127);
        if(l.low>l.high)return false;
        if(response){
            auto integer=[&](const Identifier& id,int& target) {
                auto value=row.getProperty(id,target);
                if(!(value.isInt()||value.isInt64())||(int64)value < -100||(int64)value>127)return false;
                target=(int)value;
                return true;
            };
            if(!integer("velocityLow",l.velocityLow)||!integer("velocityHigh",l.velocityHigh)||
               !integer("velocityFade",l.velocityFade)||!integer("velocityCurve",l.velocityCurve)||
               !integer("delayMs",l.delayMs)||!l.validResponse())return false;
        }
        t.layers.push_back(std::move(l));
    }
    return true;
}
var writeParametricEq(const EqSettings& settings) {
    auto eq=object();
    put(eq,"bypass",settings.bypass);
    Array<var> bands;
    for (const auto& band:settings.bands) {
        auto node=object();
        put(node,"type",band.type);
        put(node,"hz",band.hz);
        put(node,"gain",band.gain);
        put(node,"q",band.q);
        put(node,"enabled",band.enabled);
        bands.add(node);
    }
    put(eq,"bands",bands);
    return eq;
}
bool readParametricEq(const var& value, EqSettings& settings) {
    if(value.isVoid())return true;
    if(!value.isObject())return false;
    auto* bands=value["bands"].getArray();
    if(!bands || bands->size()!=(int)settings.bands.size())return false;
    if(value.hasProperty("bypass")&&!value["bypass"].isBool())return false;
    settings.bypass=(bool)value.getProperty("bypass",false);
    for(int i=0;i<bands->size();++i) {
        const auto& node=bands->getReference(i);
        if(!node.isObject() || !node["type"].isInt() ||
           !isPositiveAndBelow((int)node["type"],(int)EqBand::Count) ||
           (node.hasProperty("enabled")&&!node["enabled"].isBool()))return false;
        for(auto key:{"hz","gain","q"}) {
            const auto& n=node[key];
            if(!(n.isInt()||n.isInt64()||n.isDouble()) || !std::isfinite((double)n))return false;
        }
        auto& band=settings.bands[(size_t)i];
        band.type=(int)node["type"];
        band.hz=(float)num(node,"hz",band.hz,20,20000);
        band.gain=(float)num(node,"gain",0,-18,18);
        band.q=(float)num(node,"q",band.q,.25,12);
        band.enabled=(bool)node.getProperty("enabled",true);
    }
    return true;
}
}
namespace {
template <class E> auto afterBeat(const std::vector<E>& events,double beat) {
    return std::upper_bound(events.begin(),events.end(),beat,[](double b,const E& e){return b<e.beat;});
}
template <class E> void orderEvents(std::vector<E>& events) {
    std::stable_sort(events.begin(),events.end(),[](const E& a,const E& b){return a.beat<b.beat;});
    std::vector<E> unique;
    for(auto e:events) {
        if(!unique.empty() && unique.back().beat==e.beat) unique.back()=e;
        else unique.push_back(e);
    }
    events.swap(unique);
}
}
void Project::rebuildTimeline() {
    orderEvents(tempos);
    TempoChange prev{0,bpm,0};
    std::erase_if(tempos,[&](TempoChange& e) {
        if(e.beat==0){bpm=e.bpm;prev={0,bpm,0};return true;}
        if(e.bpm==prev.bpm)return true;
        e.seconds=prev.seconds+(e.beat-prev.beat)*60/prev.bpm;prev=e;return false;
    });
    orderEvents(meters);
    MeterChange last{0,beatsPerBar,denominator,0};
    std::erase_if(meters,[&](MeterChange& e){
        if(e.beat==0){beatsPerBar=e.numerator;denominator=e.denominator;last=e;return true;}
        if(e.numerator==last.numerator && e.denominator==last.denominator)return true;
        e.bar=last.bar+(int)std::ceil((e.beat-last.beat)/(last.numerator*4./last.denominator)-1.e-9);
        last=e;return false;
    });
}
double Project::tempoAt(double beat) const {
    auto it=afterBeat(tempos,beat);return it==tempos.begin()?bpm:std::prev(it)->bpm;
}
double Project::framesPerBeat11(double beat,double rate) const {
    return rate*60./tempoAt(beat)*4./meterAt(beat).denominator;
}
double Project::secondsAt(double beat) const {
    auto it=afterBeat(tempos,beat);if(it==tempos.begin())return beat*60/bpm;
    const auto& p=*std::prev(it);return p.seconds+(beat-p.beat)*60/p.bpm;
}
double Project::beatAtSeconds(double seconds) const {
    auto it=std::upper_bound(tempos.begin(),tempos.end(),seconds,[](double s,const TempoChange& e){return s<e.seconds;});
    if(it==tempos.begin())return seconds*bpm/60;
    const auto& p=*std::prev(it);return p.beat+(seconds-p.seconds)*p.bpm/60;
}
MeterChange Project::meterAt(double beat) const {
    auto it=afterBeat(meters,beat);return it==meters.begin()?MeterChange{0,beatsPerBar,denominator,0}:*std::prev(it);
}
double Project::barLength(double beat) const {auto m=meterAt(beat);return m.numerator*4./m.denominator;}
double Project::barStart(double beat) const {auto m=meterAt(beat);double len=m.numerator*4./m.denominator;return m.beat+std::floor((beat-m.beat)/len+1.e-10)*len;}
int Project::barNumber(double beat) const {auto m=meterAt(beat);return m.bar+1+(int)std::floor((beat-m.beat)/(m.numerator*4./m.denominator)+1.e-10);}
namespace {
template <typename T>
var busValues(const std::array<T,limits21::buses>& values,int width) {
    Array<var> list;
    for(int i=0;i<width;++i)list.add(values[i]);
    return list;
}
void readBusValues(const var& value,std::array<float,limits21::buses>& target,float lo,float hi) {
    const auto* list=value.getArray();
    if(!list||(list->size()!=limits21::legacyBuses&&list->size()!=limits21::v17Buses&&list->size()!=limits21::buses))return;
    for(int i=0;i<list->size();++i) {
        const auto& x=list->getReference(i);
        if(!x.isInt()&&!x.isInt64()&&!x.isDouble())continue;
        const auto number=(double)x;
        if(std::isfinite(number))target[i]=(float)jlimit((double)lo,(double)hi,number);
    }
}
void readBusFlags(const var& value,std::array<bool,limits21::buses>& target) {
    const auto* list=value.getArray();
    if(!list||(list->size()!=limits21::legacyBuses&&list->size()!=limits21::v17Buses&&list->size()!=limits21::buses))return;
    for(int i=0;i<list->size();++i) {
        const auto& x=list->getReference(i);
        if(x.isBool()||x.isInt()||x.isInt64())target[i]=(bool)x;
    }
}
var encodeRack(const std::vector<EffectSlot>& rack,bool trackInsert=false){
    Array<var> rows;
    for(const auto& f:rack){
        auto x=object();
        put(x,"uid",f.uid);
        if(f.wet!=1.f)put(x,"wet",f.wet);
        if(f.parallelNext)put(x,"parallelNext",true);
        put(x,"xml",f.xml);put(x,"state",f.state);put(x,"bypass",f.bypass);
        if(trackInsert)put(x,"sidechain",f.sidechain);
        rows.add(x);
    }
    return rows;
}
// The app stores one element per descriptor. The XML reader recurses into anything nested.
bool flatXml(const String& xml){
    int tags=0;
    for(auto* c=xml.toRawUTF8();*c;++c)if(*c=='<'&&(c[1]=='!'||++tags>16))return false;
    return true;
}
bool readRack(const var& value,std::vector<EffectSlot>& rack,int most,bool allowSidechain=false){
    if(value.isVoid())return true;
    auto* rows=value.getArray();if(!rows||rows->size()>most)return false;
    for(const auto& x:*rows){
        if(!x.isObject()||x["state"].toString().length()>maxStateLength||!flatXml(x["xml"].toString()))return false;
        rack.push_back({x["xml"].toString(),x["state"].toString(),(bool)x["bypass"],
                        allowSidechain && x["sidechain"].isBool() && (bool)x["sidechain"]});
        if(x.hasProperty("parallelNext")){
            if(!x["parallelNext"].isBool())return false;
            rack.back().parallelNext=(bool)x["parallelNext"];
            if(rack.back().parallelNext&&(rack.size()==(size_t)rows->size()||(rack.size()>1&&rack[rack.size()-2].parallelNext)))return false;
        }
        if(x.hasProperty("wet")){
            auto wet=x.getProperty("wet",juce::var());
            if(!(wet.isDouble()||wet.isInt())||!(double(wet)>=0.&&double(wet)<=1.))return false;
            rack.back().wet=float(wet);
        }
        if(x.hasProperty("uid")){
            const auto uid=x["uid"].toString();
            if(uid.isEmpty()||uid.length()>96||std::any_of(rack.begin(),rack.end()-1,[&](const auto& f){return f.uid==uid;}))return false;
            rack.back().uid=uid;
        }
    }
    return true;
}
}
void Track::disconnectSidechain(){
    // A missing external detector must not silently turn into self-compression.
    // Retain a separately configured self compressor and all Insert bus layouts.
    if(sidechainId.isNotEmpty() && sidechainComp && compressorThreshold<0 && compressorRatio>1){
        compressorThreshold=0;
        makeupDb=0;
    }
    sidechainId.clear();sidechainExtra.clear();
}
int Project::validateSidechains(){
    int disconnected=0;
    std::map<String,const Track*> index;
    for(auto& t:tracks)disconnected+=drumOut::validate(t);
    for(const auto& t:tracks)if(!index.emplace(t.id,&t).second)index[t.id]=nullptr;
    // A kit channel can key other tracks like a track of its own.
    for(const auto& t:tracks)if(!t.reference)for(const auto& c:t.channels)
        if(!index.emplace(c.id,&c).second)index[c.id]=nullptr;
    // A bus may hear tracks, pads and other buses. Nothing but a bus can hear a bus.
    for(int k=0;k<(int)master.channels.size();++k){
        auto& t=master.channels[(size_t)k];
        const auto source=[&](const String& id){
            if(busOut::index(id)>=0)return busOut::keySource(*this,k,id);
            const auto i=index.find(id);
            return id.isNotEmpty()&&i!=index.end()&&i->second&&!i->second->reference;
        };
        std::set<String> seen{t.sidechainId};
        std::erase_if(t.sidechainExtra,[&](const auto& id){
            if(!source(id)||!seen.insert(id).second){++disconnected;return true;}
            return false;
        });
        if(source(t.sidechainId))continue;
        if(t.sidechainId.isNotEmpty())++disconnected;
        if(!t.sidechainExtra.empty()){
            t.sidechainId=t.sidechainExtra.front();t.sidechainExtra.erase(t.sidechainExtra.begin());
        }else t.disconnectSidechain();
    }
    for(auto& t:tracks){
        auto source=[&](const String& id)->const Track*{
            auto i=index.find(id);
            if(t.reference||id==t.id||id.isEmpty()||i==index.end()||!i->second||i->second->reference)return nullptr;
            return i->second;
        };
        if(t.outputSourceId.isNotEmpty()||t.outputPair){
            auto* input=source(t.outputSourceId);
            if(!input||input->instrument!="vst3"||t.instrument!="audio"||t.outputPair<1||t.outputPair>15){
                t.outputSourceId.clear();t.outputPair=0;++disconnected;
            }
        }
        std::set<String> seen{t.sidechainId};
        std::erase_if(t.sidechainExtra,[&](const auto& id){
            if(!source(id)||!seen.insert(id).second){++disconnected;return true;}
            return false;
        });
        if(source(t.sidechainId))continue;
        if(t.sidechainId.isNotEmpty())++disconnected;
        if(!t.sidechainExtra.empty()){
            t.sidechainId=t.sidechainExtra.front();t.sidechainExtra.erase(t.sidechainExtra.begin());
        }else t.disconnectSidechain();
    }
    for(auto& lane:controlTracks){
        if(lane.targetId.isEmpty())continue;
        auto i=index.find(lane.targetId);
        // A missing or ambiguous destination leaves the entire lane available to reconnect.
        if(i==index.end()||!i->second||i->second->reference||i->second->instrument=="audio"){
            lane.targetId.clear();++disconnected;
        }
    }
    return disconnected;
}
String legalTitle(const String& name){
    // Imported track names may hold tabs or line breaks. Windows rejects them.
    String plain;
    for(auto ch:name)plain+=String::charToString(ch<32?(juce_wchar)' ':ch);
    auto stem=File::createLegalFileName(plain).trim().trimCharactersAtEnd(". ");
    if(stem.isEmpty())stem="Hwaddoru";
    if(stem.startsWithChar('~')||project25::windowsDevice27(stem))stem="_"+stem;
    return stem;
}
double Project::endBeat(bool includeReference) const {
    double end = 0;
    for(const auto& c:master.automationClips)end=jmax(end,c.start+c.length);
    for(const auto& bus:master.channels)for(const auto& c:bus.automationClips)end=jmax(end,c.start+c.length);
    for (const auto& t : tracks) { if(!includeReference&&t.reference)continue; for(const auto& c:t.automationClips)end=jmax(end,c.start+c.length); for (const auto& c : t.clips) end = jmax(end, c.start + c.length); for(const auto& c:t.audioClips) end=jmax(end,c.start+audioLength(c)); }
    // Include e.g. a pedal release beyond the last note. An unassigned lane
    // should not append silence to a bounce.
    for(const auto& lane:controlTracks){
        if(lane.muted||lane.targetId.isEmpty()||lane.controls.empty())continue;
        if(std::any_of(tracks.begin(),tracks.end(),[&](const Track& t){
                return t.id==lane.targetId&&t.instrument!="audio"&&!t.reference;}))
            end=jmax(end,jmin(65536.,lane.controls.back().beat+1./960.));
    }
    return end > 0 ? end : barLength(0);
}
static var soundSettings(const Track& t){
    auto row=object();
    const auto& c=t.colourFx;const auto& r=t.reverb;const auto& s=t.stereo;
    put(row,"filter",c.filter);put(row,"cutoff",c.cutoff);put(row,"resonance",c.resonance);
    put(row,"drive",c.drive);put(row,"bits",c.bits);put(row,"hold",c.hold);
    put(row,"crushMix",c.crushMix);put(row,"chorusRate",c.chorusRate);put(row,"chorusDepth",c.chorusDepth);
    put(row,"chorusMix",c.chorusMix);put(row,"bypassColour",c.bypass);
    put(row,"roomSize",r.roomSize);put(row,"damping",r.damping);put(row,"reverbWidth",r.width);
    put(row,"preDelayMs",r.preDelayMs);put(row,"lowCutHz",r.lowCutHz);
    put(row,"width",s.width);put(row,"monoBelowHz",s.monoBelowHz);put(row,"trimDb",s.trimDb);
    put(row,"invertLeft",s.invertLeft);put(row,"invertRight",s.invertRight);put(row,"swap",s.swap);
    return row;
}
static bool readSoundSettings(const var& row,Track& t){
    if(row.isVoid())return true;
    if(!row.isObject())return false;
    auto& c=t.colourFx;auto& r=t.reverb;auto& s=t.stereo;
    auto number=[&](const char* id,auto& dest,double lo,double hi){
        if(!row.hasProperty(id))return true;
        const auto value=row[id];
        if(!value.isDouble()&&!value.isInt()&&!value.isInt64())return false;
        const auto x=(double)value;
        if(!std::isfinite(x)||x<lo||x>hi)return false;
        using T=std::remove_reference_t<decltype(dest)>;
        if constexpr(std::is_integral_v<T>)if(std::floor(x)!=x)return false;
        dest=(T)x;return true;
    };
    auto flag=[&](const char* id,bool& dest){
        if(!row.hasProperty(id))return true;
        if(!row[id].isBool())return false;
        dest=(bool)row[id];return true;
    };
    return number("filter",c.filter,0,2)&&number("cutoff",c.cutoff,20,20000)&&number("resonance",c.resonance,.5,8)
        &&number("drive",c.drive,0,30)&&number("bits",c.bits,2,16)&&number("hold",c.hold,1,64)
        &&number("crushMix",c.crushMix,0,1)&&number("chorusRate",c.chorusRate,.05,8)&&number("chorusDepth",c.chorusDepth,0,12)
        &&number("chorusMix",c.chorusMix,0,1)&&flag("bypassColour",c.bypass)
        &&number("roomSize",r.roomSize,0,1)&&number("damping",r.damping,0,1)&&number("reverbWidth",r.width,0,1)
        &&number("preDelayMs",r.preDelayMs,0,250)&&number("lowCutHz",r.lowCutHz,0,1500)
        &&number("width",s.width,0,2)&&number("monoBelowHz",s.monoBelowHz,0,1000)&&number("trimDb",s.trimDb,-18,18)
        &&flag("invertLeft",s.invertLeft)&&flag("invertRight",s.invertRight)&&flag("swap",s.swap);
}
static void encodeLanes(var& tv,const Track& t,int nativeTargets){
        Array<var> binds;
        for(const auto& b:t.fxBindings)binds.add(Array<var>{b.slot,b.parameterId,b.name,b.parameterIndex,b.initial});
        put(tv,"fxBindings",binds);
        Array<var> curves;
        for(const auto& c:t.automationClips){
            auto row=object();put(row,"target",c.target>=automation::count?c.target-automation::count+nativeTargets:c.target);put(row,"start",c.start);
            put(row,"length",c.length);put(row,"muted",c.muted);
            Array<var> points;
            for(auto& point:c.points)points.add(Array<var>{point.beat,point.value,point.curve,point.shape});
            put(row,"points",points);curves.add(row);
        }
        put(tv,"automation",curves);
}
static Result decodeLanes(const var& tv,Track& t,bool v9,int oldCount){
            const auto invalid=[](){return Result::fail(String::fromUTF8("Automation Clip 데이터가 올바르지 않습니다."));};
            if(v9){
                if(tv.hasProperty("fxBindings")&&!tv["fxBindings"].isArray())return invalid();
                if(auto* links=tv["fxBindings"].getArray()){
                    if(links->size()>128)return invalid();
                    for(const auto& b:*links){
                        if(!b.isArray()||b.size()!=5||!b[0].isString()||!b[1].isString()||!b[2].isString()||
                           !b[3].isInt()||(!b[4].isInt()&&!b[4].isDouble()))return invalid();
                        t.fxBindings.push_back({b[0].toString(),b[1].toString(),b[2].toString(),(int)b[3],(float)b[4]});
                    }
                }
            }
            if(tv.hasProperty("automation")&&!tv["automation"].isArray())return invalid();
            int total=0;
            if(auto* rows=tv["automation"].getArray()){
                if(rows->size()>2048)return invalid();
                for(const auto& row:*rows){
                    const auto* points=row["points"].getArray();
                    if(!row.isObject()||!row["target"].isInt()||!points||(total+=points->size())>65536)return invalid();
                    AutomationClip c{(int)row["target"],(double)row["start"],(double)row["length"],(bool)row["muted"],{}};
                    // Prior files numbered insert bindings from 13. Keep the binding
                    // index intact when expanding the set of native destinations.

                    if(c.target>=oldCount){
                        if(c.target-oldCount>=(int)t.fxBindings.size())return invalid();
                        c.target+=automation::count-oldCount;
                    }
                    for(auto& pt:*points){
                        if(!pt.isArray()||pt.size()!=4||!pt[3].isInt())return invalid();
                        for(int k=0;k<3;++k)if(!pt[k].isDouble()&&!pt[k].isInt()&&!pt[k].isInt64())return invalid();
                        c.points.push_back({(double)pt[0],(float)pt[1],(float)pt[2],(int)pt[3]});
                    }
                    t.automationClips.push_back(std::move(c));
                }
            }
            automation::sort(t);if(!automation::valid(t))return invalid();
    return Result::ok();
}
namespace {
Result validateControlTracks(const Project& p){
    size_t events=0;
    for(const auto& t:p.tracks)for(const auto& c:t.clips)events+=c.controls.size();
    if(p.controlTracks.size()>limits21::tracks)return Result::fail(tr("MIDI 컨트롤 트랙은 512개까지 지원합니다."));
    std::set<String> ids;
    for(const auto& lane:p.controlTracks){
        if(lane.id.isEmpty()||lane.id.length()>4096||!ids.insert(lane.id).second||
           lane.targetId.length()>4096||lane.name.length()>4096||lane.channel<1||lane.channel>16)
            return Result::fail(tr("MIDI 컨트롤 트랙 설정을 확인하세요."));
        events+=lane.controls.size();
        double previous=0;
        for(const auto& e:lane.controls){
            if(!std::isfinite(e.beat)||e.beat<previous||e.beat>=65536||e.controller<0||e.controller>258||
               e.value<0||e.value>(e.controller==128?16383:127))
                return Result::fail(tr("MIDI 컨트롤의 위치와 값을 확인하세요."));
            previous=e.beat;
        }
    }
    if(events>limits21::events)return Result::fail(tr("MIDI 컨트롤 이벤트는 프로젝트당 100만 개까지 지원합니다."));
    return Result::ok();
}
var encodeControlTracks(const Project& p){
    Array<var> tracks;
    for(const auto& lane:p.controlTracks){
        auto item=object();
        put(item,"id",lane.id);put(item,"name",lane.name);put(item,"targetId",lane.targetId);
        put(item,"channel",lane.channel);put(item,"muted",lane.muted);
        Array<var> data;
        for(const auto& e:lane.controls)data.add(var(Array<var>{e.beat,e.controller,e.value}));
        put(item,"events",data);
        tracks.add(item);
    }
    return tracks;
}
Result decodeControlTracks(Project& p,const var& data,int controlCount){
    auto invalid=[] {return Result::fail(tr("MIDI 컨트롤 트랙 데이터 형식 오류"));};
    if(!data.isArray()||data.size()>limits21::tracks)return invalid();
    for(const auto& item:*data.getArray()){
        if(!item.isObject()||!item["name"].isString()||!item["id"].isString()||!item["targetId"].isString()||
           !item["channel"].isInt()||!item["muted"].isBool()||!item["events"].isArray())return invalid();
        auto& lane=p.controlTracks.emplace_back();
        lane.id=item["id"].toString();lane.name=item["name"].toString();
        lane.channel=(int)item["channel"];lane.muted=(bool)item["muted"];
        lane.targetId=item["targetId"].toString();
        for(const auto& event:*item["events"].getArray()){
            if(++controlCount>limits21::events||!event.isArray()||event.size()!=3||
               !(event[0].isInt()||event[0].isInt64()||event[0].isDouble())||
               !event[1].isInt()||!event[2].isInt())return invalid();
            lane.controls.push_back({(double)event[0],(int)event[1],(int)event[2]});
        }
        std::stable_sort(lane.controls.begin(),lane.controls.end(),[](const auto& a,const auto& b){return a.beat<b.beat;});
    }
    return validateControlTracks(p);
}
}
namespace {
bool requiresV18(const Project& p){
    if(p.busCount!=8||minimumBusCount22(p)>8)return true;
    for(const auto& t:p.tracks){
        if(t.outputPair||t.outputSourceId.isNotEmpty()||!t.sidechainExtra.empty())return true;
        for(const auto& c:t.audioClips)if(c.formant||c.preserveFormant||c.stretchMode)return true;
        for(const auto& c:t.clips)for(const auto& n:c.notes)if(n.mpe||!n.expression.empty())return true;
    }
    return false;
}
bool validNote22(const Note& n,size_t& points){
    if(!n.mpe)return n.expression.empty();
    if(n.mpe<2||n.mpe>16||n.expression.size()>256||(points+=n.expression.size())>limits21::events)return false;
    int last=-1;
    for(auto& e:n.expression){
        const int key=int(e.position)*256+e.controller;
        if(key<=last||(e.controller!=74&&e.controller!=128&&e.controller!=129)||e.value>(e.controller==128?16383:127))return false;
        last=key;
    }
    return true;
}
bool requiresV17(const Project& p){
    if(p.tracks.size()>limits21::legacyTracks||p.controlTracks.size()>limits21::legacyTracks)return true;
    for(int i=0;i<limits21::buses;++i){
        if(p.busOutput[i]>4)return true;
        if(i>=4&&(p.busOutput[i]||p.busLevels[i]!=1.f||p.busPan[i]||p.busMute[i]||
                  p.busSolo[i]||p.busFx[i]||p.folded[i]))return true;
    }
    size_t notes=0,controls=0;
    for(const auto& lane:p.controlTracks)controls+=lane.controls.size();
    for(const auto& t:p.tracks){
        if(t.bus>4||t.folder.containsChar('/')||t.folder.length()>64)return true;
        for(int i=4;i<limits21::buses;++i)if(t.busSends[i]||t.sendPre[i])return true;
        for(const auto& c:t.automationClips)if(c.target>=automation::busE&&c.target<automation::count)return true;
        for(const auto& c:t.clips){notes+=c.notes.size();controls+=c.controls.size();}
    }
    for(const auto& f:p.collapsedFolders)if(f.containsChar('/')||f.length()>64)return true;
    return notes>limits21::legacyEvents||controls>limits21::legacyEvents;
}
bool validFolder(const String& path){
    return path.length()<=64||folders21::valid(path);
}
}
// Pad and view metadata are bounded by the MIDI note range. Only the paths
// are persisted here. Audio is collected by the same transaction as clips.
var encodeDrumPads(const DrumPads& pads) {
    Array<var> rows;
    for(const auto& [pitch,pad]:pads) {
        auto row=object();
        put(row,"pitch",pitch); put(row,"file",pad.file); put(row,"name",pad.name);
        put(row,"gainDb",pad.gainDb); put(row,"pan",pad.pan); put(row,"tune",pad.tune);
        put(row,"start",pad.start); put(row,"end",pad.end); put(row,"choke",pad.choke);
        if(pad.output.isNotEmpty())put(row,"output",pad.output);
        auto range=[](var& v,const DrumSample& s){if(s.low!=1||s.high!=127){put(v,"low",s.low);put(v,"high",s.high);}};
        range(row,pad);
        if(!pad.more.empty()){
            Array<var> more;
            for(const auto& s:pad.more){
                auto v=object();
                put(v,"file",s.file);put(v,"gainDb",s.gainDb);put(v,"pan",s.pan);put(v,"tune",s.tune);put(v,"start",s.start);put(v,"end",s.end);
                range(v,s);more.add(v);
            }
            put(row,"more",more);
        }
        if(pad.robin)put(row,"robin",true);
        if(pad.hold)put(row,"hold",true);
        if(pad.shaped()){put(row,"attack",pad.attack);put(row,"decay",pad.decay);put(row,"sustain",pad.sustain);put(row,"release",pad.release);}
        rows.add(row);
    }
    return var(rows);
}
bool decodeDrumPads(const var& data,DrumPads& out) {
    const auto* rows=data.getArray();
    if(!rows||rows->size()>128)return false;
    DrumPads next;
    for(const auto& row:*rows) {
        if(!row.isObject()||!row["pitch"].isInt()||!row["file"].isString()||
           !row["name"].isString()||!row["choke"].isInt())return false;
        const int pitch=row["pitch"];
        if(!isPositiveAndBelow(pitch,128)||next.count(pitch))return false;
        DrumPad p;
        p.file=row["file"].toString();
        p.name=row["name"].toString();
        p.choke=row["choke"];
        if(row.hasProperty("output")){
            if(!row["output"].isString()||row["output"].toString().length()>4096)return false;
            p.output=row["output"].toString();
        }
        auto read=[](const var& from,const Identifier& key,float& dest,double lo,double hi){
            const auto& value=from[key];
            if(!(value.isDouble()||value.isInt()||value.isInt64()))return false;
            const auto real=static_cast<double>(value);
            if(!std::isfinite(real)||real<lo||real>hi)return false;
            dest=static_cast<float>(real);
            return true;
        };
        auto sample=[&](const var& from,DrumSample& s){
            if(from.hasProperty("low")||from.hasProperty("high")){
                if(!from["low"].isInt()||!from["high"].isInt())return false;
                s.low=from["low"];s.high=from["high"];
                if(s.low<1||s.high>127||s.low>s.high)return false;
            }
            return s.file.trim().isNotEmpty()&&s.file.length()<=32768&&read(from,"gainDb",s.gainDb,-60,12)&&
                read(from,"pan",s.pan,-1,1)&&read(from,"tune",s.tune,-24,24)&&
                read(from,"start",s.start,0,1)&&read(from,"end",s.end,0,1)&&s.end>s.start;
        };
        if(p.name.length()>255||!isPositiveAndBelow(p.choke,17)||!sample(row,p))return false;
        if(row.hasProperty("more")){
            const auto* more=row["more"].getArray();
            if(!more||more->size()>=DrumPad::most)return false;
            for(const auto& item:*more){
                auto& s=p.more.emplace_back();
                if(!item.isObject()||!item["file"].isString())return false;
                s.file=item["file"].toString();
                if(!sample(item,s))return false;
            }
        }
        for(const auto* key:{"robin","hold"})if(row.hasProperty(key)&&!row[key].isBool())return false;
        p.robin=(bool)row.getProperty("robin",false);p.hold=(bool)row.getProperty("hold",false);
        if(row.hasProperty("attack")&&(!read(row,"attack",p.attack,0,10000)||!read(row,"decay",p.decay,0,10000)||
           !read(row,"sustain",p.sustain,0,1)||!read(row,"release",p.release,0,10000)))return false;
        next.emplace(pitch,std::move(p));
    }
    out=std::move(next);
    return true;
}
namespace {
var encodeGrid(const StepGridState& grid) {
    auto v=object();
    put(v,"expanded",grid.expanded);put(v,"mode",grid.mode);put(v,"pitch",grid.pitch);
    put(v,"source",grid.source);
    Array<var> keys,names;
    for(int key:grid.custom)keys.add(key);
    for(const auto& [pitch,name]:grid.names){
        auto label=object();put(label,"pitch",pitch);put(label,"name",name);names.add(label);
    }
    put(v,"custom",keys);put(v,"names",names);
    return v;
}
StepGridState decodeGrid(const var& v) {
    StepGridState g;
    if(!v.isObject())return g;
    g.expanded=(int)num(v,"expanded",-1,-1,1);
    g.mode=(int)num(v,"mode",-1,-1,2);
    g.pitch=(int)num(v,"pitch",-1,-1,127);
    g.source=str(v,"source",{});
    std::bitset<128> seen;
    if(const auto* arr=v["custom"].getArray();arr&&arr->size()<=128)
        for(const auto& note:*arr)if(note.isInt()&&isPositiveAndBelow((int)note,128)&&!seen[(int)note]){
            g.custom.push_back((int)note);seen.set((int)note);
        }
    if(const auto* arr=v["names"].getArray();arr&&arr->size()<=128)
        for(const auto& row:*arr)if(row.isObject()&&row["pitch"].isInt()&&
            isPositiveAndBelow((int)row["pitch"],128)&&row["name"].isString())
            g.names[(int)row["pitch"]]=row["name"].toString().substring(0,255);
    return g;
}
}
// Everything 1.1 stores. An older reader would drop it silently, so it must refuse.
static bool requiresV22(const Project& p){
    return drumOut::count(p)>0||std::any_of(p.tracks.begin(),p.tracks.end(),[](const Track& t){
        return t.groove!=Groove{}||
            (t.instrument=="drumsampler"&&std::any_of(t.drumPads.begin(),t.drumPads.end(),[](const auto& pad){return !pad.second.plain();}))||
            std::any_of(t.clips.begin(),t.clips.end(),[](const Clip& c){
                return !c.takes.empty()||std::any_of(c.notes.begin(),c.notes.end(),[](const Note& n){return n.repeat>1;});
            });
    });
}
// Everything 1.2 stores.
static bool requiresV23(const Project& p){
    if(busOut::used(p)||!p.cues.empty()||p.master.inserts.size()>limits21::legacyInserts)return true;
    bool found=false;
    drumOut::each(p.tracks,[&](const Track& t){
        found|=t.inserts.size()>limits21::legacyInserts||t.reverbMute||
            std::any_of(t.sendMute.begin(),t.sendMute.end(),[](bool b){return b;});
    });
    return found;
}
static var encodeCues(const Project& p){
    Array<var> rows;
    for(const auto& cue:p.cues){
        auto row=object();
        put(row,"id",cue.id);put(row,"name",cue.name);put(row,"mute",cue.mute);put(row,"click",cue.click);
        put(row,"level",cue.level);put(row,"clickLevel",cue.clickLevel);
        Array<var> levels;
        for(const auto& [id,v]:cue.tracks)levels.add(Array<var>{id,v.gain,v.pan});
        put(row,"tracks",levels);rows.add(row);
    }
    return rows;
}
static bool decodeCues(const var& value,Project& p){
    if(value.isVoid())return true;
    const auto* rows=value.getArray();
    if(!rows||rows->size()>limits21::cues)return false;
    for(const auto& row:*rows){
        const auto* levels=row["tracks"].getArray();
        if(!row.isObject()||!row["id"].isString()||row["id"].toString().isEmpty()||row["id"].toString().length()>96||
           !levels||levels->size()>limits21::rows)return false;
        auto& cue=p.cues.emplace_back();
        cue.id=row["id"].toString();cue.name=str(row,"name",{}).substring(0,64);
        cue.mute=(bool)row.getProperty("mute",true);cue.click=(bool)row["click"];
        cue.level=(float)num(row,"level",.5,0,1.5);cue.clickLevel=(float)num(row,"clickLevel",.5,0,1.5);
        for(const auto& v:*levels){
            if(!v.isArray()||v.size()!=3||!v[0].isString()||v[0].toString().length()>4096)return false;
            for(int k=1;k<3;++k)if(!(v[k].isDouble()||v[k].isInt())||!std::isfinite((double)v[k]))return false;
            cue.tracks[v[0].toString()]={jlimit(0.f,1.5f,(float)v[1]),jlimit(-1.f,1.f,(float)v[2])};
        }
    }
    return true;
}
var encode(const Project& p) {

    // Retain v14/v15 interchange without independent tracks. Older readers
    // must refuse files where silently dropping a field would change playback.
    const auto mixed=[](const Track& t){return std::any_of(t.inserts.begin(),t.inserts.end(),[](const EffectSlot& f){return f.wet!=1.f||f.parallelNext;});};
    const bool curves25=std::any_of(p.tracks.begin(),p.tracks.end(),[](const Track& t){return t.velocityCurve25!=1.f;});
    const bool hasKit=std::any_of(p.tracks.begin(),p.tracks.end(),[](const Track& t){return t.instrument=="drumsampler";});
    const bool eleven=requiresV22(p);
    const bool twelve=requiresV23(p);
    const bool newest=twelve||eleven||hasKit||curves25||p.tracks.size()>256||p.controlTracks.size()>256||mixed(p.master)||std::any_of(p.tracks.begin(),p.tracks.end(),mixed);
    const bool modern=newest||requiresV18(p),extended=modern||requiresV17(p);
    const int width=modern?limits21::buses:extended?limits21::v17Buses:limits21::legacyBuses;
    const int nativeTargets=modern?automation::count:extended?24:20;
    int version=14;
    auto v = object(); put(v, "format", "Hwaddoru"); put(v, "version", version);
    if(p.gridDivision!=3)put(v,"gridDivision",p.gridDivision);
    if(p.gridBars!=1)put(v,"gridBars",p.gridBars);
    if(modern)put(v,"busCount",jmax(p.busCount,minimumBusCount22(p)));
    put(v,"title",p.title); put(v,"bpm",p.bpm); put(v,"beatsPerBar",p.beatsPerBar);
    put(v,"loop",p.loop); put(v,"loopStart",p.loopStart); put(v,"loopEnd",p.loopEnd);
    put(v,"denominator",p.denominator);put(v,"protectOutput",p.protectOutput);
    put(v,"protectionThresholdDb",p.protectionThresholdDb);put(v,"protectionCeilingDb",p.protectionCeilingDb);
    put(v,"protectionReleaseMs",p.protectionReleaseMs);
    Array<var> tempos,meters,markers;
    for(auto e:p.tempos){auto x=object();put(x,"beat",e.beat);put(x,"bpm",e.bpm);tempos.add(x);}
    for(auto e:p.meters){auto x=object();put(x,"beat",e.beat);put(x,"n",e.numerator);put(x,"d",e.denominator);meters.add(x);}
    for(const auto& e:p.markers){auto x=object();put(x,"beat",e.beat);put(x,"name",e.name);if(e.colour>=0){put(x,"colour",e.colour);version=15;}markers.add(x);}
    put(v,"tempos",tempos);put(v,"meters",meters);put(v,"markers",markers);
    put(v,"panLaw",p.panLaw);put(v,"listenReference",p.listenReference);put(v,"masterInserts",encodeRack(p.master.inserts));
    put(v,"busLevels",busValues(p.busLevels,width));put(v,"folded",busValues(p.folded,width));
    put(v,"busPan",busValues(p.busPan,width));put(v,"busMute",busValues(p.busMute,width));put(v,"busSolo",busValues(p.busSolo,width));
    put(v,"busFx",busValues(p.busFx,width));put(v,"busOutput",busValues(p.busOutput,width));
    auto masterLanes=object();encodeLanes(masterLanes,p.master,nativeTargets);put(v,"masterAutomation",masterLanes);
    Array<var> folders;
    for(auto& name:p.collapsedFolders)folders.add(name);
    put(v,"collapsedFolders",folders);
    Array<var> tracks;
    const auto writeTrack=[&](const auto& self,const Track& t)->var {
        auto tv=object(); put(tv,"id",t.id);
        if(t.grid!=StepGridState{})put(tv,"stepGrid",encodeGrid(t.grid));
        if(t.instrument=="drumsampler")put(tv,"drumPads",encodeDrumPads(t.drumPads));
        if(t.velocityCurve25!=1.f) put(tv,"velocityCurve",t.velocityCurve25);
        if(t.groove!=Groove{}){
            auto g=object();Array<var> rows;
            for(const auto& [pitch,share]:t.groove.rows){Array<var> row;row.add(pitch);row.add(share);rows.add(var(row));}
            put(g,"swing",t.groove.swing);put(g,"eighths",t.groove.eighths);put(g,"rows",rows);put(tv,"groove",g);
        }
         put(tv,"name",t.name); put(tv,"instrument",t.instrument);
        if(isSampleLibrary(t.instrument)) {
            put(tv,"samplePatch",t.samplePatch);
            put(tv,"sampleSwitch",t.sampleSwitch);
        }
        put(tv,"gmProgram",t.gmProgram);
        if(!t.layers.empty()||t.tone!=LayerTone{})put(tv,"stack",writeStack(t));
        put(tv,"folder",t.folder);put(tv,"sendsOnly",t.sendsOnly);
        encodeLanes(tv,t,nativeTargets);
        if(t.outputPair){put(tv,"outputPair",t.outputPair);put(tv,"outputSourceId",t.outputSourceId);}
        if(!t.sidechainExtra.empty()){Array<var> extra;for(auto& id:t.sidechainExtra)extra.add(id);put(tv,"sidechainExtra",extra);}
        put(tv,"highPassHz",t.highPassHz);
        put(tv,"compressorThreshold",t.compressorThreshold);
        put(tv,"compressorRatio",t.compressorRatio);
        put(tv,"compressorAttack",t.compressorAttack);
        put(tv,"compressorRelease",t.compressorRelease);
        put(tv,"makeupDb",t.makeupDb);
        put(tv,"inserts",encodeRack(t.inserts,true));put(tv,"frozen",t.frozenFile);put(tv,"freezeStamp",t.freezeStamp);put(tv,"bus",t.bus);put(tv,"send",t.send);put(tv,"reference",t.reference);put(tv,"gatePedal",t.gatePedal);put(tv,"midiChannel",t.midiChannel);put(tv,"pluginXml",t.pluginXml); put(tv,"pluginState",t.pluginState);
        put(tv,"busSends",busValues(t.busSends,width));put(tv,"sendPre",busValues(t.sendPre,width));put(tv,"reverbPre",t.reverbPre);
        if(std::any_of(t.sendMute.begin(),t.sendMute.end(),[](bool b){return b;}))put(tv,"sendMute",busValues(t.sendMute,width));
        if(t.reverbMute)put(tv,"reverbMute",true);
        put(tv,"sidechainId",t.sidechainId);put(tv,"sidechainDb",t.sidechainDb);
        put(tv,"sidechainPost",t.sidechainPost);put(tv,"sidechainComp",t.sidechainComp);
        put(tv,"colour",t.colour.toString()); put(tv,"gain",t.gain); put(tv,"pan",t.pan);
        put(tv,"space",t.space); put(tv,"mute",t.mute); put(tv,"solo",t.solo);
        Array<var> clips;
        auto writeEvents=[&](var& cv,const std::vector<Note>& source,const std::vector<MidiControl>& events){
            Array<var> notes;
            for(const auto& n:source) { auto nv=object(); put(nv,"start",n.start); put(nv,"length",n.length); put(nv,"pitch",n.pitch); put(nv,"velocity",n.velocity); if(n.pan!=0)put(nv,"pan",n.pan);
                if(n.muted){put(nv,"muted",true);version=15;}
                if(n.probability!=100){put(nv,"probability",n.probability);version=15;}
                if(n.repeat>1){put(nv,"repeat",n.repeat);if(n.repeatEnd>0)put(nv,"repeatEnd",n.repeatEnd);}
                if(n.mpe){
                    put(nv,"mpe",n.mpe);Array<var> expr;
                    for(auto& e:n.expression)expr.add(Array<var>{int(e.position),int(e.controller),int(e.value)});
                    put(nv,"expression",expr);
                }
                notes.add(nv); }
            put(cv,"notes",notes);
            Array<var> controls;for(const auto& e:events){auto event=object();put(event,"beat",e.beat);put(event,"cc",e.controller);put(event,"value",e.value);controls.add(event);}put(cv,"controls",controls);
        };
        for (const auto& c : t.clips) {
            auto cv=object(); put(cv,"name",c.name); put(cv,"patternId",c.patternId); put(cv,"muted",c.muted); put(cv,"start",c.start); put(cv,"length",c.length);
            writeEvents(cv,c.notes,c.controls);
            if(!c.takes.empty()){
                Array<var> takes;
                for(const auto& take:c.takes){auto row=object();put(row,"pass",take.pass);writeEvents(row,take.notes,take.controls);takes.add(row);}
                put(cv,"takes",takes);put(cv,"take",c.take);
            }
            Array<var> lanes;for(int key:c.linearLanes)lanes.add(key);put(cv,"linearLanes",lanes);
            clips.add(cv);
        }
        put(tv,"clips",clips);
        put(tv,"parametricEq",writeParametricEq(t.parametricEq));
        put(tv,"eqLow",t.eqLow);put(tv,"eqMid",t.eqMid);put(tv,"eqHigh",t.eqHigh);put(tv,"delayMix",t.delayMix);put(tv,"delayFeedback",t.delayFeedback);put(tv,"delayBeats",t.delayBeats);put(tv,"fxBypass",t.fxBypass);
        if(t.colourFx!=ColourSettings{}||t.reverb!=SpaceSettings{}||t.stereo!=StereoSettings{})
            put(tv,"soundFx",soundSettings(t));
        put(tv,"delayPingPong",t.delayPingPong);put(tv,"delayHighCutHz",t.delayHighCutHz);
        Array<var> audio;
        for(const auto& c:t.audioClips){auto a=object();put(a,"name",c.name);put(a,"file",c.file);put(a,"start",c.start);put(a,"sourceOffset",c.sourceOffset);put(a,"stretchBeats",c.stretchBeats);put(a,"duration",c.duration);put(a,"fadeIn",c.fadeIn);put(a,"fadeOut",c.fadeOut);put(a,"gain",c.gain);
            put(a,"muted",c.muted);put(a,"reversed",c.reversed);put(a,"transpose",c.transpose);put(a,"fadeShape",c.fadeShape);
            if(c.formant||c.stretchMode||c.preserveFormant){
                put(a,"formant",c.formant);put(a,"stretchMode",c.stretchMode);put(a,"preserveFormant",c.preserveFormant);
            }
            audio.add(a);}
        put(tv,"audioClips",audio);
        if(!t.channels.empty()){
            Array<var> rows;
            for(const auto& c:t.channels)rows.add(self(self,c));
            put(tv,"drumChannels",rows);
        }
        return tv;
    };
    for(const auto& t:p.tracks)tracks.add(writeTrack(writeTrack,t));
    if(busOut::used(p)){
        int count=(int)p.master.channels.size();
        while(busOut::neutral(p.master.channels[(size_t)count-1],count-1))--count;
        Array<var> strips;
        for(int k=0;k<count;++k){
            auto row=writeTrack(writeTrack,p.master.channels[(size_t)k]);
            if(p.master.channels[(size_t)k].fxReturn)put(row,"fxReturn",true);
            strips.add(row);
        }
        put(v,"busStrips",strips);
    }
    if(!p.cues.empty())put(v,"cues",encodeCues(p));
    if(extended||!p.controlTracks.empty()){
        put(v,"controlTracks",encodeControlTracks(p));
        version=twelve?23:eleven?22:hasKit?21:curves25?20:newest?19:modern?18:extended?17:16;
    }
    put(v,"masterEq",writeParametricEq(p.masterEq));
    put(v,"tracks",tracks);put(v,"metronome",p.metronome);put(v,"masterGain",p.master.gain); put(v,"version",version);
    return v;
}
String freezeSignature(const Project& p,const Track& t){
    // Both EQ stages, Sound FX and delay follow the freeze tap and remain editable.
    MemoryOutputStream stream;stream.writeDouble(p.bpm);stream.writeInt(p.beatsPerBar);stream.writeInt(p.denominator);
    for(auto e:p.tempos){stream.writeDouble(e.beat);stream.writeDouble(e.bpm);}
    for(auto m:p.meters){stream.writeDouble(m.beat);stream.writeInt(m.numerator);stream.writeInt(m.denominator);}
    if(t.velocityCurve25!=1.f){stream.writeString("velocityCurve");stream.writeFloat(t.velocityCurve25);}
    if(t.groove.swing){
        stream.writeString("groove");stream.writeInt(t.groove.swing);stream.writeBool(t.groove.eighths);
        for(const auto& [pitch,share]:t.groove.rows){stream.writeInt(pitch);stream.writeInt(share);}
        for(const auto& c:t.clips)stream.writeDouble(p.barStart(c.start));
    }
    if(!t.layers.empty()||t.tone!=LayerTone{})stream.writeString(JSON::toString(writeStack(t),true));
    if(t.instrument=="drumsampler")stream.writeString(JSON::toString(encodeDrumPads(t.drumPads),true));
    if(t.instrument=="gm"){stream.writeInt(t.gmProgram);stream.writeBool(t.midiChannel==10);}
    stream.writeBool(t.gatePedal);stream.writeString(t.instrument);stream.writeString(t.pluginState);stream.writeString(t.pluginXml);
    if(isSampleLibrary(t.instrument)) {
        stream.writeString(t.samplePatch);
        stream.writeInt(t.sampleSwitch);
    }
    for(const auto& c:t.clips){stream.writeBool(c.muted);stream.writeDouble(c.start);stream.writeDouble(c.length);for(auto n:c.notes){stream.writeDouble(n.start);stream.writeDouble(n.length);stream.writeInt(n.pitch);stream.writeFloat(n.velocity);stream.writeFloat(n.pan);
            if(n.mpe){
                stream.writeInt(0x4d504531);stream.writeInt(n.mpe);stream.writeInt((int)n.expression.size());
                for(auto& e:n.expression){stream.writeInt(e.position);stream.writeInt(e.controller);stream.writeInt(e.value);}
            }
            if(n.muted||n.probability!=100){stream.writeInt(0x4e4f5445);stream.writeBool(n.muted);stream.writeInt(n.probability);if(n.probability!=100)stream.writeString(t.id);}
            if(n.repeat>1){stream.writeString("repeat");stream.writeInt(n.repeat);stream.writeFloat(n.repeatEnd);}}
        for(auto e:c.controls)if(!isMixController(e.controller)){stream.writeDouble(e.beat);stream.writeInt(e.controller);stream.writeInt(e.value);}}
    // CC 7/10/11 are applied after Freeze, so editing those does not require
    // rendering the instrument again. Other routed controls affect its sound.
    for(const auto& lane:p.controlTracks)if(!lane.muted&&lane.targetId==t.id)
        for(const auto& e:lane.controls)if(!isMixController(e.controller)){
            stream.writeInt(0x43435452);stream.writeDouble(e.beat);
            stream.writeInt(e.controller);stream.writeInt(e.value);
        }
    for(const auto& c:t.audioClips){stream.writeString(c.file);stream.writeDouble(c.start);stream.writeDouble(c.duration);stream.writeDouble(c.sourceOffset);stream.writeDouble(c.stretchBeats);stream.writeDouble(c.fadeIn);stream.writeDouble(c.fadeOut);stream.writeFloat(c.gain);stream.writeBool(c.muted);stream.writeBool(c.reversed);stream.writeFloat(c.transpose);stream.writeInt(c.fadeShape);
        if(c.formant||c.preserveFormant||c.stretchMode){stream.writeInt(0x53545232);stream.writeFloat(c.formant);stream.writeBool(c.preserveFormant);stream.writeInt(c.stretchMode);}
    }
    uint64_t hash=14695981039346656037ull;auto* bytes=(const unsigned char*)stream.getData();for(size_t i=0;i<stream.getDataSize();++i){hash^=bytes[i];hash*=1099511628211ull;}return String::toHexString((int64)hash);
}
Result decode(const var& v, Project& dest) {
    if(!v.isObject() || v["format"].toString() != "Hwaddoru" || !v["version"].isInt() || ((int)v["version"] < 1 || (int)v["version"] > 23))
        return Result::fail(tr("This is not a supported Hwaddoru project."));
    const bool v14=(int)v["version"]>=14,v17=(int)v["version"]>=17;
    const bool v18=(int)v["version"]>=18,v23=(int)v["version"]>=23;
    const int slots=v23?limits21::inserts:limits21::legacyInserts;
    const int width=v18?limits21::buses:v17?limits21::v17Buses:limits21::legacyBuses;
    const int oldCount=v18?automation::count:v17?24:v14?20:13;
    const bool routing=(int)v["version"]>=7, advanced=(int)v["version"]>=8;
    if(!v["tracks"].isArray() || v["tracks"].size()>limits21::tracks) return Result::fail(tr("Invalid track list (maximum 512 tracks)."));
    Project p;
    p.gridDivision=(int)num(v,"gridDivision",3,1,5);
    const int bars=(int)num(v,"gridBars",1,1,8);
    p.gridBars=(bars==2||bars==4||bars==8)?bars:1;
    if(v18){
        if(!v["busCount"].isInt()||(int)v["busCount"]<1||(int)v["busCount"]>limits21::buses)return Result::fail(String::fromUTF8("Bus 개수가 올바르지 않습니다."));
        p.busCount=(int)v["busCount"];
    }
    p.title=str(v,"title",tr("Untitled orbit")); p.bpm=num(v,"bpm",126,30,300);
    p.beatsPerBar=(int)num(v,"beatsPerBar",4,1,64);p.denominator=(int)num(v,"denominator",4,1,64);
    p.protectOutput=(bool)v.getProperty("protectOutput",true);
    if(v14){
        p.protectionThresholdDb=(float)num(v,"protectionThresholdDb",0,-24,0);
        p.protectionCeilingDb=(float)num(v,"protectionCeilingDb",-.17547849,-12,0);
        p.protectionReleaseMs=(float)num(v,"protectionReleaseMs",80,5,1000);
    }
    if((int)v["version"]>=9 && !readParametricEq(v["masterEq"],p.masterEq))
        return Result::fail(String::fromUTF8("Master EQ 데이터가 올바르지 않습니다."));
    const auto numeric=[](const var& x){
        return (x.isDouble()||x.isInt()||x.isInt64())&&std::isfinite((double)x);
    };
    for(auto key:{"tempos","meters","markers"}){
        const String type(key);
        const auto& events=v[key];
        if(v.hasProperty(key)&&!events.isArray())return Result::fail(String::fromUTF8("타임라인 데이터가 올바르지 않습니다."));
        if(events.size()>65536)return Result::fail(String::fromUTF8("타임라인 이벤트가 너무 많습니다."));
        if(auto* list=events.getArray())for(const auto& e:*list)
            if(!e.isObject()||!numeric(e["beat"])||
               (type=="tempos"&&!numeric(e["bpm"]))||
               (type=="meters"&&(!numeric(e["n"])||!numeric(e["d"])))||
               (type=="markers"&&!e["name"].isString()))
                return Result::fail(String::fromUTF8("타임라인 이벤트가 올바르지 않습니다."));
    }
    if(auto* list=v["tempos"].getArray())for(const auto& e:*list)p.tempos.push_back({num(e,"beat",0,0,65536),num(e,"bpm",120,1,1000)});
    if(auto* list=v["meters"].getArray())for(const auto& e:*list)p.meters.push_back({num(e,"beat",0,0,65536),(int)num(e,"n",4,1,64),(int)num(e,"d",4,1,64)});
    if(auto* list=v["markers"].getArray())for(const auto& e:*list)p.markers.push_back({num(e,"beat",0,0,65536),str(e,"name","Marker"),(int)num(e,"colour",-1,-1,7)});
    p.panLaw=(int)num(v,"panLaw",3,0,6);p.listenReference=(bool)v["listenReference"];
    if((int)v["version"]>=12 && v.hasProperty("masterAutomation")){
        auto lanes=v["masterAutomation"];
        if(!lanes.isObject()||decodeLanes(lanes,p.master,true,oldCount).failed()||
           std::any_of(p.master.automationClips.begin(),p.master.automationClips.end(),
             [](const auto& c){return c.target!=automation::level&&c.target<automation::count;}))
            return Result::fail(String::fromUTF8("Master Automation 데이터가 올바르지 않습니다."));
    }
    if(!readRack(v["masterInserts"],p.master.inserts,slots))return Result::fail(String::fromUTF8("Master FX 설정이 올바르지 않습니다."));
    readBusValues(v["busLevels"],p.busLevels,0,2);
    readBusFlags(v["folded"],p.folded);
    const bool v9=(int)v["version"]>=9;
    if(v9&&v.hasProperty("busOutput")){
        auto routes=v["busOutput"].getArray();
        if(!routes||routes->size()!=width)return Result::fail(String::fromUTF8("Bus 출력 목록이 올바르지 않습니다."));
        for(int i=0;i<width;i++){
            if(!(*routes)[i].isInt()||(int)(*routes)[i]>width)return Result::fail(String::fromUTF8("Bus 출력 설정이 올바르지 않습니다."));
            p.busOutput[i]=(int)(*routes)[i];
        }
        if(!BusRouting(p).valid)return Result::fail(String::fromUTF8("Bus 연결이 순환하거나 출력이 잘못됐습니다."));
    }
    if(routing){
        readBusValues(v["busPan"],p.busPan,-1,1);
        readBusFlags(v["busMute"],p.busMute);
        readBusFlags(v["busSolo"],p.busSolo);
        if(const auto* fx=v["busFx"].getArray(); fx && fx->size()==width){
            for(int i=0;i<width;++i){
                const auto& value=fx->getReference(i);
                if((value.isInt()||value.isInt64())&&(int64)value>=0&&(int64)value<=3)
                    p.busFx[i]=(int)value;
            }
        }
    }
    p.rebuildTimeline(); p.loop=(bool)v.getProperty("loop",true);
    p.metronome=(bool)v.getProperty("metronome",false);p.master.gain=(float)num(v,"masterGain",1,0,1.5);
    p.loopStart=num(v,"loopStart",0,0,65532); p.loopEnd=num(v,"loopEnd",32,p.loopStart+1,65536);
    if(advanced)if(auto* names=v["collapsedFolders"].getArray()){
        for(const auto& name:*names)if(name.isString()&&name.toString().isNotEmpty()){
            if(!validFolder(name.toString()))return Result::fail(tr("폴더 이름 또는 경로가 너무 깁니다."));
            p.collapsedFolders.insert(name.toString());
        }
    }
    int count=0,controlCount=0;size_t pointCount22=0;
    const auto readTrack=[&](const auto& self,const var& tv,std::vector<Track>& dest)->Result {
        if(!tv.isObject() || !tv["clips"].isArray() || tv["clips"].size()>2048) return Result::fail(tr("Invalid clip list."));
        Track t;
        if((int)v["version"]>=20 && tv.hasProperty("velocityCurve")){
            const auto curve=tv["velocityCurve"];
            if(!(curve.isDouble()||curve.isInt())||!std::isfinite((double)curve)||(double)curve<0.25||(double)curve>4)
                return Result::fail(String::fromUTF8("Velocity Curve 값이 올바르지 않습니다."));
            t.velocityCurve25=(float)curve;
        }
        if((int)v["version"]>=22&&tv["groove"].isObject()){
            const auto g=tv["groove"];
            t.groove.swing=(int)num(g,"swing",0,0,100);t.groove.eighths=(bool)g.getProperty("eighths",false);
            if(const auto* rows=g["rows"].getArray();rows&&rows->size()<=128)for(const auto& row:*rows)
                if(row.size()==2&&row[0].isInt()&&row[1].isInt()&&isPositiveAndBelow((int)row[0],128)&&isPositiveAndBelow((int)row[1],101))
                    t.groove.rows[(int)row[0]]=(int)row[1];
        }
        if(tv.hasProperty("frozen")&&!tv["frozen"].isString())
            return Result::fail(String::fromUTF8("Freeze 파일 경로 오류"));
        if(advanced){
            t.folder=str(tv,"folder",{});
            if(!validFolder(t.folder))return Result::fail(tr("폴더 이름 또는 경로가 너무 깁니다."));
            if(v9)t.sendsOnly=(bool)tv["sendsOnly"];
            if(auto result=decodeLanes(tv,t,v9,oldCount);result.failed())return result;
        }
        const auto id=tv["id"].toString();
        if(id.isNotEmpty() && id.length()<=4096)t.id=id;
        if(!readRack(tv["inserts"],t.inserts,slots,routing))return Result::fail(String::fromUTF8("트랙 FX 데이터가 올바르지 않습니다."));
        if(v17&&((int)tv["bus"]<0||(int)tv["bus"]>width))return Result::fail(String::fromUTF8("트랙 출력 설정이 올바르지 않습니다."));
        t.bus=(int)num(tv,"bus",0,0,width);t.send=(float)num(tv,"send",0,0,1);t.reference=(bool)tv["reference"];t.gatePedal=(bool)tv["gatePedal"];t.frozenFile=tv["frozen"].toString();t.freezeStamp=str(tv,"freezeStamp",{});
        if(t.sendsOnly)t.bus=0;
        if(v18){
            if(tv.hasProperty("outputPair")||tv.hasProperty("outputSourceId")){
                if(!tv["outputPair"].isInt()||(int)tv["outputPair"]<1||(int)tv["outputPair"]>15||
                   !tv["outputSourceId"].isString()||tv["outputSourceId"].toString().length()>4096)return Result::fail(String::fromUTF8("트랙의 출력 채널 설정이 올바르지 않습니다."));
                t.outputSourceId=tv["outputSourceId"].toString();t.outputPair=(int)tv["outputPair"];
            }
            if(tv.hasProperty("sidechainExtra")){
                auto* entries=tv["sidechainExtra"].getArray();
                if(!entries||entries->size()>7)return Result::fail(String::fromUTF8("Sidechain 입력 목록이 올바르지 않습니다."));
                for(auto& e:*entries){
                    if(!e.isString()||e.toString().isEmpty()||e.toString().length()>4096)return Result::fail(String::fromUTF8("Sidechain 연결 정보가 올바르지 않습니다."));
                    t.sidechainExtra.push_back(e.toString());
                }
            }
        }
        if((int)v["version"]>=10&&!readStack(tv["stack"],t,(int)v["version"]>=13))return Result::fail(String::fromUTF8("악기 Layer 데이터가 올바르지 않습니다."));
        t.gmProgram=(int)num(tv,"gmProgram",0,0,127);
        t.highPassHz=(float)num(tv,"highPassHz",0,0,1000);
        t.compressorThreshold=(float)num(tv,"compressorThreshold",0,-60,0);
        t.compressorRatio=(float)num(tv,"compressorRatio",4,1,20);
        t.compressorAttack=(float)num(tv,"compressorAttack",10,0.1,100);
        t.compressorRelease=(float)num(tv,"compressorRelease",120,10,1000);
        t.makeupDb=(float)num(tv,"makeupDb",0,0,18);
        if(routing){
            readBusValues(tv["busSends"],t.busSends,0,1);
            readBusFlags(tv["sendPre"],t.sendPre);
            t.reverbPre=(bool)tv.getProperty("reverbPre",false);
            if(v23){readBusFlags(tv["sendMute"],t.sendMute);t.reverbMute=(bool)tv.getProperty("reverbMute",false);}
            t.sidechainId=tv["sidechainId"].toString();
            t.sidechainDb=(float)num(tv,"sidechainDb",0,-36,24);
            t.sidechainPost=(bool)tv.getProperty("sidechainPost",false);
            t.sidechainComp=(bool)tv.getProperty("sidechainComp",true);
            if(!tv["sidechainId"].isString()||t.sidechainId.length()>4096)t.disconnectSidechain();
        }
        t.midiChannel=(int)num(tv,"midiChannel",0,0,16); t.name=str(tv,"name",tr("Track")); t.instrument=str(tv,"instrument","piano");
        // v1–4 built-in voices. Preserve the performance and mixer.
        if(t.instrument=="piano") t.instrument="salamander";
        else if(t.instrument=="drums"){ t.instrument="gm"; t.midiChannel=10; }
        else if(t.instrument=="bell"||t.instrument=="pad"||t.instrument=="bass"){
            t.gmProgram=t.instrument=="bell"?10:(t.instrument=="pad"?89:38);
            t.instrument="gm";
        }
        t.grid=decodeGrid(tv["stepGrid"]);
        if(t.instrument=="drumsampler"){
            if((int)v["version"]<21||!decodeDrumPads(tv["drumPads"],t.drumPads))
                return Result::fail(String::fromUTF8("Drum Sampler 패드 설정을 확인하세요."));
        }
        else if(isSampleLibrary(t.instrument)) {
            t.samplePatch=str(tv,"samplePatch",{});
            t.sampleSwitch=(int)num(tv,"sampleSwitch",-1,-1,127);
        }
        else if(!StringArray{"sana","vst3","fami","audio","gm"}.contains(t.instrument)) return Result::fail(tr("Unknown instrument type."));
        // Plugin descriptors are serialized XML, not 4096-character UI labels.
        // Truncation here breaks long search paths and user-defined metadata.
        if((tv.hasProperty("pluginXml")&&!tv["pluginXml"].isString())||
           (tv.hasProperty("pluginState")&&!tv["pluginState"].isString())||
           (tv.hasProperty("audioClips")&&!tv["audioClips"].isArray()))
            return Result::fail(String::fromUTF8("악기 또는 오디오 파트 데이터 오류"));
        t.pluginXml=tv["pluginXml"].toString(); t.pluginState=tv["pluginState"].toString();
        if(t.instrument=="vst3"&&!flatXml(t.pluginXml))return Result::fail(String::fromUTF8("악기 또는 오디오 파트 데이터 오류"));
        if(t.pluginState.length()>maxStateLength) return Result::fail(tr("Plugin state is too large."));
        t.colour=Colour::fromString(str(tv,"colour","ff8dcbbf"));
        t.gain=(float)num(tv,"gain",.7,0,1.5); t.pan=(float)num(tv,"pan",0,-1,1); t.space=(float)num(tv,"space",.15,0,1);
        t.mute=(bool)tv["mute"]; t.solo=(bool)tv["solo"];
        if(v9 && !readParametricEq(tv["parametricEq"],t.parametricEq))
            return Result::fail(String::fromUTF8("트랙 EQ 데이터가 올바르지 않습니다."));
        t.eqLow=(float)num(tv,"eqLow",0,-18,18);t.eqMid=(float)num(tv,"eqMid",0,-18,18);t.eqHigh=(float)num(tv,"eqHigh",0,-18,18);
        t.delayMix=(float)num(tv,"delayMix",0,0,1);t.delayFeedback=(float)num(tv,"delayFeedback",.3,0,.85);
        if(v14&&!readSoundSettings(tv["soundFx"],t))return Result::fail(String::fromUTF8("트랙 FX 설정이 올바르지 않습니다."));
        t.delayBeats=num(tv,"delayBeats",.5,(int)v["version"]>=13?.0625:.125,4);t.fxBypass=(bool)tv["fxBypass"];
        if((int)v["version"]>=13){
            t.delayPingPong=(bool)tv["delayPingPong"];
            t.delayHighCutHz=(float)num(tv,"delayHighCutHz",0,0,20000);
        }
        if(auto* list=tv["audioClips"].getArray()){
            if(list->size()>2048)return Result::fail(String::fromUTF8("오디오 파트는 트랙마다 2,048개까지 저장할 수 있습니다."));
            for(const auto& a:*list){if(!a.isObject()||!a["file"].isString())return Result::fail(String::fromUTF8("오디오 파트 형식 오류"));AudioClip c;
                c.name=str(a,"name","Audio");c.file=a["file"].toString();c.start=num(a,"start",0,0,65532);c.sourceOffset=num(a,"sourceOffset",0,0,86400);c.duration=num(a,"duration",1,.001,86400);
                c.stretchBeats=num(a,"stretchBeats",0,0,65536);c.fadeIn=num(a,"fadeIn",.005,0,c.duration);c.fadeOut=num(a,"fadeOut",.005,0,c.duration);c.gain=(float)num(a,"gain",1,0,4);c.muted=(bool)a.getProperty("muted",false);
                c.reversed=(bool)a.getProperty("reversed",false);c.transpose=(float)num(a,"transpose",0,-24,24);
                if(v18){
                    c.formant=(float)num(a,"formant",0,-12,12);c.stretchMode=(int)num(a,"stretchMode",0,0,2);
                    c.preserveFormant=(bool)a.getProperty("preserveFormant",false);
                }
                c.fadeShape=(int)num(a,"fadeShape",0,0,2);t.audioClips.push_back(c);
            }
        }
        auto readEvents=[&](const var& data,double length,std::vector<Note>& notes,std::vector<MidiControl>& controls)->Result{
            for(const auto& nv:*data["notes"].getArray()) {
                if(++count>limits21::events) return Result::fail(tr("Project exceeds 1,000,000 notes."));
                if(!nv.isObject()) return Result::fail(tr("Invalid note."));
                // Keep short gates from high-resolution MIDI and split notes
                // at the right edge. A drawing-tool minimum is not a file limit.
                constexpr double minGate=1.e-7;
                Note n; n.start=num(nv,"start",0,0,jmax(0.,length-minGate));
                n.length=num(nv,"length",1,minGate,jmax(minGate,length-n.start)); n.pitch=(int)num(nv,"pitch",60,0,127); n.velocity=(float)num(nv,"velocity",.8,1./127,1);
                if(advanced)n.pan=(float)num(nv,"pan",0,-1,1);
                if((int)v["version"]>=15){n.muted=(bool)nv.getProperty("muted",false);n.probability=(int)num(nv,"probability",100,1,100);}
                if((int)v["version"]>=22){n.repeat=(int)num(nv,"repeat",1,1,8);n.repeatEnd=n.repeat>1?(float)num(nv,"repeatEnd",0,0,1):0.f;}
                if(v18&&(nv.hasProperty("mpe")||nv.hasProperty("expression"))){
                    auto* array=nv["expression"].getArray();
                    const auto bad=[](){return Result::fail(String::fromUTF8("MPE 데이터 오류"));};
                    if(!array||array->size()>256||!nv["mpe"].isInt())return bad();
                    n.mpe=(int)nv["mpe"];
                    for(auto& e:*array){
                        if(!e.isArray()||e.size()!=3||!e[0].isInt()||!e[1].isInt()||!e[2].isInt()||
                           !isPositiveAndBelow(int(e[0]),65536)||!isPositiveAndBelow(int(e[1]),256)||!isPositiveAndBelow(int(e[2]),16384))return bad();
                        n.expression.push_back({uint16_t(int(e[0])),uint8_t(int(e[1])),uint16_t(int(e[2]))});
                    }
                    if(!validNote22(n,pointCount22))return bad();
                }
                notes.push_back(std::move(n));
            }
            if(data.hasProperty("controls")&&!data["controls"].isArray())return Result::fail(String::fromUTF8("MIDI 컨트롤 데이터 형식 오류"));
            if(auto* mix=data["controls"].getArray())for(const auto& e:*mix){
                if(++controlCount>limits21::events||!e.isObject()||!numeric(e["beat"])||!e["cc"].isInt()||!e["value"].isInt())
                    return Result::fail(String::fromUTF8("MIDI 컨트롤 데이터 형식 오류"));
                const int cc=e["cc"], value=e["value"];
                if(cc<0||(cc>258&&cc<1024)||cc>16383||value<0||value>((cc==128||cc>=1024)?16383:127))
                    return Result::fail(String::fromUTF8("MIDI 컨트롤 데이터 범위 오류"));
                controls.push_back({num(e,"beat",0,0,length),cc,value});
            }
            std::stable_sort(controls.begin(),controls.end(),[](const auto&a,const auto&b){return a.beat<b.beat;});
            return Result::ok();
        };
        for(const auto& cv:*tv["clips"].getArray()) {
            if(!cv.isObject() || !cv["notes"].isArray()) return Result::fail(tr("Invalid MIDI part."));
            Clip c; c.muted=(bool)cv.getProperty("muted",false); c.patternId=str(cv,"patternId",{}).substring(0,64); c.name=str(cv,"name",tr("Part")); c.start=num(cv,"start",0,0,65532); c.length=num(cv,"length",16,.01,65536-c.start);
            if(auto r=readEvents(cv,c.length,c.notes,c.controls);r.failed())return r;
            if(auto* lanes=cv["linearLanes"].getArray())for(auto k:*lanes)if(isMixController((int)k)||((int)k>=1024&&(int)k<16384))c.linearLanes.insert((int)k);
            if((int)v["version"]>=22&&cv.hasProperty("takes")){
                const auto* takes=cv["takes"].getArray();
                const auto bad=[]{return Result::fail(String::fromUTF8("녹음 회차 데이터가 올바르지 않습니다."));};
                if(!takes||takes->isEmpty()||takes->size()>loopTake::mostTakes||!cv["take"].isInt()||!isPositiveAndBelow((int)cv["take"],takes->size()))return bad();
                for(const auto& row:*takes){
                    if(!row.isObject()||!row["notes"].isArray()||!row["pass"].isInt()||(int)row["pass"]<1)return bad();
                    auto& take=c.takes.emplace_back();take.pass=(int)row["pass"];
                    if(auto r=readEvents(row,c.length,take.notes,take.controls);r.failed())return r;
                }
                c.take=(int)cv["take"];
            }
            t.clips.push_back(std::move(c));
        }
        patterns::validateLinks(t);
        if((int)v["version"]>=22&&tv.hasProperty("drumChannels")){
            const auto* rows=tv["drumChannels"].getArray();
            // Channels do not nest. The kit limit also bounds the engine's track list.
            if(&dest!=&p.tracks||!rows||rows->size()>drumOut::perKit||!drumOut::kit(t))
                return Result::fail(String::fromUTF8("드럼 채널 데이터가 올바르지 않습니다."));
            for(const auto& row:*rows){
                if(auto r=self(self,row,t.channels);r.failed())return r;
                drumOut::normalise(t.channels.back());
            }
            if(!t.channels.empty()){t.frozenFile.clear();t.freezeStamp.clear();}
        }
        dest.push_back(std::move(t));
        return Result::ok();
    };
    for(const auto& tv:*v["tracks"].getArray())if(auto r=readTrack(readTrack,tv,p.tracks);r.failed())return r;
    if((int)p.tracks.size()+drumOut::count(p)>limits21::tracks)
        return Result::fail(tr("Invalid track list (maximum 512 tracks)."));
    if(v23&&v.hasProperty("busStrips")){
        const auto* rows=v["busStrips"].getArray();
        if(!rows||rows->size()>limits21::buses)return Result::fail(String::fromUTF8("Bus 채널 데이터가 올바르지 않습니다."));
        p.master.channels.reserve(limits21::buses);
        for(const auto& row:*rows){
            if(auto r=readTrack(readTrack,row,p.master.channels);r.failed())return r;
            auto& strip=p.master.channels.back();
            busOut::normalise(strip,(int)p.master.channels.size()-1);
            strip.fxReturn=(bool)row.getProperty("fxReturn",false);
        }
        busOut::mirror(p);
    }
    if(v23&&!decodeCues(v["cues"],p))return Result::fail(String::fromUTF8("헤드폰 믹스 데이터가 올바르지 않습니다."));
    // Resolve forward references only once all tracks have loaded. Validate before
    // assigning fresh IDs so ambiguous keys never resolve to an arbitrary track.
    if((int)v["version"]>=16){
        if(auto r=decodeControlTracks(p,v["controlTracks"],controlCount);r.failed())return r;
    }else if(v.hasProperty("controlTracks"))return Result::fail(tr("MIDI 컨트롤 트랙에는 프로젝트 형식 16이 필요합니다."));
    p.validateSidechains();
    if(!p.master.channels.empty()&&!BusRouting(p).valid)
        return Result::fail(String::fromUTF8("Bus 연결이 순환합니다 · ")+BusRouting::loopText(p));
    p.busCount=jmax(p.busCount,minimumBusCount22(p));
    if(std::none_of(p.tracks.begin(),p.tracks.end(),[](const Track& t){return t.reference;}))
        p.listenReference=false;
    StringArray ids{p.master.id};
    for(auto& t:p.tracks){
        if(ids.contains(t.id)||busOut::index(t.id)>=0)t.id=Uuid().toString();
        ids.add(t.id);
    }
    for(auto& t:p.tracks)for(auto& c:t.channels){
        if(ids.contains(c.id)){
            const auto old=c.id;c.id=Uuid().toString();
            // The first owner of a repeated ID keeps its pads.
            if(drumOut::find(t,old)<0)for(auto& [key,pad]:t.drumPads)if(pad.output==old)pad.output=c.id;
        }
        ids.add(c.id);
    }
    dest=std::move(p); return Result::ok();
}
bool verifyRoutingModel(){
    Project p;
    p.tracks.resize(3);
    auto& target=p.tracks[0];
    auto& key=p.tracks[1];
    const auto before=freezeSignature(p,target);
    p.busPan={-1.f,.125f,.5f,1.f};
    p.busMute[2]=p.busSolo[1]=true;
    p.busFx={0,1,2,3};
    p.busLevels[1]=.25f;
    target.bus=2;
    target.busSends={.25f,1.f,.5f,.375f};
    target.sendPre={true,false,false,true};
    target.reverbPre=true;
    target.sidechainId=key.id;
    target.sidechainDb=-4.5f;
    target.sidechainPost=true;
    target.compressorThreshold=-18;
    target.makeupDb=3;
    target.inserts.push_back({"fx","state",false,true});
    key.sidechainId=target.id; // Both taps precede all inserts, so this pair is valid.
    key.sidechainComp=false;
    key.compressorThreshold=-7;
    key.makeupDb=4;
    if(before!=freezeSignature(p,target))return false;
    auto saved=encode(p);
    Project copy;
    const auto json=JSON::toString(saved);
    if((int)saved["version"]!=14||decode(JSON::parse(json),copy).failed()
       ||JSON::toString(encode(copy))!=json)return false;
    if(copy.tracks[0].busSends!=target.busSends||copy.tracks[0].sendPre!=target.sendPre
       ||!copy.tracks[0].reverbPre||copy.tracks[0].inserts.size()!=1||!copy.tracks[0].inserts[0].sidechain
       ||copy.busPan!=p.busPan||copy.busMute!=p.busMute||copy.busSolo!=p.busSolo||copy.busFx!=p.busFx)return false;

    // Key links follow IDs across reorder and duplication. Losing the key disables
    // external Comp, whereas removing a key used only by an Insert preserves Comp.
    auto clone=target;
    clone.id=Uuid().toString();
    copy.tracks.push_back(clone);
    std::swap(copy.tracks[1],copy.tracks[2]);
    if(copy.validateSidechains()!=0||copy.tracks.back().sidechainId!=key.id)return false;
    const auto snapshot=copy;
    copy.tracks.erase(copy.tracks.begin()+2);
    if(copy.validateSidechains()!=2||copy.tracks[0].sidechainId.isNotEmpty()
       ||copy.tracks[0].compressorThreshold!=0||copy.tracks[0].makeupDb!=0
       ||!copy.tracks[0].inserts[0].sidechain)return false;
    copy=snapshot;
    copy.tracks[2].reference=true;
    if(copy.validateSidechains()!=3||copy.tracks[2].compressorThreshold!=-7||copy.tracks[2].makeupDb!=4)return false;
    copy=p;
    copy.tracks[0].sidechainId=target.id;
    if(copy.validateSidechains()!=1||copy.tracks[0].sidechainId.isNotEmpty())return false;
    copy=p;
    copy.tracks[2].id=key.id;
    if(decode(encode(copy),copy).failed()||copy.tracks[1].id==copy.tracks[2].id
       ||copy.tracks[0].sidechainId.isNotEmpty())return false;
    copy=p;
    copy.tracks[0].sidechainId="deleted";
    copy.tracks[0].sidechainDb=50;
    copy.tracks[0].busSends[2]=-1;
    copy.busPan[1]=-10;
    copy.busFx={-1,4,2,3};
    copy.master.inserts.push_back({"master","",false,true});
    auto invalid=encode(copy);
    (*invalid["masterInserts"].getArray())[0].getDynamicObject()->setProperty("sidechain",true);
    if(decode(invalid,copy).failed()||copy.tracks[0].sidechainId.isNotEmpty()
       ||copy.tracks[0].sidechainDb!=24||copy.tracks[0].busSends[2]!=0||copy.busPan[1]!=-1
       ||copy.busFx!=std::array<int,limits21::buses>{0,0,2,3}
       ||copy.master.inserts.empty()||copy.master.inserts[0].sidechain)return false;
    for(int version=1;version<7;++version){
        put(saved,"version",version);
        if(decode(saved,copy).failed()||copy.tracks.empty())return false;
        const auto& old=copy.tracks.front();
        if(old.sidechainId.isNotEmpty()||!old.sidechainComp||old.reverbPre||old.sidechainPost
           ||old.inserts.empty()||old.inserts[0].sidechain||old.bus!=2||old.compressorThreshold!=-18
           ||copy.busLevels[1]!=.25f||copy.busSolo[1]||copy.busMute[2]||copy.busPan[1]||old.busSends[0]
           ||copy.busFx!=std::array<int,limits21::buses>{})return false;
    }
    return true;
}
namespace {
// A portable asset keeps its ID when copied to a different .media directory.
// Clean only the destination basename. The original file is never renamed.
String portableMediaName(const File& source,int attempt) {
    auto stem=displayText(source.getFileNameWithoutExtension());
    auto extension=source.getFileExtension();
    if(extension.length()>12 || !extension.substring(1).containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"))
        extension.clear();
    String id;
    if(source.getParentDirectory().hasFileExtension("media")){
        // Older saves could accumulate a hash on every Save As. Only unpack
        // those prefixes inside managed media directories, never on import.
        for(;;){
            const int n=stem.indexOfChar('-');
            if(n<12 || n>16 || !stem.substring(0,n).containsOnly("0123456789abcdef"))break;
            if(id.isEmpty())id=stem.substring(0,n);
            stem=stem.substring(n+1);
        }
    }
    if(id.isEmpty() || attempt>0){
        const auto key=source.getFullPathName()+"|"+String(source.getSize())+"|"+
                       String(source.getLastModificationTime().toMilliseconds())+"|"+String(attempt);
        id=String::toHexString(key.hashCode64()).paddedLeft('0',16);
    }
    const String forbidden="<>:\"/\\|?*";
    String clean;
    for(auto ch:stem.substring(0,48))
        clean+=String::charToString(ch<32 || forbidden.containsChar(ch) ? '_' : ch);
    clean=clean.trim().trimCharactersAtEnd(". ");
    return id+"-"+(clean.isEmpty()?String("media"):clean)+extension;
}
}
namespace {
#include "EmbeddedMedia.inc"
// An absolute path that only the other OS can open. It stays as it is, so the
// file is found again when the project goes back.
bool foreignPath28(const String& path){
   #if JUCE_WINDOWS
    return path.startsWithChar('/');
   #else
    return path.length()>2&&path[1]==':'&&CharacterFunctions::isLetter(path[0])&&path[0]<128&&(path[2]=='/'||path[2]=='\\');
   #endif
}
void resolveMedia27(const File& f,Project& loaded){
    auto resolve=[&](String& path){
        if(path.isEmpty())return;
        if(foreignPath28(path)){path=path.replaceCharacter('\\','/');return;}
        // Native absolute paths can contain literal backslashes on macOS.
        // Relative paths from another OS may use either directory separator.
        if(!File::isAbsolutePath(path))
            path=f.getParentDirectory().getChildFile(path.replaceCharacter('\\','/')).getFullPathName();
    };
    for(auto& t:loaded.tracks){for(auto& c:t.audioClips)resolve(c.file);if(t.instrument=="drumsampler")for(auto& [key,pad]:t.drumPads)for(auto* path:pad.files())resolve(*path);resolve(t.frozenFile);if(t.instrument=="gm")resolve(t.pluginXml);if(t.frozenFile.isNotEmpty())t.freezeStamp=freezeSignature(loaded,t);}
}
Result decodeText27(const String& data,Project& dest,var& attachments){
    var v;
    if(auto parsed=parseJSON(data,v);parsed.failed())return parsed;
    if(v.hasProperty("embeddedMedia")){
        if(!v["embeddedMedia"].isArray())return embedded::invalid();
        attachments=v["embeddedMedia"];
    }
    return decode(v,dest);
}
Result commit27(const File&,const Project&,Project*,const var& attachments={});
}
Result parseJSON(const String& text,var& result){
    constexpr int maxDepth=64; // The deepest value in a project is about ten levels down.
    int depth=0;
    for(auto* c=text.toRawUTF8();*c;++c){
        if(const char quote=*c;quote=='"'||quote=='\''){
            while(*++c&&*c!=quote)if(*c=='\\'&&c[1])++c;
            if(!*c)break;
        }else if(*c=='['||*c=='{'){
            if(++depth>maxDepth)return Result::fail(String::fromUTF8("파일이 손상되어 읽을 수 없습니다."));
        }else if(*c==']'||*c=='}')--depth;
    }
    return JSON::parse(text,result);
}
var parseJSON(const String& text){
    var v;
    return parseJSON(text,v).wasOk()?v:var();
}
Result readProject(const File& f,Project& p) {
    if(f.getSize()>(int64)maxProjectBytes)return Result::fail(tr("Project is larger than 256 MB."));
    Project loaded;
    var attachments;
    if(auto r=decodeText27(readText(f),loaded,attachments);r.failed())return r;
    if(attachments.isArray())if(auto r=embedded::unpack(loaded,attachments);r.failed())return r;
    resolveMedia27(f,loaded);
    p=std::move(loaded);return Result::ok();
}
Result writeProject(const File& f,const Project& p) {
    Project verified;
    return writeVerifiedProject27(f,p,verified);
}
Result writeVerifiedProject27(const File& f,Project saved,Project& verified) {
    if(f==File()||f.isDirectory()||project25::linked(f))return Result::fail(String::fromUTF8("저장할 프로젝트 파일을 확인하세요."));
    if(saved.embedMedia){
        var attachments;
        if(auto r=embedded::pack(saved,attachments);r.failed())return r;
        return commit27(f,saved,&verified,attachments);
    }
    const auto folder=project25::folderFor(f);
    std::map<String,String> stored;
    auto store=[&](String& path)->Result{
        if(path.isEmpty()||foreignPath28(path))return Result::ok();
        if(!File::isAbsolutePath(path))return Result::fail(String::fromUTF8("미디어 원본 경로를 확인하세요."));
        if(auto it=stored.find(path);it!=stored.end()){path=it->second;return Result::ok();}
        const File source(path);
        if(!source.exists()){
            // A lost sample must not keep the rest of the work from being saved.
            // Keep the reference, so the file can come back or be linked again.
            const auto lost=path;
            if(source.getParentDirectory()==folder){
                path=folder.getFileName()+"/"+source.getFileName();
                if(path.startsWithChar('~'))path="./"+path;
            }
            stored.emplace(lost,path);
            return Result::ok();
        }
        if(!source.existsAsFile())return Result::fail(String::fromUTF8("미디어 파일이 없음 · ")+source.getFileName());
        if(source==f||project25::linked(folder))
            return Result::fail(String::fromUTF8("프로젝트와 미디어 저장 위치를 확인하세요."));
        if(auto made=folder.createDirectory();made.failed())return made;
        for(int attempt=0;attempt<1024;++attempt){
            const auto dest=folder.getChildFile(portableMediaName(source,attempt));
            if(project25::linked(dest))continue;
            if(dest.exists()){
                // The ID is a lookup key, not proof of identical bytes.
                if(!source.hasIdenticalContentTo(dest))continue;
            }else{
                const auto beforeSize=source.getSize();
                const auto beforeTime=source.getLastModificationTime();
                TemporaryFile tmp(dest,folder.getChildFile(".hw-media-"+Uuid().toString()+".tmp"));
                if(!source.copyFileTo(tmp.getFile())||tmp.getFile().getSize()!=beforeSize||
                   !source.existsAsFile()||source.getSize()!=beforeSize||source.getLastModificationTime()!=beforeTime||
                   project25::linked(folder)||!project25::moveNew(tmp.getFile(),dest))
                    return Result::fail(String::fromUTF8("미디어 복사 실패 · ")+source.getFileName());
            }
            String relative=folder.getFileName()+"/"+dest.getFileName();
            if(relative.startsWithChar('~'))relative="./"+relative;
            stored.emplace(path,relative);
            path=relative;
            return Result::ok();
        }
        return Result::fail(String::fromUTF8("미디어 이름 중복 · ")+source.getFileName());
    };
    for(auto& t:saved.tracks){
        for(auto& c:t.audioClips){auto r=store(c.file);if(r.failed())return r;}
        if(t.instrument=="drumsampler")for(auto& [key,pad]:t.drumPads)for(auto* path:pad.files())if(auto status=store(*path);status.failed())return status;
        auto r=store(t.frozenFile);if(r.failed())return r;
        if(t.instrument=="gm"){r=store(t.pluginXml);if(r.failed())return r;}if(t.frozenFile.isNotEmpty())t.freezeStamp=freezeSignature(saved,t);
    }
    return commit27(f,saved,&verified);
}
Result writeProjectSnapshot(const File& f,const Project& saved) {
    return commit27(f,saved,nullptr);
}
namespace {
Result commit27(const File& f,const Project& saved,Project* verified,const var& attachments) {
    if(f==File()||project25::linked(f)||f.isDirectory())
        return Result::fail(String::fromUTF8("저장할 프로젝트 파일을 확인하세요."));
    if(!automation::valid(saved.master)||!std::isfinite(saved.bpm)||
        !std::isfinite(saved.loopStart)||!std::isfinite(saved.loopEnd)||
        saved.tempos.size()>65536||saved.meters.size()>65536||saved.markers.size()>65536)
        return Result::fail(String::fromUTF8("마스터 또는 타임라인 설정을 확인하세요."));
    for(const auto& t:saved.tracks)
        if(!(t.velocityCurve25>=.25f&&t.velocityCurve25<=4.f))return Result::fail(String::fromUTF8("Velocity Curve 값이 올바르지 않습니다."));
    // Protect both the user's previous save and the last good recovery file.
    const auto oversized=[](const auto& rack){
        return std::any_of(rack.begin(),rack.end(),[](const EffectSlot& fx){return fx.state.length()>maxStateLength;});
    };
    const auto validRack23=[](const auto& rack){
        if(rack.size()>limits21::inserts)return false;
        for(size_t i=0;i<rack.size();++i){
            if(!(rack[i].wet>=0.f&&rack[i].wet<=1.f))return false;
            if(rack[i].parallelNext&&(i+1==rack.size()||rack[i+1].parallelNext))return false;
        }
        return true;
    };
    const auto badRack=[&](const Track& t){
        return !validRack23(t.inserts)||std::any_of(t.channels.begin(),t.channels.end(),[&](auto& c){return !validRack23(c.inserts);});
    };
    if(!validRack23(saved.master.inserts)||badRack(saved.master)||std::any_of(saved.tracks.begin(),saved.tracks.end(),badRack))
        return Result::fail(juce::String::fromUTF8("Insert의 병렬 연결 또는 Wet 값을 확인하세요."));
    size_t pointCount22=0;
    if(saved.busCount<1||saved.busCount>limits21::buses)return Result::fail(String::fromUTF8("Bus 개수가 올바르지 않습니다."));
    for(auto& t:saved.tracks){
        if(t.sidechainExtra.size()>7||t.outputPair<0||t.outputPair>15||bool(t.outputPair)!=t.outputSourceId.isNotEmpty())
            return Result::fail(String::fromUTF8("트랙 입출력 설정 오류"));
        if(!std::isfinite(t.gain)||!std::isfinite(t.pan)||!std::isfinite(t.space)||
           std::any_of(t.channels.begin(),t.channels.end(),[](auto& c){return !std::isfinite(c.gain)||!std::isfinite(c.pan)||!std::isfinite(c.space);}))
            return Result::fail(String::fromUTF8("트랙의 음량과 Pan, Reverb 설정을 확인하세요."));
        for(const auto& c:t.audioClips)if(!std::isfinite(c.start)||!std::isfinite(c.duration)||
           !std::isfinite(c.sourceOffset)||!std::isfinite(c.stretchBeats)||!std::isfinite(c.gain))
            return Result::fail(String::fromUTF8("오디오 파트 데이터 오류"));
        for(const auto& c:t.clips){
            if(!std::isfinite(c.start)||!std::isfinite(c.length))
                return Result::fail(tr("Invalid MIDI part."));
            const auto good=[](const std::vector<Note>& notes,const std::vector<MidiControl>& controls){
                return std::all_of(controls.begin(),controls.end(),[](const auto& e){return std::isfinite(e.beat)&&e.controller>=0&&
                        (e.controller<=258||e.controller>=1024)&&e.controller<=16383&&e.value>=0&&e.value<=(e.controller==128||e.controller>=1024?16383:127);})
                    &&std::all_of(notes.begin(),notes.end(),[](const auto& n){return std::isfinite(n.start)&&std::isfinite(n.length)&&
                        std::isfinite(n.velocity)&&std::isfinite(n.pan)&&n.pitch>=0&&n.pitch<=127;});
            };
            for(const auto& take:c.takes)if(!good(take.notes,take.controls))return Result::fail(String::fromUTF8("녹음 회차 데이터가 올바르지 않습니다."));
            for(const auto& e:c.controls)if(!std::isfinite(e.beat)||e.controller<0||
               (e.controller>258&&e.controller<1024)||e.controller>16383||
               e.value<0||e.value>((e.controller==128||e.controller>=1024)?16383:127))
                return Result::fail(String::fromUTF8("MIDI 컨트롤 데이터 범위 오류"));
            for(const auto& n:c.notes)if(!std::isfinite(n.start)||!std::isfinite(n.length)||
                !std::isfinite(n.velocity)||!std::isfinite(n.pan)||n.pitch<0||n.pitch>127)
                return Result::fail(tr("Invalid note."));
        }
        for(auto& c:t.clips)for(auto& n:c.notes)if(!validNote22(n,pointCount22))
            return Result::fail(String::fromUTF8("MPE 데이터 범위 또는 개수 한도 초과"));
    }
    if((int)saved.tracks.size()+drumOut::count(saved)>limits21::tracks)return Result::fail(tr("Invalid track list (maximum 512 tracks)."));
    size_t notes=0;
    for(const auto& t:saved.tracks){
        if(!validFolder(t.folder)||t.bus<0||t.bus>limits21::buses)return Result::fail(tr("트랙의 폴더와 출력 설정을 확인하세요."));
        if(t.clips.size()>2048||t.audioClips.size()>2048)return Result::fail(tr("Invalid clip list."));
        for(const auto& c:t.clips){
            for(const auto& take:c.takes)notes+=take.notes.size();
            if((notes+=c.notes.size())>limits21::events)return Result::fail(tr("Project exceeds 1,000,000 notes."));
        }
    }
    for(const auto& f:saved.collapsedFolders)if(!validFolder(f))return Result::fail(tr("폴더 이름 또는 경로가 너무 깁니다."));
    if(!BusRouting(saved).valid)return Result::fail(String::fromUTF8("Bus 연결이 올바르지 않습니다."));
    if(auto r=validateControlTracks(saved);r.failed())return r;
    for(const auto* list:{&saved.tracks,&saved.master.channels})for(const auto& t:*list)if(!automation::valid(t))return Result::fail(String::fromUTF8("Automation Clip 범위를 확인하세요."));
    if(oversized(saved.master.inserts)||std::any_of(saved.master.channels.begin(),saved.master.channels.end(),[&](auto& c){return oversized(c.inserts);}))return Result::fail(tr("Plugin state is too large."));
    for(const auto& t:saved.tracks)
        if(t.pluginState.length()>maxStateLength||oversized(t.inserts)||
           std::any_of(t.channels.begin(),t.channels.end(),[&](auto& c){return oversized(c.inserts);}))
            return Result::fail(tr("Plugin state is too large."));
    auto document=encode(saved);
    if(attachments.isArray())put(document,"embeddedMedia",attachments);
    const auto data=repairText(JSON::toString(document,true));
    document=var();
    if(data.getNumBytesAsUTF8()>maxProjectBytes)return Result::fail(tr("Project is larger than 256 MB."));
    // Keep a short, hidden sibling name even for very long or ~-prefixed
    // project names. No invalid draft can replace the previous document.
    const auto draft=f.getParentDirectory().getChildFile(".hw-save-"+Uuid().toString()+".tmp");
    if(draft.exists()||project25::linked(draft))return Result::fail(tr("Could not write the project."));
    TemporaryFile temp(f,draft);
    const auto size=data.getNumBytesAsUTF8();
    const auto bytes=data.toRawUTF8();
    {
        FileOutputStream out(draft,65536);
        if(!out.openedOk()||!out.write(bytes,size))return Result::fail(tr("Could not write the project."));
        out.flush();
        if(out.getStatus().failed())return out.getStatus();
    }
    {
        FileInputStream in(draft);
        if(!in.openedOk()||draft.getSize()!=(int64)size)return Result::fail(tr("Could not write the project."));
        constexpr int block=65536;
        HeapBlock<char> buffer(block);
        for(size_t offset=0;offset<size;){
            const int n=(int)std::min<size_t>(size-offset,block);
            if(in.read(buffer.getData(),n)!=n||in.getStatus().failed()||std::memcmp(bytes+offset,buffer.getData(),(size_t)n)!=0)
                return Result::fail(String::fromUTF8("저장본 확인 실패 · 저장 공간을 확인하세요."));
            offset+=(size_t)n;
        }
    }
    // Parsing the checked bytes in memory avoids loading a second copy of a
    // large file. The freshly decoded graph replaces the existing read-back.
    Project loaded;
    var checked;
    if(auto status=decodeText27(data,loaded,checked);status.failed())return status;
    const auto invalid=[](){return Result::fail(String::fromUTF8("저장본의 트랙 또는 연결이 달라져 원본을 유지했습니다."));};
    if(loaded.gridBars!=saved.gridBars||loaded.gridDivision!=saved.gridDivision)return invalid();
    if(loaded.tracks.size()!=saved.tracks.size()||loaded.controlTracks.size()!=saved.controlTracks.size())return invalid();
    for(size_t i=0;i<saved.tracks.size();++i){
        const auto& t=saved.tracks[i];const auto& r=loaded.tracks[i];
        if(t.grid!=r.grid||t.groove!=r.groove||(t.instrument=="drumsampler"&&t.drumPads!=r.drumPads))return invalid();
        if(!std::equal(t.channels.begin(),t.channels.end(),r.channels.begin(),r.channels.end(),
                       [](auto& a,auto& b){return a.id==b.id&&a.inserts.size()==b.inserts.size();}))return invalid();
        if(t.id!=r.id||t.clips.size()!=r.clips.size()||t.audioClips.size()!=r.audioClips.size()||
           t.pluginXml!=r.pluginXml||t.sidechainId!=r.sidechainId||t.sidechainExtra!=r.sidechainExtra||
           t.outputSourceId!=r.outputSourceId||t.outputPair!=r.outputPair)return invalid();
    }
    for(size_t i=0;i<saved.master.channels.size();++i){
        const auto& t=saved.master.channels[i];
        if(i>=loaded.master.channels.size()){if(!busOut::neutral(t,(int)i))return invalid();continue;}
        const auto& r=loaded.master.channels[i];
        if(t.name!=r.name||t.inserts.size()!=r.inserts.size()||t.automationClips.size()!=r.automationClips.size()||
           t.fxBindings!=r.fxBindings||t.busSends!=r.busSends||t.sidechainId!=r.sidechainId)return invalid();
    }
    if(loaded.cues!=saved.cues||loaded.master.inserts.size()!=saved.master.inserts.size())return invalid();
    for(size_t i=0;i<saved.controlTracks.size();++i)if(loaded.controlTracks[i].targetId!=saved.controlTracks[i].targetId)return invalid();
    if(checked.isArray())if(auto r=embedded::unpack(loaded,checked);r.failed())return r;
    if(verified)resolveMedia27(f,loaded);
    if(!project25::publishDocument27(draft,f))return Result::fail(tr("Could not replace the project file."));
    if(verified)*verified=std::move(loaded);
    return Result::ok();
}
}
bool verifyEmbeddedProject(const File& dir,Project source){
    const auto sandbox=dir.getChildFile("embedded-"+Uuid().toString());
    const ScopedValueSetter<const File*> scope(embedded::testRoot,&sandbox);
    const auto original=sandbox.getChildFile("source.wav");
    const auto document=sandbox.getChildFile("single.hwaddoru");
    const auto moved=sandbox.getChildFile("moved.hwaddoru");
    const auto assets=sandbox.getChildFile("Hwaddoru/EmbeddedMedia");
    auto test=[&]{
        if(sandbox.createDirectory().failed()||!original.replaceWithText("test media"))return false;
        source.embedMedia=true;
        auto& clips=source.tracks.front().audioClips;
        clips.front().file=original.getFullPathName();
        clips.push_back(clips.front());clips.back().start+=2;
        auto& kit=source.tracks.emplace_back();
        kit.instrument="drumsampler";kit.drumPads[36].file=original.getFullPathName();
        Project loaded;
        if(writeProject(document,source).failed()||!original.deleteFile()||!assets.deleteRecursively()||
           !document.moveFileTo(moved)||readProject(moved,loaded).failed()||!loaded.embedMedia||
           project25::folderFor(document).exists()||assets.getNumberOfChildFiles(File::findFiles)!=1)return false;
        const auto& restored=loaded.tracks.front().audioClips;
        if(restored.size()!=2||restored[0].file!=restored[1].file||
           loaded.tracks.back().drumPads.at(36).file!=restored[0].file||
           File(restored[0].file).loadFileAsString()!="test media")return false;
        loaded.title="Edited";
        if(writeProject(moved,loaded).failed()||project25::folderFor(moved).exists()||
           readProject(moved,loaded).failed()||loaded.title!="Edited")return false;
        auto text=JSON::parse(moved);
        auto* rows=text["embeddedMedia"].getArray();
        if(!rows||rows->size()!=1)return false;
        rows->getReference(0).getDynamicObject()->setProperty("data","YWJj");
        return moved.replaceWithText(JSON::toString(text,true))&&readProject(moved,source).failed()&&source.title!="Edited";
    };
    const auto ok=test();
    sandbox.deleteRecursively();
    return ok;
}
String instrumentName(const String& s) {
    if(s=="drumsampler")return "Drum Sampler";
    if(s=="salamander")return "Salamander Grand";
    if(s=="vcsl")return "VCSL";
    if(s=="vsco2")return "VSCO 2 CE";
    if(s=="gm")return "GM / SoundFont"; if(s=="audio") return "Audio"; if(s=="fami") return "FAMISYNTH-II"; if(s=="sana") return "SANA 8BIT"; if(s=="vst3") return tr("External VST3");
    return s;
}
String pitchName(int p) { return MidiMessage::getMidiNoteName(p,true,true,4); }
Project blankProject() {
    Project p;
    p.loopEnd=8;
    return p;
}
// Only called for newly created tracks. Imported MIDI and saved instruments
// keep the original decoder and program handling, including the old piano ID.
void chooseDefaultPiano(Track& t){
    const auto piano=setup::monginst();
    if(!File(piano.fileOrIdentifier).exists()){
        t.instrument="gm";t.gmProgram=0;
        return;
    }
    t.instrument="vst3";
    t.pluginXml=piano.createXml()->toString(); // An empty state plays Hikari Grand.
}
bool fallbackNewPiano(Track& t){
    if(t.instrument!="vst3"||t.pluginState.isNotEmpty()||t.frozenFile.isNotEmpty())return false;
    PluginDescription piano;
    const auto xml=parseXML(t.pluginXml);
    if(!xml||!piano.loadFromXml(*xml)||!setup::bundledMonginst(piano))return false;
    t.instrument="gm";t.gmProgram=0;
    t.pluginXml.clear(); // GM uses this field for the path of a custom SoundFont.
    return true;
}
Project emptyProject(const String& instrument) {
    auto p=blankProject();
    Track t;
    if(instrument.isEmpty())chooseDefaultPiano(t);
    else t.instrument=instrument;
    Clip c; c.length=p.loopEnd; c.name="Piano 01";
    t.clips.push_back(c); p.tracks.push_back(t);
    return p;
}
Project starterProject() {
    auto p=emptyProject();
    const StringArray names{"Piano","SANA 8BIT","Strings","Drum Kit"};
    const StringArray kinds{p.tracks.front().instrument,"sana","vsco2","gm"};
    for(int i=1;i<names.size();++i){
        Track t;
        t.name=names[i]; t.instrument=kinds[i]; t.colour=studio_ui::trackColour(i);
        if(i==2){
            for(auto id:samplePatches("vsco2"))
                if(samplePatchName("vsco2",id).containsIgnoreCase("violin")){t.samplePatch=id;break;}
            if(samplePatches("vsco2").isEmpty()){t.instrument="gm";t.gmProgram=48;}
            else if(t.samplePatch.isEmpty())t.name="VSCO 2 CE";
        }
        if(i==3){t.midiChannel=10;t.space=0;}
        Clip c; c.length=p.loopEnd; c.name=t.name+" 01";
        t.clips.push_back(c);p.tracks.push_back(t);
    }
    return p;
}
void NoteIndex21::build(const Track& track){
    parts.clear();parts.resize(track.clips.size());
    for(size_t i=0;i<parts.size();++i){
        const auto& c=track.clips[i];
        if(c.notes.size()<width*2)continue;
        auto& p=parts[i];
        const auto blocks=(c.notes.size()+width-1)/width;
        p.lastOff.assign(blocks,-1.e100);p.firstOn.assign(blocks,1.e100);
        for(size_t n=0;n<c.notes.size();++n){
            const auto& note=c.notes[n];const auto k=n/width;
            const double on=c.start+note.start;
            p.lastOff[k]=jmax(p.lastOff[k],jmin(c.start+c.length,on+note.length));
            p.firstOn[k]=jmin(p.firstOn[k],on);
        }
        for(size_t k=1;k<blocks;++k)p.lastOff[k]=jmax(p.lastOff[k],p.lastOff[k-1]);
        for(size_t k=blocks-1;k>0;--k)p.firstOn[k-1]=jmin(p.firstOn[k-1],p.firstOn[k]);
    }
}
std::pair<size_t,size_t> NoteIndex21::range(size_t i,size_t count,double start,double end)const noexcept{
    if(i>=parts.size()||parts[i].lastOff.empty())return {0,count};
    const auto& part=parts[i];
    const auto a=std::lower_bound(part.lastOff.begin(),part.lastOff.end(),start-1.e-9);
    const auto b=std::lower_bound(part.firstOn.begin(),part.firstOn.end(),end-1.e-9);
    return {size_t(a-part.lastOff.begin())*width,jmin(count,size_t(b-part.firstOn.begin())*width)};
}
void schedule(const Track& t, double start, int samples, double bps, bool chase, MidiBuffer& midi,
              const std::bitset<128>& switchKeys, double stopBeat, bool perNotePan, bool tagLayerReleases, uint32_t passNumber, const NoteIndex21* index) {
    scheduleUntil27(t,start,start+samples*bps,samples,bps,chase,midi,switchKeys,stopBeat,perNotePan,
                    tagLayerReleases,passNumber,index);
}
void scheduleUntil27(const Track& t, double start, double end, int samples, double bps, bool chase, MidiBuffer& midi,
                     const std::bitset<128>& switchKeys, double stopBeat, bool perNotePan, bool tagLayerReleases,
                     uint32_t passNumber, const NoteIndex21* index) {
    // A keyswitch remains in effect after its note ends, even in a later part.
    const bool hasSwitches = switchKeys.any();
    if (hasSwitches && chase) {
        double last = -1;
        int key = -1;
        for (const auto& c : t.clips) {
            for (const auto& n : c.notes) {
                if(!playsNote(t,c,n,passNumber))continue;
                const double on = c.start + n.start;
                if (on < start - 1.e-9 && on >= last && switchKeys[(size_t)n.pitch]) {
                    last = on;
                    key = n.pitch;
                }
            }
        }
        if (key >= 0) {
            midi.addEvent(MidiMessage::noteOn(1, key, (uint8)100), 0);
            midi.addEvent(MidiMessage::noteOff(1, key), 0);
        }
    }
    // At the same sample: release old notes, select the articulation, then start new notes.
    for (int pass = 0; pass <= (hasSwitches ? 2 : 1); ++pass) {
        const bool offs = pass == 0;
        const bool switches = hasSwitches && pass == 1;
        for(size_t ci=0;ci<t.clips.size();++ci){
            const auto& c=t.clips[ci];
            if(c.start>end||c.start+c.length<start)continue;
            const auto [begin,limit]=index?index->range(ci,c.notes.size(),start,end):std::pair<size_t,size_t>{0,c.notes.size()};
            for(size_t j=begin;j<limit;++j){
                const auto& n=c.notes[j];
                if(!playsNote(t,c,n,passNumber))continue;
                if (!offs && hasSwitches && switches != switchKeys[(size_t)n.pitch]) continue;
                const double on = c.start + n.start, off = jmin(c.start + c.length, on + n.length);
                if (off <= on || (!offs && on >= stopBeat - 1.e-9)) continue;
                const int channel=t.instrument=="vst3"&&mpe22::member(n.mpe)?n.mpe:1;
                if(!offs&&channel>1)mpe22::render(n,on,jmin(off,stopBeat),start,end,bps,samples,chase,midi);
                const double time = offs ? off : on;
                const bool active = !offs && !switches && chase && on < start - 1.e-9 && off > start;
                if ((time >= start - 1.e-9 && time < end - 1.e-9) || active) {
                    const int sample = jlimit(0, samples - 1, (int)std::llround(jmax(0., time - start) / bps));
                    if(perNotePan&&!offs&&!switches){notePan::append(midi,n,sample);notePan::turn(midi,n,sample,passNumber);}
                    if(tagLayerReleases&&offs)notePan::tagRelease(midi,n,sample);
                    midi.addEvent(offs ? MidiMessage::noteOff(channel, n.pitch) :
                                         MidiMessage::noteOn(channel, n.pitch, n.velocity), sample);
                }
            }
        }
    }
}
}
