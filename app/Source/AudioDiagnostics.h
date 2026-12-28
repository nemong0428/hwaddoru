#pragma once
#include <JuceHeader.h>

namespace hw {
class Studio;
juce::Component* makeAudioDiagnostics(Studio&);
bool verifyAudioDiagnostics();
}
