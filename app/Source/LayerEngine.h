#pragma once
#include "PluginLoad25.h"
#include "Latency.h"
#include "Isolated22.h"
#include "Layers.h"

namespace hw {
class LayerEngine {
public:
    // A MIDI Note Off carries a release velocity, not the attack velocity.
    // Pair each one with its original admission decision (FIFO per key/channel).
    struct KeyGate {
        std::bitset<256> accepted;
        unsigned head=0,held=0;
        bool press(bool play,juce::uint8 velocity,juce::uint8* history) noexcept;
        bool release(int attack,juce::uint8* history) noexcept;
    };
    struct Response {
        std::array<KeyGate,128*16> gates;
        // Pianoroll messages always use channel 1. Live inputs retain the
        // original order and don't need per-velocity indexes.
        std::array<std::array<juce::uint8,256>,128> attacks{};
        std::array<juce::uint8,128> velocity{};
        std::vector<pdc::Stereo> buffer;
        double rate=0;
        int cursor=0,valid=0,ramp=0,remaining=0,current=0,next=0,target=0;
        void prepare(double, const InstrumentLayer&);
        void configure(const InstrumentLayer&,bool);
        bool map(juce::MidiMessage&,int attack=0) noexcept;
        void clearDelay() noexcept;
        void delay(juce::AudioBuffer<float>&) noexcept;
    };
    struct Voice {
        InstrumentLayer patch;
        std::unique_ptr<PluginLoad25> meter25=std::make_unique<PluginLoad25>();
        std::unique_ptr<std::atomic<bool>> failed=std::make_unique<std::atomic<bool>>(false);
        std::unique_ptr<juce::AudioProcessor> processor;
        juce::MidiBuffer midi;
        juce::AudioBuffer<float> sound; // This voice alone, so that voices can run side by side.
        bool fading=false,sounding=false;
        std::bitset<128> switches;
        bool sounded=true; // Since the last All Sound Off, see sparing().
        std::unique_ptr<Response> response=std::make_unique<Response>();
        Voice()=default;
        Voice(Voice&&)=default;
        ~Voice();
    };
    std::vector<Voice> voices;
    juce::int64 missing28=0; // AudioEngine::sources28 when a layer could not be opened
    bool ready=true, native=false, justAdded=true,tagReleases=false;
    // At a loop wrap, a Vial layer releases its notes without All Sound Off.
    bool hasVial=false, keepTails=false, live=false;
    // With its MPE switch on, Vial takes All Notes Off on channel 1 for the member
    // channels only. On channel 2 it always releases every voice, whatever the switch.
    static juce::MidiMessage softCut(const juce::MidiMessage& m){return m.isAllSoundOff()?juce::MidiMessage::allNotesOff(2):m;}
    // Vial's memory is clear already if it got no note and made no sound since its last All
    // Sound Off, as when playback starts after a stop. Clearing it again only takes time.
    static bool sparing(juce::MidiBuffer& midi,juce::MidiBuffer& spare,bool keepTails,bool live,bool& sounded);
    // Its own window has a keyboard, and those notes never pass through the host.
    static bool audible(const juce::AudioBuffer<float>& block,int samples){return block.getMagnitude(0,samples)>1.e-5f;}
    bool matches(const Track&) const;
    bool faulted()const{
        return std::any_of(voices.begin(),voices.end(),[](const auto& v){return v.failed->load(std::memory_order_relaxed)||isolate22::failed(v.processor.get());});
    }
    // Layers that a render has given up on. A worker process may end between two blocks, so
    // compare this around a block, and not faulted(), to report each one once.
    int faults()const{return (int)std::count_if(voices.begin(),voices.end(),[](const auto& v){return v.failed->load(std::memory_order_relaxed);});}
    void build(const Track&,AudioEngine&,double,int,juce::StringArray&);
    void prepare(double,int,bool);
    void reset();
    // One block in three steps. begin() and finish() belong to the audio callback. Between
    // them, every voice may be rendered on a thread of its own.
    void begin(juce::MidiBuffer&,const std::bitset<128>& mainSwitches,bool mainNative);
    void renderVoice(size_t index,int samples) noexcept;
    void finish(int samples,int latency,float* peaks=nullptr);
    void render(juce::MidiBuffer& input,const std::bitset<128>& mainSwitches,bool mainNative,int samples,int latency,float* peaks=nullptr){
        begin(input,mainSwitches,mainNative);
        for(size_t i=0;i<voices.size();++i)renderVoice(i,samples);
        finish(samples,latency,peaks);
    }
    void addTo(juce::AudioBuffer<float>&);
    void update(const Track&,bool);
private:
    juce::AudioBuffer<float> sum;
    juce::MidiBuffer filtered;
    pdc::Delay<pdc::Stereo> sync;
    std::array<std::array<juce::SmoothedValue<float>,2>,3> gains;
};
struct LayerStrip {
    juce::SmoothedValue<float> level[2],high,drive;
    float lp[2]{},coefficient=.2f;
    bool fresh=true;
    void update(const Track&,double,bool);
    void apply(juce::AudioBuffer<float>&,LayerEngine*,float* peak=nullptr);
};
}
