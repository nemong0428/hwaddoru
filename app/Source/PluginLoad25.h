#pragma once
#include <JuceHeader.h>
namespace hw {
// One audio writer per processor. No registry, allocation or lock on that path.
// Keep elapsed time per sample so split automation blocks remain comparable.
struct PluginLoad25 {
    std::atomic<float> ticksPerFrame{0};
    std::atomic<juce::int64> last{0};
    void finish(juce::int64 start,int frames) noexcept {
        const auto now=juce::Time::getHighResolutionTicks();
        if(frames<=0||now<start)return;
        const float value=(float)(now-start)/frames;
        const float avg=ticksPerFrame.load(std::memory_order_relaxed);
        ticksPerFrame.store(avg>0?avg+(value-avg)*juce::jmin(1.f,frames/12000.f):value,std::memory_order_relaxed);
        last.store(now,std::memory_order_relaxed);
    }
    float load(double rate)const noexcept {
        const auto hz=juce::Time::getHighResolutionTicksPerSecond();
        if(juce::Time::getHighResolutionTicks()-last.load(std::memory_order_relaxed)>hz)return 0;
        return (float)(100.*rate*ticksPerFrame.load(std::memory_order_relaxed)/hz);
    }
};
struct ProcessorRow25 {
    juce::String slot, name;
    float load=0;
    bool failed=false;
};
}
