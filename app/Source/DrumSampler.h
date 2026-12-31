#pragma once
#include "Model.h"

namespace hw {
// Both checks read metadata only. The editor can preflight a whole drop
// before touching the track or undo stack.
juce::Result validateDrumSample(const juce::AudioFormatReader&);
juce::Result validateDrumKit(const DrumPads&);

// Construction, file I/O and resampling tables live on the graph builder.
// A partial kit remains playable while missing files are being relinked.
std::unique_ptr<juce::AudioProcessor> makeDrumSampler(const Track&, juce::String& error);
void swapDrumSamplerBank(juce::AudioProcessor& live, juce::AudioProcessor& prepared) noexcept;
bool verifyDrumSampler();
bool verifyDrumLayers11();
}
