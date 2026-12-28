#pragma once
#include <JuceHeader.h>
#include <array>

namespace mong {
enum Id { Release, HighRelease, LowRelease, Attack, Velocity, Tune, Brightness, Body, Width, Pan, Output, Count };
struct Range {
    const char* id; const char* name; const char* unit;
    float lo, hi, step, def, centre;
};
inline constexpr std::array<Range,Count> ranges{{
    {"release","Release","%", 10,1600,1,100,140},
    {"highRelease","High Release","ms", 1,250,.1f,7.4f,22},
    {"lowRelease","Low Release","ms", 2,750,.1f,34.2f,75},
    {"attack","Attack","ms", 0,100,.1f,0,12},
    {"velocity","Velocity","%", 0,200,1,100,100},
    {"tune","Tune","ct", -100,100,1,0,0},
    {"brightness","Brightness","dB", -12,12,.1f,0,0},
    {"body","Body","dB", -12,12,.1f,0,0},
    {"stereoWidth","Stereo Width","%", 0,180,1,100,100},
    {"pan","Pan","%", -100,100,1,0,0},
    {"output","Output","dB", -60,12,.1f,0,-6}
}};
using Values = std::array<float,Count>;
struct Patch { const char* name; Values v; };
inline constexpr std::array<Patch,5> patches{{
    {"Original", {100,7.4f,34.2f,0,100,0,0,0,100,0,0}},
    {"Tight Cut",{68,6.2f,25,0,93,0,1.1f,-1.4f,90,0,-.8f}},
    {"Bright Hook",{116,10,37,0,85,0,2.3f,-.8f,114,0,-1.6f}},
    {"Warm Verse",{155,16,52,1.2f,117,0,-2.6f,1.2f,88,0,-.5f}},
    {"Open Grand",{290,37,82,.6f,105,0,.4f,.5f,121,0,-1.4f}}
}};
juce::String valueText(int,float,bool unit=true);
class Piano final: public juce::AudioProcessor {
public:
    Piano();
    ~Piano() override;
    void prepareToPlay(double,int) override;
    void releaseResources() override;
    void reset() override;
    void processBlock(juce::AudioBuffer<float>&,juce::MidiBuffer&) override;
    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        return l.getMainOutputChannelSet()==juce::AudioChannelSet::stereo() && l.getMainInputChannelSet().isDisabled();
    }
    const juce::String getName() const override {return "Monginst";}
    bool acceptsMidi() const override {return true;}
    bool producesMidi() const override {return false;}
    bool isMidiEffect() const override {return false;}
    double getTailLengthSeconds() const override {return 3.0;}
    bool hasEditor() const override {return true;}
    juce::AudioProcessorEditor* createEditor() override;
    int getNumPrograms() override {return 1;}
    int getCurrentProgram() override {return 0;}
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override {return "Pop Cut Grand";}
    void changeProgramName(int,const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*,int) override;
    juce::AudioProcessorValueTreeState state;
    std::array<std::atomic<float>*, Count> raw{};
    float val(int i) const noexcept {return raw[(size_t)i]->load(std::memory_order_relaxed);}
    void loadPatch(int index);
    int currentPatch() const;
    std::atomic<int> audition{0}; // velocity * 128 + MIDI key, zero to release
    std::atomic<bool> panic{false},ready{false};
    std::atomic<unsigned> voices{0};
    std::array<std::atomic<bool>,128> lit{};
    std::array<std::atomic<float>,2> meter{};
private:
    struct Engine;
    std::unique_ptr<Engine> engine;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Piano)
};
}
