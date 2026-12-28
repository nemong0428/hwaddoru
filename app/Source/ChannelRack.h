#pragma once
#include <JuceHeader.h>

namespace hw {
class Studio;
juce::Component* makeChannelRack(Studio&);
bool verifyRackEditing();
}
