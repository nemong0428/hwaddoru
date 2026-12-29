#pragma once
#include "Studio.h"
namespace hw {
juce::Component* makeKeyEditor(Studio&);
juce::Component* makeAudioEditor(Studio&);
juce::Component* makeTimeline(Studio&);
juce::Component* makeExportDialog(Studio&,bool stems=false);
juce::Component* makeMixer(Studio&);
juce::Component* makeSampleEditor(Studio&,const juce::String& library);
void drawWave(juce::Graphics&,const AudioAsset&,juce::Rectangle<float>,double start,double duration,juce::Colour,bool reversed=false);
}
