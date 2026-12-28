#pragma once
#include <JuceHeader.h>

namespace hw {
class Studio;
juce::Component* makeSampleBrowser(Studio&);
juce::File sampleFileFromDrag(const juce::DragAndDropTarget::SourceDetails&);
bool verifySampleBrowser10();
}
