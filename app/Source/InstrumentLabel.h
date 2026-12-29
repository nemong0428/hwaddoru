#pragma once
#include "Model.h"
#include "SampleLibrary.h"
namespace hw {
// Monginst is a library like VCSL. These are the sounds inside it. Its plug-in has
// one so far: a second one also needs a way to tell the plug-in which one to play.
inline const juce::StringArray& monginstSounds() {
    static const juce::StringArray sounds{"Hikari Grand"};
    return sounds;
}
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
    return isMonginst(t)?monginstSounds()[0]:instrumentLabel(t);
}
}
