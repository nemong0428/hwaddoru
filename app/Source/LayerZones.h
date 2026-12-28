#pragma once
#include "Appearance.h"
#include "Layers.h"

namespace hw::layerui {
using namespace juce;
using namespace studio_ui;

// White keys occupy equal space. Semitone boundaries are halfway between
// neighbouring key centres, so the range handles and preview keys line up.
class Scale {
    std::array<float,129> edge{};
    std::array<Rectangle<float>,128> key;
    bool velocity;
public:
    Scale(int width,int height,bool vel):velocity(vel){
        const float unit=width/75.f;
        int white=0;
        for(int n=0;n<128;++n){
            const auto black=MidiMessage::isMidiNoteBlack(n);
            key[n]={unit*(white-(black?.32f:0.f)),0.f,unit*(black?.64f:1.f),height*(black?.61f:1.f)};
            if(n)edge[n]=.5f*(key[n].getCentreX()+key[n-1].getCentreX());
            if(!black)++white;
        }
        edge.back()=(float)width;
        if(vel)for(int n=1;n<=128;++n)edge[n]=width*(n-1)/127.f;
    }
    int min()const{return velocity?1:0;}
    float x(int n)const{return edge[jlimit(min(),128,n)];}
    int index(float at)const{
        return jlimit(min(),127,(int)(std::upper_bound(edge.begin()+min(),edge.end(),at)-edge.begin())-1);
    }
    int pitch(Point<float> p)const{
        for(bool black:{true,false})
            for(int n=0;n<128;++n)
                if(MidiMessage::isMidiNoteBlack(n)==black&&key[n].contains(p))return n;
        return -1;
    }
    void keyboard(Graphics& g,int hovered,int note)const{
        for(bool black:{false,true})for(int n=0;n<128;++n){
            if(MidiMessage::isMidiNoteBlack(n)!=black)continue;
            auto r=key[n];
            g.setColour(n==note?accent:n==hovered?ink:black?sanaKeyBlack:sanaKeyWhite);
            g.fillRect(r.withTrimmedRight(black?0.f:.8f));
            if(n%12==0&&r.getHeight()>32&&n>0){
                g.setColour(bg);g.setFont(FontOptions(11.f,Font::bold));
                g.drawText(String(n/12-1),r.removeFromBottom(14).expanded(2.f,0.f),Justification::centred,false);
            }
        }
    }
};
class Zone final:public Component,public SettableTooltipClient{
    int row,edge=0,down=0,a=0,b=0;
    bool vel=false,enabledLayer=true;
    InstrumentLayer patch;
    int low=0,high=127,needle=-1;
    Colour tint;
    int highlight=-1;
    int hit(float x)const{
        Scale s(getWidth(),getHeight(),vel);
        auto dl=std::abs(x-s.x(low)),dh=std::abs(x-s.x(high+1));
        if(jmin(dl,dh)<9.f)return dl<dh?1:2;
        if(x<s.x(low)||x>s.x(high+1))return 4;
        return 3;
    }
public:
    std::function<void()> select;
    std::function<void(bool,int,int)> commit;
    explicit Zone(int i):row(i),tint(trackColour(i)){
        setComponentID("zone"+String(i));
        setTooltip(i?String::fromUTF8("양 끝을 드래그해 범위 조절\n가운데를 드래그해 이동\nShift와 함께 드래그해 범위 지정\n더블클릭으로 전체 범위 복원"):
                     String::fromUTF8("기본 악기는 입력 범위를 제한하지 않음"));
    }
    void sync(const InstrumentLayer* source,bool velocity,bool enabled,int pitch,int amount){
        if(source){
            patch.copyResponse(*source);
            patch.low=source->low;patch.high=source->high;
        }
        if(vel!=velocity){edge=0;highlight=-1;}
        vel=velocity;enabledLayer=enabled;
        if(!edge){
            low=row?(vel?patch.velocityLow:patch.low):(vel?1:0);
            high=row?(vel?patch.velocityHigh:patch.high):127;
        }
        needle=vel?amount:pitch;repaint();
    }
    void cancel(){edge=0;}
    void mouseMove(const MouseEvent& e)override{
        if(!row)return;
        const auto id=hit(e.position.x);
        setMouseCursor(id==3?MouseCursor::DraggingHandCursor:id==4?MouseCursor::CrosshairCursor:MouseCursor::LeftRightResizeCursor);
        highlight=Scale(getWidth(),getHeight(),vel).index(e.position.x);repaint();
    }
    void mouseExit(const MouseEvent&)override{highlight=-1;repaint();}
    void mouseDown(const MouseEvent& e)override{
        if(select)select();
        if(!row||!e.mods.isLeftButtonDown())return;
        down=Scale(getWidth(),getHeight(),vel).index(e.position.x);a=low;b=high;
        edge=e.mods.isShiftDown()?4:hit(e.position.x);
    }
    void mouseDrag(const MouseEvent& e)override{
        if(!edge||e.getDistanceFromDragStart()<2)return;
        Scale s(getWidth(),getHeight(),vel);
        const auto n=s.index(e.position.x);
        if(edge==4){low=jmin(n,down);high=jmax(n,down);}
        else if(edge==3){const int d=jlimit(s.min()-a,127-b,n-down);low=a+d;high=b+d;}
        else if(edge==1)low=jmin(n,b);
        else high=jmax(n,a);
        highlight=n;repaint();
    }
    void mouseUp(const MouseEvent&)override{
        if(!edge)return;
        edge=0;highlight=-1;
        if(commit&&(low!=a||high!=b))commit(vel,low,high);
        repaint();
    }
    void mouseDoubleClick(const MouseEvent&)override{
        if(row&&commit){edge=0;commit(vel,vel?1:0,127);}
    }
    void paint(Graphics& g)override{
        const int w=getWidth(),h=getHeight();
        Scale s(w,h,vel);
        const auto color=enabledLayer?tint:tint.interpolatedWith(bg,.6f);
        const auto left=s.x(low),right=s.x(high+1);
        g.fillAll(bg.darker(.16f));
        if(!vel){
            for(int n=0;n<128;++n)if(MidiMessage::isMidiNoteBlack(n)){
                g.setColour(Colours::black.withAlpha(.18f));g.fillRect(s.x(n),0.f,s.x(n+1)-s.x(n),(float)h);
            }
        }
        g.setColour(ink.withAlpha(.13f));
        for(int k=vel?16:12;k<128;k+=vel?16:12)g.drawVerticalLine(roundToInt(s.x(k)),0.f,(float)h);
        g.setColour(color.withAlpha(row?.23f:.12f));
        g.fillRect(left,1.f,right-left,h-2.f);
        if(vel&&row){
            auto draft=patch;draft.velocityLow=low;draft.velocityHigh=high;
            Path p;
            for(int k=low;k<=high;++k){
                const auto y=h-2.f-(h-5)*layerVelocity(draft,k)/127.f;
                if(k==low)p.startNewSubPath(s.x(k),y);
                p.lineTo(s.x(k+1),y);
            }
            g.setColour(color.withAlpha(.78f));g.strokePath(p,PathStrokeType(1.6f));
        }
        if(row){
            g.setColour(color);
            g.fillRect(left,1.f,3.f,h-2.f);g.fillRect(jmax(0.f,right-3.f),1.f,3.f,h-2.f);
            g.fillRect(left,h-2.f,jmax(1.f,right-left),2.f);
        }
        if(needle>=s.min()){
            g.setColour(ink.withAlpha(.78f));
            g.drawVerticalLine(roundToInt((s.x(needle)+s.x(needle+1))/2),0.f,(float)h);
        }
        if(highlight>=s.min()){
            g.setColour(ink.withAlpha(.5f));g.drawVerticalLine(roundToInt(s.x(highlight)),0.f,(float)h);
        }
        auto desc=[&](int n){return vel?String(n):pitchName(n);};
        String text=edge?desc(low)+"  -  "+desc(high):highlight>=s.min()?desc(highlight):String();
        if(text.isNotEmpty()){
            g.setColour(bg.withAlpha(.94f));g.fillRoundedRectangle(.5f*w-48,.5f*h-10,96,20,3);
            g.setFont(FontOptions(13.f));g.setColour(ink);g.drawText(text,getLocalBounds(),Justification::centred);
        }
    }
};
class Keys final:public Component,public SettableTooltipClient{
    int hover=-1;
public:
    int pitch=60;
    std::function<void(int)> play;
    Keys(){
        setComponentID("layerKeys");
        setTooltip(String::fromUTF8("건반을 눌러 현재 설정으로 한 음 미리 듣기"));
        setMouseCursor(MouseCursor::PointingHandCursor);
    }
    void mouseExit(const MouseEvent&)override{hover=-1;repaint();}
    void mouseMove(const MouseEvent& e)override{
        hover=Scale(getWidth(),getHeight(),false).pitch(e.position);repaint();
    }
    void mouseDown(const MouseEvent& e)override{
        mouseMove(e);
        if(hover>=0&&play)play(hover);
    }
    void paint(Graphics& g)override{Scale(getWidth(),getHeight(),false).keyboard(g,hover,pitch);}
};
}
