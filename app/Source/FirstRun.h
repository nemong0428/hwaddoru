#pragma once
#include "SetupScan.h"
namespace hw {
bool verifySetupPanel();
juce::Component* makeFirstRun(std::function<void(bool close)> ready, setup::Selection focus={});
}
