#pragma once
#include "Studio.h"

namespace hw {
struct Velocity15 {
    enum Method { absolute, offset, percent };
    Method method=absolute;
    int first=55, last=105, curve=0, strength=100;
    bool smooth=false;

    // Bias the position rather than the velocity. Monotone for both directions,
    // including when the ramp crosses zero in offset mode.
    double valueAt(double fraction) const {
        const auto t=juce::jlimit(0.,1.,fraction);
        double u=t;
        if (curve>0) u=std::pow(t,1.+curve*.04);
        if (curve<0) u=1.-std::pow(1.-t,1.-curve*.04);
        if (smooth) u=u*u*(3.-2.*u);
        return first+(last-first)*u;
    }
    float transform(float v,double t)const{
        const double amount=valueAt(t), old=v*127.;
        const double target=method==absolute?amount:method==offset?old+amount:old*amount*.01;
        const int before=juce::roundToInt(old);
        const int next=juce::jlimit(1,127,juce::roundToInt(old+(target-old)*strength*.01));
        // An unchanged MIDI value must not quantise the original floating-point
        // velocity or create a spurious history entry.
        return strength==0||(before==next&&old>=.99999&&old<=127.)?v:next/127.f;
    }
};

struct VelocitySpan {
    double lo=std::numeric_limits<double>::max(), hi=std::numeric_limits<double>::lowest();
    VelocitySpan(const std::vector<Note>& notes,const edit::Selection& selection){
        for (const int i:selection) if (juce::isPositiveAndBelow(i,(int)notes.size())) {
            const auto x=notes[(size_t)i].start;
            lo=std::min(lo,x);hi=std::max(hi,x);
        }
    }
    bool single()const{return hi>=lo && hi-lo<1e-8;}
    double fraction(double x)const{return hi>lo&&!single()?(x-lo)/(hi-lo):0.;}
};

namespace {
using namespace juce;

// A single child in the MIDI strip. The parent owns preview, undo and selection.
class VelocityEditor final : public Component {
    struct Display final : Component, SettableTooltipClient {
        explicit Display(VelocityEditor& v):owner(v){
            setComponentID("velocityGraph");
            setMouseCursor(MouseCursor::UpDownResizeCursor);
            setTooltip(String::fromUTF8("양 끝을 위아래로 드래그해 시작과 끝을 조절합니다.\n가운데 점을 드래그하면 곡률이 바뀝니다."));
        }
        VelocityEditor& owner;
        int handle=0;
        double atDown=0;
        Rectangle<float> plot()const{return getLocalBounds().toFloat().reduced(12.f,11.f).withTrimmedLeft(42.f);}
        float y(double v)const{
            auto r=plot();auto& s=owner.fields[0];
            return r.getBottom()-r.getHeight()*(float)((v-s.getMinimum())/(s.getMaximum()-s.getMinimum()));
        }
        void paint(Graphics& g)override{
            using namespace studio_ui;
            const auto area=getLocalBounds().toFloat().reduced(.5f),r=plot();
            if(r.getWidth()<=1||r.getHeight()<=1)return;
            const auto spec=owner.settings();
            auto& scale=owner.fields[0];
            g.setColour(keyBlack);g.fillRoundedRectangle(area,4);
            g.setColour(line);g.drawRoundedRectangle(area,4,1);
            g.setFont(FontOptions(12));
            for(int i=0;i<=4;++i){
                auto v=scale.getMinimum()+(scale.getMaximum()-scale.getMinimum())*i/4.;
                g.setColour(i==2?line:line.withAlpha(.54f));
                g.drawHorizontalLine(roundToInt(y(v)),r.getX(),r.getRight());
                if(i%2==0){
                    g.setColour(keyWhite);
                    g.drawText(scale.getTextFromValue(v),2,roundToInt(y(v))-9,40,18,Justification::centredRight);
                }
                g.setColour(line.withAlpha(.54f));
                g.drawVerticalLine(roundToInt(r.getX()+r.getWidth()*i/4),r.getY(),r.getBottom());
            }
            const auto pos=[&](float t){return Point<float>(r.getX()+r.getWidth()*t,y(spec.valueAt(owner.single?0.:t)));};
            Path curve;curve.startNewSubPath(pos(0));
            for(int i=1;i<=128;++i)curve.lineTo(pos(i/128.f));
            g.setColour(accent);g.strokePath(curve,PathStrokeType(2.f));
            curve.lineTo(r.getBottomRight());curve.lineTo(r.getBottomLeft());curve.closeSubPath();
            g.setColour(accent.withAlpha(.08f));g.fillPath(curve);
            auto dot=[&](float t,Colour c){
                auto p=pos(t);
                g.setColour(keyBlack);g.fillEllipse(p.x-6,p.y-6,12,12);
                g.setColour(c);g.fillEllipse(p.x-4,p.y-4,8,8);
            };
            dot(0,accent);
            if(!owner.single){
                if(spec.first!=spec.last)dot(.5f,warning);
                dot(1,accent);
            }
        }
        void mouseDown(const MouseEvent& e)override{
            const float t=(e.position.x-plot().getX())/jmax(1.f,plot().getWidth());
            auto s=owner.settings();
            handle=owner.single?0:(t<.25f?0:t>.75f?1:s.first!=s.last?2:t<.5f?0:1);
            atDown=s.curve;
            mouseDrag(e);
        }
        void mouseDrag(const MouseEvent& e)override{
            const auto r=plot();
            if(r.isEmpty())return;
            auto& field=owner.fields[(size_t)handle];
            const auto spec=owner.settings();
            const auto v=handle==2?atDown+e.getDistanceFromDragStartY()*200./r.getHeight()*(spec.last>spec.first?1.:-1.):
                field.getMinimum()+jlimit(0.f,1.f,(r.getBottom()-e.position.y)/r.getHeight())*(field.getMaximum()-field.getMinimum());
            field.setValue(v,sendNotificationSync);
        }
    };
    ComboBox method;
    TextButton flip{String::fromUTF8("뒤집기")},reset{String::fromUTF8("초기화")},smooth{String::fromUTF8("S자 곡선")};
    std::array<Label,4> names;
    std::array<Slider,4> fields;
    std::array<Velocity15,3> saved{};
    Display graph{*this};
    bool single=false,loading=false;
    int index=0;
    static Velocity15 initial(int mode){
        if(mode==1)return {Velocity15::offset,-16,16};
        if(mode==2)return {Velocity15::percent,75,125};
        return {};
    }
    void changed(){
        if(loading)return;
        saved[(size_t)index]=settings();
        graph.repaint();
        if(onChange)onChange();
    }
    void load(){
        loading=true;
        auto s=saved[(size_t)index];
        for(int i=0;i<2;++i){
            auto& f=fields[(size_t)i];
            f.setRange(index==0?1:index==1?-126:0,index==0?127:index==1?126:200,1.);
            f.setTextValueSuffix(index==2?"%":"");
            f.setValue(i?s.last:s.first,dontSendNotification);
            f.updateText();
        }
        fields[2].setValue(s.curve,dontSendNotification);
        fields[3].setValue(s.strength,dontSendNotification);
        smooth.setToggleState(s.smooth,dontSendNotification);
        loading=false;changed();
    }
public:
    std::function<void()> onChange;
    VelocityEditor(){
        setComponentID("velocityEditor");
        for(int i=0;i<3;++i)saved[(size_t)i]=initial(i);
        addAndMakeVisible(graph);
        addAndMakeVisible(method);
        method.setComponentID("velocityMethod");
        method.addItemList({String::fromUTF8("절댓값"),String::fromUTF8("더하기"),String::fromUTF8("배율")},1);
        method.setScrollWheelEnabled(false);
        method.setSelectedId(1,dontSendNotification);
        method.onChange=[this]{index=jlimit(0,2,method.getSelectedId()-1);load();};
        for(auto* b:{&flip,&reset,&smooth}){addAndMakeVisible(b);b->setWantsKeyboardFocus(false);}
        flip.setComponentID("velocityFlip");reset.setComponentID("velocityReset");
        smooth.setComponentID("velocitySmooth");
        flip.onClick=[this]{auto& s=saved[(size_t)index];std::swap(s.first,s.last);s.curve=-s.curve;load();};
        reset.onClick=[this]{saved[(size_t)index]=initial(index);load();};
        smooth.setClickingTogglesState(true);
        smooth.onClick=[this]{changed();};
        const char* titles[]{"시작","끝","곡률","강도"};
        const char* tips[]{"첫 음표에 적용할 값","마지막 음표에 적용할 값","음수는 초반에, 양수는 후반에 더 크게 바뀝니다.","기존 Velocity와 목표값을 섞는 비율"};
        for(int i=0;i<4;++i){
            auto& name=names[(size_t)i];auto& field=fields[(size_t)i];
            addAndMakeVisible(name);addAndMakeVisible(field);
            name.setText(String::fromUTF8(titles[i]),dontSendNotification);
            name.setFont(FontOptions(13));name.setColour(Label::textColourId,studio_ui::muted);
            field.setTitle(name.getText());field.setTooltip(String::fromUTF8(tips[i]));
            field.setComponentID("velocityValue"+String(i));
            field.setSliderStyle(Slider::LinearHorizontal);field.setTextBoxStyle(Slider::TextBoxRight,false,60,24);
            field.setScrollWheelEnabled(false);field.onValueChange=[this]{changed();};
        }
        fields[2].setRange(-100,100,1);fields[3].setRange(0,100,1);
        fields[2].setDoubleClickReturnValue(true,0);fields[3].setDoubleClickReturnValue(true,100);
        fields[3].setTextValueSuffix("%");
        load();
    }
    void selectionChanged(bool one){
        if(single==one)return;
        single=one;
        for(auto* c:std::initializer_list<Component*>{&fields[1],&fields[2],&names[1],&names[2],&smooth,&flip})
            c->setEnabled(!single);
        graph.repaint();
    }
    Velocity15 settings()const{
        return {static_cast<Velocity15::Method>(index),(int)fields[0].getValue(),(int)fields[1].getValue(),
            (int)fields[2].getValue(),(int)fields[3].getValue(),smooth.getToggleState()};
    }
    void resized()override{
        method.setBounds(0,33,144,27);smooth.setBounds(0,66,144,27);
        flip.setBounds(0,99,69,27);reset.setBounds(75,99,69,27);
        const auto x=getWidth()-jlimit(246,370,getWidth()/3);
        graph.setBounds(155,0,x-166,126);
        for(int i=0;i<4;++i){
            names[(size_t)i].setBounds(x,i*33,42,27);
            fields[(size_t)i].setBounds(x+42,i*33,getWidth()-x-42,27);
        }
    }
    bool hitTest(int x,int y)override{return x>=150||y>=32;}
};
} // namespace
} // namespace hw
