#pragma once
#include <JuceHeader.h>

namespace hw {
class Studio;
juce::Component* makeDrumSamplerEditor(Studio&, juce::String trackId);
bool verifyDrumSamplerEditor();
}
