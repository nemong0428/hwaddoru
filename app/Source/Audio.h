#pragma once
#include "AudioSettings28.h"
#include "Model.h"
#include "MidiLearn23.h"
#include "Recording.h"
#include "MixOutput.h"
#include "ParametricEq.h"
#include "Reference.h"
#include "AudioExtras.h"
#include "ReverbRest.h"
#include <deque>
#include <map>
#include <array>
#include <optional>
namespace hw {
class AudioStream19;
struct AudioAsset {
    static constexpr int64_t fileLimit=limits21::filePCM;
    std::shared_ptr<AudioStream19> stream;
    std::array<float,2048> peaks{};
    juce::AudioBuffer<float> samples;
    double sampleRate=48000;
    int frames() const noexcept;
    int channels() const noexcept;
    float peakAt(int bin) const noexcept;
    bool thumbnailReady() const noexcept;
    bool readRegion(int first,int count,juce::AudioBuffer<float>& result) const;
    float magnitude(int first,int count) const;
    double duration() const {return frames()/sampleRate;}
    int64_t bytes()const{return (int64_t)frames()*channels()*sizeof(float);}
    juce::Result load(const juce::File&,std::unique_ptr<juce::AudioFormatReader>,bool useStream);
};
bool verifyStreamEdits19(const AudioAsset&);
bool verifyStream19(const juce::File&);
std::shared_ptr<AudioAsset> stretchAsset(const AudioAsset&,const AudioClip&,double,const std::atomic<bool>* cancel=nullptr);
juce::String stretchKey22(const AudioClip&,double);
// The files that may be opened for a plug-in named in a project, best first. The project's
// own path counts only when it is registered or lies inside one of the given folders.
std::vector<juce::PluginDescription> pluginSources28(const juce::PluginDescription& wanted,
    const juce::KnownPluginList& registered,const juce::FileSearchPath& folders);
bool verifyPluginSources28();
class AudioEngine : public juce::AudioIODeviceCallback, public juce::AudioPlayHead, private juce::MidiInputCallback {
public:
    AudioEngine();
    ~AudioEngine() override;
    juce::AudioDeviceManager devices;
    juce::KnownPluginList plugins;
    LoudnessMeter loudness;
    std::atomic<int> liveTarget{-1};
    void selectMidiTrack(int);
    void startMidiTake(int notes=limits21::events,int controls=limits21::events);
    bool midiTakeComplete() const {return takeLimit.load();}
    Clip finishMidiTake();
    bool midiRecording() const {return taking.load();}
    // Loop recording. The transport repeats the range, and each event carries its pass.
    struct TakeEvent{double beat;juce::MidiMessage message;int pass=0;};
    struct LoopTakeState{int pass=0;double beat=0,secondsLeft=0;bool complete=false,stopped=false;juce::int64 countIn=0;};
    static constexpr int loopTakeRoom=16384;
    void startLoopTake(juce::Range<double> beats,int countBeats,int notes,int controls);
    // Swaps the new events into the buffer, which gives its memory to the audio thread.
    LoopTakeState readLoopTake(std::vector<TakeEvent>& events,bool finish=false);
    juce::AudioProcessor* effect(int track,int slot);
    std::shared_ptr<juce::AudioPluginInstance> effectHandle(int track,int slot);
    EqSpectrum& outputScope(){return *analysisTap;}
    std::atomic<bool> offline{false};bool preFader=false;
    std::atomic<bool> cancelRender{false};
    // The delay of the sound where it leaves a strip. The Master is -1.
    int latency12(int row)const;
    int latencySamples() const noexcept {return reportedLatency.load(std::memory_order_relaxed);}
    bool latencyExceeded() const noexcept {return excessiveLatency.load(std::memory_order_relaxed);}
    juce::Result exportMix(const juce::File&,double end,int bits=24,bool flac=false,
                           std::atomic<float>* progress=nullptr,juce::Range<double> range={});
    void resetMeters();
    // Device monitoring only. The mode is never stored in a Project.
    int masterListenMode() const noexcept {return listenMode.load(std::memory_order_relaxed);}
    void setMasterListenMode(int mode) noexcept {
        listenMode.store(juce::isPositiveAndBelow(mode,5)?mode:0,std::memory_order_relaxed);
    }
    // Return the highest linear in/out peaks and largest reduction since the
    // last UI poll. 1 - the third value is the minimum linked gain.
    std::array<float,3> readMasterPeaks() noexcept {
        return {masterPeaks[0].exchange(0),masterPeaks[1].exchange(0),masterPeaks[2].exchange(0)};
    }
    float gainReduction(int i) const noexcept {return juce::isPositiveAndBelow(i,limits21::rows)?reductions[(size_t)i].load():0.f;}
    float busLevel(int i) const noexcept {return juce::isPositiveAndBelow(i,limits21::buses)?busPeaks[(size_t)i].load():0.f;}
    int sidechainChannels(int track,int slot) const;
    bool sidechainSupported(int track,int slot) const;
    // Offline tap before Master. -1 sums all outputs, 0 is direct, 1..16 are groups, 17 is the wet return.
    // 18..33 tap a single bus after its fader, wherever it goes next.
    void setStemOutput(int index);


