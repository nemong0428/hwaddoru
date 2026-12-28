#pragma once
#include "Model.h"
namespace hw {
std::unique_ptr<juce::AudioProcessor> makeSoundFont(const Track &, juce::String &error);
}
