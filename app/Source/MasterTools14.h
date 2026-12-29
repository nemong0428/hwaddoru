#pragma once
#include "Studio.h"

namespace hw::master_ui {
using namespace juce;
using namespace studio_ui;

inline String text(const char* value){return String::fromUTF8(value);}

class OutputPanel final : public Component, private Timer {
    Studio& studio;
    TextButton protect{text("출력 보호")},defaults{text("기본값")},play{text("재생")},reset{text("미터 초기화")};
    std::array<TextButton,5> modes;
    std::array<Slider,3> sliders;
    using Field=float Project::*;
    static constexpr Field fields[]{&Project::protectionThresholdDb,&Project::protectionCeilingDb,&Project::protectionReleaseMs};
    static constexpr float initial[]{0.f,-.17547849f,80.f};
    static constexpr const char* names[]{"Threshold","Ceiling","Release"};
    std::array<float,3> readings{},held{};
    std::array<int,3> holdTicks{};
    uint64_t revision=0;
    bool dragging=false,started=false,blocked=false;
    bool locked()const{return studio.busy()||studio.audio.isRecording()||studio.audio.midiRecording();}
    int gap()const{return jmax(54,(getHeight()-237)/3);}
    int mid()const{return getWidth()*56/100;}
    int row(int i)const{return 62+i*gap();}
    int meterY()const{return row(3)+8;}
    int modeY()const{return getHeight()-65;}
    static String level(float linear){
        return linear>1.e-5f?String(Decibels::gainToDecibels(linear),1):String("--");
    }
    void button(TextButton& b,const char* id,const String& tip) {
        b.setComponentID(id);b.setWantsKeyboardFocus(false);b.setTooltip(tip);addAndMakeVisible(b);
    }
    void beginEdit(){
        if(!dragging||!started){studio.checkpoint();started=true;}
    }
    void update(){
        studio.mixerChanged();
        sync();
    }
    void configure(int index,const char* id,double low,double high,double step,const char* suffix,const char* hint){
        auto& slider=sliders[index];
        slider.setName(names[index]);slider.setComponentID(id);slider.setScrollWheelEnabled(false);
        slider.setSliderStyle(Slider::LinearHorizontal);
        slider.setRange(low,high,step);slider.setTextBoxStyle(Slider::TextBoxRight,false,95,26);
        slider.setTextValueSuffix(suffix);
        slider.setNumDecimalPlacesToDisplay(index==2?0:index==0?1:2);
        slider.setDoubleClickReturnValue(true,initial[index]);
        if(index==2)slider.setSkewFactorFromMidPoint(100);
        slider.setTooltip(text(hint));
        slider.onDragStart=[this]{dragging=true;started=false;};
        slider.onDragEnd=[this]{dragging=started=false;sync();};
        slider.onValueChange=[this,index]{
            if(locked()){sync();return;}
            auto& current=studio.project.*fields[index];
            const float next=(float)sliders[index].getValue();
            if(current==next)return;
            beginEdit();current=next;update();
        };
        addAndMakeVisible(slider);
    }
    void setMode(int selected){
        studio.audio.setMasterListenMode(selected);
        for(int i=0;i<5;++i)modes[i].setToggleState(i==selected,dontSendNotification);
        repaint(0,modeY()-35,getWidth(),getHeight()-modeY()+35);
    }
    void sync(){
        auto& p=studio.project;
        blocked=locked();revision=studio.revision();
        protect.setToggleState(p.protectOutput,dontSendNotification);
        play.setButtonText(studio.audio.isPlaying()?text("정지"):text("재생"));
        for(auto* b:{&protect,&defaults,&play})b->setEnabled(!blocked);
        reset.setEnabled(!studio.busy());
        for(int i=0;i<3;++i){
            auto& slider=sliders[i];slider.setEnabled(!blocked);
            if(!slider.isMouseButtonDown())
                slider.setValue(p.*fields[i],dontSendNotification);
        }
        if(!p.protectOutput){readings[2]=held[2]=0;holdTicks[2]=0;}
        repaint();
    }
    void timerCallback()override{
        if(revision!=studio.revision()||locked()!=blocked||protect.getToggleState()!=studio.project.protectOutput||
           (play.getButtonText()==text("정지"))!=studio.audio.isPlaying())sync();
        auto values=studio.audio.readMasterPeaks();
        if(!studio.project.protectOutput)values[2]=0;
        bool changed=false;
        for(int i=0;i<3;++i){
            const float amount=i==2?-Decibels::gainToDecibels(jmax(0.f,1.f-values[i]),-80.f)
                                   :jmax(0.f,60.f+Decibels::gainToDecibels(values[i],-60.f));
            const auto shown=jmax(amount,readings[i]-1.35f);
            if(shown!=readings[i])changed=true;
            readings[i]=shown;
            if(amount>=held[i]){holdTicks[i]=25;held[i]=amount;}
            else if(holdTicks[i]>0)--holdTicks[i];
            else{
                const auto next=jmax(shown,held[i]-1.f);
                if(next!=held[i])changed=true;
                held[i]=next;
            }
        }
        if(changed)repaint(mid(),row(0),getWidth()-mid(),gap()*3);
        const auto l=studio.audio.loudness.integrated.load(),tp=studio.audio.loudness.truePeak.load();
        if(l!=integrated||tp!=truePeak){
            integrated=l;truePeak=tp;repaint(0,meterY(),getWidth(),42);
        }
    }
    float integrated=-INFINITY,truePeak=0;
    void paintMeter(Graphics& g,int i,int y){
        const int left=mid()+20,width=getWidth()-left-33;
        const bool gr=i==2;
        const float scale=gr?24.f:60.f;
        const auto x=[&](float amount){return left+roundToInt(width*jlimit(0.f,1.f,amount/scale));};
        auto c=gr?warning:trackColour(i==0?0:4);
        g.setFont(FontOptions(14.f));
        g.setColour(ink);g.drawText(gr?"Gain Reduction":i?"Output":"Input",left,y,width-97,21,Justification::centredLeft);
        String s=gr?String(held[i]<=-.05f?held[i]:0.f,1)+" dB":(held[i]>0?String(held[i]-60.f,1):String("--"))+" dBFS";
        g.setColour(!gr&&held[i]>60?trackColour(5):c);
        g.drawText(s,left,y,width,21,Justification::centredRight);
        y+=25;
        g.setColour(keyBlack);g.fillRect(left,y,width,10);
        for(int k=left;k<x(readings[i]);k+=5){
            g.setColour(!gr&&k>=x(54)?warning:c);
            g.fillRect(k,y,jmin(4,x(readings[i])-k),10);
        }
        if(held[i]>0){g.setColour(c);g.fillRect(x(held[i])-1,y-2,2,14);}
        if(!gr&&studio.project.protectOutput){
            g.setColour(ink.withAlpha(.70f));
            g.fillRect(x(60+studio.project.protectionCeilingDb)-1,y-3,1,16);
        }
    }
public:
    explicit OutputPanel(Studio& s):studio(s) {
        setWantsKeyboardFocus(true);setOpaque(true);setComponentID("masterTools14");
        button(protect,"masterProtection",text("Master 양쪽의 샘플 피크를 함께 제한\nTrue Peak는 별도로 확인하세요."));
        button(defaults,"masterDefaults",text("Threshold, Ceiling, Release만 기본값으로 복원"));
        button(play,"masterPlay",text("재생 또는 정지  ·  Space"));
        button(reset,"masterMeterReset",text("전체 미터와 LUFS 누적 측정 초기화"));
        play.onClick=[this]{if(!locked()){studio.togglePlayback();sync();}};
        protect.onClick=[this]{
            if(locked())return;
            studio.checkpoint();
            studio.project.protectOutput=!studio.project.protectOutput;
            update();
        };
        defaults.onClick=[this]{
            if(locked())return;
            bool change=false;
            for(int i=0;i<3;++i)change|=studio.project.*fields[i]!=initial[i];
            if(!change)return;
            studio.checkpoint();
            for(int i=0;i<3;++i)studio.project.*fields[i]=initial[i];
            update();
        };
        reset.onClick=[this]{
            if(studio.busy())return;
            studio.audio.resetMeters();readings={};held={};holdTicks={};integrated=-INFINITY;truePeak=0;repaint();
        };
        configure(0,"masterThreshold",-24,0,.1," dB","Ceiling을 기준으로 입력 세기를 조절\n−3 dB로 낮추면 제한 전에 입력이 3 dB 커집니다.");
        configure(1,"masterCeiling",-12,0,0," dBFS","출력의 최대 샘플 피크\n더블클릭으로 기존 0.98로 복원");
        configure(2,"masterRelease",5,1000,1," ms","피크를 제한한 뒤 원래 레벨로 회복하는 속도");
        const char* titles[]{"Stereo","Mono · Mid","Side","L","R"};
        const char* ids[]{"monitorStereo","monitorMid","monitorSide","monitorLeft","monitorRight"};
        const char* tips[]{"원래 스테레오 복귀","좌우 합의 절반을 양쪽으로 듣기","좌우 차이의 절반을 양쪽으로 듣기",
                           "왼쪽 신호만 양쪽으로 듣기","오른쪽 신호만 양쪽으로 듣기"};
        for(int i=0;i<5;++i){
            button(modes[i],ids[i],text(tips[i]));modes[i].setButtonText(text(titles[i]));
            modes[i].onClick=[this,i]{setMode(i);};
        }
        studio.audio.readMasterPeaks();
        setSize(720,460);setMode(0);sync();startTimerHz(25);
    }
    ~OutputPanel()override{stopTimer();studio.audio.setMasterListenMode(0);}
    void visibilityChanged()override{if(!isShowing()&&studio.audio.masterListenMode()!=0)setMode(0);}
    bool keyPressed(const KeyPress& key)override{
        if(key==KeyPress::escapeKey&&modes[0].isVisible()&&!modes[0].getToggleState()){setMode(0);return true;}
        if(key==KeyPress::spaceKey&&!locked()){studio.togglePlayback();sync();return true;}
        if(key.getModifiers().isCommandDown()&&key.getKeyCode()=='Z'&&!locked()){
            if(key.getModifiers().isShiftDown())studio.redo();else studio.undo();
            sync();return true;
        }
        return false;
    }
    void resized()override{
        const int w=getWidth();
        protect.setBounds(w-292,14,102,30);defaults.setBounds(w-183,14,83,30);play.setBounds(w-93,14,75,30);
        reset.setBounds(w-130,meterY()+6,112,30);
        for(int i=0;i<3;++i)sliders[i].setBounds(129,row(i)+(gap()-28)/2,mid()-152,28);
        const int unit=(w-36-4*8)/5;
        for(int i=0;i<5;++i)modes[i].setBounds(18+i*(unit+8),modeY(),unit,33);
    }
    void paint(Graphics& g)override{
        g.fillAll(bg);const int w=getWidth(),m=mid();
        auto label=[&](String t,int left,int y,int width,int h,Colour c,int size=14,bool bold=false){
            if(width<=0)return;
            g.setFont(FontOptions((float)size,bold?Font::bold:Font::plain));g.setColour(c);
            g.drawText(t,left,y,width,h,Justification::centredLeft,true);
        };
        label("MASTER",18,12,90,34,accent,18,true);
        label(studio.project.protectOutput?"Sample Peak Limiter":"Bypass",107,12,m-157,34,studio.project.protectOutput?ink:warning,15);
        g.setColour(panel);g.fillRoundedRectangle(14.f,56.f,w-28.f,(float)gap()*3+11.f,4.f);
        g.setColour(line);g.drawVerticalLine(m,row(0)+7.f,row(3)-7.f);
        for(int i=0;i<3;++i){
            label(names[i],29,row(i),100,gap(),studio.project.protectOutput?ink:ink.withAlpha(.6f),14);
            paintMeter(g,i,row(i)+(gap()-37)/2);
        }
        int y=meterY();
        label(text("통합 음량"),22,y,84,42,muted);
        label((std::isfinite(integrated)?String(integrated,1):String("--"))+" LUFS",107,y,117,42,ink,15);
        label("True Peak",235,y,88,42,muted);
        label(level(truePeak)+" dBTP",326,y,w-465,42,truePeak>1?warning:ink,15);
        const int my=modeY();
        g.setColour(line);g.drawHorizontalLine(my-43,18.f,(float)w-18);
        label("MONITOR",18,my-35,96,26,accent,14,true);
        label(text("내보내기 제외"),120,my-35,165,26,ink,13);
        g.setColour(muted);g.setFont(FontOptions(13.f));
        g.drawText(text("Esc   Stereo 복귀"),w-202,my-35,184,26,Justification::centredRight);
    }
};
}
namespace hw {
juce::Component* makeMasterTools14(Studio& studio){return new master_ui::OutputPanel(studio);}
}
