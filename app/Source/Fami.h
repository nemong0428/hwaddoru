#pragma once
#include "Language.h"
namespace hw {
std::unique_ptr<juce::AudioProcessor> createFamiInstrument(double,int,juce::AudioPluginFormatManager&,juce::String&);
bool famiRenderHealthy(const juce::AudioProcessor*);
bool famiPreviewPending(const juce::AudioProcessor*);
juce::String famiRuntimeError(const juce::AudioProcessor*);
void saveFamiPatch(juce::AudioProcessor&,juce::MemoryBlock&,bool cached25=false);
void loadFamiPatch(juce::AudioProcessor&,const juce::MemoryBlock&);
bool runFamiTests(const juce::File&);
#if JUCE_MAC
juce::File famiFolder();
#endif
}
