#pragma once
#include <algorithm>
#include <array>
#include <cmath>
namespace hw {
class ResampleKernel {
    static constexpr int taps = 32, phases = 256;
    std::array<std::array<float, taps>, phases> table{};

  public:
    ResampleKernel(double input, double output) {
        const double cutoff = .96 * std::min(1., output / input);
        constexpr double pi = 3.14159265358979323846;
        for (int p = 0; p < phases; ++p) {
            double sum = 0;
            for (int i = 0; i < taps; ++i) {
                double x = i - (taps / 2 - 1) - p / (double)phases;
                double w = .5 + .5 * std::cos(pi * x / (taps / 2));
                double h = std::abs(x) < 1.e-10 ? cutoff : std::sin(pi * cutoff * x) / (pi * x);
                table[p][i] = (float)(h * w);
                sum += h * w;
            }
            for (auto &w : table[p])
                w /= float(sum);
        }
    }
    float read(const float *src, int length, double pos) const {
        int base = (int)pos, phase = std::clamp(int((pos - base) * phases), 0, phases - 1);
        float result = 0;
        const int first = base - (taps / 2 - 1);
        if (first >= 0 && first <= length - taps) {
            const auto &weights = table[phase];
            for (int i = 0; i < taps; ++i)
                result += src[first + i] * weights[i];
            return result;
        }
        for (int i = 0; i < taps; ++i)
            result += src[std::clamp(base + i - (taps / 2 - 1), 0, length - 1)] * table[phase][i];
        return result;
    }
};
} // namespace hw
