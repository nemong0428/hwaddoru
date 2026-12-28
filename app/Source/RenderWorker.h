#pragma once
#include "PluginLoad25.h"
#include "Model.h"
#include "AudioThread.h"
namespace hw {
// Exactly one in-flight block owns the scratch storage. Late results are
// discarded by the audio thread before the next submission.
class RenderWorker final : private juce::Thread, public juce::AudioPlayHead {
  public:
    PluginLoad25 meter25;
    RenderWorker(juce::AudioProcessor &p, int capacity)
        : Thread("FAMISYNTH render"), processor(p), buffer(2, capacity) {
        midi.ensureSize(65536);
        processor.setPlayHead(this);
        startThread(Priority::high);
    }
    ~RenderWorker() override {
        signalThreadShouldExit();
        signal.signal();
        stopThread(-1);
        processor.setPlayHead(nullptr);
    }
    bool submit(const juce::MidiBuffer &events, int count, juce::Optional<PositionInfo> pos) {
        if (state.load(std::memory_order_acquire) == 2)
            state.store(0);
        if (state.load() != 0)
            return false;
        midi.clear();
        midi.addEvents(events, 0, -1, 0);
        frames = count;
        position = pos;
        state.store(1, std::memory_order_release);
        signal.signal();
        return true;
    }
    bool collect(juce::AudioBuffer<float> &out, double deadline) {
        while (state.load(std::memory_order_acquire) != 2) {
            if (juce::Time::getMillisecondCounterHiRes() >= deadline)
                return false;
            juce::Thread::yield();
        }
        for (int ch = 0; ch < 2; ++ch)
            out.copyFrom(ch, 0, buffer, ch, 0, frames);
        state.store(0, std::memory_order_release);
        return true;
    }
    juce::Optional<PositionInfo> getPosition() const override {
        return position;
    }

  private:
    void run() override {
        AudioThreadClass priority;
        priority.live(true);
        while (!threadShouldExit()) {
            signal.wait(-1);
            if (threadShouldExit())
                break;
            if (state.load(std::memory_order_acquire) != 1)
                continue;
            juce::AudioBuffer<float> view(buffer.getArrayOfWritePointers(), 2, frames);
            view.clear();
            auto start=juce::Time::getHighResolutionTicks();
            processor.processBlock(view, midi);
            meter25.finish(start,frames);
            state.store(2, std::memory_order_release);
        }
    }
    juce::AudioProcessor &processor;
    juce::AudioBuffer<float> buffer;
    juce::MidiBuffer midi;
    juce::WaitableEvent signal;
    std::atomic<int> state{0};
    int frames = 0;
    juce::Optional<PositionInfo> position;
};
} // namespace hw
