#pragma once
#include <JuceHeader.h>

namespace hw {
class Studio;
juce::Component* makePresetLibrary(Studio&, bool master, bool sound=false);
bool verifyPresetLibrary09();
}