    std::atomic<bool> parallelSamples22{true};
    std::atomic<int> parallelChannels22{0},parallelEffects23{0};
    bool safePlugins=false;
    // Safe mode stops external plug-ins only.
    bool blockedPlugin(const juce::String& xml) const;
    MidiLearn23 midiLearn23;
    bool retryFaults22=false;
    // Changes with the plug-in list and the sample library. What failed to open is
    // tried again only then, not on every edit.
    juce::int64 sources28()const;
    // Undo keeps the running plug-ins: only a changed state is loaded into them, so
    // their windows stay open and playback goes on.
    bool restoreInPlace=false;
    // Reads the settings a plug-in started with, before its window can change them.
    void keepDefaults(const juce::AudioProcessor*);
    void adoptStates(const Project&);
    // For another sound of the same plug-in. Only what differs between the two is loaded.
    juce::String switchSound(const Project& current,const Project& next);
    int ownerIndex25(const juce::AudioProcessor*)const;
    int faultCount22()const;
    // Why an Insert does not do its work.
    enum class Slot12 {ok,missing,stopped,late};
    Slot12 slotState12(int row,int slot)const;
    // The instrument of the row did not open or stopped, so the row is silent.
    bool instrumentMissing12(int row)const;
    std::vector<ProcessorRow25> processorRows25()const;
    bool containsEffect23(const juce::AudioPluginInstance*)const;
    std::atomic<bool> pluginFault{false};
    juce::AudioPluginFormatManager formats;
    juce::String startDevice(const juce::File& settings);
    void saveDevice(const juce::File& settings);
    DeviceMemory28 deviceMemory;
    void prepare(double sampleRate, int blockSize);
    juce::String setProject(const Project&, bool restoreStates = false);
    juce::String loadNewPiano(Project&, int track, bool restoreStates);
    bool captureStates(Project&,int only=-2,juce::uint64 recoveryTicket=0,bool* delayed=nullptr);
    std::shared_ptr<const AudioAsset> asset(const juce::String&) const;
    juce::Result importAsset(const juce::File&);
    void cacheEditedAudio(const AudioClip&,double,const std::shared_ptr<AudioAsset>&);
    void aliasAsset(const juce::String& from,const juce::String& to);
    int voiceDemand(int)const;
    int outputPairs22(int)const;
    // One Layer window per studio. The reader drains each held peak at UI rate.
    void monitorLayers(int index) noexcept {
        if(layerMonitor.exchange(index)!=index)
            for(auto& peak:layerPeaks)peak.store(0.f);
    }
    float readLayerPeak(int row) noexcept {
        return juce::isPositiveAndBelow(row,4)?layerPeaks[(size_t)row].exchange(0.f):0.f;
    }
    float trackLevel(int i) const {return i>=0&&i<limits21::rows?trackPeaks[(size_t)i].load():0;}
    juce::Result beginRecording(const juce::File&,const RecordingOptions& = {});
    juce::Result enableMonitor(bool on,int source);
    void setMonitorLevel(float db) noexcept;
    bool monitoring() const noexcept {return monitorOn.load();}
    float monitorLevel() const noexcept {return monitorDb.load();}
    float recordingPeak(int channel) const noexcept {return juce::isPositiveAndBelow(channel,maxInputs22)?micPeak[channel].load():0.f;}
    const RecordingPlan& recordingPlan()const noexcept{return recordPlan;}
    bool recordingComplete()const noexcept{return recordComplete.load();}
    int remainingCount()const noexcept;
    int currentTake() const noexcept;
    juce::int64 recordedFrames()const noexcept{return recordedSamples.load();}
    double finishRecording();
    // False when every recorded sample was silent, as with a refused microphone.
    bool recordingHeard()const noexcept{return recordHeard.load();}
    // Ends the take when its input is unplugged or the device stops answering. UI timer.
    void watchRecording(juce::uint32 now);
    bool usesFile(const juce::File&)const;
    bool isRecording() const { return recordActive.load(); }
    bool recordingOverrun() const { return recordOverrun.load(); }

