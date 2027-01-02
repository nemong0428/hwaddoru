#include "DrumOutputs.h"
#include "SearchText.h"
#include "InstrumentLabel.h"
#include "PresetLibrary.h"
#include "VelocityControl25.h"
#include "SetupScan.h"
#include "BusRouting.h"
#include "Studio.h"
#include "SampleLibrary.h"
#include "TempoDelay.h"
#include "MixState18.h"

namespace hw {
using namespace juce;
namespace preset {
String ko(const char* value) { return String::fromUTF8(value); }
enum Kind { voice=1, slot, chain, equalizer, channel, soundFx };
using Rack = std::vector<EffectSlot>;

String kindName(int kind) {
    static const StringArray names{ko("전체 종류"), ko("악기"), "Insert FX", "FX Chain", "EQ", ko("트랙 전체"), "Sound FX"};
    return names[jlimit(0, 6, kind)];
}
bool usesInstrument(int kind) { return kind == voice || kind == channel; }
bool usesRack(int kind) { return kind == slot || kind == chain || kind == channel; }

struct Item {
    File dir;
    int kind = channel;
    String title, group, summary, parameters;
    bool archived = false;
    String instrument;
    File data() const { return dir.getChildFile("settings.hwtrack"); }
    File info() const { return dir.getChildFile("info.json"); }
    bool matches(const String& query, int filter, const String& category, bool hidden) const {
        if (archived != hidden || (filter && kind != filter) || (category.isNotEmpty() && category != group))
            return false;
        if (query.isEmpty()) return true;
        auto normalize = [](String s){ return displayText(s).toLowerCase().removeCharacters(" -_./"); };
        const auto terms = StringArray::fromTokens(query, " \t", "");
        const auto text = normalize(title + "\n" + group + "\n" + kindName(kind) + "\n" + summary + "\n" +
                                    instrument.fromFirstOccurrenceOf("|",false,false));
        for (const auto& term : terms) if (term.isNotEmpty() && !holdsText(text,normalize(term))) return false;
        return true;
    }
};

String clean(String s, int length) { return displayText(s).replaceCharacters("\r\n\t", "   ").trim().substring(0, length); }

String pluginName(const String& xml) {
    PluginDescription d;
    if (auto node=parseXML(xml); node && d.loadFromXml(*node)) return d.name;
    return "VST3";
}

String voiceName(const Track& t) {
    if (t.instrument=="vst3") return isMonginst(t) ? soundLabel(t) : pluginName(t.pluginXml);
    if (t.instrument=="gm") return t.midiChannel==10 ? String("GM Drums") : String("GM  ") + MidiMessage::getGMInstrumentName(t.gmProgram);
    if (isSampleLibrary(t.instrument)) return instrumentName(t.instrument) + "  " + samplePatchName(t.instrument,t.samplePatch);
    return instrumentName(t.instrument);
}

String instrumentKey(const Track& t){
    return t.instrument=="vst3" ? "vst3|"+pluginName(t.pluginXml) : t.instrument;
}
bool probeable(const Track& t){
    if(t.instrument=="vst3"){
        PluginDescription desc;
        auto xml=parseXML(t.pluginXml);
        return xml&&desc.loadFromXml(*xml)&&(setup::bundledVial(desc)||setup::bundledMonginst(desc));
    }
    return t.instrument=="sana"||t.instrument=="fami"||t.instrument=="gm"||isSampleLibrary(t.instrument)||
        (t.instrument=="drumsampler"&&!t.drumPads.empty());
}
String describe(const Track& t, int kind) {
    StringArray labels;
    if (usesInstrument(kind)) labels.add(voiceName(t));
    if (usesRack(kind)) {
        for (auto& fx : t.inserts) labels.add(pluginName(fx.xml));
        if (labels.isEmpty()) labels.add(ko("빈 Insert"));
    }
    if(kind==soundFx){
        const auto& c=t.colourFx;
        if(c.filter!=0)labels.add(c.filter==1?"Low Pass":"High Pass");
        if(c.drive>0)labels.add("Drive");
        if(c.crushMix>0)labels.add("Crusher");
        if(c.chorusMix>0)labels.add("Chorus");
        if(t.space>0)labels.add("Reverb");
        if(t.stereo!=StereoSettings{})labels.add("Stereo");
        if(labels.isEmpty())labels.add("Sound FX");
    }
    if (kind==equalizer) {
        labels.add(t.parametricEq.bypass ? "EQ Bypass" : "EQ");
        for (auto& b : t.parametricEq.bands) if (b.enabled) labels.add(String(roundToInt(b.hz))+" Hz");
    }
    return clean(labels.joinIntoString(ko(" · ")), 768);
}

// Files arrive from old .hwtrack saves as well as the library. Make sure a
// malformed length prefix never reaches JUCE's state decoder.
bool validState(const String& state) {
    if (state.isEmpty()) return true;
    const int dot=state.indexOfChar('.');
    const int size=state.length();
    if (dot<=0 || dot>8 || size>32*1024*1024) return false;
    const auto prefix=state.substring(0,dot);
    if (!prefix.containsOnly("0123456789")) return false;
    const int bytes=prefix.getIntValue();
    if (size-dot-1!=(bytes*8+5)/6) return false;
    for (auto p=state.getCharPointer()+dot+1; !p.isEmpty();) {
        const auto c=p.getAndAdvance();
        if (c!='.' && c!='+' && !(c>='A' && c<='Z') && !(c>='a' && c<='z') && !(c>='0' && c<='9')) return false;
    }
    return true;
}
bool validPlugin(const String& xml, bool instrument) {
    if (xml.length()>32768 || xml.contains("<!")) return false;
    PluginDescription d;
    auto node=parseXML(xml);
    return node && d.loadFromXml(*node) && d.pluginFormatName=="VST3" &&
        d.isInstrument==instrument && d.name.isNotEmpty() && (d.uniqueId!=0 || d.deprecatedUid!=0);
}

bool valid(const Track& t, int kind) {
    if (kind<voice || kind>soundFx || t.inserts.size()>limits21::inserts || !validState(t.pluginState) ||
        !t.clips.empty() || !t.audioClips.empty() || !t.automationClips.empty() || t.frozenFile.isNotEmpty()) return false;
    if (kind==voice && t.instrument=="audio") return false;
    for (const auto& layer:t.layers) if (!layer.validResponse() || !validState(layer.state)) return false;
    if (t.instrument=="vst3" && !validPlugin(t.pluginXml,true)) return false;
    if (kind==slot && t.inserts.size()!=1) return false;
    if (!usesRack(kind) && !t.inserts.empty()) return false;
    for (auto& fx : t.inserts) if (!validPlugin(fx.xml,false) || !validState(fx.state)) return false;
    if (t.channels.size()>(size_t)drumOut::perKit || (kind!=channel && !t.channels.empty())) return false;
    for (auto& c : t.channels) {
        if (c.inserts.size()>limits21::inserts) return false;
        for (auto& fx : c.inserts) if (!validPlugin(fx.xml,false) || !validState(fx.state)) return false;
    }
    return true;
}

void setVoice(Track& dest, const Track& src) {
    // Retain the destination's MIDI input routing except channel 10 GM drums.
    if (src.instrument=="gm" && src.midiChannel==10) dest.midiChannel=10;
    else if (dest.midiChannel==10 && (dest.instrument=="gm" || src.instrument=="gm")) dest.midiChannel=0;
    dest.instrument=src.instrument;
    dest.drumPads=src.drumPads;
    dest.grid=src.grid;
    dest.pluginXml=src.pluginXml;
    dest.pluginState=src.pluginState;
    dest.samplePatch=src.samplePatch;
    dest.sampleSwitch=src.sampleSwitch;
    dest.gmProgram=src.gmProgram;
    dest.velocityCurve25=src.velocityCurve25;
    dest.tone=src.tone;
    dest.layers=src.layers;
}

void copySound(Track& dst,const Track& src){
    dst.colourFx=src.colourFx;dst.stereo=src.stereo;dst.reverb=src.reverb;dst.space=src.space;
}
Result capture(const Project& p, int ti, int kind, int index, Track& out) {
    const bool master=ti==-1;
    const auto* bus=ti<-1 ? busOut::at(p,-2-ti) : nullptr;
    if (kind<voice || kind>soundFx || (master && (usesInstrument(kind)||kind==soundFx)) || (bus && usesInstrument(kind)) ||
        (!master && !bus && !isPositiveAndBelow(ti,(int)p.tracks.size())))
        return Result::fail(ko("프리셋을 저장할 트랙을 선택하세요."));
    const auto* t=master ? nullptr : bus ? bus : &p.tracks[(size_t)ti];
    if (usesInstrument(kind) && t->frozenFile.isNotEmpty())
        return Result::fail(ko("먼저 트랙의 Freeze를 해제하세요."));
    const auto& rack=master ? p.master.inserts : t->inserts;
    Track saved;
    if(kind==soundFx){
        copySound(saved,*t);
    }else if (kind==channel) {
        saved=*t;
        saved.name=t->name;
        saved.folder.clear();
        saved.clips.clear();
        saved.audioClips.clear();
        saved.automationClips.clear();
        saved.fxBindings.clear();
        saved.frozenFile.clear();
        saved.freezeStamp.clear();
        saved.id=Uuid().toString();
        saved.reference=saved.mute=saved.solo=false;
        saved.disconnectSidechain();saved.outputSourceId.clear();saved.outputPair=0;
        saved.touchTarget=-1;
        saved.touchValue=0;
    } else if (kind==voice) {
        if (t->instrument=="audio") return Result::fail(ko("악기를 저장하려면 MIDI 트랙을 선택하세요."));
        setVoice(saved,*t);
    } else if (kind==slot) {
        if (!isPositiveAndBelow(index,(int)rack.size())) return Result::fail(ko("저장할 Insert 슬롯을 선택하세요."));
        saved.inserts={rack[(size_t)index]};
        saved.inserts.front().parallelNext=false;
    } else if (kind==chain) {
        if (rack.empty()) return Result::fail(ko("먼저 Insert에 FX를 추가하세요."));
        saved.inserts=rack;
    } else {
        saved.parametricEq=master ? p.masterEq : t->parametricEq;
    }
    for (auto& f : saved.inserts) {
        f.uid=Uuid().toString();
        f.sidechain=false;
    }
    // Kit channels travel with a track preset. They are new ones wherever it is used.
    // A sound alone keeps its outputs, which count only on a track that has them.
    if (kind==channel) drumOut::renew(saved);
    for (auto& c : saved.channels) {
        drumOut::normalise(c);
        c.mute=c.solo=false;
        for (auto& f : c.inserts) f.uid=Uuid().toString();
    }
    if (!valid(saved,kind)) return Result::fail(ko("악기 또는 FX 상태를 저장할 수 없습니다."));
    out=std::move(saved);
    return Result::ok();
}

// The filename in an imported preset is never passed to a plug-in loader.
// Bind only to a matching, already registered VST3 on this computer.
Result localise(Track& stored, const KnownPluginList& list) {
    auto bind=[&](String& xml, bool synth)->Result{
        PluginDescription d;
        auto node=parseXML(xml);
        if (!node || !d.loadFromXml(*node)) return Result::fail(ko("VST3 정보가 잘못되었습니다."));
        for (const auto& local : list.getTypes()) {
            if (local.pluginFormatName!="VST3" || local.isInstrument!=synth ||
                !local.manufacturerName.equalsIgnoreCase(d.manufacturerName) ||
                !((d.uniqueId!=0 && d.uniqueId==local.uniqueId) ||
                  (d.deprecatedUid!=0 && d.deprecatedUid==local.deprecatedUid && d.name==local.name))) continue;
            xml=local.createXml()->toString();
            return Result::ok();
        }
        return Result::fail(d.name+ko(" · 플러그인 관리에서 먼저 검색하세요."));
    };
    if (stored.instrument=="vst3") {
        if (auto result=bind(stored.pluginXml,true); result.failed()) return result;
    }
    for (auto& fx : stored.inserts) if (auto result=bind(fx.xml,false); result.failed()) return result;
    for (auto& c : stored.channels)
        for (auto& fx : c.inserts) if (auto result=bind(fx.xml,false); result.failed()) return result;
    return Result::ok();
}

Result merge(Project& p, int ti, const Track& stored, int kind, int index) {
    if (!valid(stored,kind)) return Result::fail(ko("프리셋 형식이 올바르지 않습니다."));
    bool master=ti==-1;
    // Below the Master are the buses: -2 is Bus A.
    Track* bus=ti<-1 && -2-ti<p.busCount ? &busOut::strip(p,-2-ti) : nullptr;
    if ((!master && !bus && !isPositiveAndBelow(ti,(int)p.tracks.size())) || (master && (usesInstrument(kind)||kind==soundFx)) ||
        (bus && usesInstrument(kind)))
        return Result::fail(ko("적용할 트랙을 선택하세요."));
    auto* t=master ? nullptr : bus ? bus : &p.tracks[(size_t)ti];
    if(kind==soundFx){
        copySound(*t,stored);
        return Result::ok();
    }
    if (kind==equalizer) {
        (master ? p.masterEq : t->parametricEq)=stored.parametricEq;
        return Result::ok();
    }
    if (usesInstrument(kind)) {
        if (t->frozenFile.isNotEmpty()) return Result::fail(ko("먼저 트랙의 Freeze를 해제하세요."));
        if ((t->instrument=="audio")!=(stored.instrument=="audio")) return Result::fail(ko("같은 종류의 트랙에 적용하세요."));
        if (kind==voice) {
            // The pads keep an output only if this track has it.
            setVoice(*t,stored);
            drumOut::validate(*t);
            p.validateSidechains();
            return Result::ok();
        }
        if (const int extra=(int)stored.channels.size()-(int)t->channels.size(); extra>0 && !drumOut::room(p,*t,extra))
            return Result::fail(ko("개별 채널은 키트마다 32개, 트랙과 합쳐 512개까지"));
    }
    Rack& rack=master ? p.master.inserts : t->inserts;
    if (kind==slot && (index<0 || index>(int)rack.size() || index>=(int)limits21::inserts))
        return Result::fail(ko("기존 슬롯을 선택하거나 빈 슬롯을 확보하세요."));
    Rack next=kind==slot ? rack : stored.inserts;
    if (kind==slot) {
        if (index==(int)rack.size()) next.push_back(stored.inserts.front());
        else next[(size_t)index]=stored.inserts.front();
        next[(size_t)index].parallelNext=false;
        if(index>0)next[(size_t)index-1].parallelNext=false;
    }
    for (int i=0; i<(int)next.size(); ++i) {
        if (kind==slot && i!=index) continue;
        auto& fx=next[(size_t)i];
        const bool same=i<(int)rack.size() && rack[(size_t)i].xml==fx.xml;
        fx.uid=same ? rack[(size_t)i].uid : Uuid().toString();
        fx.sidechain=!master && same && rack[(size_t)i].sidechain;
    }
    if (kind==channel) {
        // Leave local metadata, performance, routing from other tracks, and
        // automation identities on the target, including dormant FX bindings.
        Track changed=stored;
        drumOut::renew(changed);
        changed.groove=t->groove;
        changed.id=t->id; changed.name=t->name; changed.colour=t->colour;
        changed.folder=t->folder; changed.reference=t->reference;
        changed.mute=t->mute; changed.solo=t->solo;
        changed.sidechainId=t->sidechainId;changed.sidechainExtra=t->sidechainExtra;
        changed.outputSourceId=t->outputSourceId;changed.outputPair=t->outputPair;
        changed.clips=std::move(t->clips);
        changed.audioClips=std::move(t->audioClips);
        changed.automationClips=std::move(t->automationClips);
        changed.fxBindings=std::move(t->fxBindings);
        *t=std::move(changed);
        p.validateSidechains();
        p.busCount=jmax(p.busCount,minimumBusCount22(p));
    }
    rack=std::move(next);
    return Result::ok();
}

// A/B is scoped to one live MIDI track. Unlike a channel preset it must
// never replace an insert uid, input channel, routing or automation.
struct VoiceCompare {
    Track patch;
    mix18::StripFx effects{};
    Result store(const Project& p,int ti) {
        if (auto r=capture(p,ti,voice,-1,patch);r.failed()) return r;
        effects=mix18::StripFx::read(p.tracks[(size_t)ti]);
        return Result::ok();
    }
    Result recall(Project& p,int ti) const {
        if (!isPositiveAndBelow(ti,(int)p.tracks.size())) return Result::fail(ko("MIDI 트랙을 선택하세요."));
        auto& t=p.tracks[(size_t)ti];
        const auto input=t.midiChannel;
        if (auto r=merge(p,ti,patch,voice,-1);r.failed()) return r;
        t.midiChannel=input;
        effects.put(t);
        return Result::ok();
    }
};
bool canUseLayers(const Track& stored,int kind) {
    return (kind==voice || kind==channel) && stored.instrument!="audio"
        && !stored.layers.empty() && stored.layers.size()<=3;
}
Result replaceLayers(Project& p,int ti,const Track& stored,int kind) {
    if (!isPositiveAndBelow(ti,(int)p.tracks.size()) || !canUseLayers(stored,kind) || !valid(stored,kind))
        return Result::fail(ko("Layer가 있는 악기나 트랙 프리셋을 선택하세요."));
    auto& t=p.tracks[(size_t)ti];
    if (t.frozenFile.isNotEmpty() || t.instrument=="audio")
        return Result::fail(ko("Freeze를 해제한 MIDI 트랙을 선택하세요."));
    t.layers=stored.layers;
    return Result::ok();
}

Result loadTrack(const File& file, int kind, Track& dest) {
    Project in;
    if (!file.existsAsFile() || file.isSymbolicLink() || file.getSize()>64*1024*1024)
        return Result::fail(ko("프리셋 파일 위치와 크기를 확인하세요."));
    if (auto result=readProject(file,in); result.failed()) return result;
    if (in.tracks.size()!=1 || !in.master.inserts.empty() || !valid(in.tracks.front(),kind))
        return Result::fail(ko("파트나 녹음이 없는 트랙 프리셋만 열 수 있습니다."));
    dest=std::move(in.tracks.front());
    return Result::ok();
}

bool readInfo(const File& dir, Item& result) {
    Item i;
    i.dir=dir;
    if (!dir.isDirectory() || dir.isSymbolicLink() || !dir.getFileName().startsWith("preset-") ||
        i.info().isSymbolicLink() || !i.info().existsAsFile() || i.info().getSize()>16384 ||
        !i.data().existsAsFile() || i.data().isSymbolicLink()) return false;
    const auto meta=parseJSON(readText(i.info()));
    if (!meta.isObject() || meta["format"].toString()!="HwaddoruPreset1" || !meta["kind"].isInt()) return false;
    i.kind=(int)meta["kind"];
    i.title=clean(meta["name"].toString(),80);
    i.group=clean(meta["category"].toString(),40);
    i.summary=clean(meta["summary"].toString(),768);
    i.parameters=meta["parameters"].toString().substring(0,2048);
    i.archived=(bool)meta["archived"];
    i.instrument=clean(meta["instrument"].toString(),128);
    if (i.title.isEmpty() || i.kind<voice || i.kind>soundFx) return false;
    result=std::move(i);
    return true;
}

Result writeInfo(const Item& i) {
    var object(new DynamicObject());
    auto* m=object.getDynamicObject();
    m->setProperty("format","HwaddoruPreset1");
    m->setProperty("kind",i.kind);
    m->setProperty("name",i.title);
    m->setProperty("category",i.group);
    m->setProperty("summary",i.summary);
    m->setProperty("parameters",i.parameters);
    m->setProperty("archived",i.archived);
    if(i.instrument.isNotEmpty())m->setProperty("instrument",i.instrument);
    TemporaryFile temp(i.info());
    if (!temp.getFile().replaceWithText(JSON::toString(object,true)) || !temp.overwriteTargetFileWithTemporary())
        return Result::fail(ko("프리셋 정보를 저장할 수 없습니다."));
    return Result::ok();
}

struct Library {
    explicit Library(File folder):root(std::move(folder)){}
    const File root;
    std::vector<Item> items;

