#pragma once
#include "Language.h"
#include "ColourSettings14.h"
#include "SpaceSettings14.h"
#include <array>
#include <set>
#include <map>
#include <bitset>

namespace hw {
namespace limits21 {
    inline constexpr int tracks=512, buses=16, v17Buses=8, events=1000000;
    inline constexpr int legacyTracks=64, legacyBuses=4, legacyEvents=200000;
    inline constexpr int64_t filePCM=4LL*1024*1024*1024, recordPCM=2LL*1024*1024*1024;
    inline constexpr int streams=256;
    inline constexpr int inserts=32, legacyInserts=8; // Slots of one strip, and what formats before 23 hold.
    inline constexpr int cues=4;
    inline constexpr int rows=tracks+buses; // Strips of the audio engine
}
struct Expression22 {
    uint16_t position=0;
    uint8_t controller=74;
    uint16_t value=64;
    bool operator==(const Expression22&) const=default;
};
struct Note { double start = 0, length = 1; int pitch = 60; float velocity = 0.8f, pan = 0; bool muted=false; int probability=100; int mpe=0; std::vector<Expression22> expression;
    int repeat=1; float repeatEnd=0; // Hits in one note, and the velocity of the last. 0 keeps the velocity.
    // Set on the engine copy only, never stored: the start that decides the probability,
    // the turn of the sample, and the turns in one loop.
    double cell=-1; int turn=-1, turnsInLoop=0;
    bool operator==(const Note&) const = default; };
struct MidiControl {
    double beat=0;
    int controller=7,value=127;
    bool routed=false; // Runtime ownership of a chase/reset, not persisted.
    bool operator==(const MidiControl&) const = default;
};
// Independent MIDI messages use project beats. targetId is stable across
// instrument-track reordering; an empty ID deliberately routes nowhere.
struct MidiControlTrack {
    juce::String id=juce::Uuid().toString(), name, targetId;
    int channel=1;
    bool muted=false;
    std::vector<MidiControl> controls;
    bool operator==(const MidiControlTrack&) const=default;
};
inline bool isMixController(int cc) { return cc==7||cc==10||cc==11; }
// One pass of a loop recording. The take that is heard lives in the part itself.
struct ClipTake {
    int pass=1;
    std::vector<Note> notes;
    std::vector<MidiControl> controls;
    bool operator==(const ClipTake&) const=default;
};
struct Clip {
    juce::String name = tr("New part");
    double start = 0, length = 16;
    std::vector<Note> notes;
    std::vector<MidiControl> controls;
    std::set<int> linearLanes;
    juce::String patternId;
    std::vector<ClipTake> takes;
    int take=0;
    bool muted=false;
    bool curvesOnly=false; // Internal playback copy, skips MIDI default chasing.
    bool operator==(const Clip&) const = default;
};
struct AudioClip {
    juce::String name, file;
    double start=0, sourceOffset=0, duration=0;
    double stretchBeats=0;
    double fadeIn=.005, fadeOut=.005;
    float gain=1;
    bool muted=false,reversed=false;
    float transpose=0;
    int fadeShape=0;
    float formant=0;
    bool preserveFormant=false;
    int stretchMode=0;
    bool needsStretch()const{return stretchBeats>0||transpose!=0||formant!=0;}
    double lengthBeats(double bpm) const { return duration*bpm/60.; }
};
struct EffectSlot { juce::String xml,state; bool bypass=false,sidechain=false;
    juce::String uid=juce::Uuid().toString();
    float wet=1.f; // Parallel dry/wet blend after latency alignment.
    bool parallelNext=false;
};
struct FxBinding {
    juce::String slot, parameterId, name;
    int parameterIndex=0;
    float initial=0;
    bool operator==(const FxBinding&) const=default;
};
struct EqBand {
    enum Type { Bell, LowShelf, HighShelf, LowCut, HighCut, Notch, Count };
    int type=Bell;
    float hz=1000, gain=0, q=1;
    bool enabled=true;
    bool operator==(const EqBand&) const = default;
};
struct EqSettings {
    std::array<EqBand,6> bands{{
        {EqBand::LowShelf,80,0,.707f}, {EqBand::Bell,240}, {EqBand::Bell,650},
        {EqBand::Bell,1800}, {EqBand::Bell,4600}, {EqBand::HighShelf,11000,0,.707f}
    }};
    bool bypass=false;
    bool operator==(const EqSettings&) const = default;
};
struct AutomationPoint {
    double beat=0;
    float value=0,curve=0;
    int shape=0; // segment leaving this point: linear / step / tension
    bool operator==(const AutomationPoint&)const=default;
};
struct AutomationClip {
    int target=0;
    double start=0,length=4;
    bool muted=false;
    std::vector<AutomationPoint> points;
    float valueAt(double relativeBeat)const noexcept;
    bool operator==(const AutomationClip&) const=default;
};
struct Track;
namespace automation {
    enum Target {level=0,pan,send,busA,busB,busC,busD,keyTrim,threshold,makeup,highPass,delayMix,reverb,cutoff,resonance,drive,crushMix,chorusMix,stereoWidth,outputTrim,busE,busF,busG,busH,busI,busJ,busK,busL,busM,busN,busO,busP,count};
    float at(const Track&,int target,double absoluteBeat,float fallback) noexcept;
    AutomationClip slice(const AutomationClip&,double relativeStart,double relativeEnd);
    void sort(Track&);
    bool valid(const Track&);
    float baseline(const Track&,int target);
    struct Spec {const char* name;float min,max;};
    const Spec& spec(int target);
}
struct LayerMix {
    float db=0, pan=0;
    bool mute=false, solo=false;
    bool operator==(const LayerMix&) const=default;
};
struct LayerTone {
    LayerMix main;
    float brightness=0, texture=0, length=1;
    bool headroom=true;
    bool operator==(const LayerTone&) const=default;
};
struct InstrumentLayer {
    // Closed set of built-ins. Never load an arbitrary plug-in path from a layer.
    juce::String instrument, samplePatch, state;
    int sampleSwitch=-1, gmProgram=0;
    bool drums=false;
    int transpose=0, low=0, high=127;
    LayerMix mix;
    int velocityLow=1, velocityHigh=127, velocityFade=0, velocityCurve=0, delayMs=0;
    void copyResponse(const InstrumentLayer& from) noexcept {
        velocityLow=from.velocityLow;velocityHigh=from.velocityHigh;
        velocityFade=from.velocityFade;velocityCurve=from.velocityCurve;delayMs=from.delayMs;
    }
    bool validResponse() const noexcept {
        return velocityLow>=1&&velocityHigh<=127&&velocityLow<=velocityHigh
            &&velocityFade>=0&&velocityFade<=63&&velocityCurve>=-100&&velocityCurve<=100
            &&delayMs>=0&&delayMs<=100;
    }
    bool operator==(const InstrumentLayer&) const=default;
    bool sameVoice(const InstrumentLayer& other) const {
        // Velocity response and micro-delay are live controls, like the mix.
        return instrument==other.instrument && samplePatch==other.samplePatch && state==other.state
            && sampleSwitch==other.sampleSwitch && gmProgram==other.gmProgram && drums==other.drums
            && transpose==other.transpose && low==other.low && high==other.high;
    }
};
struct StereoSettings {
    float width=1,monoBelowHz=0,trimDb=0;
    bool invertLeft=false,invertRight=false,swap=false;
    bool operator==(const StereoSettings&) const=default;
};
// A row is a view of a track's MIDI data. No duplicated notes or voices.
struct StepGridState {
    int expanded=-1, mode=-1, pitch=-1;
    std::vector<int> custom;
    std::map<int,juce::String> names;
    juce::String source;
    bool operator==(const StepGridState&) const=default;
};
struct DrumSample {
    juce::String file;
    float gainDb=0, pan=0, tune=0, start=0, end=1;
    int low=1, high=127; // Velocities that play it.
    bool operator==(const DrumSample&) const=default;
};
// The pad is its own first sample, as it was before 1.1.
struct DrumPad : DrumSample {
    static constexpr int most=8;
    juce::String name;
    int choke=0;
    juce::String output; // Id of a channel of the same kit. Empty is the kit output.
    std::vector<DrumSample> more;
    bool robin=false; // Samples of one velocity take turns instead of sounding together.
    bool hold=false;  // Note Off releases the pad. A one-shot plays to the end.
    float attack=0, decay=0, sustain=1, release=0; // ms, and a level
    int count() const noexcept {return 1+(int)more.size();}
    DrumSample& sample(int i) noexcept {return i>0?more[(size_t)i-1]:*this;}
    const DrumSample& sample(int i) const noexcept {return i>0?more[(size_t)i-1]:*this;}
    bool shaped() const noexcept {return attack>0||decay>0||sustain<1||release>0;}
    bool plain() const noexcept {return more.empty()&&low==1&&high==127&&!robin&&!hold&&!shaped();}
    // The samples a velocity plays, as bits.
    int matching(int velocity) const noexcept {
        int bits=0;
        for(int i=0;i<count();++i)if(velocity>=sample(i).low&&velocity<=sample(i).high)bits|=1<<i;
        return bits;
    }
    std::vector<juce::String*> files() {
        std::vector<juce::String*> all{&file};
        for(auto& s:more)all.push_back(&s.file);
        return all;
    }
    std::vector<const juce::String*> files() const {
        std::vector<const juce::String*> all{&file};
        for(const auto& s:more)all.push_back(&s.file);
        return all;
    }
    bool operator==(const DrumPad&) const=default;
};
// Swing delays every second step. Full swing is the triplet of the step pair.
struct Groove {
    int swing=0;
    bool eighths=false;
    std::map<int,int> rows; // Share of the swing for one key. Without an entry it is 100.
    bool operator==(const Groove&) const=default;
};
using DrumPads = std::map<int,DrumPad>;
juce::var encodeDrumPads(const DrumPads&);
bool decodeDrumPads(const juce::var&,DrumPads&);
struct Track {
    StepGridState grid;
    DrumPads drumPads;
    Groove groove;
    juce::String id = juce::Uuid().toString(), name = tr("Piano"), instrument = "salamander";
    juce::String pluginXml, pluginState, samplePatch;
    int sampleSwitch = -1;
    juce::Colour colour {0xff85daeb};
    float velocityCurve25=1.f;
    float gain = 0.7f, pan = 0, space = 0.15f;
    int midiChannel=0,bus=0;
    float send=0;
    // Sends to the selected output bus are dormant until the output changes.
    std::array<float,limits21::buses> busSends{};
    std::array<bool,limits21::buses> sendPre{};
    bool reverbPre=false;
    // A muted send keeps its amount, its tap and its curves.
    std::array<bool,limits21::buses> sendMute{};
    bool reverbMute=false;
    juce::String sidechainId;
    std::vector<juce::String> sidechainExtra;
    juce::String outputSourceId;
    int outputPair=0;
    float sidechainDb=0;
    bool sidechainPost=false,sidechainComp=true;
    bool reference=false,gatePedal=false;
    juce::String frozenFile,freezeStamp;
    std::vector<EffectSlot> inserts;
    bool mute = false, solo = false;
    juce::String folder;
    std::vector<AutomationClip> automationClips;
    std::vector<FxBinding> fxBindings;
    bool sendsOnly=false;
    // Mixer channels of a Drum Sampler. See DrumOutputs.h. In the Master these are the
    // strips of the buses. See BusStrips.h.
    std::vector<Track> channels;
    bool fxReturn=false; // A bus made with ‘리턴 만들기’.
    // Audio engine playback copy only, never stored in the project file.
    int kitParent=-1,kitPair=0,busIndex=-1;
    int touchTarget=-1;
    float touchValue=0;
    std::vector<Clip> clips;
    std::vector<AudioClip> audioClips;
    float eqLow=0, eqMid=0, eqHigh=0, delayMix=0, delayFeedback=.3f;
    double delayBeats=.5;
    float delayHighCutHz=0;
    bool delayPingPong=false;
    ColourSettings colourFx;
    SpaceSettings reverb;
    StereoSettings stereo;
    int gmProgram=0;
    float highPassHz=0, compressorThreshold=0, compressorRatio=4, compressorAttack=10, compressorRelease=120, makeupDb=0;
    bool fxBypass=false;
    EqSettings parametricEq;
    LayerTone tone;
    std::vector<InstrumentLayer> layers;
    // Use for a lost key. Selecting the internal detector explicitly retains Comp settings.
    void disconnectSidechain();
};
// A headphone mix. Which jack it uses belongs to the computer, never to the project.
struct CueLevel {
    float gain=0,pan=0;
    bool operator==(const CueLevel&) const=default;
};
struct CueMix {
    juce::String id=juce::Uuid().toString(),name;
    bool mute=true,click=false;
    float level=.5f,clickLevel=.5f;
    std::map<juce::String,CueLevel> tracks;
    bool operator==(const CueMix&) const=default;
};
struct TempoChange { double beat=0,bpm=120,seconds=0; };
struct MeterChange { double beat=0; int numerator=4,denominator=4,bar=0; bool operator==(const MeterChange&) const=default; };
struct Marker { double beat=0; juce::String name; int colour=-1; };
struct Project {
    int gridDivision=3, gridBars=1;
    juce::String title = tr("Untitled orbit");
    // One count of the metronome, in the metre and tempo of that bar.
    double framesPerBeat11(double beat,double rate) const;
    double bpm = 126, loopStart = 0, loopEnd = 32;
    int beatsPerBar=4, denominator=4;
    std::vector<TempoChange> tempos;
    std::vector<MeterChange> meters;
    std::vector<Marker> markers;
    bool protectOutput=true,listenReference=false;
    float protectionThresholdDb=0,protectionCeilingDb=-.17547849f,protectionReleaseMs=80;
    std::array<int,limits21::buses> busOutput{}; // Master=0, Bus A..H=1..8
    int busCount=limits21::v17Buses;
    std::array<float,limits21::buses> busLevels{1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1};
    std::array<float,limits21::buses> busPan{};
    std::array<bool,limits21::buses> busMute{},busSolo{};
    std::array<int,limits21::buses> busFx{}; // 0 dry, 1 Reverb, 2 Delay 1/4, 3 Compressor
    std::array<bool,limits21::buses> folded{};
    std::set<juce::String> collapsedFolders;
    int panLaw=3;
    // Master owns an insert rack and envelope lanes, never a Playlist row.
    Track master=[] { Track t;t.id="@master";t.name="Master";t.instrument="audio";
                      t.gain=1;t.space=0;return t; }();
    void rebuildTimeline();
    double tempoAt(double beat) const;
    double secondsAt(double beat) const;
    double beatAtSeconds(double seconds) const;
    MeterChange meterAt(double beat) const;
    double barLength(double beat) const;
    double barStart(double beat) const;
    int barNumber(double beat) const;
    double barPosition(double beat) const {return barNumber(beat)-1+(beat-barStart(beat))/barLength(beat);}
    double beatForBar(double bar) const {auto it=std::upper_bound(meters.begin(),meters.end(),bar,[](double b,const MeterChange& e){return b<e.bar;});auto m=it==meters.begin()?MeterChange{0,beatsPerBar,denominator,0}:*std::prev(it);return m.beat+(bar-m.bar)*m.numerator*4./m.denominator;}
    double audioLength(const AudioClip& clip) const {return clip.stretchBeats>0?clip.stretchBeats:beatAtSeconds(secondsAt(clip.start)+clip.duration)-clip.start;}

