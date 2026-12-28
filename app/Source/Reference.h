#pragma once
#include "ParametricEq.h"

namespace hw {
class Studio;
juce::Component* makeReferencePanel(Studio&);
bool verifyReference10();

// Temporary monitoring only. No settings here belong to a project, plug-in
// state, undo stack or render. All analysis compares the same stereo frames.
struct ReferenceMonitor {
    struct Reading {
        std::atomic<float> rms{-100.f},peak{-100.f};
        EqSpectrum spectrum;
    } meters[2];
    std::atomic<int> measuredMs{0};
    std::atomic<bool> available{false},listenB{false};
    std::atomic<float> trimDb[2]{};
    std::atomic<bool> restart{false};

    // The engine guard protects the selected ID and all graph configuration.
    bool enabled=false,session=false,paired=false;
    unsigned panelGeneration=0; // Only accessed by the message thread.
    juce::String referenceId;
    juce::AudioBuffer<float> second;
    void prepare(double sampleRate,int blockSize);
    void clear() noexcept;
    void process(juce::AudioBuffer<float>&,int offset,int count,float master,bool measure) noexcept;
    bool match() noexcept;
    void unmatch() noexcept;

    // Entire passages captured in parallel before the A/B crossfade. The
    // reader only gets numbers, never PCM, and never blocks the audio thread.
    struct Passage {
        enum Metric { rms, peak, low, mid, high, side, count };
        std::array<std::array<float,count>,2> values{};
        double seconds=0;
    };
    void beginPassage() noexcept;
    bool measuringPassage()const noexcept {return requested.load()!=0;}
    Passage endPassage() noexcept;
private:
    struct Integrator {
        std::array<double,Passage::count> sums{};
        double lp[2]{},wide[2]{};
        void add(float,float,float,double,double) noexcept;
    };
    std::array<Integrator,2> passage{};
    struct Publication {
        std::array<std::array<std::atomic<double>, Passage::count>,2> energy{};
        std::atomic<double> seconds{0};
        std::atomic<uint64_t> samples{0};
        std::atomic<unsigned> stamp{0},token{0};
    } finished;
    static_assert(std::atomic<double>::is_always_lock_free && std::atomic<uint64_t>::is_always_lock_free);
    std::atomic<unsigned> requested{0};
    unsigned counter=0; // message thread only
    unsigned working=0; // audio thread only
    uint64_t integrated=0;
    double aLow=0,aHigh=0;
    void publishPassage() noexcept;
    double rate=48000;
    int bucketSize=4800,frame=0,head=0,history=0;
    struct Meter {
        std::array<double,30> energy{};
        std::array<float,30> peak{};
        double sum=0;
        float high=0;
    } accumulators[2];
    juce::SmoothedValue<float> crossfade,trim[2];
    void publish() noexcept;
};
}
