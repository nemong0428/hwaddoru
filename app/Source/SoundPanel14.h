#pragma once
#include "Studio.h"
#include "MixTools.h"
#include "AutomationMonitor22.h"
#include <optional>
namespace hw::sound14 {
using namespace juce;
using namespace studio_ui;
inline String ko(const char* value){return String::fromUTF8(value);}

struct Snapshot {
    ColourSettings c;
    SpaceSettings r;
    StereoSettings s;
    float wet=.15f;
    bool operator==(const Snapshot&)const=default;
    static Snapshot read(const Track& t){return {t.colourFx,t.reverb,t.stereo,t.space};}
    void put(Track& t)const{t.colourFx=c;t.reverb=r;t.stereo=s;t.space=wet;}
};

class FilterPlot final:public Component,public SettableTooltipClient{
public:
    ColourSettings state;
    double sr=48000;
    std::function<void(float,float,bool)> change;
    std::function<void()> release;
    FilterPlot(){
        setComponentID("filterPlot");setMouseCursor(MouseCursor::CrosshairCursor);
        setTooltip(ko("좌우로 Cutoff, 위아래로 Q 조절\n꺼진 상태에서 드래그하면 Low Pass로 시작"));
    }
    void update(Point<float> p,bool begin){
        float x=jlimit(0.f,1.f,(p.x-6)/jmax(1,getWidth()-12));
        float y=jlimit(0.f,1.f,(p.y-5)/jmax(1,getHeight()-10));
        if(change)change(roundToInt(20.f*std::pow(1000.f,x)),std::round(.5f*std::pow(16.f,1.f-y)*1000.f)/1000.f,begin);
    }
    void mouseDown(const MouseEvent& e)override{if(e.mods.isLeftButtonDown())update(e.position,true);}
    void mouseDrag(const MouseEvent& e)override{if(e.mods.isLeftButtonDown())update(e.position,false);}
    void mouseUp(const MouseEvent&)override{if(release)release();}
    void paint(Graphics& g)override{
        auto w=getWidth(),h=getHeight();
        g.fillAll(bg.darker(.18f));
        auto xAt=[&](float f){return 6.f+(w-12)*std::log(f/20.f)/std::log(1000.f);};
        const float zero=5+(h-11)*.33f;
        g.setColour(line.withAlpha(.62f));
        for(float f:{100.f,1000.f,10000.f})g.drawVerticalLine(roundToInt(xAt(f)),0.f,(float)h);
        g.drawHorizontalLine(roundToInt(zero),1.f,w-1.f);
        const bool on=state.filter!=0;
        const double rate=jmax(8000.,sr);
        const auto k=std::tan(MathConstants<double>::pi*jmin(rate*.475,(double)state.cutoff)/rate);
        Path path;
        for(int x=0;x<w;x+=2){
            const double f=20.*std::pow(1000.,(x-6.)/jmax(1,w-12));
            const double v=std::tan(MathConstants<double>::pi*jmin(rate*.499,f)/rate)/k;
            const double gain=(state.filter==2?v*v:1.)/std::hypot(1.-v*v,v/state.resonance);
            const auto db=on?Decibels::gainToDecibels(gain,-44.):0.;
            const float y=jlimit(1.f,h-1.f,(float)(zero-db*(h-11.)/60.));
            if(!x)path.startNewSubPath(0,y);else path.lineTo((float)x,y);
        }
        const auto tone=on&&!state.bypass?accent:ink.withAlpha(.42f);
        g.setColour(tone);g.strokePath(path,PathStrokeType(1.7f));
        path.lineTo((float)w,(float)h);path.lineTo(0.f,(float)h);path.closeSubPath();
        g.setColour(tone.withAlpha(.1f));g.fillPath(path);
        if(on){
            const float x=xAt(state.cutoff);
            const float y=5+(h-10)*(1.f-std::log(state.resonance*2.f)/std::log(16.f));
            g.setColour(tone);g.drawVerticalLine(roundToInt(x),1.f,h-1.f);
            g.fillEllipse(x-4,y-4,8,8);
        }
        if(h>=56){
            g.setFont(FontOptions(12.f));g.setColour(ink.withAlpha(.7f));
            for(float f:{100.f,1000.f,10000.f})
                g.drawText(f<1000?"100":f<10000?"1k":"10k",roundToInt(xAt(f))-18,h-19,36,17,Justification::centred);
        }
    }
};