    void reload() {
        items.clear();
        if (root.isSymbolicLink() || !root.isDirectory()) return;
        for (auto& dir : root.findChildFiles(File::findDirectories,false,"preset-*",File::FollowSymlinks::no)) {
            Item i;
            if (readInfo(dir,i)) items.push_back(std::move(i));
        }
        std::sort(items.begin(),items.end(),[](const Item& a, const Item& b){
            int c=a.title.compareNatural(b.title);
            return c==0 ? a.dir.getFileName()>b.dir.getFileName() : c<0;
        });
    }

    Result change(const Item& old, String name, String category, bool archive) {
        Item item;
        if (root.isSymbolicLink() || old.dir.getParentDirectory()!=root || !readInfo(old.dir,item)
            || item.kind!=old.kind || item.title!=old.title || item.group!=old.group || item.archived!=old.archived)
            return Result::fail(ko("목록이 변경됐습니다. 새로고침 후 다시 시도하세요."));
        item.title=clean(name,80);
        if (item.title.isEmpty()) return Result::fail(ko("프리셋 이름을 입력하세요."));
        item.group=clean(category,40);
        item.archived=archive;
        return writeInfo(item);
    }

    Result add(const Track& stored, int kind, String name, String category, File& result, String parameters={}) {
        if (!valid(stored,kind)) return Result::fail(ko("프리셋에 저장할 수 없는 데이터가 있습니다."));
        Item next;
        next.title=clean(name,80);
        if (next.title.isEmpty()) return Result::fail(ko("프리셋 이름을 입력하세요."));
        next.group=clean(category,40);
        next.kind=kind;
        next.summary=describe(stored,kind);
        if(usesInstrument(kind))next.instrument=instrumentKey(stored);
        next.parameters=parameters.substring(0,2048);
        const auto stamp=String(Time::currentTimeMillis())+"-"+Uuid().toString();
        if (root.isSymbolicLink()) return Result::fail(ko("프리셋 폴더에 링크를 사용할 수 없습니다."));
        const auto stage=root.getChildFile("pending-"+stamp);
        const auto dest=root.getChildFile("preset-"+stamp);
        if (stage.exists() || dest.exists() || stage.createDirectory().failed())
            return Result::fail(ko("프리셋 폴더를 만들지 못했습니다."));
        struct Cleanup {
            File file;
            ~Cleanup(){if(file.isDirectory() && !file.isSymbolicLink()) file.deleteRecursively();}
        } cleanup{stage};
        next.dir=stage;
        Project snapshot;
        snapshot.title=next.title;
        snapshot.tracks.push_back(stored);
        // The personal library references an external SF2. Do not silently
        // duplicate large sound banks each time the user saves a variation.
        if (auto status=writeProjectSnapshot(next.data(),snapshot); status.failed()) return status;
        Track test;
        if (auto status=loadTrack(next.data(),kind,test); status.failed()) return status;
        if (auto status=writeInfo(next); status.failed()) return status;
        if (dest.exists() || !stage.moveFileTo(dest)) return Result::fail(ko("프리셋 저장을 마치지 못했습니다."));
        result=dest;
        return Result::ok();
    }
};

StringArray details(const Track& t,int kind) {
    StringArray lines;
    if (usesInstrument(kind)) {
        lines.add(voiceName(t));
        if(t.instrument!="audio")lines.add("Velocity Curve   "+String(t.velocityCurve25,2));
        if (t.instrument=="gm" && t.pluginXml.isNotEmpty()) lines.add("SF2   "+File(t.pluginXml).getFileName());
        if (t.sampleSwitch>=0) lines.add("Keyswitch   "+pitchName(t.sampleSwitch));
        if (t.pluginState.isNotEmpty()) lines.add(ko("악기 상태 저장됨"));
        if (kind==voice) lines.add(ko("현재 Mixer와 파트 유지"));
    }
    if(kind==channel||kind==soundFx){
        const auto& c=t.colourFx;
        if(c.filter)lines.add(String(c.filter==1?"Low Pass  ":"High Pass  ")+String(roundToInt(c.cutoff))+" Hz   Q "+String(c.resonance,2));
        if(c.drive>0)lines.add("Drive   "+String(c.drive,1)+" dB");
        if(c.crushMix>0)lines.add("Crusher   "+String(c.bits)+" bit   "+String(c.hold)+" samples");
        if(c.chorusMix>0)lines.add("Chorus   "+String(c.chorusRate,2)+" Hz   "+String(c.chorusDepth,1)+" ms");
        if(c.bypass)lines.add("Colour   Bypass");
        if(t.space>0)lines.add("Reverb   "+String(roundToInt(100*t.space))+"%    Pre-delay   "+String(roundToInt(t.reverb.preDelayMs))+" ms");
        lines.add("Width   "+String(roundToInt(100*t.stereo.width))+"%   Trim   "+String(t.stereo.trimDb,1)+" dB");
        if(kind==soundFx)lines.add(ko("악기, EQ, Delay, Insert와 Automation 유지"));
    }
    if (kind==channel) {
        lines.add("Level  "+Decibels::toString(Decibels::gainToDecibels(t.gain),1)+"    Pan  "+String(roundToInt(t.pan*100)));
        lines.add(String("Output   ")+(t.sendsOnly ? String("Sends only") : (t.bus==0 ? String("Master") : String("Bus ")+String::charToString(64+t.bus))));
        lines.add("Comp  "+String(t.compressorThreshold,1)+" dB   "+String(t.compressorRatio,1)+" : 1");
        lines.add("Delay  "+String(roundToInt(100*t.delayMix))+"%   Reverb  "+String(roundToInt(100*t.space))+"%");
        if (t.delayMix>0) {
            lines.add(String(t.delayPingPong ? "Ping Pong   " : "Stereo   ")+delay::description(t.delayBeats));
            lines.add("Feedback  "+String(roundToInt(100*t.delayFeedback))+"%   High Cut  "+
                (t.delayHighCutHz>0 ? String(roundToInt(t.delayHighCutHz))+" Hz" : String("Off")));
        }
        lines.add(t.parametricEq.bypass ? "EQ   Bypass" : "EQ   On");
        if (t.fxBypass) lines.add("FX   Bypass");
        if (t.inserts.empty()) lines.add(ko("Insert 없음"));
    }
    if (usesRack(kind)) {
        int n=0;
        for (const auto& fx : t.inserts) {
            String label=kind==slot ? String() : String(++n).paddedLeft('0',2)+"    ";
            lines.add(label+pluginName(fx.xml)+(fx.bypass ? "   [Off]" : ""));
        }
    }
    if (kind==equalizer) {
        const char* labels[]{"Bell","Low Shelf","High Shelf","Low Cut","High Cut","Notch"};
        lines.add(t.parametricEq.bypass?"EQ   Bypass":"EQ   On");
        for (auto& b : t.parametricEq.bands) {
            String label=b.enabled ? String() : String("[Off] ");
            label<<labels[jlimit(0,5,b.type)]<<"  "<<String(roundToInt(b.hz))<<" Hz";
            if (b.type<=EqBand::HighShelf) label<<"   "<<String(b.gain,1)<<" dB";
            label<<"   Q "<<String(b.q,2);
            lines.add(label);
        }
    }
    return lines;
}

// Save a bounded text preview so browsing does not instantiate plug-ins.
String parameterPreview(AudioProcessor* processor) {
    if (!processor) return {};
    StringArray modified, rest;
    for (auto* parameter : processor->getParameters()) {
        if (!parameter || !parameter->isAutomatable() || parameter->isMetaParameter()) continue;
        const String title=clean(parameter->getName(36),36);
        const auto text=clean(parameter->getCurrentValueAsText(),38);
        if (title.isEmpty() || text.isEmpty()) continue;
        const bool changed=std::abs(parameter->getValue()-parameter->getDefaultValue())>.00001f;
        if (changed || rest.size()<12) (changed?modified:rest).add(title+"     "+text);
        if (modified.size()>=12) break;
    }
    for (const auto& s:rest) if (modified.size()<12) modified.add(s);
    return modified.joinIntoString("\n");
}
} // namespace preset

class PresetLibrary final : public Component, private ListBoxModel, private Timer {
    Studio& studio;
    preset::Library library;
    ComboBox target, saveKind, sourceSlot, filter, category, destinationSlot;
    TextEditor search, name, group, summary;
    TextButton save, apply, refresh, change, archive, importTrack;
    TextButton storeAB[2],recallAB[2],layersOnly,play;
    std::optional<preset::VoiceCompare> snapshots[2];
    ToggleButton archived,sameInstrument;
    Slider curve;
    TextButton listenTrack,listenPreset;
    String instrument25,dragId25;
    bool dragging25=false;
    bool matchesInstrument(const preset::Item& item) const {
        if(!preset::usesInstrument(item.kind)||!studio.track()||mixerOnly())return false;
        if(item.instrument.isNotEmpty())return item.instrument==instrument25;
        // Older libraries have no instrument key. Their summary starts with
        // voiceName. Never parse all of the large patch files on a filter click.
        const auto& t=*studio.track();
        if(t.instrument=="gm")return item.summary.startsWith("GM ");
        const String prefix=t.instrument=="vst3"?preset::pluginName(t.pluginXml):instrumentName(t.instrument);
        return item.summary==prefix||startsWithText(item.summary,prefix+" ");
    }
    void checkSound(bool selected) {
        updateTarget();
        if(!(selected?listenPreset:listenTrack).isEnabled())return;
        if(!selected)studio.audio.captureStates(studio.project);
        const auto& t=selected?*preview:*studio.track();
        const auto key=isSampleLibrary(t.instrument)?
            samplePreviewNote(t.instrument,t.samplePatch,t.sampleSwitch,sound25::velocity(96,t.velocityCurve25)):
            t.instrument=="drumsampler"||(t.instrument=="gm"&&t.midiChannel==10)?36:60;
        const auto result=studio.audio.audition(t,key);
        if(result.failed())tell(result.getErrorMessage(),true);
        else tell((selected?ko("선택 프리셋"):ko("현재 악기"))+ko("  ·  ")+preset::voiceName(t)+ko("  ·  기본 악기만 듣는 중"));
    }
    ListBox list{"Preset Library"};
    std::unique_ptr<FileChooser> chooser;
    std::vector<int> visible;
    std::unique_ptr<Track> preview;
    String targetKey, targetName, notice, slotKey;
    bool selecting=false, failed=false;
    uint64_t lastRevision=0;
    static String ko(const char* s){return preset::ko(s);}
    bool master() const {return target.getSelectedId()==2;}
    // The bus that was selected in the mixer when the window opened.
    int busNumber=-1;
    bool bus() const {return target.getSelectedId()==3 && busNumber>=0 && busNumber<studio.project.busCount;}
    bool mixerOnly() const {return master() || bus();}
    int trackNumber() const {return master() ? -1 : bus() ? -2-busNumber : studio.selectedTrack;}
    int rackRow() const {return bus() ? busOut::engineRow(studio.project,busNumber) : trackNumber();}
    bool idle() const {return !studio.busy() && !studio.audio.isRecording() && !studio.audio.midiRecording();}
    bool hasTrack() const {return mixerOnly() || (target.getSelectedId()==1 && studio.track()!=nullptr);}
    const preset::Rack& rack() const {
        static const preset::Rack empty;
        if (master()) return studio.project.master.inserts;
        if (bus()) {const auto* t=busOut::at(studio.project,busNumber);return t ? t->inserts : empty;}
        return studio.track() ? studio.track()->inserts : empty;
    }
    const preset::Item* at(int row) const {
        if (!isPositiveAndBelow(row,(int)visible.size())) return nullptr;
        return &library.items[(size_t)visible[(size_t)row]];
    }
    const preset::Item* current() const {return at(list.getSelectedRow());}
    File selectedDir() const {return current() ? current()->dir : File();}
    int getNumRows() override {return (int)visible.size();}

