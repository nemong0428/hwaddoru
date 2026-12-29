#pragma once
#include "Model.h"

namespace hw {
class Studio;
std::unique_ptr<juce::Component> createEqPanel(Studio&, bool master);
bool verifyEq09();

// Six stereo biquads. The inactive bank is warmed and faded in on live edits.
// Stable filters are never interpolated across unrelated shapes.
class ParametricEq {
public:
    void reset() noexcept;
    void process(juce::AudioBuffer<float>&, const EqSettings&, double sampleRate) noexcept;
private:
    struct Filter {
        std::array<double,5> c{};
        double z1[2]{}, z2[2]{};
    };
    struct Bank {
        EqSettings settings;
        std::array<Filter,6> filters;
        int count=0;
        void configure(const EqSettings&, double rate) noexcept;
        void run(float*, float*, int samples) noexcept;
        bool settled() const noexcept;
        void settle() noexcept;
    } banks[2];
    std::array<float,512> scratchL{}, scratchR{};
    double rate=0;
    int current=0, remaining=0, fadeSamples=0;
};

// One single-producer FIFO for each of the Track and Master windows. The audio
// callback never waits for a spectrum frame and the UI owns all FFT work.
struct EqSpectrum {
    unsigned generation=0; // UI reader ownership
    static constexpr int size=4096, capacity=4*size;
    std::atomic<int> source{-1};
    void push(const juce::AudioBuffer<float>&, int index, double rate) noexcept;
    int consume(float*, float*, double& rate) noexcept;
    void discard() noexcept;
    void setRate(double hz) noexcept {sampleRate.store(hz,std::memory_order_relaxed);}
    double rate() const noexcept {return sampleRate.load(std::memory_order_relaxed);}
private:
    juce::AbstractFifo fifo{capacity};
    std::array<float,capacity> left{}, right{};
    std::atomic<double> sampleRate{48000};
};
}
