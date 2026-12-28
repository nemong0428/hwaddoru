#pragma once
#include "Audio.h"
#include <array>
#include <atomic>
#include <memory>

namespace hw::pdc {
// Storage is allocated when the graph is built, never from the audio callback.
// Each track or master chain may introduce up to 65,536 samples of delay.
constexpr int limit = 1 << 16;
struct Stereo { float left, right; };

template<class Frame, int Capacity = limit>
class Delay {
    static_assert((Capacity & (Capacity - 1)) == 0);
    // A valid-count guard lets us clear the line in constant time. Unwritten
    // frames are never read, even after increasing a delay or seeking.
    std::unique_ptr<Frame[]> data{new Frame[Capacity]};
    int write = 0, valid = 0;
public:
    void clear() noexcept { write = valid = 0; }
    Frame previous(int distance) const noexcept {
        if(distance<1||distance>valid)return {};
        return data[(write + Capacity - distance) & (Capacity - 1)];
    }
    Frame push(Frame value, int samples, Frame before = {}) noexcept {
        if (samples == 0) { clear(); return value; }
        const auto output = samples <= valid ? data[(write + Capacity - samples) & (Capacity - 1)] : before;
        data[write] = value;
        write = (write + 1) & (Capacity - 1);
        if (valid < Capacity) ++valid;
        return output;
    }
};

inline void alignStereo(Delay<Stereo>& fifo,juce::AudioBuffer<float>& buffer,int samples) noexcept {
    if (samples==0) {fifo.clear();return;}
    auto* l=buffer.getWritePointer(0);
    auto* r=buffer.getWritePointer(1);
    for(int n=0;n<buffer.getNumSamples();++n) {
        auto aligned=fifo.push({l[n],r[n]},samples);
        l[n]=aligned.left;r[n]=aligned.right;
    }
}

// JUCE's getLatencySamples() reads plain processor state. Capture updates at
// their source instead of polling a mutable plug-in on the render thread.
struct Reporter final : private juce::AudioProcessorListener {
    Reporter() = default;
    Reporter(const Reporter&) = delete;
    Reporter& operator=(const Reporter&) = delete;
    ~Reporter() override { observe(nullptr); }

    void observe(juce::AudioProcessor* source) {
        if(processor==source)return;
        if(processor)processor->removeListener(this);
        processor=source;
        if(processor)processor->addListener(this);
        update();
    }
    void update() noexcept {
        latency.store(processor ? juce::jmax(0,processor->getLatencySamples()) : 0,
                      std::memory_order_relaxed);
    }
    int samples() const noexcept {return latency.load(std::memory_order_relaxed);}
private:
    juce::AudioProcessor* processor=nullptr;
    std::atomic<int> latency{0};
    void audioProcessorParameterChanged(juce::AudioProcessor*,int,float) override {}
    void audioProcessorChanged(juce::AudioProcessor* changed,const ChangeDetails& changes) override {
        if(changes.latencyChanged)
            latency.store(juce::jmax(0,changed->getLatencySamples()),std::memory_order_relaxed);
    }
};

struct Rack {
    std::array<Reporter,8> taps;
    void observe(const std::vector<RackEntry>& fx) {
        for(size_t i=0;i<taps.size();++i)taps[i].observe(i<fx.size()?fx[i].plugin.get():nullptr);
    }
    int at(size_t index) const noexcept {return index<taps.size()?taps[index].samples():0;}
    int samples(const std::vector<EffectSlot>& fx) const noexcept {
        std::int64_t sum=0;
        for(size_t i=0;i<fx.size()&&i<taps.size();++i){
            int cost=fx[i].bypass?0:taps[i].samples();
            if(fx[i].parallelNext&&i+1<fx.size()&&i+1<taps.size()){
                ++i;
                if(!fx[i].bypass)cost=juce::jmax(cost,taps[i].samples());
            }
            sum+=cost;
        }
        return (int)juce::jmin<std::int64_t>(limit+1,sum);
    }
};

struct TrackTiming {
    Reporter instrument;
    Rack inserts;
    Delay<Stereo> output;
    std::unique_ptr<Delay<Stereo>> media;
    Delay<float> level,pan;
    int source=0, input=0, total=0, wait=0, flush=0;
    int sourceFlush=0;
    bool needKey=false, running=false;
    bool active=false;
    void clear() noexcept {
        if(media)media->clear();
        output.clear();level.clear();pan.clear();
    }
};
} // namespace hw::pdc
