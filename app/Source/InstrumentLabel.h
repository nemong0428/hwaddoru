#pragma once
#include "Model.h"
#include "SampleLibrary.h"
namespace hw {
// Monginst is a library like VCSL. These are the sounds inside it, in the order of the
// plug-in's "instrument" setting. The choice lives in the plug-in state of a track or layer;
// an empty state plays the first one.
const juce::StringArray& monginstSounds();
int monginstSound(const juce::String& state);
// The same state with another sound chosen. The knobs of every sound are kept.
juce::String withMonginstSound(const juce::String& state,int sound);
bool verifyMonginstState();
inline bool isMonginst(const Track& t) {
    return t.instrument=="vst3" && t.pluginXml.contains("name=\"Monginst\"") && t.pluginXml.contains("nemong");
}
inline juce::String instrumentLabel(const Track& t) {
    if(t.instrument=="vst3" && t.pluginXml.contains("name=\"Vial\"") && t.pluginXml.contains("Vial Audio"))
        return "Vial";
    if(isMonginst(t))return "Monginst";
    return instrumentName(t.instrument);
}
// The sound a track plays: the patch of a library, or the instrument's own name.
inline juce::String soundLabel(const Track& t) {
    if(isSampleLibrary(t.instrument))return samplePatchName(t.instrument,t.samplePatch);
    return isMonginst(t)?monginstSounds()[monginstSound(t.pluginState)]:instrumentLabel(t);
}
}
