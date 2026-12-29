#pragma once
#include "Model.h"
#include <array>
#include <cmath>

namespace hw {

// Stereo-linked peak compressor and a 12 dB/octave Butterworth high-pass.
// The filter keeps integrator state across blocks and cutoff changes.
class Dynamics {
public:
    void prepare(double rate) {
        sampleRate = rate >= 8000. ? rate : 48000.;
        reset();
    }

    void reset() {
        channels = {};
        reductionGain = 1.f;
        lastCutoff = -1;
        lastAttack = lastRelease = -1;
        makeup.reset(sampleRate, .005);
        makeup.setCurrentAndTargetValue(1.f);
    }

    float gainReduction() const noexcept {
        return -juce::Decibels::gainToDecibels((float)reductionGain,-96.f);
    }
    void process(juce::AudioBuffer<float>& buffer, const Track& track,
                 const juce::AudioBuffer<float>* key=nullptr) {
        process(buffer,track,key,track.highPassHz,track.compressorThreshold,track.makeupDb);
    }
    void process(juce::AudioBuffer<float>& buffer,const Track& track,
                 const juce::AudioBuffer<float>* key,float highPassHz,
                 float thresholdDb,float makeupDb) {
        if (buffer.getNumChannels() < 2)
            return;
        const bool filtering = highPassHz > 0;
        const bool compressing = thresholdDb < 0 && track.compressorRatio > 1;
        if (lastCutoff != highPassHz) {
            if (filtering) {
                const double cutoff = juce::jlimit(1., sampleRate * .45, (double)highPassHz);
                g = (float)std::tan(juce::MathConstants<double>::pi * cutoff / sampleRate);
                a = 1.f / (1.f + g * (g + damping));
            } else {
                channels = {};
            }
            lastCutoff = highPassHz;
        }
        if (lastAttack != track.compressorAttack || lastRelease != track.compressorRelease) {
            attack = timeCoefficient(track.compressorAttack);
            release = timeCoefficient(track.compressorRelease);
            lastAttack = track.compressorAttack;
            lastRelease = track.compressorRelease;
        }
        makeup.setTargetValue(juce::Decibels::decibelsToGain(makeupDb));
        if (!filtering && !compressing && !makeup.isSmoothing() && makeupDb == 0 &&
            reductionGain == 1.f)
            return;

        const int samples = buffer.getNumSamples();
        const auto quiet = [samples](const juce::AudioBuffer<float>& b) {
            return b.getMagnitude(0, 0, samples) == 0 && b.getMagnitude(1, 0, samples) == 0;
        };
        const bool silent = quiet(buffer);
        if (!makeup.isSmoothing() && reductionGain == 1.f) {
            // Silence stays silence once the filter has settled. A key signal
            // still has to move the gain.
            if (silent && settled() && (!compressing || !key || quiet(*key)))
                return;
            if (!compressing) {
                // Only the filter and a fixed gain.
                if (filtering) {
                    highPass(buffer.getWritePointer(0), buffer.getWritePointer(1), samples);
                    if (silent) settle();
                }
                const float gain = makeup.getCurrentValue();
                if (gain != 1.f)
                    for (int ch = 0; ch < 2; ++ch) {
                        auto* data = buffer.getWritePointer(ch);
                        for (int i = 0; i < samples; ++i) data[i] *= gain;
                    }
                return;
            }
        }
        const float threshold = juce::Decibels::decibelsToGain(thresholdDb);
        const float slope = 1.f - 1.f / juce::jmax(1.f, track.compressorRatio);
        auto* left = buffer.getWritePointer(0);
        auto* right = buffer.getWritePointer(1);
        const auto* detectL=key?key->getReadPointer(0):left;
        const auto* detectR=key?key->getReadPointer(1):right;
        for (int i = 0; i < samples; ++i) {
            if (filtering) {
                left[i] = highPass(left[i], channels[0]);
                right[i] = highPass(right[i], channels[1]);
            }
            const float peak = juce::jmax(std::abs(detectL[i]), std::abs(detectR[i]));
            const float target = compressing && peak > threshold ? std::pow(threshold / peak, slope) : 1.f;
            // Use a short release when switching the compressor off. A long release
            // must not keep the channel attenuated after bypass.
            const float coefficient = !compressing ? .025f : target < reductionGain ? attack : release;
            reductionGain += (target - reductionGain) * coefficient;
            if (target == 1.f && reductionGain > .99999)
                reductionGain = 1.f;
            const float gain = (float)reductionGain * makeup.getNextValue();
            left[i] *= gain;
            right[i] *= gain;
        }
        if (silent) settle();
    }

private:
    struct State {
        float band = 0, low = 0;
    };
    std::array<State, 2> channels{};
    static constexpr float damping = 1.41421356f;
    double sampleRate = 48000.;
    float a = 1, g = 0, lastCutoff = -1;
    float lastAttack = -1, lastRelease = -1, attack = 0, release = 0;
    double reductionGain = 1;
    juce::SmoothedValue<float> makeup;