    struct Spec{
        const char *name,*id,*suffix,*hint;
        double lo,hi,step,normal;
        int target=-1;
        float scale=1;
    };

class SpacePlot final:public Component,public SettableTooltipClient {
public:
    SpaceSettings state;
    float wet=0;
    bool bypass=false;
    std::function<void(float,float,bool)> change;
    SpacePlot(){
        setComponentID("spacePlot");
        setMouseCursor(MouseCursor::CrosshairCursor);
        setTooltip(ko("잔향 모양 예시   ·   실측값과 다를 수 있습니다.\n좌우로 Pre-delay, 위아래로 Room Size 조절"));
    }
    void set(Point<float> p,bool first){
        if(!change)return;
        const int width=getWidth()-10,height=getHeight()-6;
        const float ms=jlimit(0.f,250.f,(p.x-5)*500.f/jmax(1,width));
        const float room=1.f-jlimit(0.f,1.f,(p.y-3)/jmax(1,height));
        change((float)roundToInt(ms),(float)roundToInt(room*100)/100.f,first);
    }
    void mouseDown(const MouseEvent& e)override{if(e.mods.isLeftButtonDown())set(e.position,true);}
    void mouseDrag(const MouseEvent& e)override{if(e.mods.isLeftButtonDown())set(e.position,false);}
    void paint(Graphics& g)override{
        const float height=getHeight()-6.f, y=height+3.f;
        const int width=getWidth()-10;
        const float start=width*state.preDelayMs/500.f;
        auto colour=wet<=0||bypass?keyWhite:accent;
        g.setColour(keyBlack);g.fillRoundedRectangle(getLocalBounds().toFloat(),3.f);
        g.setColour(line);g.drawHorizontalLine(roundToInt(y),5.f,width+5.f);
        g.setColour(keyWhite);g.fillRect(4.f,2.f,2.f,height+1.f);
        for(int i=0;i<width-start;i+=4){
            const float fall=std::exp(-i/(width*(.05f+.39f*state.roomSize)));
            const float top=height*fall;
            const float x=5+start+i;
            g.setColour(colour.withAlpha(.25f));g.fillRect(x,y-top,2.f,top);
            g.setColour(colour);g.fillRect(x,y-top,2.f,jmin(2.f,top));
        }
        const float dotY=3+height*(1.f-state.roomSize);
        g.setColour(warning);g.fillEllipse(5+start-3,dotY-3,6,6);
    }
};

class Panel final:public Component,private Timer{
    Studio& studio;
    String trackId;
    uint64_t seen=0;
    bool enabled=false,second=false,plotEdit=false;
    int currentSample=-1;
    float meter=0,animatedWidth=1;
    bool hearingLane=false;
    std::optional<Snapshot> other,shown;
    TextButton colourBypass{"Bypass"},bypass{"FX Bypass"},presets{ko("프리셋")},play{ko("재생")},
        reset{ko("초기화")},compareA{"A"},compareB{"B"},copy{"A > B"},flipL{ko("L 반전")},flipR{ko("R 반전")},swap{ko("좌우 교환")},
        prev{"<"},next{">"},automationButton{"Automation"};
    ComboBox mode;
    FilterPlot plot;
    SpacePlot spacePlot;
    bool draggingSpace=false;
    uint64_t spaceRevision=0;
    enum Control { cutoff,q,drive,bits,hold,crush,rate,depth,chorus,wet,room,damping,size,pre,lowcut,width,bass,trim,total };
    static constexpr Spec params[]{
        {"Cutoff","cutoff"," Hz","필터의 기준 주파수",20,20000,1,12000,automation::cutoff},
        {"Q","resonance","","Cutoff 부근의 공진 강도",.5,8,.001,.707,automation::resonance},
        {"Drive","drive"," dB","입력에 따라 부드럽게 포화되는 비선형 효과",0,30,.1,0,automation::drive},
        {"Bits","bits"," bit","양자화 비트 수",2,16,1,16},
        {"Hold","hold"," smp","한 샘플을 유지할 프레임 수",1,64,1,1},
        {"Mix","crushMix","%","Bit Crusher와 원음을 섞는 비율",0,100,.1,0,automation::crushMix,100},
        {"Rate","chorusRate"," Hz","Chorus 변조 속도",.05,8,.01,.35},
        {"Depth","chorusDepth"," ms","15 ms를 중심으로 한 지연 변화량",0,12,.1,5},
        {"Mix","chorusMix","%","Chorus와 원음을 섞는 비율",0,100,.1,0,automation::chorusMix,100},
        {"Reverb","reverb","%","Mixer의 Reverb, Layer의 Space와 같은 값",0,100,.1,15,automation::reverb,100},
        {"Room Size","roomSize","%","잔향이 남는 길이",0,100,.1,78,-1,100},
        {"Damping","damping","%","잔향의 고역 감쇠",0,100,.1,48,-1,100},
        {"Width","roomWidth","%","잔향에만 적용하는 좌우 폭",0,100,.1,85,-1,100},
        {"Pre-delay","preDelay"," ms","원음을 유지한 채 잔향이 시작되는 시간 조절",0,250,.1,0},
        {"Low Cut","lowCut"," Hz","잔향에 들어가는 저음을 줄이기",0,1500,1,0},
        {"Width","stereoWidth","%","트랙 전체 폭\n0% Mono · 100% 원래 폭",0,200,.1,100,automation::stereoWidth,100},
        {"Mono Low","monoBelow"," Hz","지정한 주파수 아래의 Side를 줄여 저음 모으기",0,1000,1,0},
        {"Trim","outputTrim"," dB","FX 뒤에서 채널 페이더로 들어가는 음량 조절",-18,18,.1,0,automation::outputTrim}
    };
    static_assert(std::size(params)==total);
    struct Knob final:Slider{
        std::function<void()> showLane;
        bool popup=false;
        void mouseDown(const MouseEvent& e)override{
            popup=e.mods.isPopupMenu();
            if(popup){if(showLane)showLane();return;}
            Slider::mouseDown(e);
        }
        void mouseDrag(const MouseEvent& e)override{if(!popup)Slider::mouseDrag(e);}
        void mouseUp(const MouseEvent& e)override{if(!popup)Slider::mouseUp(e);popup=false;}
    };
    Knob controls[total];
    std::array<bool,total> dragging{},undoMade{},writing{};
    int current=automation::cutoff;
    int gap()const{return (getHeight()-109)/14;}
    int half()const{return getWidth()/2;}
    int y(int row)const{return 59+row*gap();}
    int right()const{return half()+16;}
    int left()const{return 16;}
    int col()const{return half()-32;}
    bool canEdit()const{return studio.mixerTrack()&&!studio.busy();}
    Track* source(){
        return enabled&&canEdit()&&trackId==studio.mixerTrack()->id?studio.mixerTrack():nullptr;
    }
    static float value(const Track& t,int i){
        auto& c=t.colourFx;auto& r=t.reverb;auto& s=t.stereo;
        const float values[]={c.cutoff,c.resonance,c.drive,(float)c.bits,(float)c.hold,c.crushMix,c.chorusRate,
            c.chorusDepth,c.chorusMix,t.space,r.roomSize,r.damping,r.width,r.preDelayMs,r.lowCutHz,s.width,s.monoBelowHz,s.trimDb};
        return values[i];
    }
    static void set(Track& t,int i,float v){
        auto& c=t.colourFx;auto& r=t.reverb;auto& s=t.stereo;
        switch(i){
            case cutoff:c.cutoff=v;break;case q:c.resonance=v;break;case drive:c.drive=v;break;
            case bits:c.bits=roundToInt(v);break;case hold:c.hold=roundToInt(v);break;case crush:c.crushMix=v;break;
            case rate:c.chorusRate=v;break;case depth:c.chorusDepth=v;break;case chorus:c.chorusMix=v;break;
            case wet:t.space=v;break;case room:r.roomSize=v;break;case damping:r.damping=v;break;
            case size:r.width=v;break;case pre:r.preDelayMs=v;break;case lowcut:r.lowCutHz=v;break;
            case width:s.width=v;break;case bass:s.monoBelowHz=v;break;case trim:s.trimDb=v;break;
        }
    }
    void end(int i){
        if(writing[i])studio.endMixerWrite();
        dragging[i]=undoMade[i]=writing[i]=false;
    }
    void sync(bool local=false){
        auto* t=studio.mixerTrack();
        bool changed=trackId!=(t?t->id:String());
        if(changed){
            trackId=t?t->id:String();other.reset();second=false;plotEdit=false;hearingLane=false;meter=0;currentSample=-1;
            current=automation::cutoff;shown.reset();draggingSpace=false;
            for(int i=0;i<total;++i)end(i);
        }
        enabled=canEdit();
        for(auto* b:{&reset,&compareA,&compareB,&copy,&flipL,&flipR,&swap,&colourBypass,&bypass,&presets,&automationButton})b->setEnabled(enabled);
        prev.setEnabled(enabled&&studio.selectedTrack>0);
        next.setEnabled(enabled&&studio.selectedTrack+1<(int)studio.project.tracks.size());
        play.setEnabled(!studio.busy());play.setButtonText(studio.audio.isPlaying()?ko("정지"):ko("재생"));
        mode.setEnabled(enabled);plot.setEnabled(enabled);
        spacePlot.setEnabled(enabled);spacePlot.setVisible(enabled);
        for(auto& c:controls)c.setEnabled(enabled);
        seen=studio.revision();
        if(t){
            const auto stored=Snapshot::read(*t);
            if(!local&&other&&shown&&*other==stored&&*shown!=stored){other=shown;second=!second;}
            shown=stored;
            compareA.setToggleState(!second,dontSendNotification);compareB.setToggleState(second,dontSendNotification);
            copy.setButtonText(second?"B > A":"A > B");
            mode.setSelectedId(t->colourFx.filter+1,dontSendNotification);
            colourBypass.setToggleState(t->colourFx.bypass,dontSendNotification);
            bypass.setToggleState(t->fxBypass,dontSendNotification);
            flipL.setToggleState(t->stereo.invertLeft,dontSendNotification);
            flipR.setToggleState(t->stereo.invertRight,dontSendNotification);
            swap.setToggleState(t->stereo.swap,dontSendNotification);
            for(int i=0;i<total;++i)if(!dragging[i]&&!(controls[i].hasKeyboardFocus(true)&&dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent())))
                controls[i].setValue(value(*t,i)*params[i].scale,dontSendNotification);
            plot.state=t->colourFx;plot.sr=studio.audio.rate();plot.repaint();
            spacePlot.state=t->reverb;spacePlot.wet=t->space;spacePlot.bypass=t->fxBypass;
            spacePlot.repaint();
        }
        repaint();
    }
    void timerCallback()override{
        auto* t=studio.mixerTrack();
        if((t?t->id:String())!=trackId||seen!=studio.revision()||enabled!=canEdit()||
           (studio.audio.isPlaying()!=(play.getButtonText()==ko("정지")))||
           (t&&shown&&t->space!=shown->wet))sync();
        if(!t||!isShowing()||!enabled)return;
        const auto level=jlimit(0.f,1.f,1.f+Decibels::gainToDecibels(studio.audio.trackLevel(studio.mixerRow()),-54.f)/54.f);
        float nextMeter=jmax(level,meter-.055f);
        if(nextMeter!=meter){meter=nextMeter;repaint(284,getHeight()-43,getWidth()-539,36);}
        const bool run=studio.audio.isPlaying();
        const auto time=studio.audio.position();
        const int stamp=run?roundToInt(time*2048):-1;
        if(currentSample==stamp&&!hearingLane)return;
        currentSample=stamp;
        bool moving=false;
        auto c=t->colourFx;
        float image=t->stereo.width;
        auto* lane=run?studio.findChildWithID("automationLane"):nullptr;
        if(run&&(lane||!t->automationClips.empty())){
            for(int i=0;i<total;++i){
                auto param=params[i].target;
                if(param<0||dragging[i]||controls[i].hasKeyboardFocus(true))continue;
                const float manual=value(*t,i);
                const auto live=automation::monitor22(lane,*t,param,time);
                moving|=live!=manual;
                if(i==cutoff)c.cutoff=live;
                if(i==q)c.resonance=live;
                if(i==width)image=live;
                if(hearingLane||live!=manual)controls[i].setValue(live*params[i].scale,dontSendNotification);
            }
        }else if(hearingLane)sync(true);
        if(c!=plot.state&&!plotEdit){plot.state=c;plot.repaint();}
        if(image!=animatedWidth||moving!=hearingLane){
            animatedWidth=image;repaint(right(),y(12),col(),gap()*2);
        }
        hearingLane=moving;
    }
    template<class Fn>void edit(Fn fn){
        if(auto* t=source()){
            studio.checkpoint();fn(*t);studio.mixerChanged();sync(true);
        }
    }
    void compare(bool toB){
        auto* t=source();if(!t||second==toB)return;
        Snapshot before=Snapshot::read(*t);
        if(other&&*other!=before){
            studio.checkpoint();other->put(*t);studio.mixerChanged();
        }
        other=before;second=toB;sync(true);
    }
    void moveTrack(int direction){
        auto i=studio.selectedTrack+direction;
        if(!source()||!isPositiveAndBelow(i,(int)studio.project.tracks.size()))return;
        studio.select(i,studio.project.tracks[i].clips.empty()?-1:0);sync();
    }
    void add(TextButton& b,const char* id,const char* tip){
        addAndMakeVisible(b);b.setWantsKeyboardFocus(false);b.setComponentID(id);b.setTooltip(ko(tip));
    }
    void slider(int i){
        auto& control=controls[i];auto& spec=params[i];
        addAndMakeVisible(control);control.setComponentID(spec.id);control.setTitle(spec.name);
        control.setSliderStyle(Slider::LinearHorizontal);control.setScrollWheelEnabled(false);
        control.setTextBoxStyle(Slider::TextBoxRight,false,79,26);
        control.setRange(spec.lo,spec.hi,spec.step);
        if(i==cutoff)control.setSkewFactorFromMidPoint(1000);
        if(i==bass||i==lowcut)control.setSkewFactorFromMidPoint(180);
        control.setDoubleClickReturnValue(true,spec.normal);
        control.setTooltip(ko(spec.hint)+(spec.target>=0?ko("\n우클릭으로 Automation 레인 열기"):String()));
        if(i==lowcut||i==bass){
            control.textFromValueFunction=[](double v){return v==0?String("Off"):String(roundToInt(v))+" Hz";};
        }else control.setTextValueSuffix(spec.suffix);
        control.updateText();
        control.setColour(Slider::trackColourId,i<3?accent:i<=crush?trackColour(1):i<=chorus?trackColour(3):i<=lowcut?trackColour(2):trackColour(4));
        if(spec.target>=0)control.showLane=[this,i]{
            if(!source())return;
            current=params[i].target;repaint();studio.editSoundAutomation(current);
        };
        control.onDragStart=[this,i]{dragging[i]=true;undoMade[i]=writing[i]=false;};
        control.onDragEnd=[this,i]{end(i);sync(true);};
        control.onValueChange=[this,i]{
            auto* t=source();if(!t)return;
            const auto v=(float)(controls[i].getValue()/params[i].scale);const int k=params[i].target;
            if(k>=0){
                current=k;
                if(dragging[i]&&!undoMade[i]){
                    if(studio.writeMixerValue(t->id,k,v)){writing[i]=true;return;}
                    if(writing[i])return;
                }
            }
            if(v==value(*t,i))return;
            if(!undoMade[i])studio.checkpoint();
            undoMade[i]=dragging[i];set(*t,i,v);
            studio.mixerChanged();sync(true);
        };
    }
public:
    explicit Panel(Studio& s):studio(s){
        setComponentID("soundPanel");setWantsKeyboardFocus(true);setOpaque(true);
        add(play,"soundPlay","Space 재생 · 정지");
        add(prev,"fxPrev","이전 트랙");add(next,"fxNext","다음 트랙");
        add(presets,"fxPresets","Sound FX 프리셋 열기");
        add(bypass,"fxBypass","이 트랙의 Insert와 내장 FX를 모두 우회");
        add(colourBypass,"bypassColour","Filter, Drive, Bit Crusher, Chorus만 우회");
        add(reset,"fxReset","이 창의 설정만 초기화\n다른 FX와 Automation은 유지");
        add(flipL,"invertLeft","왼쪽 신호의 극성 반전");add(flipR,"invertRight","오른쪽 신호의 극성 반전");
        add(swap,"swapStereo","좌우 신호 교환");
        add(compareA,"soundA","A 설정으로 전환");add(compareB,"soundB","B 설정으로 전환");
        add(copy,"soundCopy","반대쪽 설정을 현재 값으로 덮어쓰기");
        add(automationButton,"soundAutomation","마지막으로 조절한 자동화 가능 항목의 레인 열기");
        for(auto* b:{&bypass,&colourBypass}){
            b->setColour(TextButton::buttonOnColourId,warning);b->setColour(TextButton::textColourOnId,bg);
        }
        flipL.onClick=[this]{edit([](Track& t){t.stereo.invertLeft=!t.stereo.invertLeft;});};
        flipR.onClick=[this]{edit([](Track& t){t.stereo.invertRight=!t.stereo.invertRight;});};
        swap.onClick=[this]{edit([](Track& t){t.stereo.swap=!t.stereo.swap;});};
        play.onClick=[this]{studio.togglePlayback();sync();};
        prev.onClick=[this]{moveTrack(-1);};next.onClick=[this]{moveTrack(1);};
        colourBypass.onClick=[this]{edit([](Track& t){t.colourFx.bypass=!t.colourFx.bypass;});};
        bypass.onClick=[this]{edit([](Track& t){t.fxBypass=!t.fxBypass;});};
        presets.onClick=[this]{studio.openPresets(false,true);};
        reset.onClick=[this]{edit([](Track& t){Snapshot{}.put(t);});};
        compareA.onClick=[this]{compare(false);};compareB.onClick=[this]{compare(true);};
        copy.onClick=[this]{if(auto* t=source()){other=Snapshot::read(*t);studio.showStatus(second?ko("A에 설정 복사됨"):ko("B에 설정 복사됨"));}};
        automationButton.onClick=[this]{if(source())studio.editSoundAutomation(current);};
        addAndMakeVisible(mode);mode.setComponentID("filterMode");
        mode.addItemList({"Off","Low Pass","High Pass"},1);
        mode.setScrollWheelEnabled(false);
        mode.onChange=[this]{edit([&](Track& t){t.colourFx.filter=jlimit(0,2,mode.getSelectedId()-1);});};
        addAndMakeVisible(plot);
        plot.change=[this](float hz,float resonance,bool begin){
            auto* t=source();if(!t)return;
            if(begin){studio.checkpoint();plotEdit=true;}
            if(!plotEdit)return;
            if(!t->colourFx.filter)t->colourFx.filter=1;
            t->colourFx.cutoff=hz;t->colourFx.resonance=resonance;current=automation::cutoff;
            studio.mixerChanged();sync(true);
        };
        plot.release=[this]{plotEdit=false;};
        addAndMakeVisible(spacePlot);
        spacePlot.change=[this](float delay,float roomSize,bool begin){
            auto* t=source();if(!t)return;
            if(begin){draggingSpace=false;spaceRevision=studio.revision();}
            if(spaceRevision!=studio.revision())return;
            auto& reverb=t->reverb;
            if(reverb.preDelayMs==delay&&reverb.roomSize==roomSize)return;
            if(!draggingSpace){studio.checkpoint();draggingSpace=true;}
            reverb.preDelayMs=delay;reverb.roomSize=roomSize;
            studio.mixerChanged();spaceRevision=studio.revision();sync(true);
        };
        for(int i=0;i<total;++i)slider(i);
        setSize(956,646);sync();startTimerHz(12);
    }
    ~Panel()override{
        stopTimer();
        for(int i=0;i<total;++i)end(i);
    }
    bool keyPressed(const KeyPress& k)override{
        if(dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent()))return false;
        if(k==KeyPress::spaceKey){if(!studio.busy())studio.togglePlayback();sync();return true;}
        if(k==KeyPress::escapeKey&&studio.finishAutomation(true)){sync(true);return true;}
        if(k.getModifiers().isCommandDown()&&k.getKeyCode()=='Z'){
            if(k.getModifiers().isShiftDown())studio.redo();else studio.undo();sync();return true;
        }
        if(!k.getModifiers().isAnyModifierKeyDown()){
            if(k.getKeyCode()=='A'||k.getKeyCode()=='B'){compare(k.getKeyCode()=='B');return true;}
            if(k==KeyPress::upKey||k==KeyPress::downKey){moveTrack(k==KeyPress::upKey?-1:1);return true;}
        }
        return false;
    }
    void resized()override{
        const int w=getWidth(),h=getHeight();
        prev.setBounds(133,12,28,29);next.setBounds(166,12,28,29);
        compareA.setBounds(w-434,12,33,29);compareB.setBounds(w-396,12,33,29);copy.setBounds(w-358,12,65,29);
        presets.setBounds(w-279,12,83,29);bypass.setBounds(w-190,12,98,29);play.setBounds(w-86,12,70,29);
        int g=gap(),rowH=jmin(29,g-2);
        auto mid=[&](int row){return y(row)+(g-rowH)/2;};
        mode.setBounds(left()+col()-229,mid(0),130,rowH);
        colourBypass.setBounds(left()+col()-92,mid(0),83,rowH);
        plot.setBounds(left()+9,y(1)+3,col()-18,2*g-6);
        spacePlot.setBounds(right()+98,y(0)+3,col()-107,g-6);
        for(int i=0;i<total;++i){
            const int index=i<=drive?3+i:i<=crush?7+i-bits:i<=chorus?11+i-rate:i<=lowcut?1+i-wet:8+i-width;
            const int l=i<=chorus?left():right();
            controls[i].setBounds(l+99,mid(index),col()-108,rowH);
        }
        int span=(col()-17)/3;
        flipL.setBounds(right()+9,mid(11),span-4,rowH);
        flipR.setBounds(right()+9+span,mid(11),span-4,rowH);
        swap.setBounds(right()+9+2*span,mid(11),span-4,rowH);
        reset.setBounds(w-94,h-41,78,28);
        automationButton.setBounds(16,h-41,119,28);
    }
    void paint(Graphics& g)override{
        const int w=getWidth(),h=getHeight(),d=gap();
        g.fillAll(bg);
        auto text=[&](const String& title,int x,int top,int width,int high,Colour c,int size=14,bool bold=false){
            g.setColour(c);g.setFont(FontOptions((float)size,bold?Font::bold:Font::plain));
            g.drawText(title,x,top,width,high,Justification::centredLeft,true);
        };
        text("SOUND FX",16,10,112,32,accent,18,true);
        auto* t=studio.mixerTrack();
        text(t?displayText(t->name):ko("트랙 없음"),207,11,w-652,30,ink,16);
        auto band=[&](int x,int row,int span,String title,Colour c,bool on){
            const int top=y(row),bottom=y(row+span)-3;
            g.setColour(panel);g.fillRoundedRectangle((float)x,(float)top,(float)col(),(float)bottom-top,4);
            g.setColour(c.withAlpha(on?1.f:.32f));g.fillRect(x+9,top+d/2-4,7,7);
            text(title,x+24,top,col()-35,d,c,14,true);
        };
        band(left(),0,6,w<880?"Filter":"Filter  +  Drive",accent,t&&(t->colourFx.filter||t->colourFx.drive>0)&&!t->colourFx.bypass);
        band(left(),6,4,"Bit Crusher",trackColour(1),t&&t->colourFx.crushMix>0&&!t->colourFx.bypass);
        band(left(),10,4,"Chorus",trackColour(3).brighter(.25f),t&&t->colourFx.chorusMix>0&&!t->colourFx.bypass);
        band(right(),0,7,"Reverb",trackColour(2).brighter(.2f),t&&t->space>0);
        band(right(),7,7,"Stereo",trackColour(4),t&&t->stereo!=StereoSettings{});
        for(int i=0;i<total;++i){
            auto area=controls[i].getBounds();
            text(params[i].name,area.getX()-90,area.getY(),91,area.getHeight(),ink,14);
        }
        if(t){
            const auto top=y(12),barY=top+d;
            const float amount=(hearingLane?animatedWidth:t->stereo.width)*.5f;
            const int center=right()+col()/2;
            const int pixels=roundToInt((col()/2-18)*amount);
            g.setColour(line);g.fillRect(right()+17,barY-2,col()-34,4);
            g.setColour(trackColour(4));g.fillRect(center-pixels,barY-2,2*pixels+1,4);
            for(int i:{-1,0,1}){
                int tick=center+i*(col()/2-18)/2;
                g.setColour(i?ink:trackColour(4));g.fillRect(tick,barY-5,1,10);
            }
            text("L",right()+13,top,20,d,muted,12);
            text("R",right()+col()-25,top,20,d,muted,12);
            text("M",center-5,top,20,d,muted,12);
        }
        g.setColour(line);g.drawHorizontalLine(h-49,16.f,(float)w-16);
        text(automation::spec(current).name,149,h-42,134,29,accent);
        int segments=jmin(36,(w-544)/5);
        for(int i=0;i<segments;++i){
            g.setColour(i<roundToInt(segments*meter)?(i>segments*.89?warning:accent):line.withAlpha(.6f));
            g.fillRect(284+5*i,h-32,3,9);
        }
        if(t&&t->fxBypass)text(ko("트랙 FX 꺼짐"),w-234,h-42,128,29,warning);
        else if(t&&t->colourFx.bypass)text(ko("왼쪽 FX 꺼짐"),w-234,h-42,128,29,warning);
    }
};
}
namespace hw{
juce::Component* makeSoundFx14(Studio& s){return new sound14::Panel(s);}
}
