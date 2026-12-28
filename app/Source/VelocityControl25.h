#pragma once
#include "Sound25.h"
#include "Studio.h"

namespace hw::sound25 {
// The drawing and the live engine use the same rounded MIDI transfer function.
inline void setupCurve(juce::Slider& s) {
    s.setComponentID("velocityCurve25");
    s.setTitle("Velocity Curve");
    s.setSliderStyle(juce::Slider::LinearHorizontal);
    s.setRange(.25,4.,.01);
    s.setSkewFactorFromMidPoint(1.);
    s.setTextBoxStyle(juce::Slider::TextBoxRight,false,54,24);
    s.setDoubleClickReturnValue(true,1.);
    s.setScrollWheelEnabled(false);
    s.setTooltip(juce::String::fromUTF8("Velocity Curve\n1보다 작으면 약한 입력을 키우고, 크면 줄입니다.\n더블클릭하면 1.00으로 돌아갑니다."));
}
inline void drawCurve(juce::Graphics& g,juce::Rectangle<int> area,float curve) {
    auto r=area.toFloat().reduced(2.f);
    g.setColour(studio_ui::line);
    g.fillRect(r);
    g.setColour(studio_ui::muted);
    g.drawLine(r.getX(),r.getBottom(),r.getRight(),r.getY());
    juce::Path path;
    path.startNewSubPath(r.getX(),r.getBottom());
    for(int x=1;x<=32;++x) {
        auto y=velocity(juce::roundToInt(x*127.f/32.f),curve);
        path.lineTo(r.getX()+r.getWidth()*x/32.f,r.getBottom()-r.getHeight()*y/127.f);
    }
    g.setColour(studio_ui::accent);
    g.strokePath(path,juce::PathStrokeType(1.75f));
}
}
