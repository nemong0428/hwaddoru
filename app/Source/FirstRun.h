#pragma once
#include <JuceHeader.h>
namespace hw {
juce::Component* makeFirstRun(std::function<void()> ready, bool initial=true);
}
