#pragma once
#include <JuceHeader.h>

namespace hw {
class Studio;
juce::Component* makeBrowser(Studio&);
bool verifyBrowserCatalog();
bool verifyBrowser10();
}