    void tell(String text, bool warning=false) {
        notice=std::move(text);
        failed=warning;
        repaint();
    }

    void updateTarget(bool force=false) {
        auto* t=studio.track();
        const String next=master() ? String("master") : bus() ? busOut::id(busNumber) : t ? "track-"+t->id : String();
        const bool changed=next!=targetKey;
        if (!force && !changed && studio.revision()==lastRevision) {buttons();return;}
        if (changed) {
            for (int i=0;i<2;++i) {
                snapshots[i].reset();
                recallAB[i].setTooltip(ko("현재 악기와 내장 FX를 먼저 담으세요."));
            }
            tell({});
        }
        targetKey=next;
        lastRevision=studio.revision();
        targetName=master() ? String("Master") : bus() ? busOut::name(studio.project,busNumber) : t ? displayText(t->name) : ko("트랙 선택 필요");
        const bool audioOnly=mixerOnly() || !t || t->instrument=="audio";
        const auto kind25=audioOnly?String():preset::instrumentKey(*t);
        if(instrument25!=kind25){
            instrument25=kind25;
            if(sameInstrument.getToggleState()){
                if(audioOnly)sameInstrument.setToggleState(false,dontSendNotification);
                refilter();
            }
        }
        if(!dragging25&&(!curve.hasKeyboardFocus(true)||changed))
            curve.setValue(audioOnly?1.:t->velocityCurve25,dontSendNotification);
        if (changed || force) {
            const int old=saveKind.getSelectedId();
            saveKind.clear(dontSendNotification);
            for (int k=preset::voice;k<=preset::soundFx;++k)
                if (!(mixerOnly() && preset::usesInstrument(k)) && !(master() && k==preset::soundFx) && !(audioOnly && k==preset::voice))
                    saveKind.addItem(preset::kindName(k),k);
            saveKind.setSelectedId(saveKind.indexOfItemId(old)>=0 ? old :
                mixerOnly() ? (rack().empty()?preset::equalizer:preset::chain) : audioOnly ? preset::channel : preset::voice,
                dontSendNotification);
            if (changed) tell({});
        }
        String key;
        for (const auto& fx:rack()) key<<fx.uid<<fx.xml;
        if (force || changed || key!=slotKey) {
            slotKey=key;
            const auto oldSlot=sourceSlot.getSelectedId();
            sourceSlot.clear(dontSendNotification);
            destinationSlot.clear(dontSendNotification);
            if (rack().size()<limits21::inserts) destinationSlot.addItem(ko("+ 맨 뒤에 추가"),99);
            int i=0;
            for (auto& fx:rack()) {
                const String text=String(++i)+"   "+preset::pluginName(fx.xml);
                sourceSlot.addItem(text,i);
                destinationSlot.addItem(ko("교체   ")+text,i);
            }
            sourceSlot.setSelectedId(i ? (changed?1:jlimit(1,i,oldSlot)) : 0,dontSendNotification);
            destinationSlot.setSelectedId(i<(int)limits21::inserts?99:0,dontSendNotification);
        }
        buttons();
        repaint();
    }

