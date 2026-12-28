#pragma once
#include "GUI/StudioStyle.h"
namespace hw {
struct Theme : studio_ui::LookAndFeel {
    Theme();
    void drawButtonBackground(juce::Graphics&,juce::Button&,const juce::Colour&,bool,bool) override;
    void drawButtonText(juce::Graphics&,juce::TextButton&,bool,bool) override;
    void drawAlertBox(juce::Graphics&,juce::AlertWindow&,const juce::Rectangle<int>&,juce::TextLayout&) override;
    void drawLevelMeter(juce::Graphics&,int width,int height,float level) override;
};
// Shows a message box and returns at once. Without a callback JUCE runs a nested
// message loop here, which paints and fires timers while the caller is half done.
void notice(juce::MessageBoxIconType,const juce::String& title,const juce::String& text,
            const juce::String& button={},juce::Component* owner=nullptr,std::function<void()> closed={});
// Collects the errors of one event into a single box, in order.
class Notices {
public:
    void add(const juce::String& text);
    // Runs at once, or after the user has closed every box. Only the latest request is kept.
    void after(std::function<void()> next);
private:
    void show();
    juce::StringArray texts;
    std::function<void()> waiting;
    bool open=false;
    JUCE_DECLARE_WEAK_REFERENCEABLE(Notices)
};
bool verifyNotice();
bool verifyLevelMeter();
}
