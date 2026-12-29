#pragma once
#include "GUI/StudioStyle.h"
namespace hw {
juce::Font galmuri(float height, bool bold = false);
struct Theme : studio_ui::LookAndFeel {
    Theme();
    juce::Font getTextButtonFont(juce::TextButton&,int height) override;
    juce::Font getAlertWindowTitleFont() override { return galmuri(18.f,true); }
    juce::Font getAlertWindowMessageFont() override { return galmuri(16.f); }
    juce::Font getAlertWindowFont() override { return galmuri(16.f); }
    void drawButtonBackground(juce::Graphics&,juce::Button&,const juce::Colour&,bool,bool) override;
    void drawButtonText(juce::Graphics&,juce::TextButton&,bool,bool) override;
    void drawAlertBox(juce::Graphics&,juce::AlertWindow&,const juce::Rectangle<int>&,juce::TextLayout&) override;
    void drawComboBox(juce::Graphics&,int,int,bool,int,int,int,int,juce::ComboBox&) override;
    void drawComboBoxTextWhenNothingSelected(juce::Graphics&,juce::ComboBox&,juce::Label&) override;
    void drawToggleButton(juce::Graphics&,juce::ToggleButton&,bool,bool) override;
    void drawPopupMenuItem(juce::Graphics&,const juce::Rectangle<int>&,bool separator,bool active,bool highlighted,bool ticked,
                           bool subMenu,const juce::String&,const juce::String& keys,const juce::Drawable*,const juce::Colour*) override;
    void drawLevelMeter(juce::Graphics&,int width,int height,float level) override;
};
// Mute and Solo have the same colours in every window.
void styleMute(juce::TextButton&);
void styleSolo(juce::TextButton&);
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