    void buttons() {
        const auto* item=current();
        const auto kind=saveKind.getSelectedId();
        const bool selectingSlot=kind==preset::slot;
        const bool applySlot=item && item->kind==preset::slot;
        sourceSlot.setVisible(selectingSlot);
        destinationSlot.setVisible(applySlot);
        bool ready=idle() && hasTrack();
        auto canUse=[&](int k) {
            if (!ready || (master() && k==preset::soundFx)) return false;
            if (!preset::usesInstrument(k)) return true;
            return !mixerOnly() && studio.track()->frozenFile.isEmpty() && (k!=preset::voice || studio.track()->instrument!="audio");
        };
        save.setEnabled(canUse(kind) && (!selectingSlot || sourceSlot.getSelectedId()>0)
            && (kind!=preset::chain || !rack().empty()));
        apply.setEnabled(item && preview && !item->archived && canUse(item->kind) &&
                         (!applySlot || destinationSlot.getSelectedId()>0) &&
                         (item->kind!=preset::channel || ((preview->instrument=="audio")== (studio.track()->instrument=="audio"))));
        const bool compare=canUse(preset::voice);
        sameInstrument.setEnabled(!instrument25.isEmpty());
        curve.setEnabled(compare);
        listenTrack.setEnabled(compare&&preset::probeable(*studio.track()));
        listenPreset.setEnabled(idle()&&preview&&item&&preset::usesInstrument(item->kind)&&preset::probeable(*preview));
        for(int i=0;i<2;++i){
            storeAB[i].setEnabled(compare);
            recallAB[i].setEnabled(compare && snapshots[i].has_value());
        }
        layersOnly.setEnabled(compare && item && !item->archived && preview && preset::canUseLayers(*preview,item->kind));
        play.setEnabled(idle());
        play.setButtonText(studio.audio.isPlaying()?ko("일시정지"):ko("재생"));
        archive.setEnabled(item!=nullptr);
        archive.setButtonText(item && item->archived ? ko("복원") : ko("보관"));
        change.setEnabled(item!=nullptr);
        const bool append=applySlot && destinationSlot.getSelectedId()==99;
        apply.setButtonText(append ? ko("Insert 추가") : applySlot ? ko("슬롯 교체") :
            item && item->kind==preset::chain ? ko("체인 교체") : item && item->kind==preset::channel ? ko("트랙 설정 적용") : ko("적용"));
        if (applySlot!=slotWasVisible || selectingSlot!=sourceWasVisible) {
            slotWasVisible=applySlot;
            sourceWasVisible=selectingSlot;
            resized();
        }
    }
    bool slotWasVisible=false, sourceWasVisible=false;
    void timerCallback() override {updateTarget();}

