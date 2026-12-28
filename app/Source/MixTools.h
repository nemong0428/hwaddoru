#pragma once
#include "Model.h"
#include "BusRouting.h"
namespace hw {
class Studio;
juce::Component* makeRoutingMatrix(Studio&);
juce::Component* makeAnalysis(Studio&);
juce::Component* makeSoundFx14(Studio&);
juce::Component* makeMasterTools14(Studio&);
bool verifyMasterTools14();
bool verifyMixTools12();
bool verifyMatrix12();
}