    bool loop = true;
    bool metronome=false;
    EqSettings masterEq;
    std::vector<Track> tracks;
    std::vector<MidiControlTrack> controlTracks;
    std::vector<CueMix> cues;
    double endBeat(bool includeReference=true) const;
    // Drops every link that the file format would drop on load: keys, multi-output
    // inputs and MIDI control targets. Call it after changing a track's instrument,
    // Reference flag or the track list. Returns the number of links dropped.
    int validateSidechains();
    // Explicit saves retain the single-file format. Snapshots keep cached paths.
    bool embedMedia = false;
};
bool verifyRoutingModel();
bool verifyDelay13();
juce::String legalTitle(const juce::String&);
juce::String freezeSignature(const Project&,const Track&);
juce::var encode(const Project&);
juce::Result decode(const juce::var&, Project&);
// JSON from a file the user did not write. Refuses nesting that would exhaust the parser's stack.
juce::Result parseJSON(const juce::String&,juce::var&);
juce::var parseJSON(const juce::String&); // Void when the text is refused.
juce::Result readProject(const juce::File&, Project&);
juce::Result writeProject(const juce::File&, const Project&);
// Return the verified result of the same-directory transaction only on success.
juce::Result writeVerifiedProject27(const juce::File&, Project, Project& verified);
juce::Result writeProjectSnapshot(const juce::File&, const Project&);
Project blankProject();
Project starterProject();
// A single part for guided practice. Fixtures can request a native instrument
// explicitly so they don't inherit a VST3 descriptor as a SoundFont path.
Project emptyProject(const juce::String& instrument={});
struct MidiImportInfo { int noteCount=0; juce::StringArray notices; };
void applyControlTracks(Project& playbackCopy);
bool verifyControlTracks19(const juce::File& dir);
juce::MidiMessage controlMessage(const MidiControl&,int channel=1);
Track sustainedTrack(const Track&);
struct MidiMixPoint { double beat=0; float gain=1,pan=0,volume=1,expression=1; };
std::vector<MidiMixPoint> buildMidiMix(const Track&);
juce::Result importMidi(const juce::File&, Project&, MidiImportInfo* = nullptr);
juce::Result appendMidi(Project& destination, const Project& imported, double atBeat);
juce::Result writeMidi(const juce::File&, const Project&);
juce::String bounceTitle(const Project&,const juce::String& source);
juce::String instrumentName(const juce::String&);
void chooseDefaultPiano(Track&);
bool fallbackNewPiano(Track&);
juce::String pitchName(int);
// Generates MIDI events at sample-accurate offsets in a non-wrapping beat interval.
// Immutable block summaries on the engine copy only. Prefix/suffix extrema
// handle unsorted edits, overlapping notes and releases clipped at part ends.
struct NoteIndex21 {
    static constexpr size_t width=16;
    struct Part {std::vector<double> lastOff,firstOn;};
    std::vector<Part> parts;
    void build(const Track&);
    std::pair<size_t,size_t> range(size_t,size_t,double,double)const noexcept;
};
void schedule(const Track&, double startBeat, int samples, double beatsPerSample,
              bool chase, juce::MidiBuffer&, const std::bitset<128>& switchKeys = {}, double stopBeat=1.e100,
              bool perNotePan=false, bool tagLayerReleases=false, uint32_t passNumber=0, const NoteIndex21* index=nullptr);
// A repeatable decision per occurrence. Note-on, note-off, chasing, seeking,
// offline bounce, Freeze and MIDI export all use the same first pass.
inline bool playsNote(const Track& t,const Clip& c,const Note& n,uint32_t passNumber=0) noexcept {
    if(c.muted||n.muted)return false;
    if(n.probability>=100)return true;
    uint32_t seed=(uint32_t)std::llround((c.start+(n.cell>=0?n.cell:n.start))*960.) ^ ((uint32_t)n.pitch*0x9e3779b9u);
    seed^=(uint32_t)t.id.hashCode() + passNumber*0x85ebca6bu;
    seed=(seed^(seed>>16))*0x7feb352du;
    seed=(seed^(seed>>15))*0x846ca68bu;
    return (int)((seed^(seed>>16))%100u)<n.probability;
}
}
