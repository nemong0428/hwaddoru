#include "Audio.h"
#include "Isolated22.h"
#include "SetupScan.h"
#include "PluginDiagnostics.h"
#include "SampleLibrary.h"
#include <deque>
namespace hw {
using namespace juce;

namespace {
// Only negotiate layouts on a new, inactive instance. VST3 queries while
// active may return true even for layouts the underlying plug-in rejects.
bool selectInsertLayout(RackEntry& entry, bool requested) {
    auto& p = *entry.plugin;
    auto stereo = p.getBusesLayout();
    if (stereo.inputBuses.isEmpty() || stereo.outputBuses.isEmpty())
        return false;
    for (auto& bus : stereo.inputBuses) bus = AudioChannelSet::disabled();
    for (auto& bus : stereo.outputBuses) bus = AudioChannelSet::disabled();
    stereo.inputBuses.set(0, AudioChannelSet::stereo());
    stereo.outputBuses.set(0, AudioChannelSet::stereo());
    entry.sidechainChannels = requested ? -1 : 0;
    entry.sidechainSupported = false;
    if (stereo.inputBuses.size() > 1) {
        // The first auxiliary input receives the common track key. Leave
        // every other auxiliary input and all auxiliary outputs disconnected.
        auto keyed = stereo;
        for (auto layout : {AudioChannelSet::stereo(), AudioChannelSet::mono()}) {
            keyed.inputBuses.set(1, layout);
            if (!requested) {
                if (!p.checkBusesLayoutSupported(keyed)) continue;
                entry.sidechainSupported = true;
                break;
            }
            if (p.setBusesLayout(keyed) && p.getBusesLayout() == keyed) {
                entry.sidechainSupported = true;
                entry.sidechainChannels = layout.size();
                return true;
            }
        }
    }
    // Preserve the normal stereo path for a project from a machine with
    // a different version of the plug-in. The mixer flags this as unavailable.
    return p.setBusesLayout(stereo) && p.getBusesLayout() == stereo;
}

bool validInsertChannels(const AudioProcessor& p, int keyChannels) {
    return p.getMainBusNumInputChannels() == 2 && p.getMainBusNumOutputChannels() == 2 &&
           p.getTotalNumInputChannels() == 2 + keyChannels && p.getTotalNumOutputChannels() == 2 &&
           (keyChannels == 0 || p.getChannelCountOfBus(true, 1) == keyChannels);
}
} // namespace

void prepareInsertScratch(RackEntry& entry, int maximumBlock) {
    if (entry.sidechainChannels > 0)
        entry.sidechainScratch = std::make_shared<AudioBuffer<float>>(entry.sidechainChannels, maximumBlock);
    else
        entry.sidechainScratch.reset();
}

void processInsert(RackEntry& entry, AudioBuffer<float>& main, const AudioBuffer<float>& key,
                   MidiBuffer& midi) {
    const int count = main.getNumSamples();
    const int channels = jmax(0, entry.sidechainChannels);
    if (!entry.healthy() || count <= 0 || main.getNumChannels() < 2 || channels > 2 ||
        !validInsertChannels(*entry.plugin, channels))
        return;

    // A four-pointer AudioBuffer view uses JUCE's fixed inline pointer array.
    // Keep the auxiliary data private even if a plug-in writes to its input.
    float* audio[4]{main.getWritePointer(0), main.getWritePointer(1)};
    if (channels > 0) {
        auto* scratch = entry.sidechainScratch.get();
        if (!scratch || scratch->getNumSamples() < count || scratch->getNumChannels() < channels)
            return;
        for (int ch = 0; ch < channels; ++ch)
            audio[2 + ch] = scratch->getWritePointer(ch);
        if (key.getNumSamples() < count || key.getNumChannels() == 0) {
            for (int ch = 0; ch < channels; ++ch)
                FloatVectorOperations::clear(audio[2 + ch], count);
        } else if (channels == 1 && key.getNumChannels() > 1) {
            FloatVectorOperations::copyWithMultiply(audio[2], key.getReadPointer(0), .5f, count);
            FloatVectorOperations::addWithMultiply(audio[2], key.getReadPointer(1), .5f, count);
        } else {
            for (int ch = 0; ch < channels; ++ch)
                FloatVectorOperations::copy(audio[2 + ch], key.getReadPointer(jmin(ch, key.getNumChannels() - 1)), count);
        }
    }
    AudioBuffer<float> view(audio, 2 + channels, count);
    guardedProcess(*entry.plugin,view,midi,*entry.failed,entry.meter25.get());
}

bool verifyInsertSidechain() {
    // Test the same bus selection and input packing used by a real insert,
    // including processors which only accept mono or reject their aux bus.
    struct Probe final : AudioPluginInstance {
        static BusesProperties buses(int width) {
            BusesProperties props;
            props.addBus(true, "Main", AudioChannelSet::stereo());
            if (width != 0)
                props.addBus(true, "Key", width == 1 ? AudioChannelSet::mono() : AudioChannelSet::stereo(), false);
            props.addBus(false, "Out", AudioChannelSet::stereo());
            return props;
        }
        explicit Probe(int width) : AudioPluginInstance(buses(width)), accepted(width) {}
        int accepted, calls = 0, fault = 0;
        float left = 0, right = 0;
        bool isBusesLayoutSupported(const BusesLayout& b) const override {
            const int aux = b.getNumChannels(true, 1);
            return b.getMainInputChannels() == 2 && b.getMainOutputChannels() == 2 &&
                   (aux == 0 || aux == accepted);
        }
        void processBlock(AudioBuffer<float>& b, MidiBuffer&) override {
            if (b.getNumChannels() != getTotalNumInputChannels()) return;
            ++calls;
            if(fault==1){b.setSample(0,0,std::numeric_limits<float>::quiet_NaN());return;}
            if(fault==2)throw 1;
            auto signal = getBusBuffer(b, true, 0);
            signal.applyGain(.5f);
            left = right = 0;
            if (b.getNumChannels() > 2) {
                auto aux = getBusBuffer(b, true, 1);
                left = aux.getSample(0, b.getNumSamples() - 1);
                right = aux.getSample(aux.getNumChannels() - 1, b.getNumSamples() - 1);
                aux.clear(); // Deliberately overwrite the supposedly read-only input.
            }
        }
        void prepareToPlay(double, int) override {}
        void releaseResources() override {}
        void fillInPluginDescription(PluginDescription&) const override {}
        const String getName() const override { return "Aux input probe"; }
        bool acceptsMidi() const override { return false; }
        bool producesMidi() const override { return false; }
        double getTailLengthSeconds() const override { return 0; }
        bool hasEditor() const override { return false; }
        AudioProcessorEditor* createEditor() override { return nullptr; }
        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram(int) override {}
        const String getProgramName(int) override { return {}; }
        void changeProgramName(int, const String&) override {}
        void getStateInformation(MemoryBlock&) override {}
        void setStateInformation(const void*, int) override {}
    };
    AudioBuffer<float> block(4, 117), key(2, 117), silence;
    MidiBuffer midi;
    key.clear();
    key.setSample(0, 116, .75f);
    key.setSample(1, 116, -.25f);
    for (int width : {2, 1, 0, -1}) {
        auto probe = std::make_shared<Probe>(width);
        RackEntry entry;
        entry.plugin = probe;
        if (!selectInsertLayout(entry, false) || entry.sidechainChannels != 0 ||
            entry.sidechainSupported != (width > 0)) return false;
        if (!selectInsertLayout(entry, true) || entry.sidechainChannels != (width > 0 ? width : -1) ||
            entry.sidechainSupported != (width > 0)) return false;
        prepareInsertScratch(entry, 512);
        block.clear();
        block.setSample(0, 116, .25f);
        block.setSample(2, 116, .875f);
        processInsert(entry, block, key, midi);
        if (probe->calls != 1 || probe->left != (width == 2 ? .75f : width == 1 ? .25f : 0.f) ||
            probe->right != (width == 2 ? -.25f : width == 1 ? .25f : 0.f) ||
            block.getSample(0, 116) != .125f || block.getSample(1, 116) != 0 ||
            block.getSample(2, 116) != .875f || key.getSample(0, 116) != .75f ||
            key.getSample(1, 116) != -.25f) return false;
        processInsert(entry, block, silence, midi);
        if (probe->calls != 2 || probe->left != 0 || probe->right != 0) return false;
        if (!selectInsertLayout(entry, false)) return false;
        prepareInsertScratch(entry, 512);
        processInsert(entry, block, key, midi);
        if (entry.sidechainScratch || probe->calls != 3 || probe->left != 0 || probe->right != 0)
            return false;
        probe->fault=width==1?1:2;
        processInsert(entry,block,key,midi);
        processInsert(entry,block,key,midi);
        if(entry.healthy()||probe->calls!=4||block.getSample(0,0)!=0)return false;
    }
    return true;
}

namespace {
bool samePlugin(const PluginDescription& a, const PluginDescription& b) {
    return a.pluginFormatName == b.pluginFormatName && a.isInstrument == b.isInstrument &&
           a.manufacturerName.equalsIgnoreCase(b.manufacturerName) &&
           ((a.uniqueId != 0 && a.uniqueId == b.uniqueId) ||
            (a.deprecatedUid != 0 && a.deprecatedUid == b.deprecatedUid && a.name == b.name));
}
}
std::vector<PluginDescription> pluginSources28(const PluginDescription& wanted, const KnownPluginList& registered,
                                               const FileSearchPath& folders) {
    std::vector<PluginDescription> sources;
    const auto& path = wanted.fileOrIdentifier;
    bool known = false;
    for (const auto& d : registered.getTypes()) {
        const bool here = d.fileOrIdentifier == path;
        known |= here;
        if (samePlugin(d, wanted)) sources.insert(here ? sources.begin() : sources.end(), d);
    }
    if (!sources.empty() && sources.front().fileOrIdentifier == path) return sources;
    // Do not touch a network path at all: on Windows even looking for the file signs in to the server.
    if (wanted.pluginFormatName != "VST3" || !File::isAbsolutePath(path) || path.contains("..") ||
        path.replaceCharacter('\\', '/').startsWith("//")) return sources;
    const File file(path);
    for (int i = 0; i < folders.getNumPaths() && !known; ++i) known = file.isAChildOf(folders[i]);
    if (known && file.exists()) sources.push_back(wanted);
    return sources;
}
bool verifyPluginSources28() {
    const auto root = File::getSpecialLocation(File::tempDirectory).getChildFile("hw-sources-" + Uuid().toString());
    const ScopeGuard cleanup{[&] { root.deleteRecursively(); }};
    const auto standard = root.getChildFile("VST3"), other = root.getChildFile("Downloads");
    auto describe = [](const File& f, int uid) {
        PluginDescription d;
        d.name = "Probe"; d.pluginFormatName = "VST3"; d.manufacturerName = "QA"; d.uniqueId = uid;
        d.fileOrIdentifier = f.getFullPathName();
        return d;
    };
    for (auto& folder : {standard, other})
        if (folder.getChildFile("Vendor/Probe.vst3").createDirectory().failed()) return false;
    const auto inside = describe(standard.getChildFile("Vendor/Probe.vst3"), 7);
    const auto outside = describe(other.getChildFile("Vendor/Probe.vst3"), 7);
    FileSearchPath folders;
    folders.add(standard);
    KnownPluginList list;
    auto paths = [&](const PluginDescription& wanted) {
        StringArray result;
        for (const auto& d : pluginSources28(wanted, list, folders)) result.add(d.fileOrIdentifier);
        return result;
    };
    auto via = [&](const String& path) { auto d = outside; d.fileOrIdentifier = path; return paths(d); };
    const auto in = inside.fileOrIdentifier, out = outside.fileOrIdentifier;
    // Nothing registered: only an existing file in a plug-in folder qualifies.
    if (paths(inside) != StringArray(in) || !paths(outside).isEmpty() ||
        !paths(describe(standard.getChildFile("Gone.vst3"), 7)).isEmpty() ||
        !via(standard.getFullPathName() + "/../Downloads/Vendor/Probe.vst3").isEmpty() ||
        !via("\\\\server\\share\\Probe.vst3").isEmpty() || !via("//server/share/Probe.vst3").isEmpty()) return false;
    // A registered copy replaces a path from another computer and comes before the stored one.
    list.addType(outside);
    if (paths(outside) != StringArray(out) || paths(inside) != StringArray(out, in) ||
        via("C:\\Program Files\\Common Files\\VST3\\Probe.vst3") != StringArray(out) ||
        via("\\\\server\\share\\Probe.vst3") != StringArray(out)) return false;
    // The exact registered file is preferred over another copy, and a file whose class ID changed stays usable.
    list.addType(inside);
    if (paths(outside) != StringArray(out, in) || paths(inside) != StringArray(in, out)) return false;
    list.clear();
    list.addType(describe(File(out), 8));
    if (paths(outside) != StringArray(out)) return false;
    auto synth = outside;
    synth.isInstrument = true;
    list.clear();
    list.addType(synth);
    return paths(inside) == StringArray(in);
}
bool AudioEngine::blockedPlugin(const String& text) const {
    if(!safePlugins)return false;
    PluginDescription d;
    const auto xml=parseXML(text);
    return !xml||!d.loadFromXml(*xml)||(!setup::bundledMonginst(d)&&!setup::bundledVial(d));
}
int64 AudioEngine::sources28() const {
    int64 sum=1;
    for(const auto& d:plugins.getTypes())
        sum+=(d.fileOrIdentifier+"|"+d.version+"|"+String(d.uniqueId)+"|"+String(d.lastFileModTime.toMilliseconds())).hashCode64();
    sum+=sampleSources21();
    return sum?sum:1; // 0 means that nothing is missing
}
std::unique_ptr<AudioPluginInstance> AudioEngine::instantiate(PluginDescription wanted, String &error) try {
    // Vial and Monginst come with the app and run in their own process, so safe
    // mode keeps them. The path is always ours, whatever the project says.
    if (setup::bundledMonginst(wanted)) {
        const auto local=setup::monginst();
        if(File(local.fileOrIdentifier).exists())
            return isolate22::open(local,sampleRate,maximumBlock,error);
    }
    if (setup::bundledVial(wanted)) {
        wanted.fileOrIdentifier=setup::bundledFolder().getChildFile("Vial.vst3").getFullPathName();
        return isolate22::open(wanted,sampleRate,maximumBlock,error);
    }
    if(safePlugins){error=String::fromUTF8("보호 모드 · 외부 플러그인 중지");return {};}
    auto create=[&](const PluginDescription& d){
        return d.pluginFormatName=="VST3"?isolate22::open(d,sampleRate,maximumBlock,error):
               formats.createPluginInstance(d,sampleRate,maximumBlock,error);
    };
    // Projects can arrive from another OS or from someone else. Resolve the type
    // locally, and never load a file just because the project names it.
    FileSearchPath folders;
    for(auto* format:formats.getFormats())
        if(format->getName()=="VST3")folders=format->getDefaultLocationsToSearch();
    folders.add(setup::privateFolder());folders.add(setup::bundledFolder());
    for (const auto &d : pluginSources28(wanted,plugins,folders))
        if (auto p = create(d)) {
            error.clear();
            return p;
        }
    if(error.isEmpty())error=wanted.name+String::fromUTF8(" · 로컬 VST3를 찾을 수 없습니다.");
    for (auto *format : formats.getFormats())
        if (format->getName() == wanted.pluginFormatName) {
            const auto files =
                format->searchPathsForPlugins(format->getDefaultLocationsToSearch(), true, false);
            const auto basename = wanted.fileOrIdentifier.replaceCharacter((juce_wchar)92, '/')
                                       .fromLastOccurrenceOf("/",false,false).upToLastOccurrenceOf(".",false,false);
            for (const auto &path : files) {
                if (format->getName() == "VST3" &&
                    !File(path).getFileNameWithoutExtension().equalsIgnoreCase(basename))
                    continue;
                OwnedArray<PluginDescription> types;
                if(format->getName()=="VST3"){
                    auto scanner=diagnostics::isolatedScanner();
                    if(!scanner->findPluginTypesFor(*format,types,path))continue;
                }else format->findAllTypesForFile(types,path);
                for (auto *d : types)
                    if (samePlugin(*d,wanted)) {
                        plugins.addType(*d);
                        return create(*d);
                    }
            }
        }
    return {};
}catch(...){
    error=String::fromUTF8("플러그인 초기화 오류");return {};
}
std::vector<RackEntry> AudioEngine::makeRack(const std::vector<EffectSlot> &slots,
                                             const std::vector<RackEntry> &old, bool restore,
                                             StringArray &errors) {
    std::vector<RackEntry> result;
    for (size_t i = 0; i < slots.size(); ++i) {
        const auto &slot = slots[i];
        size_t prior=i;
        if(!slot.uid.isEmpty())for(size_t k=0;k<old.size();++k)
            if(old[k].identity23==slot.uid){prior=k;break;}
        const bool same=!safePlugins&&prior<old.size()&&old[prior].xml==slot.xml&&old[prior].plugin&&
            (old[prior].identity23.isEmpty()||old[prior].identity23==slot.uid);
        if(same&&!(retryFaults22&&(!old[prior].healthy()||isolate22::failed(old[prior].plugin.get())))&&
           (old[prior].sidechainChannels!=0)==slot.sidechain&&(!restore||old[prior].initialState==slot.state)){
            result.push_back(old[prior]);
            if(result.back().identity23.isEmpty())result.back().identity23=slot.uid;
            continue;
        }
        if(prior<old.size()&&!old[prior].plugin&&old[prior].missing28&&old[prior].xml==slot.xml&&
           (old[prior].identity23.isEmpty()||old[prior].identity23==slot.uid)&&old[prior].wantedSidechain28==slot.sidechain&&
           !retryFaults22&&(!restore||restoreInPlace)&&old[prior].missing28==sources28()){
            result.push_back(old[prior]);
            result.back().identity23=slot.uid;result.back().initialState=slot.state;
            continue;
        }
        // A state can also carry a bus layout. Load it into the running effect only
        // when there is no sidechain input whose layout could change with it.
        if(same&&restore&&restoreInPlace&&!slot.sidechain&&old[prior].sidechainChannels==0&&old[prior].plugin->getBusCount(true)<=1&&
           old[prior].healthy()&&!isolate22::failed(old[prior].plugin.get())){
            MemoryBlock state;
            if(state.fromBase64Encoding(slot.state.isEmpty()?old[prior].defaults:slot.state)&&!state.isEmpty())try{
                old[prior].plugin->setStateInformation(state.getData(),(int)state.getSize());
                result.push_back(old[prior]);
                result.back().initialState=slot.state;result.back().identity23=slot.uid;
                continue;
            }catch(...){}
        }
        RackEntry entry{slot.xml,slot.state};entry.identity23=slot.uid;
        PluginDescription description;
        String err;
        if (auto x = parseXML(slot.xml); x && description.loadFromXml(*x))
            entry.plugin = instantiate(description, err);
        if (entry.plugin) try {
            auto &p = *entry.plugin;
            p.releaseResources();
            p.setPlayHead(this);
            p.setNonRealtime(offline.load());
            p.setRateAndBufferSizeDetails(sampleRate, maximumBlock);
            MemoryBlock state;
            if (same && !restore && old[prior].healthy() && !isolate22::failed(old[prior].plugin.get())) {
                // A layout toggle replaces the processor. Preserve live edits
                // that may not yet have made it into the project snapshot.
                try { old[prior].plugin->getStateInformation(state); }
                catch(const isolate22::CaptureTimeout&) {
                    result.push_back(old[prior]);
                    errors.add(description.name+String::fromUTF8(" · 플러그인 창에서 작업을 마친 뒤 다시 연결하세요."));
                    continue;
                }
                if (state.getSize() > 0) entry.initialState = state.toBase64Encoding();
            }
            if (state.getSize() == 0 && slot.state.isNotEmpty() && !state.fromBase64Encoding(slot.state))
                state.reset();
            if (state.getSize() > 0)
                p.setStateInformation(state.getData(), (int)state.getSize());
            // Some plug-ins restore the last bus arrangement from state.
            // Apply the project routing after loading that state.
            if (!selectInsertLayout(entry, slot.sidechain))
                entry.plugin.reset();
            else {
                p.prepareToPlay(sampleRate, maximumBlock);
                if (!validInsertChannels(p, jmax(0, entry.sidechainChannels))) {
                    p.releaseResources();
                    entry.plugin.reset();
                } else prepareInsertScratch(entry, maximumBlock);
            }
        }catch(...){
            entry.plugin.reset();err=String::fromUTF8("FX 설정 복원 오류");
        }
        if (!entry.plugin && !blockedPlugin(slot.xml)) {
            entry.missing28=sources28();
            entry.wantedSidechain28=slot.sidechain;
        }
        if (!entry.plugin)
            errors.add(description.name + String::fromUTF8(" · Stereo FX를 열 수 없음 ") + err);
        result.push_back(std::move(entry));
    }
    return result;
}
void AudioEngine::handleIncomingMidiMessage(MidiInput *, const MidiMessage &message) {
    if(midiLearn23.receive(message))return;
    if (message.getRawDataSize() <= 3 && message.getChannel() > 0)
        liveCollector.addMessageToQueue(message);
}
void AudioEngine::startMidiTake(int notes,int controls) {
    // Each accepted key press reserves its own release. Independent CCs
    // have a separate budget. Keep the callback free of reallocations.
    notes=jlimit(0,limits21::events,notes);
    controls=jlimit(0,limits21::events,controls);
    std::vector<TakeEvent> buffer;
    buffer.reserve((size_t)(2*notes+controls));
    const ScopedLock lock(guard);
    takeEvents.swap(buffer);
    takeHeld.fill(0);
    takeNotesRemaining=notes;takeControlsRemaining=controls;
    takeLimit=false;takeRange={};takePass=0;takeWait=takeWaited=0;
    takeStart = cursor;
    taking = true;
}
void AudioEngine::startLoopTake(Range<double> beats,int countBeats,int notes,int controls) {
    std::vector<TakeEvent> buffer;
    buffer.reserve((size_t)loopTakeRoom);
    // One lock for both. A song that is already playing must not move in between.
    const ScopedLock lock(guard);
    seek(beats.getStart());
    takeEvents.swap(buffer);takeLive={0,0,0,8192};takeEntry=false;
    takeHeld.fill(0);
    takeNotesRemaining=jlimit(0,limits21::events,notes);takeControlsRemaining=jlimit(0,limits21::events,controls);
    takeLimit=false;takeRange=beats;takePass=0;takeStart=beats.getStart();
    // The transport stands still during the count. Keys sound, but are not recorded.
    takeWaited=0;
    takeWait=std::llround(countBeats*project.framesPerBeat11(beats.getStart(),sampleRate));
    taking=true;
    setPlaying(takeWait==0);
}
AudioEngine::LoopTakeState AudioEngine::readLoopTake(std::vector<TakeEvent>& events,bool finish) {
    events.clear();events.reserve((size_t)loopTakeRoom);
    const ScopedLock lock(guard);
    events.swap(takeEvents);
    LoopTakeState s;
    // Keys pressed just before the edge can still arrive for the length of the latency.
    const double behind=latencySamples()/sampleRate,since=project.secondsAt(cursor)-project.secondsAt(takeRange.getStart());
    s.pass=takePass;s.beat=project.beatAtSeconds(jmax(0.,project.secondsAt(cursor)-behind));
    if(takePass>0&&since<behind){
        --s.pass;s.beat=project.beatAtSeconds(project.secondsAt(takeRange.getEnd())-(behind-since));
    }
    s.secondsLeft=project.secondsAt(takeRange.getEnd())-project.secondsAt(cursor);
    s.complete=takeLimit;s.countIn=takeWait;s.stopped=!playing&&!takeWait;
    if(finish){taking=false;takeRange={};takeWait=0;setPlaying(false);}
    return s;
}
Clip AudioEngine::finishMidiTake() {
    std::vector<TakeEvent> captured;
    double end, start;
    {
        const ScopedLock lock(guard);
        taking = false;
        captured.swap(takeEvents);
        start = takeStart;
        end = jlimit(.01,65536.-start,(takeLimit?takeStop:cursor) - start);
    }
    Clip c;
    c.name = "MIDI take";
    c.start = start;
    c.length = end;
    std::array<std::deque<std::pair<double, float>>, 128> keys;
    for (const auto &e : captured) {
        const auto &m = e.message;
        double at = jlimit(0., end, e.beat - start);
        int k = m.getNoteNumber();
        if (m.isNoteOn())
            keys[k].push_back({at, m.getFloatVelocity()});
        else if (m.isNoteOff() && !keys[k].empty()) {
            auto key = keys[k].front();
            keys[k].pop_front();
            c.notes.push_back({key.first, jmax(.01, at - key.first), k, key.second});
        } else if (m.isController())
            c.controls.push_back({at, m.getControllerNumber(), m.getControllerValue()});
        else if (m.isPitchWheel())
            c.controls.push_back({at, 128, m.getPitchWheelValue()});
        else if (m.isChannelPressure())
            c.controls.push_back({at, 129, m.getChannelPressureValue()});
        else if (m.isProgramChange())
            c.controls.push_back({at, 130, m.getProgramChangeNumber()});
        else if (m.isAftertouch())
            c.controls.push_back({at, 131 + k, m.getAfterTouchValue()});
    }
    for (int k = 0; k < 128; ++k)
        for (auto key : keys[k])
            c.notes.push_back({key.first, jmax(.01, end - key.first), k, key.second});
    for (const auto &n : c.notes)
        c.length = jmax(c.length, n.start + n.length);
    if(!c.controls.empty())c.length=jmax(c.length,c.controls.back().beat+1./960.);
    c.length=jmin(c.length,65536.-start);
    return c;
}
} // namespace hw