    float timeCoefficient(float ms) const {
        return (float)-std::expm1(-1000. / (sampleRate * juce::jmax(.1f, ms)));
    }

    bool settled() const noexcept {
        for (const auto& s : channels) if (s.band != 0 || s.low != 0) return false;
        return true;
    }
    // Drop the rest of a tail that is far below any audio.
    void settle() noexcept {
        for (const auto& s : channels)
            if (std::abs(s.band) > 1.e-30f || std::abs(s.low) > 1.e-30f) return;
        channels = {};
    }
    // The same as below for both sides in one pass.
    void highPass(float* left, float* right, int samples) noexcept {
        float band[2]{channels[0].band, channels[1].band}, low[2]{channels[0].low, channels[1].low};
        for (int i = 0; i < samples; ++i) {
            const float in[2]{left[i], right[i]};
            float high[2];
            for (int ch = 0; ch < 2; ++ch) {
                high[ch] = (in[ch] - (damping + g) * band[ch] - low[ch]) * a;
                const float b = g * high[ch] + band[ch];
                band[ch] = g * high[ch] + b;
                const float l = g * b + low[ch];
                low[ch] = g * b + l;
            }
            left[i] = high[0];
            right[i] = high[1];
        }
        for (size_t ch = 0; ch < 2; ++ch) channels[ch] = {band[ch], low[ch]};
    }
    float highPass(float sample, State& state) const {
        const float high = (sample - (damping + g) * state.band - state.low) * a;
        const float band = g * high + state.band;
        state.band = g * high + band;
        const float low = g * band + state.low;
        state.low = g * band + low;
        return high;
    }
};

inline bool verifyDynamics() {
    Dynamics processor;
    Track track;
    juce::AudioBuffer<float> block(2, 256);
    auto run = [&](int blocks) {
        for (int i = 0; i < blocks; ++i) {
            std::fill_n(block.getWritePointer(0), block.getNumSamples(), 1.f);
            std::fill_n(block.getWritePointer(1), block.getNumSamples(), .25f);
            processor.process(block, track);
        }
    };
    auto matches = [&](float expected, float tolerance) {
        return std::abs(block.getSample(0, 255) - expected) <= tolerance &&
               std::abs(block.getSample(1, 255) - expected * .25f) <= tolerance;
    };
    for (double rate : {44100., 96000.}) {
        processor.prepare(rate);
        run(1);
        if (!matches(1.f, 0.f)) return false;
        // The louder channel drives a single gain reduction for both channels.
        // A 0 dB input is 12 dB over threshold, reduced to 3 dB over at 4:1.
        track.compressorThreshold = -12.f;
        track.compressorRatio = 4.f;
        track.compressorAttack = 2.f;
        track.compressorRelease = 1000.f;
        run(16);
        if (!matches(juce::Decibels::decibelsToGain(-9.f), .0001f)) return false;
        track.compressorThreshold = 0;
        run(3);
        if (!matches(1.f, 0.f)) return false;
        track.highPassHz = 80;
        run(32);
        if (!matches(0.f, .0001f)) return false;
        track.highPassHz = 0;
        track.makeupDb = 6;
        run(4);
        if (!matches(juce::Decibels::decibelsToGain(6.f), .0001f)) return false;
        track.makeupDb = 0;
        processor.reset();
        run(1);
        if (!matches(1.f, 0.f)) return false;
    }
    return true;
}

} // namespace hw
