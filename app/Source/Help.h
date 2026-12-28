#pragma once
#include <JuceHeader.h>
namespace hw {
juce::Component* makeHelp(std::function<void()> close, std::function<void(bool)> practice={}, bool setup=false);
}