    void refreshList(File wanted={}) {
        if (wanted==File()) wanted=selectedDir();
        selecting=true;
        list.deselectAllRows();
        visible.clear();
        library.reload();
        auto groupBefore=category.getText();
        StringArray groups;
        for (auto& i : library.items) if (i.group.isNotEmpty()) groups.addIfNotAlreadyThere(i.group);
        groups.sortNatural();
        category.clear(dontSendNotification);
        category.addItem(ko("전체 분류"),1);
        category.addItemList(groups,2);
        category.setSelectedId(jmax(1,groups.indexOf(groupBefore)+2),dontSendNotification);
        selecting=false;
        refilter(wanted);
    }

    void refilter(File wanted={}) {
        if (wanted==File()) wanted=selectedDir();
        selecting=true;
        const auto query=search.getText().trim();
        const auto categoryName=category.getSelectedId()>1 ? category.getText() : String();
        int choice=0;
        visible.clear();
        for (int i=0;i<(int)library.items.size();++i) {
            const auto& item=library.items[(size_t)i];
            if (sameInstrument.getToggleState()&&!matchesInstrument(item))continue;
            if (!item.matches(query,filter.getSelectedId()-1,categoryName,archived.getToggleState())) continue;
            if (item.dir==wanted) choice=(int)visible.size();
            visible.push_back(i);
        }
        list.updateContent();
        list.setVisible(!visible.empty());
        if (visible.empty()) list.deselectAllRows();
        else {list.selectRow(choice);list.scrollToEnsureRowIsOnscreen(choice);}
        selecting=false;
        showDetails();
    }

    void showDetails() {
        preview.reset();
        tell({});
        auto* item=current();
        if (item) {
            Track stored;
            if (auto status=preset::loadTrack(item->data(),item->kind,stored); status.failed())
                summary.setText(status.getErrorMessage(),false);
            else {
                auto lines=preset::details(stored,item->kind);
                if (item->parameters.isNotEmpty()) lines.add("\n"+item->parameters);
                if (item->kind==preset::channel) lines.add(ko("파트, 이름, 색상, Automation 유지"));
                if (item->kind==preset::chain) lines.add(ko("기존 Insert 전체 교체"));
                if (item->kind==preset::slot) lines.add(ko("아래에서 추가 또는 교체 선택"));
                if (item->archived) lines.add(ko("복원 후 적용할 수 있습니다."));
                summary.setText(lines.joinIntoString("\n"),false);
                preview=std::make_unique<Track>(std::move(stored));
            }
        } else summary.setText({},false);
        summary.setCaretPosition(0);
        buttons();
        repaint();
    }

    void selectedRowsChanged(int) override {if(!selecting)showDetails();}
    void returnKeyPressed(int row) override {if (row==list.getSelectedRow()) load();}
    void listBoxItemDoubleClicked(int row,const MouseEvent&) override {if (row==list.getSelectedRow()) load();}
    void paintListBoxItem(int row,Graphics& g,int w,int h,bool selected) override {
        using namespace studio_ui;
        const auto* item=at(row);
        if (!item) return;
        g.fillAll(selected?selection:(row%2?panel:bg));
        const auto tint=trackColour(item->kind-1);
        g.setColour(tint);
        g.fillRect(0,3,3,h-6);
        g.setFont(FontOptions(13.f));
        g.drawText(preset::kindName(item->kind),w-101,4,91,19,Justification::centredRight,true);
        g.setColour(ink);g.setFont(FontOptions(16.f,Font::bold));
        g.drawText(item->title,12,3,w-114,20,Justification::centredLeft,true);
        g.setColour(keyWhite);g.setFont(FontOptions(13.f));
        auto label=(item->group.isEmpty()?String():item->group+ko("  ·  "))+item->summary;
        g.drawText(label,12,24,w-24,19,Justification::centredLeft,true);
    }

    void saveCurrent() {
        updateTarget();
        if (!save.isEnabled()) {tell(ko("저장할 대상과 트랙 상태를 확인하세요."),true);return;}
        studio.finishAutomation();
        studio.audio.captureStates(studio.project);
        Track stored;
        int kind=saveKind.getSelectedId();
        auto result=preset::capture(studio.project,trackNumber(),kind,sourceSlot.getSelectedId()-1,stored);
        if (result.failed()) {tell(result.getErrorMessage(),true);return;}
        auto title=name.getText().trim();
        if (title.isEmpty()) {
            title=(kind==preset::voice || kind==preset::slot) ? preset::describe(stored,kind) : targetName+" "+preset::kindName(kind);
            auto base=preset::clean(title,69);
            title=base;
            for(int n=2;std::any_of(library.items.begin(),library.items.end(),[&](const auto& i){return i.title==title;});++n)
                title=base+" "+String(n);
        }
        AudioProcessor* proc=nullptr;
        if (kind==preset::slot) proc=studio.audio.effect(rackRow(),sourceSlot.getSelectedId()-1);
        else if(kind==preset::voice && (stored.instrument=="vst3" || stored.instrument=="sana" || stored.instrument=="fami"))
            proc=studio.audio.processor(trackNumber());
        put(stored,kind,title,group.getText(),preset::parameterPreview(proc));
    }

    void put(const Track& stored,int kind,String title,String categoryName,String parameters={}) {
        File created;
        if (auto status=library.add(stored,kind,title,categoryName,created,parameters); status.failed()) {
            tell(status.getErrorMessage(),true);return;
        }
        name.setText({},false);
        search.setText({},false);
        archived.setToggleState(false,dontSendNotification);
        filter.setSelectedId(1,dontSendNotification);
        sameInstrument.setToggleState(false,dontSendNotification);
        category.setSelectedId(1,dontSendNotification);
        refreshList(created);
        tell(ko("새 프리셋 저장됨  ·  ")+title);
    }

    void remember(int slot) {
        const auto previous=targetKey;
        updateTarget();
        if (previous!=targetKey || !storeAB[slot].isEnabled()) return;
        studio.finishAutomation();
        studio.audio.captureStates(studio.project);
        preset::VoiceCompare next;
        auto result=next.store(studio.project,trackNumber());
        if (result.failed()) {tell(result.getErrorMessage(),true);return;}
        snapshots[slot]=std::move(next);
        String description=preset::voiceName(snapshots[slot]->patch)+ko("  ·  Layer ")
            +String((int)snapshots[slot]->patch.layers.size())+ko("  ·  내장 FX");
        recallAB[slot].setTooltip(description);
        buttons();
        tell(String(slot?"B":"A")+ko("에 담음    ")+description+ko("    트랙을 바꾸거나 창을 닫으면 초기화"));
    }
    void audition(int slot) {
        const auto previous=targetKey;
        updateTarget();
        const bool layers=slot<0;
        if (previous!=targetKey || !(layers?layersOnly:recallAB[slot]).isEnabled()) return;
        studio.finishAutomation();
        studio.pollEdits25();
        studio.audio.captureStates(studio.project);
        auto candidate=studio.project;
        auto result=layers ? preset::replaceLayers(candidate,trackNumber(),*preview,current()->kind)
                           : snapshots[slot]->recall(candidate,trackNumber());
        if (result.failed()) {tell(result.getErrorMessage(),true);return;}
        const auto& before=*studio.track();
        const auto& after=candidate.tracks[(size_t)trackNumber()];
        if (before.layers==after.layers && (layers || (before.instrument==after.instrument &&
            before.drumPads==after.drumPads && before.pluginXml==after.pluginXml && before.pluginState==after.pluginState && before.gmProgram==after.gmProgram &&
            before.sampleSwitch==after.sampleSwitch && before.samplePatch==after.samplePatch && before.tone==after.tone &&
            before.velocityCurve25==after.velocityCurve25 &&
            mix18::StripFx::read(before)==mix18::StripFx::read(after)))) {
            tell(ko("현재 설정과 같습니다."));return;
        }
        commit(std::move(candidate),layers ? ko("Layer만  ·  ")+current()->title
                                           : String(slot?"B":"A")+ko("  ·  ")+preset::voiceName(after));
    }

    void load() {
        const auto previous=targetKey;
        const auto previousRack=slotKey;
        updateTarget();
        if (previous!=targetKey || previousRack!=slotKey) {tell(ko("대상이 바뀌었습니다. 적용할 트랙과 슬롯을 확인하세요."),true);return;}
        if (!apply.isEnabled() || !preview || !current()) return;
        auto stored=*preview;
        if (auto r=preset::localise(stored,studio.audio.plugins);r.failed()) {tell(r.getErrorMessage(),true);return;}
        studio.finishAutomation();
        studio.pollEdits25();
        studio.audio.captureStates(studio.project);
        auto candidate=studio.project;
        const auto kind=current()->kind;
        int index=destinationSlot.getSelectedId()==99 ? (int)rack().size() : destinationSlot.getSelectedId()-1;
        auto result=preset::merge(candidate,trackNumber(),stored,kind,index);
        if (result.failed()) {tell(result.getErrorMessage(),true);return;}
        commit(std::move(candidate),current()->title);
    }

