#pragma once
#include "Model.h"
namespace hw {
inline juce::String instrumentLabel(const Track& t) {
    if(t.instrument=="vst3" && t.pluginXml.contains("name=\"Vial\"") && t.pluginXml.contains("Vial Audio"))
        return "Vial";
    if(t.instrument=="vst3" && t.pluginXml.contains("name=\"Monginst\"") && t.pluginXml.contains("nemong"))
        return "Monginst";
    return instrumentName(t.instrument);
}
}
