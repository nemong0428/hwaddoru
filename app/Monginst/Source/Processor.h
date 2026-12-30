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
// The original parameter IDs and ranges must stay stable for existing projects.
inline constexpr const char* instruments[]{"Hikari Grand","Nozomi Jazz"};
inline constexpr auto jazzRanges=[]{
    auto r=ranges;
    r[Release]={"jazzRelease","Jazz Release","%",10,400,1,100,100};
    r[HighRelease]={"jazzHighRelease","Jazz Upper Keys","%",10,400,1,100,100};
    r[LowRelease]={"jazzLowRelease","Jazz Lower Keys","%",10,400,1,100,100};
    r[Attack].id="jazzAttack";r[Attack].name="Jazz Attack";
    r[Velocity].id="jazzVelocity";r[Velocity].name="Jazz Velocity";
    r[Tune].id="jazzTune";r[Tune].name="Jazz Tune";
    r[Brightness].id="jazzBrightness";r[Brightness].name="Jazz Brightness";
    r[Body].id="jazzBody";r[Body].name="Jazz Body";
    r[Width].id="jazzWidth";r[Width].name="Jazz Stereo Width";
    r[Pan].id="jazzPan";r[Pan].name="Jazz Pan";
    r[Output].id="jazzOutput";r[Output].name="Jazz Output";
    return r;
}();
inline constexpr const auto& controlsFor(int which){return which==1?jazzRanges:ranges;}
using Values = std::array<float,Count>;
struct Patch { const char* name; Values v; };
inline constexpr std::array<Patch,5> patches{{
    {"Original", {100,7.4f,34.2f,0,100,0,0,0,100,0,0}},
    {"Tight Cut",{68,6.2f,25,0,93,0,1.1f,-1.4f,90,0,-.8f}},
    {"Bright Hook",{116,10,37,0,85,0,2.3f,-.8f,114,0,-1.6f}},
    {"Warm Verse",{155,16,52,1.2f,117,0,-2.6f,1.2f,88,0,-.5f}},
    {"Open Grand",{290,37,82,.6f,105,0,.4f,.5f,121,0,-1.4f}}
}};
inline constexpr std::array<Patch,5> jazzPatches{{
    {"Original",   {100,100,100,0,100,0,0,0,100,0,0}},
    {"Rhythm",     {68,95,85,0,92,0,1.2f,-.9f,88,0,-.8f}},
    {"Solo",       {110,115,90,0,86,0,1.8f,.3f,103,0,-1.5f}},
    {"Late Night", {125,115,98,1.4f,110,0,-2.8f,1.6f,92,0,-.8f}},
    {"Ballad",     {165,108,92,.8f,105,0,-.8f,.6f,120,0,-1.2f}}
}};
inline constexpr const auto& patchesFor(int which){return which==1?jazzPatches:patches;}
inline float jazzRelease(float base,int key,float overall,float high,float low){
    // Blend keyboard ranges across C3–C5. Preserve the bank's per-note
    // dampers (including the undamped treble) exactly at factory settings.
    if(overall==100 && high==100 && low==100)return base;
    const float mix=juce::jlimit(0.f,1.f,(key-48)/24.f);
    return juce::jlimit(.0008f,8.f,base*(overall*.01f)*((low+(high-low)*mix)*.01f));
}
juce::String valueText(int,float,bool unit=true,int which=0);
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
    double getTailLengthSeconds() const override {return instrument()?8.0:3.0;}
    bool hasEditor() const override {return true;}
    juce::AudioProcessorEditor* createEditor() override;
    int getNumPrograms() override {return 1;}
    int getCurrentProgram() override {return 0;}
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override {return instruments[instrument()];}
    void changeProgramName(int,const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*,int) override;
    juce::AudioProcessorValueTreeState state;
    int instrument() const noexcept {return selected->load(std::memory_order_relaxed)>=.5f?1:0;}
    void setInstrument(int which);
    float val(int i,int which) const noexcept {return raw[which][(size_t)i]->load(std::memory_order_relaxed);}
    float val(int i) const noexcept {return val(i,instrument());}
    std::atomic<float> c2Release{0},c6Release{0};
    void loadPatch(int index);
    int currentPatch() const;
    std::atomic<int> audition{0}; // velocity * 128 + MIDI key, zero to release
    std::atomic<bool> panic{false},ready{false};
    std::atomic<unsigned> voices{0};
    std::array<std::atomic<bool>,128> lit{};
    std::array<std::atomic<float>,2> meter{};
private:
    std::atomic<float>* selected=nullptr;
    std::array<std::atomic<float>*,Count> raw[2]{};
    struct Engine;
    std::unique_ptr<Engine> engine;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Piano)
};
}
