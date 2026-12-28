#pragma once
#include <JuceHeader.h>

// Hwaddoru, 2026-12-28. GPLv3 like SANA 8BIT VST.
// The chip generates the same signal on both channels. Run its 20 kHz
// low-pass once at the oscillator rate, keeping the first sample of each
// group. JUCE designs the biquad and maintains its state between blocks.
class AntiAliasFilter {
 public:
  void prepare(double rate, int oversampling) {
    factor = oversampling;
    const double hz = rate * factor;
    *filter.coefficients = dsp::IIR::ArrayCoefficients<float>::makeLowPass(
        hz, (float)jmin(20000.0, 0.49 * hz), 0.25f);
    reset();
  }

  void reset() { filter.reset(); }

  void process(AudioBuffer<float>& out, const AudioBuffer<float>& up, int start, int end) {
    const float* input = up.getReadPointer(0, start * factor);
    for (int n = start; n < end; ++n) {
      const float sample = filter.processSample(*input++);
      for (int i = 1; i < factor; ++i)
        filter.processSample(*input++);
      for (int channel = 0; channel < out.getNumChannels(); ++channel)
        out.setSample(channel, n, sample);
    }
    filter.snapToZero();
  }

 private:
  dsp::IIR::Filter<float> filter;
  int factor = 1;
};
