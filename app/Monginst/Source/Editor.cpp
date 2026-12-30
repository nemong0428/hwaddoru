#include "Processor.h"
#include <cmath>
#include "Data.h"

namespace mong {
using namespace juce;
namespace {
using Rect=juce::Rectangle<int>;
using Box=juce::Rectangle<float>;
const Colour bg(0xff32313b),panel(0xff363346),line(0xff5d4776),paper(0xfffaf9ff),muted(0xffc1bbd5),
    cyan(0xff85daeb),gold(0xfff5daa7),coral(0xfff3a787),mint(0xff8dd894),violet(0xffb7a8fa),
    tray(0xff1f1e29),control(0xff463c5e),edge(0xff534d68);
struct Fonts {
    Typeface::Ptr normal=Typeface::createSystemTypefaceFor(regularData.bytes,regularData.size);
    Typeface::Ptr heavy=Typeface::createSystemTypefaceFor(boldData.bytes,boldData.size);
};
struct Style:LookAndFeel_V4 {
    SharedResourcePointer<Fonts> fonts;
    Font type(float h,bool bold=false) const{
        return Font(FontOptions(bold?fonts->heavy:fonts->normal).withHeight(h));
    }
    Style(){
        setColour(PopupMenu::backgroundColourId,tray);setColour(PopupMenu::textColourId,paper);
        setColour(PopupMenu::highlightedBackgroundColourId,control);setColour(PopupMenu::highlightedTextColourId,cyan);
        setColour(TextEditor::backgroundColourId,tray);setColour(TextEditor::textColourId,paper);
        setColour(TextEditor::highlightColourId,control);setColour(TextEditor::focusedOutlineColourId,cyan);
        setColour(TooltipWindow::backgroundColourId,tray);setColour(TooltipWindow::textColourId,paper);
    }
    Font getPopupMenuFont() override {return type(16);}
    Font getTextButtonFont(TextButton&,int) override {return type(15);}
    Typeface::Ptr getTypefaceForFont(const Font& f) override {return f.isBold()?fonts->heavy:fonts->normal;}
    void drawButtonBackground(Graphics& g,Button& b,const Colour& c,bool hover,bool down) override{
        auto r=b.getLocalBounds().toFloat().reduced(.5f);
        g.setColour(down?c.darker(.2f):hover?c.brighter(.11f):c);g.fillRoundedRectangle(r,3);
        g.setColour(hover?cyan:line);g.drawRoundedRectangle(r,3,1);
    }
    void drawRotarySlider(Graphics& g,int x,int y,int w,int h,float pos,float start,float end,Slider& s) override {
        Point<float> c(x+w*.5f,y+h*.5f);
        const float r=std::min(w,h)*.5f-4.f,angle=start+pos*(end-start);
        auto col=s.findColour(Slider::rotarySliderFillColourId);
        auto point=[&](float a,float d){return c.getPointOnCircumference(d,a);};
        auto arc=[&](float a,float b,Colour colour,float weight){
            if(std::abs(b-a)<.0001f)return;
            Path p;p.addCentredArc(c.x,c.y,r,r,0,std::min(a,b),std::max(a,b),true);
            g.setColour(colour);g.strokePath(p,PathStrokeType(weight,PathStrokeType::curved,PathStrokeType::rounded));
        };
        float base=start;
        if(s.getMinimum()<0)base+=float(s.valueToProportionOfLength(0))*(end-start);
        arc(start,end,tray,4.5f);arc(base,angle,col,3.5f);
        const float rr=r-5.f;
        auto disc=Box(2*rr,2*rr).withCentre(c);
        g.setColour(tray);g.fillEllipse(disc.translated(0,2));
        g.setColour(s.isMouseOverOrDragging()?Colour(0xff645875):Colour(0xff49445b));g.fillEllipse(disc);
        g.setColour(Colour(0xff736885));g.drawEllipse(disc.reduced(.5f),1.f);
        g.setColour(col);g.drawLine({point(angle,rr*.30f),point(angle,rr-2.4f)},2.6f);
        g.setColour(muted.withAlpha(.67f));
        float mark=start+float(s.valueToProportionOfLength(s.getDoubleClickReturnValue()))*(end-start);
        g.drawLine({point(mark,r+2.3f),point(mark,r+4.1f)},1.3f);
    }
};
void text(Graphics& g,Style& style,String label,Rect r,float sz=15,Colour c=paper,int justify=Justification::centredLeft,bool bold=false){
    g.setColour(c);g.setFont(style.type(sz,bold));g.drawText(label,r,Justification(justify),false);
}
void section(Graphics& g,Style& f,Rect b,const String& label){
    auto r=b.toFloat().reduced(.5f);g.setColour(panel);g.fillRoundedRectangle(r,4);
    g.setColour(line);g.drawRoundedRectangle(r,4,1);
    g.drawHorizontalLine(b.getY()+31,r.getX()+1,r.getRight()-1);
    g.setColour(cyan);g.fillRect(b.getX()+12,b.getY()+12,3,8);
    text(g,f,label,b.withHeight(31).reduced(24,0),15,paper,Justification::centredLeft,true);
}
const String labels[]={String::fromUTF8("전체 릴리즈"),String::fromUTF8("고역 릴리즈"),String::fromUTF8("저역 릴리즈"),String::fromUTF8("어택"),String::fromUTF8("벨로시티"),String::fromUTF8("튜닝"),String::fromUTF8("밝기"),String::fromUTF8("바디"),String::fromUTF8("스테레오 폭"),String::fromUTF8("팬"),String::fromUTF8("출력")};
const String tips[]={
    String::fromUTF8("두 레이어의 릴리즈 시간을 함께 조절합니다. 100%가 원음입니다."),
    String::fromUTF8("건반을 뗀 뒤 타건음과 고역이 사라지는 시간입니다."),
    String::fromUTF8("건반을 뗀 뒤 저음의 울림이 사라지는 시간입니다."),
    String::fromUTF8("소리가 커지는 시간입니다. 높이면 타건이 부드러워집니다."),
    String::fromUTF8("0%는 일정한 세기, 100%는 원음입니다. 높일수록 약한 음이 작아집니다."),
    String::fromUTF8("100센트가 반음입니다. MIDI 피치 벤드와 함께 적용됩니다."),
    String::fromUTF8("높이면 고음이 밝아집니다. 가운데가 원음입니다."),
    String::fromUTF8("저음의 무게를 조절합니다. 가운데가 원음입니다."),
    String::fromUTF8("0%는 모노, 100%는 기본 스테레오 폭입니다."),
    String::fromUTF8("좌우 밸런스를 조정합니다. C는 중앙입니다."),
    String::fromUTF8("전체 출력 레벨입니다. 미터가 빨간색이면 낮춰 주세요.")};
String help(int id,int which) {
    if(which==1){
        if(id==Release)return String::fromUTF8("건반마다 다른 여운을 함께 조절합니다. 100%가 원음입니다.");
        if(id==HighRelease)return String::fromUTF8("C5 이상 건반의 여운을 조절합니다. 중간 음역으로 갈수록 효과가 줄어듭니다.");
        if(id==LowRelease)return String::fromUTF8("C3 이하 건반의 여운을 조절합니다. 중간 음역으로 갈수록 효과가 줄어듭니다.");
    }
    return tips[id];
}
struct Dial:Component {
    Slider knob{Slider::RotaryHorizontalVerticalDrag,Slider::NoTextBox};
    Label value;
    Style& style;
    int id,which;
    Colour colour;
    std::unique_ptr<AudioProcessorValueTreeState::SliderAttachment> link;
    Dial(Style& f,Piano& p,int index,Colour c,int piano):style(f),id(index),which(piano),colour(c){
        const auto& a=controlsFor(which)[id];
        addAndMakeVisible(knob);addAndMakeVisible(value);
        knob.setName(a.name);knob.setTitle(labels[id]);knob.setTooltip(help(id,which));
        knob.setColour(Slider::rotarySliderFillColourId,c);
        knob.setMouseDragSensitivity(180);
        knob.setRotaryParameters(1.22f*MathConstants<float>::pi,2.78f*MathConstants<float>::pi,true);
        knob.setWantsKeyboardFocus(false);
        link=std::make_unique<AudioProcessorValueTreeState::SliderAttachment>(p.state,a.id,knob);
        knob.setDoubleClickReturnValue(true,a.def);
        value.setJustificationType(Justification::centred);value.setEditable(false,true,false);
        value.setFont(style.type(15));value.setBorderSize(BorderSize<int>(0));
        value.setColour(Label::textColourId,c);value.setColour(Label::backgroundColourId,tray);
        value.setColour(Label::textWhenEditingColourId,paper);value.setColour(Label::backgroundWhenEditingColourId,tray);
        value.setTooltip(String::fromUTF8("두 번 클릭해서 값을 입력합니다."));
        value.onTextChange=[this]{
            auto s=value.getText().trim().toUpperCase();
            bool left=s.startsWith("L");auto n=s.retainCharacters("0123456789-+.");
            if(n.containsAnyOf("0123456789")||(id==Pan&&s=="C")){
                auto v=n.getDoubleValue();
                if(left&&id==Pan)v=-std::abs(v);
                if(std::isfinite(v)){
                    Slider::ScopedDragNotification gesture(knob);
                    knob.setValue(v,sendNotificationSync);
                }
            }
            refresh();
        };
        knob.onValueChange=[this]{if(!value.isBeingEdited())refresh();};
        refresh();
    }
    void refresh(){value.setText(valueText(id,float(knob.getValue()),true,which),dontSendNotification);}
    void paint(Graphics& g) override{
        text(g,style,labels[id],getLocalBounds().withHeight(20),15,paper,Justification::centred);
    }
    void resized() override{
        auto b=getLocalBounds();b.removeFromTop(20);
        value.setBounds(b.removeFromBottom(21).withSizeKeepingCentre(std::min(93,getWidth()-4),21));
        knob.setBounds(b.reduced(0,1));
    }
};
struct Envelope:Component {
    Piano& p; Style& f;
    Envelope(Piano& a,Style& b):p(a),f(b){}
    void paint(Graphics& g) override{
        auto b=getLocalBounds();g.setColour(tray);g.fillRoundedRectangle(b.toFloat(),3);
        const int which=p.instrument();
        const float overall=p.val(Release,which),high=p.val(HighRelease,which),low=p.val(LowRelease,which);
        if(which && (p.c2Release<=0||p.c6Release<=0)){
            text(g,f,String::fromUTF8("오디오 대기"),b,15,muted,Justification::centred);
            return;
        }
        const float fast=which?1000.f*jazzRelease(p.c6Release,84,overall,high,low):jlimit(.8f,2350.f,high*overall*.01f);
        const float slow=which?1000.f*jazzRelease(p.c2Release,36,overall,high,low):jlimit(.8f,2350.f,low*overall*.01f);
        auto legend=[&](int x,Colour c,String n,float v){
            g.setColour(c);g.fillRect(x,13,10,3);
            text(g,f,n+"  "+String(v,1)+" ms",{x+17,3,142,23},14,c);
        };
        legend(14,cyan,which?String::fromUTF8("고역 C6"):String::fromUTF8("고역"),fast);
        legend(171,gold,which?String::fromUTF8("저역 C2"):String::fromUTF8("저역"),slow);
        text(g,f,String::fromUTF8("건반을 뗀 뒤"),{getWidth()-125,3,112,23},13,muted,Justification::centredRight);
        const int x0=14,y0=34,x1=getWidth()-14,y1=getHeight()-22;
        float top=std::max(fast,slow),unit=std::pow(10.f,std::floor(std::log10(top)));
        const float limit=(top<=unit?1:top<=unit*2?2:top<=unit*4?4:top<=unit*6?6:10)*unit;
        for(int j=0;j<=4;++j){
            int y=y0+j*(y1-y0)/4,x=x0+j*(x1-x0)/4;
            g.setColour(Colour(0xff373343));g.drawHorizontalLine(y,x0,x1);g.drawVerticalLine(x,y0,y1);
            float val=j*limit/4;
            auto label=String(val,val==std::floor(val)?0:val*2==std::floor(val*2)?1:2);
            if(j==4)label+=" ms";
            text(g,f,label,{x-(j==4?64:j==0?0:32),y1+1,64,19},12,muted,j==4?Justification::centredRight:j==0?Justification::centredLeft:Justification::centred);
        }
        auto curve=[&](float duration,Colour c){
            Path path;path.startNewSubPath(float(x0),float(y0));
            float x=float(x0);
            for(int i=1;i<=256;++i){
                float u=i/256.f;
                x=x0+(x1-x0)*u*duration/limit;
                float amp=std::exp(-9.226f*u);
                float height=std::log1p(32.f*amp)/std::log(33.f);
                path.lineTo(x,y1-(y1-y0)*height);
            }
            g.setColour(c);g.strokePath(path,PathStrokeType(2.f));
            path.lineTo(x,y1);path.lineTo(x0,y1);path.closeSubPath();
            g.setColour(c.withAlpha(.105f));g.fillPath(path);
            g.setColour(c);g.fillEllipse(x-2.4f,y1-2.4f,4.8f,4.8f);
        };
        curve(slow,gold);curve(fast,cyan);
    }
};
struct Keyboard:Component{
    Style& f;Piano& p;
    int hover=-1,down=-1;
    std::array<Rect,128> slots{};
    std::array<bool,128> lit{};
    Keyboard(Style& a,Piano& b):f(a),p(b){setName("88-key piano");setMouseCursor(MouseCursor::PointingHandCursor);}
    ~Keyboard() override {p.audition=0;}
    void resized() override{
        int count=0;
        auto edgeAt=[&](float n){return roundToInt(n*getWidth()/52.f);};
        for(int i=21;i<=108;i++){
            if(MidiMessage::isMidiNoteBlack(i))
                slots[i]={edgeAt(count-.305f),0,edgeAt(count+.305f)-edgeAt(count-.305f),roundToInt(getHeight()*.59f)};
            else{
                slots[i]={edgeAt((float)count),0,edgeAt(count+1.f)-edgeAt((float)count),getHeight()};
                ++count;
            }
        }
    }
    int hit(Point<int> pos) const{
        for(bool black:{true,false})for(int k=21;k<=108;++k)
            if(MidiMessage::isMidiNoteBlack(k)==black&&slots[k].contains(pos))return k;
        return -1;
    }
    void refresh(){
        bool change=false;
        for(int k=21;k<=108;++k){bool b=p.lit[k].load(std::memory_order_relaxed);change|=lit[k]!=b;lit[k]=b;}
        if(change)repaint();
    }
    void paint(Graphics& g) override{
        g.fillAll(tray);
        for(bool black:{false,true})for(int k=21;k<=108;k++){
            if(MidiMessage::isMidiNoteBlack(k)!=black)continue;
            auto r=slots[k].withTrimmedRight(black?0:1);auto c=black?Colour(0xff252d39):Colour(0xffabb4be);
            bool pressed=k==down||lit[k];
            if(pressed)c=cyan;else if(k==hover)c=c.interpolatedWith(cyan,.48f);
            g.setColour(c);g.fillRect(r);
            g.setColour(c.darker(.3f));g.fillRect(r.removeFromBottom(3));
            if(black){
                g.setColour(pressed?cyan.brighter(.2f):Colour(0xff47505f));g.fillRect(r.reduced(2,0).removeFromBottom(3));
            }else if(k%12==0)
                text(g,f,MidiMessage::getMidiNoteName(k,true,true,4),r.removeFromBottom(18),11,tray,Justification::centred);
        }
    }
    void mouseDown(const MouseEvent& ev) override{mouseDrag(ev);}
    void mouseDrag(const MouseEvent& ev) override{
        auto k=hit(ev.getPosition());
        if(k!=down){
            down=hover=k;
            int vel=k<0?0:jlimit(1,127,roundToInt(45.f+82.f*ev.y/std::max(1,slots[k].getHeight())));
            p.audition=k<0?0:k+128*vel;repaint();
        }
    }
    void mouseUp(const MouseEvent&) override{down=-1;p.audition=0;repaint();}
    void mouseExit(const MouseEvent&) override{hover=-1;repaint();}
    void mouseMove(const MouseEvent& ev) override{int k=hit(ev.getPosition());if(hover!=k){hover=k;repaint();}}
};
struct Panel:Component,private Timer {
    Piano& p;
    Style f;
    std::array<std::unique_ptr<Dial>,Count> dials;
    TextButton hikari{instruments[0]},jazz{instruments[1]};
    int which=-1;
    int lastUsed[2]{};
    bool wasReady=false;
    Envelope envelope;
    Keyboard keyboard;
    TextButton prev{"<"},next{">"},select{"Original"},original{String::fromUTF8("초기화")},stop{String::fromUTF8("음 끄기")};
    float peaks[2]{},hold[2]{};
    Values last{};
    int choice=-2,lastPreset=0;
    TooltipWindow tooltip{this,620};
    static constexpr int W=896,H=574;
    const Rect left{14,69,460,292},right{484,69,398,292},bottom{14,371,868,189};
    Panel(Piano& owner):p(owner),envelope(p,f),keyboard(f,p){
        setLookAndFeel(&f);setOpaque(true);
        for(auto* tab:{&hikari,&jazz}){
            addAndMakeVisible(*tab);
            tab->setColour(TextButton::buttonColourId,tray);
            tab->setColour(TextButton::buttonOnColourId,control);
            tab->setColour(TextButton::textColourOffId,muted);
            tab->setColour(TextButton::textColourOnId,cyan);
            tab->setMouseCursor(MouseCursor::PointingHandCursor);
            tab->setTooltip(tab==&jazz?String::fromUTF8("자연스러운 여운의 재즈 피아노"):String::fromUTF8("짧고 또렷한 릴리즈 컷 피아노"));
            tab->onClick=[this,tab]{p.setInstrument(tab==&jazz?1:0);timerCallback();};
        }
        bind(p.instrument());
        addAndMakeVisible(envelope);addAndMakeVisible(keyboard);
        for(auto* b:{&prev,&next,&select,&original,&stop}){
            addAndMakeVisible(*b);b->setWantsKeyboardFocus(false);
            b->setColour(TextButton::buttonColourId,b==&select?tray:control);
            b->setColour(TextButton::textColourOffId,b==&select?cyan:paper);
        }
        prev.setTooltip(String::fromUTF8("이전 프리셋"));next.setTooltip(String::fromUTF8("다음 프리셋"));select.setTooltip(String::fromUTF8("프리셋 목록"));
        original.setTooltip(String::fromUTF8("모든 값을 원래 SF2 음색으로 되돌립니다."));
        stop.setTooltip(String::fromUTF8("울리는 모든 음을 즉시 끕니다."));
        prev.onClick=[this]{load((lastPreset+(int)patches.size()-1)%(int)patches.size());};
        next.onClick=[this]{load((lastPreset+1)%(int)patches.size());};
        original.onClick=[this]{load(0);};
        select.onClick=[this]{
            PopupMenu m;m.setLookAndFeel(&f);
            const auto& group=patchesFor(which);
            for(size_t i=0;i<group.size();i++)m.addItem((int)i+1,group[i].name,true,(int)i==choice);
            m.showMenuAsync(PopupMenu::Options().withTargetComponent(select).withMinimumWidth(select.getWidth()).withParentComponent(this),
              [safe=Component::SafePointer<Panel>(this),bank=which](int n){if(safe&&n>0&&bank==safe->p.instrument())safe->load(n-1);});
        };
        stop.onClick=[this]{p.panic=true;};
        setSize(W,H);timerCallback();startTimerHz(30);
    }
    ~Panel() override{stopTimer();p.audition=0;setLookAndFeel(nullptr);}
    void load(int i){p.loadPatch(i);timerCallback();envelope.repaint();}
    void bind(int target){
        if(which>=0)lastUsed[which]=lastPreset;
        which=target;choice=-2;lastPreset=lastUsed[which];
        hikari.setToggleState(which==0,dontSendNotification);
        jazz.setToggleState(which==1,dontSendNotification);
        for(int i=0;i<Count;i++){
            auto colour=i==LowRelease||i==Body||i==Tune?gold:i==Brightness||i==Velocity?violet:cyan;
            dials[i]=std::make_unique<Dial>(f,p,i,colour,which);
            addAndMakeVisible(*dials[i]);
        }
        resized();repaint();
    }
    void timerCallback() override{
        if(auto selected=p.instrument();which!=selected)bind(selected);
        if(p.ready!=wasReady){wasReady=p.ready;envelope.repaint();}
        int id=p.currentPatch();
        if(id!=choice){
            choice=id;if(id>=0)lastPreset=id;
            select.setButtonText(id<0?"Custom":patchesFor(which)[(size_t)id].name);
        }
        for(int i=0;i<3;i++){
            auto v=p.val(i);if(v!=last[i]){last[i]=v;envelope.repaint();}
        }
        for(int c=0;c<2;c++){
            float v=p.meter[c].exchange(0);peaks[c]=std::max(v,peaks[c]*.83f);
            hold[c]=std::max(v,hold[c]*.978f);
        }
        keyboard.refresh();
        repaint(520,371,357,53);repaint(18,373,371,34);repaint(22,517,840,42);
    }
    void resized() override{
        hikari.setBounds(136,16,112,34);jazz.setBounds(252,16,108,34);
        prev.setBounds(425,16,33,34);select.setBounds(462,16,178,34);next.setBounds(644,16,33,34);
        original.setBounds(692,16,87,34);stop.setBounds(786,16,96,34);
        envelope.setBounds(26,112,436,111);
        for(int i=0;i<3;i++)dials[i]->setBounds(29+144*i,235,142,113);
        constexpr int controls[]={Attack,Velocity,Tune,Output,Brightness,Body,Width,Pan};
        for(int i=0;i<8;i++)dials[controls[i]]->setBounds(492+95*(i%4),110+125*(i/4),95,113);
        keyboard.setBounds(26,418,844,99);
    }
    void paint(Graphics& g) override{
        g.fillAll(bg);
        // Five piano keys, drawn on a pixel grid.
        g.setColour(cyan);
        for(int i=0;i<5;i++)g.fillRect(16+8*i,16,7,32);
        for(int i:{1,2,4}){
            g.setColour(bg);g.fillRect(12+8*i,16,7,21);
            g.setColour(Colour(0xff5e6b82));g.fillRect(13+8*i,16,5,19);
        }
        text(g,f,"MONGINST",{60,16,75,34},15,cyan,Justification::centredLeft,true);
        text(g,f,String::fromUTF8("프리셋"),{338,16,77,34},15,muted,Justification::centredRight);
        section(g,f,left,String::fromUTF8(which?"건반별 릴리즈":"릴리즈 컷"));
        section(g,f,right,String::fromUTF8("터치와 음색"));
        section(g,f,bottom,String::fromUTF8("건반"));
        text(g,f,"RELEASE",{285,69,174,31},13,muted,Justification::centredRight);
        text(g,f,"TONE   /   MIX",{700,69,168,31},13,muted,Justification::centredRight);
        g.setColour(edge);g.drawHorizontalLine(229,495,870);
        text(g,f,String::fromUTF8("A0  –  C8"),{87,372,145,31},14,muted);
        int notes=(int)p.voices.load();
        text(g,f, String(notes)+(which?" / 192":" / 96"), {234,372,130,31},14,notes?cyan:muted);
        text(g,f,String::fromUTF8("발음 수"),{173,372,62,31},14,muted);
        text(g,f,"OUT",{540,372,47,31},13,muted);
        for(int c=0;c<2;c++){
            int y=379+c*10;
            auto norm=[](float x){return jlimit(0.f,1.f,(Decibels::gainToDecibels(x,-48.f)+48)/48.f);};
            g.setColour(tray);g.fillRect(588,y,212,7);
            for(int j=0;j<53;j++){
                float db=-48.f+48.f*(j+1.f)/53.f;
                g.setColour(j>=norm(peaks[c])*53?Colour(0xff393448):db>-3?coral:db>-9?gold:mint);
                g.fillRect(589+4*j,y+1,3,5);
            }
            if(hold[c]>.00399f){
                g.setColour(hold[c]>1.f?coral:cyan);g.fillRect(588+int(norm(hold[c])*210),y,2,7);
            }
        }
        float v=std::max(hold[0],hold[1]);
        text(g,f,v<.00399f?"- inf":String(Decibels::gainToDecibels(v),1)+" dB",{801,372,70,31},13,v>=1?coral:muted,Justification::centredRight);
        g.setColour(p.ready?mint:gold);g.fillRect(27,536,6,6);
        text(g,f,p.ready?String(roundToInt(p.getSampleRate()))+" Hz   /   Stereo":String::fromUTF8("오디오 대기"),{42,520,280,38},14,muted);
        auto tip=String(String::fromUTF8("노브 두 번 클릭  초기화     /     숫자 두 번 클릭  직접 입력"));
        if(keyboard.hover>=0)tip=MidiMessage::getMidiNoteName(keyboard.hover,true,true,4)+"    MIDI "+String(keyboard.hover);
        else for(int i=0;i<Count;i++)if(dials[i]->isMouseOverOrDragging(true)){tip=help(i,which);break;}
        text(g,f,tip,{269,520,601,38},14,muted,Justification::centredRight);
    }
};
struct Editor final:AudioProcessorEditor{
    Panel panelView;
    Editor(Piano& p):AudioProcessorEditor(p),panelView(p){
        addAndMakeVisible(panelView);
        setResizable(true,true);setResizeLimits(672,431,1344,861);
        if(auto* c=getConstrainer())c->setFixedAspectRatio(double(Panel::W)/Panel::H);
        setSize(Panel::W,Panel::H);
    }
    void resized() override{
        float scale=std::min(float(getWidth())/Panel::W,float(getHeight())/Panel::H);
        panelView.setTransform(AffineTransform::scale(scale).translated((getWidth()-Panel::W*scale)*.5f,(getHeight()-Panel::H*scale)*.5f));
    }
    void paint(Graphics& g)override{g.fillAll(bg);}
};
}
juce::AudioProcessorEditor* Piano::createEditor(){return new Editor(*this);}
}