    // Headphone mixes. A name keeps its jack on this computer, for each device.
    struct CueView12 {int state=1;juce::String jack;float peak=0;}; // out12::State
    CueView12 cueView12(int cue)const;
    juce::String mainJack12()const;
    juce::StringArray outputNames12()const; // Every real output of the device, also one that is off.
    std::atomic<int> separate12{0}; // Outputs that are not folded into others. 0 is no limit.
    // The first channel, and the second or -1. Opens the channels when they are off.
    juce::Result connectCue12(const juce::String& name,int left,int right);
    juce::Result connectMain12(int left,int right);
    void releaseCue12(const juce::String& name);
    void renameCue12(const juce::String& from,const juce::String& to);
    void watchOutputs12(); // UI timer
    juce::File outputFile12;
    void updateMixer(const Project&);
    // True when the strips of the engine are no longer those of the project.
    bool needsRows12(const Project&) const;
    void touchAutomation(const juce::String& trackId,int target,float value);
    void releaseAutomation();
    EqSpectrum& eqMonitor(bool master) noexcept { return master ? *masterMonitor : *trackMonitor; }
    ReferenceMonitor& referenceMeter() noexcept { return *referenceMonitor; }
    void monitorReference(bool enable, const juce::String& trackId={}, bool listenB=false);
    void setPlaying(bool);
    void setPatternRange(juce::Range<double> beats);
    void seek(double beat);
    bool isPlaying() const { return playing.load(); }
    double position() const { return positionBeat.load(); }
    juce::String runtimeError() const;
    std::atomic<unsigned> dropouts{0};
    // The slowest device block since the diagnostics were last reset. The audio
    // thread writes it. The panel only shows it, so the values need no lock.
    struct SlowBlock {
        std::atomic<double> ms{0},plugin{0},time{0};
        void clear(){ms=0;plugin=0;time=0;}
    } slowBlock;
    std::atomic<float> inputPeak{0};
    float level() const { return peak.load(); }
    double rate() const { return sampleRate; }
    void preview(int track, int pitch, float velocity);
    juce::Result audition(const Track&,int pitch);
    void stopAudition();
    // Worker threads prepare bounded, stereo previews. A more recent audition
    // invalidates pending decodes without affecting the project or device.
    juce::uint64 requestSamplePreview(double& outputRate);
    bool playSamplePreview(juce::uint64, juce::AudioBuffer<float>&, double outputRate);
    void configureSamplePreview23(juce::uint64,bool repeat,float gain);
    int samplePreviewPosition(juce::uint64);
    void stopSamplePreview(juce::uint64);
    void process(juce::AudioBuffer<float>&, int startSample, int count);
    juce::AudioProcessor* processor(int track);
    std::shared_ptr<juce::AudioProcessor> retainProcessor22(int);
    bool layerReady(int track) const;
    juce::Result describePlugin(const juce::File&, juce::PluginDescription&);
    juce::Result exportWav(const juce::File&,double endBeat,std::atomic<float>* progress=nullptr,
                           juce::Range<double> range={});
    juce::Optional<PositionInfo> getPosition() const override;
    void audioDeviceIOCallbackWithContext(const float* const*,int,float* const*,int,int,const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart(juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
private:
    friend bool runSelfTests(const juce::File&);
    friend bool verifyStream19(const juce::File&);
    friend bool verifyLatencyCompensation();
    friend bool verifyRouting22();
    friend bool verifyLoopWrap28();
    friend bool verifyKitOutputs11();
    friend bool verifyBusStrips12();
    friend bool verifyCues12();
    friend bool verifyBusTiming12();
    friend bool verifyLoopTake11();
    friend bool verifyTakeKeys11();
    friend bool verifySampleStart28();
    friend bool verifyAutomationEngine();
    friend bool verifyDelay13();
    friend bool verifyMasterTools14();
    friend bool verifyFx09();
    friend bool verifyEq09();
    friend bool verifyReference10();
    struct Runtime;
    std::vector<RackEntry> masterRack;
    struct Alignment;
    std::unique_ptr<Alignment> alignment;
    std::atomic<int> reportedLatency{0};
    std::atomic<bool> excessiveLatency{false};
    bool pdcReposition=true, rendering=false, draining=false, releaseAtEnd=false;
    double renderStopBeat=1.e100;
    void refreshLatency(bool stereo=true) noexcept;
    void resolveRoutes();
    int stemOutput=-1;
    std::unique_ptr<struct Cues12> cues12;
    float* const* lent12=nullptr; // The jacks of the running device block.
    int lentCount12=0;
    void loadCues12(const Project&);
    juce::Result openOutputs12(int left,int right);
    void saveOutputs12();
    std::array<juce::AudioBuffer<float>,limits21::buses> busAudio;
    std::array<std::atomic<float>,limits21::buses> busPeaks{};
    std::array<std::atomic<float>,limits21::rows> reductions{};
    juce::AudioBuffer<float> detector,keyPart;

    std::vector<RackEntry> makeRack(const std::vector<EffectSlot>&,const std::vector<RackEntry>&,bool,juce::StringArray&);
    std::unique_ptr<juce::AudioPluginInstance> instantiate(juce::PluginDescription,juce::String&);
    juce::AudioBuffer<float> sendBuffer;
    RoomReverb sendReverb;
    ReverbRest sendRest;
    juce::MidiMessageCollector liveCollector;
    juce::MidiBuffer liveEvents;
    int liveOffset=0;
    std::atomic<bool> taking{false};
    std::vector<TakeEvent> takeEvents;
    double takeStart=0,takeStop=0;
    std::atomic<bool> takeLimit{false};
    // Empty while a single take runs from the cursor to the end.
    juce::Range<double> takeRange;
    int takePass=0;
    juce::int64 takeWait=0,takeWaited=0;
    // Pedals and bend that the player holds during a loop recording.
    static constexpr std::array<int,4> takeHolds{64,66,67,128};
    std::array<int,4> takeLive{0,0,0,8192};
    bool takeEntry=false; // The count-in ends in this block.
    int takeNotesRemaining=0,takeControlsRemaining=0;
    std::array<int,128> takeHeld{};
    void handleIncomingMidiMessage(juce::MidiInput*,const juce::MidiMessage&) override;

    std::map<juce::String,std::weak_ptr<AudioAsset>> stretchCache;
    // The last few stretched sounds, so undo, unmute and an earlier tempo reuse them.
    std::deque<std::shared_ptr<AudioAsset>> recentStretch28;
    void keepStretch28(const std::shared_ptr<AudioAsset>&);
    std::map<juce::String,std::shared_ptr<AudioAsset>> assets;
    std::atomic<int> layerMonitor{-1};
    std::array<std::atomic<float>,4> layerPeaks{};
    std::array<std::atomic<float>,limits21::rows> trackPeaks{};
    juce::TimeSliceThread recordThread{"Hwaddoru audio writer"};
    juce::CriticalSection recordGuard;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> recordWriter;
    std::atomic<bool> recordActive{false},recordOverrun{false};
    std::atomic<juce::int64> recordedSamples{0};
    double recordRate=48000;
    int recordChannels=1;
    friend bool verifyRecording12();
    friend bool verifyMultiCapture22(const juce::File&);
    friend bool verifyRecordingFaults28(const juce::File&);
    RecordingPlan recordPlan;
    std::atomic<bool> recordComplete{false},monitorOn{false};
    std::atomic<juce::int64> preRollLeft{0};
    std::atomic<bool> recordHeard{false};
    // Recorded while the engine was locked. Only the audio callback uses it during a take.
    juce::int64 missedCapture=0;
    void skipCapture(juce::int64 frames);
    juce::int64 watchedFrames=0;
    juce::uint32 watchedAt=0,inputCheckedAt=0;
    bool inputListed=false;
    bool inputPresent()const;
    std::atomic<int> monitorSource{0};
    std::atomic<float> monitorDb{-24.f},micPeak[maxInputs22]{};
    float monitorRamp=0;
    juce::Result ensureInput(int source);
    void restoreInput();
    std::optional<juce::AudioDeviceManager::AudioDeviceSetup> previousDevice,temporaryDevice;
    void processDeviceBlock(const float* const*, int, float* const*,int,int);

    std::vector<std::shared_ptr<Runtime>> runtimes;
    Project project;
    mutable juce::CriticalSection guard;
    // Only for the assets map, which the audio callback never reads. The UI polls
    // it often, and must not make the callback miss 'guard'. Take guard first.
    mutable juce::CriticalSection assetGuard;
    juce::CriticalSection previewGuard;
    juce::AudioBuffer<float> previewAudio;
    int previewCursor=0;
    juce::uint64 previewGeneration=0;
    bool samplePreviewActive=false,previewRepeat23=false;
    float previewGain23=1,previewCurrent23=1;
    void mixAudition(juce::AudioBuffer<float>&);
    mutable juce::CriticalSection configurationGuard;
    juce::Range<double> patternRange;
    double sampleRate=48000, cursor=0;
    // Accumulate whole samples rather than repeatedly converting a beat to
    // seconds and back. The origin may carry a sub-sample loop remainder.
    double transportOrigin22=0, transportBeat22=-1;
    juce::int64 transportFrames22=0;
    int maximumBlock=512;
    uint32_t loopIteration=0;
    bool resetPending=true, chasePending=true;
    // Set together with resetPending when playback returns to the start of a loop.
    bool loopWrapped=false;
    std::atomic<bool> playing{false};
    std::atomic<double> positionBeat{0};
    std::atomic<float> peak{0};
    MixOutput outputProtection;
    MasterListen masterListen;
    std::atomic<int> listenMode{0};
    std::array<std::atomic<float>,3> masterPeaks{};
    ParametricEq masterParametric;
    std::unique_ptr<EqSpectrum> analysisTap=std::make_unique<EqSpectrum>();
    std::unique_ptr<EqSpectrum> masterMonitor=std::make_unique<EqSpectrum>();
    std::unique_ptr<EqSpectrum> trackMonitor=std::make_unique<EqSpectrum>();
    std::unique_ptr<ReferenceMonitor> referenceMonitor=std::make_unique<ReferenceMonitor>();
    void renderSegment(juce::AudioBuffer<float>&,int,int);
    bool requestStreamData(double beat,double lead,bool urgent) noexcept;
    bool samplesReady() const noexcept;
    bool waitingForStream=false,waitingForSamples=false;
    int primingFrames=0;
    bool streamsPresent=false;
    bool streamFault=false;
public:
    std::atomic<int> streamUnderflows{0};
    bool thumbnailsPending() const;
    int streamCount() const;
    bool waitForStreamData(int ms);

};
bool runSelfTests(const juce::File&);
bool verifyRouting22();
bool verifyLatencyCompensation();
bool verifyKitOutputs11();
bool verifyBusStrips12();
bool verifyBusTiming12();
bool verifyOutputs12();
bool verifyCues12();
bool verifyStemList12();
bool verifyBusEdits12();
bool verifyLoopTake11();
bool verifyTakeKeys11();
bool verifyLoopWrap28();
bool verifySampleStart28();
bool verifyAutomationEngine();
}
