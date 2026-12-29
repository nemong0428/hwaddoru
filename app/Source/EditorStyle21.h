#pragma once
#include "PixelIcons.h"
#include "Appearance.h"

namespace hw::editor21 {
// Companion editors use the same surface hierarchy as the mixer, and the
// application's own button painter for hover, focus and transport states.
inline const juce::Colour base{0xff262532}, surface{0xff302e3c}, divider{0xff4a465a},
                          secondary{0xffbbb7cf}, field{0xff3b384b}, inset{0xff1f1e29};
inline void style(juce::TextButton& button,const char* kind="text"){
    button.getProperties().set("hwTool",kind);
}
inline void style(juce::ComboBox& box){
    box.setColour(juce::ComboBox::backgroundColourId,field);
    box.setColour(juce::ComboBox::outlineColourId,divider);
}
inline void style(juce::Slider& slider){
    slider.setColour(juce::Slider::textBoxBackgroundColourId,inset);
    slider.setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);
    slider.setColour(juce::Slider::backgroundColourId,divider);
}
inline void style(juce::TextEditor& editor){
    editor.setJustification(juce::Justification::centredLeft);editor.setIndents(4,0);
    editor.setColour(juce::TextEditor::backgroundColourId,inset);
    editor.setColour(juce::TextEditor::outlineColourId,divider);
    editor.setColour(juce::TextEditor::focusedOutlineColourId,studio_ui::accent);
}
struct SearchField final:juce::TextEditor {
    SearchField(){style(*this);setIndents(30,0);}
    void paintOverChildren(juce::Graphics& g) override {
        juce::TextEditor::paintOverChildren(g);
        g.setColour(hasKeyboardFocus(true)?studio_ui::accent:secondary);
        hw::pixel::centred(g,hw::pixel::search,15.f,getHeight()*.5f);
    }
};
}