    void commit(Project&& candidate,String title) {
        candidate.validateSidechains();
        const auto error=studio.audio.setProject(candidate,true);
        if (error.isNotEmpty()) {
            studio.audio.setProject(studio.project,true);
            tell(ko("적용 취소  ·  ")+error.upToFirstOccurrenceOf("\n",false,false),true);
            return;
        }
        studio.checkpoint();
        studio.project=std::move(candidate);
        studio.changed(true);
        // Only the windows of plug-ins that were replaced have to go.
        studio.settleWatches();studio.pruneInstrumentViews();
        updateTarget(true);
        tell(ko("적용됨  ·  ")+title+ko("     Cmd/Ctrl+Z로 실행 취소"));
        studio.showStatus(notice);
    }

    void editName() {
        if (!current()) return;
        auto item=*current();
        auto* alert=new AlertWindow(ko("프리셋 정보 편집"),{},MessageBoxIconType::NoIcon,this);
        alert->addTextEditor("name",item.title,ko("이름"));
        alert->addTextEditor("group",item.group,ko("분류"));
        alert->addButton(ko("저장"),1,KeyPress(KeyPress::returnKey));
        alert->addButton(ko("취소"),0,KeyPress(KeyPress::escapeKey));
        alert->enterModalState(true,ModalCallbackFunction::create([safe=Component::SafePointer<PresetLibrary>(this),alert,item](int code){
            if (code!=1 || !safe) return;
            const auto result=safe->library.change(item,alert->getTextEditorContents("name"),alert->getTextEditorContents("group"),item.archived);
            if (result.failed()) {safe->tell(result.getErrorMessage(),true);return;}
            safe->search.setText({},false);
            safe->category.setSelectedId(1,dontSendNotification);
            safe->refreshList(item.dir);
            safe->tell(ko("프리셋 정보 변경됨"));
        }),true);
    }
    void moveToArchive() {
        if (!current()) return;
        const auto item=*current();
        auto status=library.change(item,item.title,item.group,!item.archived);
        if (status.failed()) {tell(status.getErrorMessage(),true);return;}
        refreshList();
        tell(item.archived ? ko("복원됨  ·  ")+item.title : ko("보관됨  ·  ‘보관함’에서 복원할 수 있습니다."));
    }
    void importFile() {
        chooser=std::make_unique<FileChooser>(ko("트랙 프리셋 가져오기"),File::getSpecialLocation(File::userDocumentsDirectory),"*.hwtrack");
        chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles,
            [safe=Component::SafePointer<PresetLibrary>(this)](const FileChooser& dialog){
                if (!safe) return;
                auto file=dialog.getResult();
                if (file==File()) return;
                Track old;
                auto result=preset::loadTrack(file,preset::channel,old);
                if (result.failed()) {safe->tell(result.getErrorMessage(),true);return;}
                Project source;source.tracks.push_back(std::move(old));
                Track stored;
                result=preset::capture(source,0,preset::channel,-1,stored);
                if (result.failed()) {safe->tell(result.getErrorMessage(),true);return;}
                safe->put(stored,preset::channel,file.getFileNameWithoutExtension(),ko("가져온 트랙"));
            });
    }
public:
    PresetLibrary(Studio& owner,bool openMaster,bool openSound)
        :studio(owner),library(owner.studioData("Presets")) {
        using namespace studio_ui;
        setWantsKeyboardFocus(true);
        for (auto* c: std::initializer_list<Component*>{&target,&saveKind,&sourceSlot,&filter,&category,&destinationSlot,
            &curve,&listenTrack,&listenPreset,&sameInstrument,&search,&name,&group,&summary,&save,&apply,&refresh,&change,&archive,&importTrack,&archived,&list}) addAndMakeVisible(c);
        for (auto* box : {&target,&saveKind,&sourceSlot,&filter,&category,&destinationSlot}) box->setScrollWheelEnabled(false);
        for (auto* entry : {&search,&name,&group,&summary}) {
            entry->setFont(FontOptions(15.f));entry->setJustification(Justification::centredLeft);entry->setIndents(4,0);
        }
        target.addItem(ko("선택 트랙"),1);
        target.addItem("Master",2);
        busNumber=owner.mixerBus();
        if(busNumber>=0)target.addItem(busOut::name(owner.project,busNumber),3);
        target.setSelectedId(openMaster?2:busNumber>=0?3:1,dontSendNotification);
        target.setTitle(ko("저장 및 적용 대상"));
        target.onChange=[this]{updateTarget(true);};
        sourceSlot.setTextWhenNothingSelected(ko("슬롯 없음"));
        sourceSlot.setTitle(ko("저장할 Insert 슬롯"));
        destinationSlot.setTitle(ko("적용할 Insert 슬롯"));
        destinationSlot.setTextWhenNothingSelected(ko("교체할 슬롯 선택"));
        saveKind.setTitle(ko("저장할 설정"));
        saveKind.onChange=destinationSlot.onChange=sourceSlot.onChange=[this]{buttons();repaint();};
        search.setTextToShowWhenEmpty(ko("이름, 악기, FX 검색"),keyWhite);
        search.setTitle(ko("프리셋 검색"));
        search.onTextChange=[this]{refilter();};
        search.onReturnKey=[this]{list.grabKeyboardFocus();};
        search.onEscapeKey=[this]{search.clear();};
        name.setTextToShowWhenEmpty(ko("이름 · 비우면 자동 지정"),keyWhite);
        name.setTitle(ko("새 프리셋 이름"));
        name.setInputRestrictions(80);
        group.setTextToShowWhenEmpty(ko("분류"),keyWhite);
        group.setTitle(ko("새 프리셋 분류"));
        group.setInputRestrictions(40);
        name.onReturnKey=group.onReturnKey=[this]{saveCurrent();};
        summary.setMultiLine(true,true);
        summary.setReadOnly(true);
        summary.setCaretVisible(false);
        summary.setJustification(Justification::topLeft);
        summary.setColour(TextEditor::backgroundColourId,panel);
        summary.setColour(TextEditor::outlineColourId,panel);
        summary.setIndents(9,6);
        summary.setLineSpacing(1.3f);
        summary.setTitle(ko("저장된 설정 미리보기"));
        for(int i=0;i<=preset::soundFx;++i)filter.addItem(preset::kindName(i),i+1);
        filter.setSelectedId(1,dontSendNotification);
        filter.setTitle(ko("종류로 검색"));category.setTitle(ko("분류로 검색"));
        filter.onChange=category.onChange=[this]{refilter();};
        sound25::setupCurve(curve);
        curve.onDragStart=[this]{
            dragging25=true;dragId25=studio.track()?studio.track()->id:String();
            if(curve.isEnabled()&&!mixerOnly()&&studio.track())studio.checkpoint();
        };
        curve.onDragEnd=[this]{dragging25=false;updateTarget(true);};
        curve.onValueChange=[this]{
            auto* t=studio.track();
            if(!t||mixerOnly()||!idle()||t->instrument=="audio"||t->frozenFile.isNotEmpty()||
               targetKey!="track-"+t->id||(dragging25&&dragId25!=t->id))return;
            if(!dragging25)studio.checkpoint();
            t->velocityCurve25=(float)curve.getValue();studio.mixerChanged();repaint();
        };
        sameInstrument.setComponentID("presetSame25");
        sameInstrument.setButtonText(ko("같은 악기"));
        sameInstrument.onClick=[this]{refilter();};
        listenTrack.setComponentID("listenTrack25");listenPreset.setComponentID("listenPreset25");
        listenTrack.setButtonText(ko("현재 듣기"));listenPreset.setButtonText(ko("선택 듣기"));
        for(auto* b:{&listenTrack,&listenPreset})
            b->setTooltip(ko("적용하지 않고 기본 악기 한 음 듣기 · 입력 Velocity 96\nLayer와 FX는 제외합니다. 외부 VST3는 적용 후 들을 수 있습니다."));
        listenTrack.onClick=[this]{checkSound(false);};
        listenPreset.onClick=[this]{checkSound(true);};
        archived.setComponentID("presetArchive25");
        archived.setButtonText(ko("보관함"));
        archived.onClick=[this]{refilter();};
        refresh.setButtonText(ko("새로고침"));
        refresh.onClick=[this]{refreshList();};
        change.setButtonText(ko("정보 편집"));change.onClick=[this]{editName();};
        archive.onClick=[this]{moveToArchive();};
        importTrack.setButtonText(ko("가져오기…"));
        importTrack.setTooltip(ko("기존 .hwtrack 프리셋을 라이브러리에 복사합니다."));
        importTrack.onClick=[this]{importFile();};
        for(int i=0;i<2;++i) {
            const String letter=i?"B":"A";
            addAndMakeVisible(storeAB[i]);
            addAndMakeVisible(recallAB[i]);
            storeAB[i].setComponentID("presetSave"+letter);
            recallAB[i].setComponentID("presetLoad"+letter);
            storeAB[i].setButtonText(letter+ko(" 담기"));
            recallAB[i].setButtonText(letter+ko(" 적용"));
            storeAB[i].setTooltip(ko("현재 악기, Layer와 내장 FX를 임시로 저장합니다.\n트랙을 바꾸거나 창을 닫으면 초기화됩니다."));
            storeAB[i].onClick=[this,i]{remember(i);};
            recallAB[i].onClick=[this,i]{audition(i);};
            recallAB[i].setColour(TextButton::textColourOffId,accent);
        }
        addAndMakeVisible(play);addAndMakeVisible(layersOnly);
        play.setComponentID("presetPlay");
        play.onClick=[this]{if(idle())studio.togglePlayback();buttons();};
        layersOnly.setComponentID("presetLayers");
        layersOnly.setButtonText(ko("Layer만 적용"));
        layersOnly.setTooltip(ko("선택한 프리셋의 Layer로 교체합니다.\n현재 기본 악기와 FX는 유지합니다."));
        layersOnly.onClick=[this]{audition(-1);};
        apply.onClick=[this]{load();};
        apply.setColour(TextButton::buttonColourId,accent);apply.setColour(TextButton::textColourOffId,bg);
        save.setButtonText(ko("저장"));save.onClick=[this]{saveCurrent();};
        save.setTooltip(ko("새 프리셋으로 저장\n이름이 같아도 기존 설정을 유지합니다."));
        list.setModel(this);
        list.setMultipleSelectionEnabled(false);
        list.setClickingTogglesRowSelection(false);
        list.setRowHeight(46);
        list.setOutlineThickness(0);
        setSize(908,600);
        updateTarget(true);
        if(openSound&&!openMaster){
            saveKind.setSelectedId(preset::soundFx,dontSendNotification);
            filter.setSelectedId(preset::soundFx+1,dontSendNotification);
        }
        refreshList();
        startTimerHz(4);
    }
    ~PresetLibrary() override {stopTimer();list.setModel(nullptr);}
    bool keyPressed(const KeyPress& key) override {
        if (!key.getModifiers().isAnyModifierKeyDown() && !dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent())) {
            if (key.getKeyCode()==KeyPress::spaceKey && idle()) {studio.togglePlayback();buttons();return true;}
            if (key.getKeyCode()=='A' || key.getKeyCode()=='B') {
                int index=key.getKeyCode()=='B'?1:0;
                if (recallAB[index].isEnabled()){audition(index);return true;}
            }
        }
        if(!key.getModifiers().isCommandDown()) return false;
        const int k=key.getKeyCode();
        if(k=='F'){search.grabKeyboardFocus();search.selectAll();return true;}
        if(k=='Z' && !dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent()) && idle()){
            if(key.getModifiers().isShiftDown()) studio.redo();else studio.undo();
            updateTarget(true);tell({});return true;
        }
        return false;
    }
    void resized() override {
        const int w=getWidth(),h=getHeight(),split=w*55/100;
        target.setBounds(14,12,133,30);
        curve.setBounds(w-394,12,160,30);
        listenTrack.setBounds(w-204,189,91,28);
        listenPreset.setBounds(w-106,189,91,28);
        importTrack.setBounds(w-224,12,104,30);
        refresh.setBounds(w-112,12,98,30);
        auto top=Rectangle<int>(14,54,w-28,32);
        saveKind.setBounds(top.removeFromLeft(116));top.removeFromLeft(7);
        if (sourceWasVisible){sourceSlot.setBounds(top.removeFromLeft(jlimit(106,185,w/5)));top.removeFromLeft(7);}
        save.setBounds(top.removeFromRight(78));top.removeFromRight(7);
        group.setBounds(top.removeFromRight(jlimit(96,160,w/6)));top.removeFromRight(7);
        name.setBounds(top);
        auto row=Rectangle<int>(100,98,w-114,30);
        for(int i=0;i<2;++i){
            storeAB[i].setBounds(row.removeFromLeft(72));row.removeFromLeft(5);
            recallAB[i].setBounds(row.removeFromLeft(72));row.removeFromLeft(14);
        }
        play.setBounds(row.removeFromLeft(83));
        layersOnly.setBounds(row.removeFromRight(114));
        auto tools=Rectangle<int>(14,150,w-28,31);
        archived.setBounds(tools.removeFromRight(80));tools.removeFromRight(3);
        sameInstrument.setBounds(tools.removeFromRight(104));tools.removeFromRight(5);
        category.setBounds(tools.removeFromRight(jlimit(130,178,w/5)));tools.removeFromRight(7);
        filter.setBounds(tools.removeFromRight(128));tools.removeFromRight(7);
        search.setBounds(tools);
        list.setBounds(14,219,split-21,h-277);
        auto bottom=Rectangle<int>(split+13,h-92,w-split-27,34);
        apply.setBounds(bottom.removeFromRight(129));bottom.removeFromRight(7);
        destinationSlot.setBounds(bottom);
        change.setBounds(split+13,h-130,104,30);
        archive.setBounds(split+124,h-130,80,30);
        summary.setBounds(split+13,246,w-split-27,h-387);
    }
    void paint(Graphics& g) override {
        using namespace studio_ui;
        g.fillAll(bg);
        auto label=[&](String text,int x,int y,int w,Colour color=ink,float size=15.f,bool bold=false){
            g.setColour(color);g.setFont(FontOptions(size,bold?Font::bold:Font::plain));
            g.drawText(text,x,y,jmax(0,w),25,Justification::centredLeft,true);
        };
        const int w=getWidth(),h=getHeight(),split=w*55/100;
        label(targetName,157,14,w-638,accent,17.f,true);
        label("Curve",w-478,14,50,curve.isEnabled()?ink:muted,14.f);
        sound25::drawCurve(g,{w-431,13,34,28},(float)curve.getValue());
        g.setColour(line);
        g.drawHorizontalLine(139,14.f,(float)w-14);
        label(ko("음색 비교"),14,100,82,accent,15.f,true);
        g.setColour(line);
        g.drawHorizontalLine(h-43,14.f,(float)w-14);
        g.drawVerticalLine(split,195.f,(float)h-55);
        label(ko("내 프리셋  ")+String(getNumRows()),14,190,split-26,accent,15.f,true);
        label(ko("설정 미리보기"),split+13,190,w-split-220,accent,14.f,true);
        if (current()) label(current()->title,split+13,217,w-split-27,ink,16.f,true);
        if (visible.empty()) {
            label(library.items.empty()?ko("저장된 프리셋 없음"):ko("조건에 맞는 프리셋이 없습니다."),24,248,split-42,keyWhite);
        }
        String lineText=notice;
        if(lineText.isEmpty()){
            if(!idle())lineText=ko("녹음이나 내보내기가 끝나면 적용할 수 있습니다.");
            else if(!hasTrack())lineText=ko("Playlist에서 트랙을 선택하세요.");
            else if(!mixerOnly() && studio.track()->frozenFile.isNotEmpty())lineText=ko("악기나 트랙 전체를 적용하려면 Freeze를 먼저 해제하세요.");
            else if(current()&&current()->kind==preset::soundFx&&master())lineText=ko("Sound FX는 트랙을 선택해 적용하세요.");
            else if(current() && preset::usesInstrument(current()->kind) && mixerOnly())lineText=ko("Master와 Bus에는 Insert FX, FX Chain, EQ를 적용할 수 있습니다.");
            else if (current() && preview && current()->kind==preset::channel &&
                     (preview->instrument=="audio")!=(studio.track()->instrument=="audio")) lineText=ko("같은 종류의 트랙에만 적용할 수 있습니다.");
        }
        label(lineText,14,h-35,w-28,failed?warning:keyWhite,14.f);
    }
};

