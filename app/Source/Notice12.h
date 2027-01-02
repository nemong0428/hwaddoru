#pragma once
#include <JuceHeader.h>
#include "Appearance.h"

namespace hw {
// A short reason next to the control that refused an edit. The main window has a status line,
// but it can be behind the mixer.
inline void showNotice12(juce::Component& at,const juce::String& text){
    using namespace juce;using namespace studio_ui;
    auto* top=at.getTopLevelComponent();
    if(!top||!at.isShowing()||text.isEmpty())return;
    for(int i=top->getNumChildComponents();--i>=0;)
        if(auto* old=dynamic_cast<BubbleMessageComponent*>(top->getChildComponent(i))){
            if(old->getComponentID()==text)return; // A drag asks again with every move.
            delete old;
        }
    auto* bubble=new BubbleMessageComponent(120);
    bubble->setColour(BubbleComponent::backgroundColourId,bg.brighter(.18f));
    bubble->setColour(BubbleComponent::outlineColourId,accent);
    top->addChildComponent(bubble);
    AttributedString line;line.append(text,FontOptions(14.f),ink);line.setWordWrap(AttributedString::none);
    bubble->setComponentID(text);
    auto spot=top->getLocalArea(&at,at.getLocalBounds());
    if(spot.getHeight()>80)spot={top->getMouseXYRelative(),{1,1}};
    bubble->showAt(spot,line,3200,true,true);
}
}
