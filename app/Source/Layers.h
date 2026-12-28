#pragma once
#include "Model.h"

namespace hw {
class Studio;
class AudioEngine;
juce::Component* makeLayers(Studio&);
bool verifyLayers10();
bool verifyLayers13();
// Zero means no Note On is sent to this layer.
int layerVelocity(const InstrumentLayer&, int velocity) noexcept;
bool layerPatch(const Track&, InstrumentLayer&);
juce::String layerName(const InstrumentLayer&);
int matchLayerLevels(Track&,AudioEngine&);
}