Component* makePresetLibrary(Studio& studio,bool master,bool sound) {return new PresetLibrary(studio,master,sound);}

bool verifyPresetLibrary09() {
    using namespace preset;
    const auto root=File::getSpecialLocation(File::tempDirectory).getChildFile("Hwaddoru-preset-test-"+Uuid().toString());
    if (root.exists() || root.createDirectory().failed()) return false;
    struct Remove {File dir; ~Remove(){dir.deleteRecursively();}} cleanup{root};
    Library library(root);
    Project p=emptyProject("sana");
    auto& source=p.tracks.front();
    source.name="Source";source.instrument="sana";source.gain=.43f;source.folder="Source folder";source.bus=2;
    source.parametricEq.bands[1].gain=3.f;
    source.delayMix=.32f;source.delayHighCutHz=3500;source.delayPingPong=true;source.delayBeats=1./3.;
    source.layers.emplace_back().instrument="sana";
    source.layers.front().transpose=-12;source.tone.texture=.25f;
    source.layers.front().velocityLow=44;source.layers.front().velocityHigh=112;
    source.layers.front().velocityCurve=38;source.layers.front().velocityFade=20;source.layers.front().delayMs=17;
    source.velocityCurve25=1.75f;
    source.pluginState=MemoryBlock("state",5).toBase64Encoding();
    source.automationClips.push_back({automation::level,0,2,false,{{0,0},{2,1}}});
    auto fx=[](String name,int id) {
        PluginDescription d;
        d.pluginFormatName="VST3";d.name=name;d.manufacturerName="Fixture";
        d.fileOrIdentifier=name+".vst3";d.uniqueId=id;
        d.isInstrument=false;
        EffectSlot f;f.xml=d.createXml()->toString();f.state=MemoryBlock("fx",2).toBase64Encoding();return f;
    };
    const auto a=fx("First",11),b=fx("Second",22);
    source.inserts={a,b};
    source.fxBindings.push_back({a.uid,"gain","Gain",0,.45f});
    source.colourFx.chorusMix=.31f;source.reverb.preDelayMs=32;source.stereo.monoBelowHz=144;
    {
        VoiceCompare stateA,stateB;
        if(stateA.store(p,0).failed() || stateB.store(p,-1).wasOk())return false;
        Project comparison=p;
        auto& t=comparison.tracks.front();
        t.instrument="gm";t.pluginState.clear();t.gmProgram=32;t.gain=.77f;t.bus=1;t.pan=.24f;
        t.layers.clear();t.tone.texture=.48f;t.delayMix=.05f;t.stereo.monoBelowHz=77;t.midiChannel=10;
        t.clips.emplace_back().name="Keep";
        const auto baseline=t;
        if(stateB.store(comparison,0).failed() || replaceLayers(comparison,0,stateA.patch,voice).failed()
            || t.layers!=source.layers || t.tone!=baseline.tone || t.instrument!="gm" || t.gmProgram!=32
            || mix18::Channel::read(t)!=mix18::Channel::read(baseline))return false;
        if(stateA.recall(comparison,0).failed() || t.layers!=source.layers || t.tone!=source.tone
            || t.instrument!="sana" || t.pluginState!=source.pluginState || mix18::StripFx::read(t)!=stateA.effects
            || t.gain!=baseline.gain || t.pan!=baseline.pan || t.bus!=baseline.bus || t.midiChannel!=10
            || t.clips!=baseline.clips || t.fxBindings!=baseline.fxBindings || t.automationClips!=baseline.automationClips
            || t.inserts.size()!=2 || t.inserts.front().uid!=a.uid || t.inserts.back().uid!=b.uid)return false;
        if(stateB.recall(comparison,0).failed() || t.instrument!="gm" || !t.layers.empty() || t.gmProgram!=32
            || t.midiChannel!=10 || mix18::Channel::read(t)!=mix18::Channel::read(baseline))return false;
        t.frozenFile="keep.wav";
        if(stateA.recall(comparison,0).wasOk() || replaceLayers(comparison,0,stateA.patch,voice).wasOk()
            || t.instrument!="gm" || !t.layers.empty())return false;
    }
    {
        Track fx,restored;
        Project test=emptyProject("audio");
        auto& destination=test.tracks.front();destination.instrument="audio";destination.gain=.52f;
        destination.delayMix=.6f;destination.inserts={a};destination.automationClips=source.automationClips;
        File f;
        if(capture(p,-1,soundFx,-1,fx).wasOk()||capture(p,0,soundFx,-1,fx).failed()||
           library.add(fx,soundFx,"FX snapshot","FX",f).failed()||
           loadTrack(f.getChildFile("settings.hwtrack"),soundFx,restored).failed()||
           merge(test,-1,restored,soundFx,-1).wasOk()||merge(test,0,restored,soundFx,-1).failed()||
           destination.colourFx!=source.colourFx||destination.stereo!=source.stereo||destination.reverb!=source.reverb||
           destination.gain!=.52f||destination.delayMix!=.6f||destination.instrument!="audio"||
           destination.inserts.size()!=1||destination.automationClips!=source.automationClips)return false;
        // Isolated fixture, the rest of the suite enumerates its own records.
        if(!f.deleteRecursively())return false;
    }
    Track entire,one,effects,sound,eq;
    if (capture(p,0,channel,0,entire).failed() || capture(p,0,slot,1,one).failed() ||
        capture(p,0,chain,-1,effects).failed() || capture(p,0,voice,-1,sound).failed() ||
        capture(p,0,equalizer,-1,eq).failed() || capture(p,-1,voice,0,eq).wasOk() ||
        capture(p,0,slot,2,eq).wasOk() || capture(p,-1,chain,0,eq).wasOk()) return false;
    if (sound.velocityCurve25!=source.velocityCurve25||sound.layers!=source.layers||sound.tone!=source.tone||entire.layers!=source.layers)return false;
    if (entire.id==source.id || !entire.clips.empty() || !entire.fxBindings.empty() ||
        !entire.automationClips.empty() || entire.folder.isNotEmpty() || !sound.inserts.empty() ||
        sound.pluginState!=source.pluginState || one.inserts.size()!=1 || effects.inserts.size()!=2) return false;
    File first,second;
    if (library.add(entire,channel,ko("하늘"),"Keys",first).failed() ||
        library.add(entire,channel,ko("하늘"),"Keys",second).failed() || first==second) return false;
    library.reload();
    if (library.items.size()!=2) return false;
    const auto before=library.items.front();
    if (!before.matches("SaNa First",channel,"Keys",false) || before.matches("Sana",slot,"Keys",false)) return false;
    if (library.change(before,"Renamed","Test",true).failed() || library.change(before,"Stale","Test",false).wasOk()) return false;
    Item archived;
    if (!readInfo(before.dir,archived) || !archived.matches("renamed",0,"",true)
        || library.change(archived,"Renamed","Test",false).failed()) return false;
    Track loaded;
    if (loadTrack(before.data(),channel,loaded).failed() || loaded.inserts.size()!=2 ||
        loaded.velocityCurve25!=source.velocityCurve25 || loaded.parametricEq!=source.parametricEq || loaded.pluginState!=source.pluginState) return false;
    Project target=emptyProject();
    auto& dest=target.tracks.front();
    dest.name="Destination";
    dest.folder="A";
    dest.solo=true;
    dest.inserts={a,a};dest.inserts[1].uid=Uuid().toString();
    dest.automationClips=source.automationClips;
    dest.fxBindings=source.fxBindings;
    const auto old=dest;
    if (merge(target,0,sound,voice,-1).failed() || dest.gain!=old.gain || dest.inserts.size()!=2 ||
        dest.delayPingPong || dest.delayHighCutHz!=0 || dest.delayMix!=0 ||
        dest.layers!=source.layers || dest.tone!=source.tone || dest.instrument!="sana" || dest.pluginState!=source.pluginState) return false;
    if (merge(target,0,loaded,channel,-1).failed() || dest.name!=old.name || dest.folder!=old.folder ||
        !dest.delayPingPong || dest.delayHighCutHz!=3500 || std::abs(dest.delayBeats-1./3.)>1.e-8 ||
        dest.layers!=source.layers || dest.tone!=source.tone || !dest.solo || dest.id!=old.id || dest.clips!=old.clips || dest.fxBindings!=old.fxBindings ||
        dest.automationClips!=old.automationClips || dest.inserts[0].uid!=old.inserts[0].uid ||
        dest.inserts[1].uid==old.inserts[1].uid || dest.inserts[1].uid==loaded.inserts[1].uid ||
        dest.gain!=source.gain || dest.bus!=source.bus) return false;
    if (merge(target,-1,eq,equalizer,-1).failed() || target.masterEq!=source.parametricEq ||
        merge(target,-1,effects,chain,-1).failed() || target.master.inserts.size()!=2 ||
        merge(target,-1,one,slot,2).failed() || target.master.inserts.size()!=3 ||
        target.master.inserts.back().xml!=b.xml || merge(target,-1,one,slot,4).wasOk()) return false;
    if (merge(target,-1,sound,voice,-1).wasOk()) return false;
    Track invalid=sound;
    invalid.pluginState="99999999.A";
    if (merge(target,0,invalid,voice,-1).wasOk() || library.add(invalid,voice,"bad","",second).wasOk()) return false;
    dest.instrument="audio";
    if (merge(target,0,sound,voice,-1).wasOk() || merge(target,0,one,slot,0).failed()) return false;
    KnownPluginList empty;
    if (localise(loaded,empty).wasOk()) return false;
    {
        // A kit with its own outputs. Each use makes channels of its own.
        Project kits;kits.tracks.resize(2);
        auto& kit=kits.tracks[0];kit.instrument="drumsampler";kits.tracks[1].instrument="gm";
        kit.channels.push_back(drumOut::make("Kick",Colours::red));kit.channels[0].gain=.6f;kit.channels[0].inserts={a};
        kit.drumPads[36].file=root.getChildFile("a.wav").getFullPathName();kit.drumPads[36].output=kit.channels[0].id;
        kits.tracks[1].groove.swing=40;
        Track saved,sounds;
        if(capture(kits,0,channel,-1,saved).failed()||capture(kits,0,voice,-1,sounds).failed()||
           saved.channels.size()!=1||saved.channels[0].id==kit.channels[0].id||saved.drumPads[36].output!=saved.channels[0].id||
           saved.channels[0].inserts[0].uid==a.uid)return false;
        if(merge(kits,1,saved,channel,-1).failed())return false;
        const auto& made=kits.tracks[1];
        if(made.channels.size()!=1||made.channels[0].id==saved.channels[0].id||made.channels[0].gain!=.6f||
           made.drumPads.at(36).output!=made.channels[0].id||made.groove.swing!=40)return false;
        if(merge(kits,0,sounds,voice,-1).failed()||kit.drumPads[36].output!=kit.channels[0].id)return false;
        if(merge(kits,1,sounds,voice,-1).failed()||made.drumPads.at(36).output.isNotEmpty())return false;
        saved.channels[0].inserts[0].xml="broken";
        if(merge(kits,1,saved,channel,-1).wasOk())return false;
    }
    return first.isDirectory() && second.isDirectory() && library.items.size()==2;
}

} // namespace hw
