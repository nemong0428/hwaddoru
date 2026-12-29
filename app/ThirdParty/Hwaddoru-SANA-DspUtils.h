#pragma once
#include <JuceHeader.h>

// Hwaddoru, 2026-12-29. GPLv3 like SANA 8BIT VST.
// The chip generates the same signal on both channels. Run its 20 kHz
// low-pass once at the oscillator rate, keeping the first sample of each
// group. JUCE designs the biquad. The loop below is JUCE's own arithmetic,
// without looking up the coefficients again for every sample.
class AntiAliasFilter {
 public:
  void prepare(double rate, int oversampling) {
    factor = oversampling;
    const double hz = rate * factor;
    const dsp::IIR::Coefficients<float> design(
        dsp::IIR::ArrayCoefficients<float>::makeLowPass(
            hz, (float)jmin(20000.0, 0.49 * hz), 0.25f));
    jassert(design.getFilterOrder() == 2);
    std::copy_n(design.getRawCoefficients(), 5, c);
    reset();
  }

  void reset() { first = second = 0.0f; }

  void process(float* out, const float* up, int start, int end) {
    const float* input = up + start * factor;
    float z1 = first, z2 = second;
    auto next = [&](float sample) {
      const float output = (c[0] * sample) + z1;
      z1 = (c[1] * sample) - (c[3] * output) + z2;
      z2 = (c[2] * sample) - (c[4] * output);
      return output;
    };
    for (int n = start; n < end; ++n) {
      out[n] = next(*input++);
      for (int i = 1; i < factor; ++i) next(*input++);
    }
    dsp::util::snapToZero(z1);
    dsp::util::snapToZero(z2);
    first = z1;
    second = z2;
  }

 private:
  float c[5]{}, first = 0, second = 0;
  int factor = 1;
};
