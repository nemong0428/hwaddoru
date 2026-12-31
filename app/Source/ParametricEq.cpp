#include "MixTools.h"
#include "ParametricEq.h"
#include "Studio.h"
#include <cmath>

namespace hw {
using namespace juce;
namespace {
using Coeff = std::array<double,5>;
bool hasGain(int type) noexcept { return type<=EqBand::HighShelf; }
bool active(const EqBand& b) noexcept { return b.enabled && (!hasGain(b.type) || b.gain!=0); }

// RBJ audio EQ cookbook, normalized by a0. The graph uses the exact same
// coefficients as rendering, including the frequency cap at low device rates.
Coeff design(const EqBand& band,double sr) noexcept {
    const auto w=MathConstants<double>::twoPi*jlimit(20.,sr*.49,(double)band.hz)/sr;
    const auto c=std::cos(w), a=std::sin(w)/(2.*jlimit(.25,12.,(double)band.q));
    const auto g=std::pow(10.,jlimit(-18.,18.,(double)band.gain)/40.);
    const auto p=g+1, m=g-1, d=2*std::sqrt(g)*a;
    auto norm=[](double x,double y,double z,double a0,double u,double v)->Coeff{
        return {x/a0,y/a0,z/a0,u/a0,v/a0};
    };
    switch(band.type) {
        case EqBand::LowShelf: return norm(g*(p-m*c+d),2*g*(m-p*c),g*(p-m*c-d),
                                           p+m*c+d,-2*(m+p*c),p+m*c-d);
        case EqBand::HighShelf:return norm(g*(p+m*c+d),-2*g*(m+p*c),g*(p+m*c-d),
                                           p-m*c+d,2*(m-p*c),p-m*c-d);
        case EqBand::LowCut:   return norm((1+c)*.5,-1-c,(1+c)*.5,1+a,-2*c,1-a);
        case EqBand::HighCut:  return norm((1-c)*.5,1-c,(1-c)*.5,1+a,-2*c,1-a);
        case EqBand::Notch:    return norm(1,-2*c,1,1+a,-2*c,1-a);
        default:               return norm(1+a*g,-2*c,1-a*g,1+a/g,-2*c,1-a/g);
    }
}
double response(const Coeff& f,double cosine,double sine) noexcept {
    auto power=[&](double a,double b,double c){
        const auto re=(a+c)*cosine+b,im=(a-c)*sine;
        return jmax(1.e-28,re*re+im*im);
    };
    return 10.*std::log10(power(f[0],f[1],f[2])/power(1,f[3],f[4]));
}
}
void ParametricEq::Bank::configure(const EqSettings& next,double sr) noexcept {
    settings=next;
    count=0;
    if(!settings.bypass)for(const auto& band:settings.bands)if(active(band))
        filters[(size_t)count++]=Filter{design(band,sr)};
}
void ParametricEq::Bank::run(float* left,float* right,int samples) noexcept {
    for(int i=0;i<count;++i){
        auto& section=filters[(size_t)i];
        const auto [b0,b1,b2,a1,a2]=section.c;
        // Both sides in one pass, which compilers turn into two-lane arithmetic.
        double first[2]{section.z1[0],section.z1[1]}, second[2]{section.z2[0],section.z2[1]};
        for(int n=0;n<samples;++n){
            const double x[2]{left[n],right[n]};
            double y[2];
            for(int ch=0;ch<2;++ch){
                y[ch]=x[ch]*b0+first[ch];
                first[ch]=x[ch]*b1-y[ch]*a1+second[ch];
                second[ch]=x[ch]*b2-y[ch]*a2;
            }
            left[n]=(float)y[0];
            right[n]=(float)y[1];
        }
        for(int ch=0;ch<2;++ch){
            section.z1[ch]=first[ch];
            section.z2[ch]=second[ch];
        }
    }
}
bool ParametricEq::Bank::settled() const noexcept {
    for(int i=0;i<count;++i)for(int ch=0;ch<2;++ch)
        if(filters[(size_t)i].z1[ch]!=0||filters[(size_t)i].z2[ch]!=0)return false;
    return true;
}
// After a silent block, drop what is left of the tail once it is far below any audio.
void ParametricEq::Bank::settle() noexcept {
    for(int i=0;i<count;++i)for(int ch=0;ch<2;++ch){
        const auto& f=filters[(size_t)i];
        if(std::abs(f.z1[ch])>1.e-30||std::abs(f.z2[ch])>1.e-30)return;
    }
    for(int i=0;i<count;++i)for(auto* z:{filters[(size_t)i].z1,filters[(size_t)i].z2})z[0]=z[1]=0;
}
void ParametricEq::reset() noexcept { rate=0; remaining=0; }
void ParametricEq::process(AudioBuffer<float>& block,const EqSettings& settings,double sr) noexcept {
    if(block.getNumChannels()<2||sr<1000)return;
    if(rate!=sr){
        rate=sr;
        fadeSamples=jmax(1,roundToInt(.008*sr));
        banks[current].configure(settings,sr);
        remaining=0;
    }
    if(remaining==0 && banks[current].settings==settings){
        auto& bank=banks[current];
        if(!bank.count)return;
        const int n=block.getNumSamples();
        const bool silent=block.getMagnitude(0,0,n)==0&&block.getMagnitude(1,0,n)==0;
        if(silent&&bank.settled())return;
        bank.run(block.getWritePointer(0),block.getWritePointer(1),n);
        if(silent)bank.settle();
        return;
    }
    auto* left=block.getWritePointer(0);
    auto* right=block.getWritePointer(1);
    int pending=block.getNumSamples();
    while(pending>0){
        if(!remaining){
            if(banks[current].settings==settings){
                banks[current].run(left,right,pending);
                return;
            }
            banks[1-current].configure(settings,sr);
            remaining=fadeSamples;
        }
        const int count=jmin(pending,remaining,(int)scratchL.size());
        FloatVectorOperations::copy(scratchL.data(),left,count);
        FloatVectorOperations::copy(scratchR.data(),right,count);
        banks[current].run(left,right,count);
        banks[1-current].run(scratchL.data(),scratchR.data(),count);
        for(int i=0;i<count;++i){
            const auto amount=1.f-(float)--remaining/(float)fadeSamples;
            left[i]+=amount*(scratchL[(size_t)i]-left[i]);
            right[i]+=amount*(scratchR[(size_t)i]-right[i]);
        }
        if(!remaining)current=1-current;
        pending-=count;
        left+=count;
        right+=count;
    }
}

void EqSpectrum::push(const AudioBuffer<float>& block,int index,double sr) noexcept {
    if(source.load(std::memory_order_relaxed)!=index||block.getNumChannels()<2)return;
    setRate(sr);
    const auto slots=fifo.write(block.getNumSamples());
    auto copy=[&](int first,int count,int offset){
        if(!count)return;
        FloatVectorOperations::copy(left.data()+first,block.getReadPointer(0,offset),count);
        FloatVectorOperations::copy(right.data()+first,block.getReadPointer(1,offset),count);
    };
    copy(slots.startIndex1,slots.blockSize1,0);
    copy(slots.startIndex2,slots.blockSize2,slots.blockSize1);
}
void EqSpectrum::discard() noexcept {
    if(const int n=fifo.getNumReady())fifo.finishedRead(n);
}
int EqSpectrum::consume(float* l,float* r,double& rateHz) noexcept {
    const int ready=fifo.getNumReady();
    if(ready==0)return 0;
    const int n=jmin(size,ready);
    if(ready>size)fifo.finishedRead(ready-size);
    const auto slots=fifo.read(n);
    auto copy=[&](int first,int count,int offset){
        if(!count)return;
        FloatVectorOperations::copy(l+offset,left.data()+first,count);
        FloatVectorOperations::copy(r+offset,right.data()+first,count);
    };
    copy(slots.startIndex1,slots.blockSize1,0);
    copy(slots.startIndex2,slots.blockSize2,slots.blockSize1);
    rateHz=sampleRate.load(std::memory_order_relaxed);
    return n;
}

namespace {
class LiveSpectrum {
public:
    static constexpr int bins=260, count=EqSpectrum::size;
    std::array<float,bins> db{};
    double rate=48000;
    LiveSpectrum(){clear();}
    const auto& samples(int ch)const{return history[ch];}
    void clear() {
        db.fill(-90);
        for(auto& b:history)b.fill(0);
        silentFrames=count;
    }
    bool update(EqSpectrum& tap) {
        int n=tap.consume(input[0].data(),input[1].data(),rate);
        if(n>0) {
            auto quiet=[&](int channel){
                return std::all_of(input[channel].data(),input[channel].data()+n,[](float x){return std::abs(x)<1.e-7f;});
            };
            silentFrames=quiet(0)&&quiet(1)?jmin(count,silentFrames+n):0;
            if(silentFrames==count)n=0;
        }
        // Large device buffers leave some ticks without new sound. Keep the picture
        // until nothing has arrived for about a quarter of a second.
        if(n>0)idle=0;
        else if(silentFrames<count&&++idle<8)return false;
        if(n==0 && *std::max_element(db.begin(),db.end())<=-90)return false;
        for(int channel=0;channel<2;++channel){
            auto& previous=history[channel];
            auto& data=work[channel];
            if(!n){ previous.fill(0);continue; }
            std::move(previous.begin()+n,previous.end(),previous.begin());
            std::copy_n(input[channel].begin(),n,previous.end()-n);
            std::copy(previous.begin(),previous.end(),data.begin());
            window.multiplyWithWindowingTable(data.data(),count);
            fft.performFrequencyOnlyForwardTransform(data.data(),true);
        }
        const double upper=jmin(20000.,rate*.49);
        for(int i=0;i<bins;++i){
            auto& now=db[(size_t)i];
            float target=-90;
            if(n){
                auto bin=[&](double pos){return jlimit(1,count/2,roundToInt(20.*std::pow(upper/20.,pos/(bins-1))*count/rate));};
                float power=0;
                for(int k=bin(i-.5);k<=bin(i+.5);++k){
                    const float l=work[0][(size_t)k],r=work[1][(size_t)k];
                    power=jmax(power,(l*l+r*r)*.5f);
                }
                target=Decibels::gainToDecibels(std::sqrt(power)*(2.f/count),-90.f);
            }
            now=jmax(now-2.f,target);
        }
        return true;
    }
private:
    int silentFrames=count,idle=0;
    dsp::FFT fft{12};
    dsp::WindowingFunction<float> window{count,dsp::WindowingFunction<float>::hann,true};
    std::array<float,count> input[2]{},history[2]{};
    std::array<float,count*2> work[2]{};
};

using namespace studio_ui;
String ko(const char* v){return String::fromUTF8(v);}
String frequencyText(float hz) {
    return hz<1000?String(roundToInt(hz))+" Hz":String(hz*.001f,hz<10000?2:1)+" kHz";
}
Colour bandInk(int index){return trackColour(index);}
class EqPanel final : public Component, private Timer {
public:
    EqPanel(Studio& s,bool isMaster)
        : studio(s),master(isMaster),monitor(s.audio.eqMonitor(isMaster)) {
        setOpaque(true);
        analyzer.rate=monitor.rate();
        setWantsKeyboardFocus(true);
        for(auto* button:{&bypass,&spectrum,&reset,&enabled}){
            addAndMakeVisible(*button);
            button->setWantsKeyboardFocus(false);
        }
        spectrum.setToggleState(true,dontSendNotification);
        spectrum.onClick=[this]{
            spectrum.setToggleState(!spectrum.getToggleState(),dontSendNotification);
            sync();repaint();
        };
        bypass.onClick=[this]{endGesture();edit([](EqSettings& e){e.bypass=!e.bypass;});};
        reset.onClick=[this]{endGesture();edit([](EqSettings& e){e=EqSettings{};});};
        enabled.onClick=[this]{endGesture();toggleBand();};
        bypass.setTooltip(ko("이 EQ 전체를 잠시 끄거나 다시 켭니다."));styleMute(bypass);
        reset.setTooltip(ko("6개 밴드를 모두 초기화합니다."));
        spectrum.setTooltip(ko("EQ 출력의 실시간 스펙트럼을 표시합니다."));
        addAndMakeVisible(shape);
        int id=1;
        for(auto name:{"Bell","Low Shelf","High Shelf","Low Cut","High Cut","Notch"})
            shape.addItem(name,id++);
        shape.onChange=[this]{
            endGesture();
            int type=shape.getSelectedItemIndex();
            if(isPositiveAndBelow(type,(int)EqBand::Count))
                edit([&](EqSettings& e){e.bands[selected].type=type;});
        };
        configure(hz,"Frequency",20,20000,1,1000);
        hz.setTextValueSuffix(" Hz");
        hz.valueFromTextFunction=[](const String& v){
            return v.getDoubleValue()*(v.containsIgnoreCase("k")?1000.:1.);
        };
        configure(gain,"Gain",-18,18,.1,0);
        gain.setTextValueSuffix(" dB");
        configure(q,"Q",.25,12,.01,1);
        q.setTooltip(ko("Q가 클수록 조절 범위가 좁아집니다. 그래프 위에서 휠로 조절할 수 있습니다."));
        setSize(860,496);
        sync();
        startTimerHz(30);
    }
    ~EqPanel() override {stopTimer();monitor.source.store(-1);}

    void resized() override {
        const int w=getWidth(),h=getHeight();
        reset.setBounds(w-95,13,79,30);
        bypass.setBounds(w-183,13,80,30);
        spectrum.setBounds(w-298,13,107,30);
        plot={55.f,76.f,(float)jmax(40,w-112),(float)jmax(65,h-236)};
        auto row=Rectangle<int>(16,h-116,w-32,31);
        for(int i=0;i<6;++i){
            const int width=row.getWidth()/(6-i);
            tabs[(size_t)i]=row.removeFromLeft(width).reduced(3,0);
        }
        auto controls=Rectangle<int>(19,h-78,w-38,68);
        enabled.setBounds(controls.removeFromLeft(68).withTrimmedTop(23).withHeight(32));
        controls.removeFromLeft(8);
        shape.setBounds(controls.removeFromLeft(127).withTrimmedTop(23).withHeight(32));
        controls.removeFromLeft(8);
        int third=controls.getWidth()/3;
        for(auto* slider:{&hz,&gain,&q})
            slider->setBounds(controls.removeFromLeft(third).reduced(5,0).withTrimmedTop(19));
    }
    void paint(Graphics& g) override {
        g.fillAll(bg);
        const auto* state=current();
        auto* track=studio.mixerTrack();
        const auto name=master?String("Master"):(track?displayText(track->name):ko("트랙 없음"));
        text(g,{19,10,152,36},"Parametric EQ",accent,17,Justification::centredLeft,true);
        text(g,{174,10,getWidth()-482,36},name,ink,16,Justification::centredLeft);
        if(!state)return;
        bool outside=master?studio.project.listenReference:(track&&track->fxBypass);
        const auto graph=plot.expanded(42.f,18.f).withBottom(plot.getBottom()+34);
        g.setColour(bg.darker(.29f));g.fillRoundedRectangle(graph,6);
        drawGrid(g);
        {
            Graphics::ScopedSaveState scope(g);
            g.reduceClipRegion(plot.toNearestInt().expanded(1));
            if(spectrum.getToggleState())drawSpectrum(g);
            drawResponse(g,*state,outside||state->bypass);
        }
        for(int i=0;i<6;++i)if(i!=selected)drawNode(g,*state,i);
        drawNode(g,*state,selected);
        if(outside||state->bypass) {
            const auto message=outside?(master?ko("Reference 재생 중"):ko("트랙 FX 꺼짐")):String("Bypass");
            auto note=plot.toNearestInt().reduced(7).withHeight(23).withWidth(154);
            g.setColour(bg.withAlpha(.9f));g.fillRoundedRectangle(note.toFloat(),3.f);
            text(g,note,message,warning,13);
        }
        for(int i=0;i<6;++i){
            const auto& band=state->bands[i];const auto tab=tabs[i];
            auto colour=bandInk(i);
            g.setColour(selected==i?selection:panel);g.fillRoundedRectangle(tab.toFloat(),4);
            g.setColour(selected==i?colour:line);g.drawRoundedRectangle(tab.toFloat().reduced(.5f),4,1);
            text(g,tab.withWidth(27),String(i+1),colour,15,Justification::centred,true);
            text(g,tab.withTrimmedLeft(23).withTrimmedRight(3),frequencyText(band.hz),
                 band.enabled?ink:ink.withAlpha(.45f),13);
            if(!band.enabled){
                g.setColour(colour);
                g.drawHorizontalLine(tab.getCentreY(),(float)tab.getX()+7,(float)tab.getX()+20);
            }
        }
        const int top=getHeight()-78;
        text(g,{enabled.getX(),top,enabled.getWidth(),22},"Band "+String(selected+1),bandInk(selected),14);
        text(g,{shape.getX(),top,shape.getWidth(),22},"Filter",muted,14);
        for(auto* slider:{&hz,&gain,&q})
            text(g,{slider->getX(),top,slider->getWidth(),22},slider->getName(),
                 slider->isEnabled()?muted:muted.withAlpha(.42f),14);
    }
    void mouseDown(const MouseEvent& e) override {
        if(studio.busy()||!current())return;
        grabKeyboardFocus();
        endGesture();
        for(int i=0;i<6;++i)if(tabs[i].contains(e.getPosition())){
            select(i);
            if(e.mods.isPopupMenu())toggleBand();
            return;
        }
        if(!plot.expanded(12.f).contains(e.position))return;
        const int found=hit(e.position);
        if(found<0)return;
        select(found);
        if(e.mods.isPopupMenu()){toggleBand();return;}
        if(e.getNumberOfClicks()>1){
            edit([this](EqSettings& s){s.bands[selected]=EqSettings{}.bands[selected];});
            return;
        }
        down=current()->bands[selected];
        beginGesture();
        dragging=true;
    }
    void mouseDrag(const MouseEvent& e) override {
        if(!dragging||studio.busy()||!current())return;
        float factor=e.mods.isShiftDown()?.16f:1.f;
        auto y=e.getDistanceFromDragStartY()*factor/plot.getHeight();
        edit([&](EqSettings& settings) {
            auto& band=settings.bands[selected];
            if(e.mods.isAltDown()||!hasGain(band.type))
                band.q=jlimit(.25f,12.f,down.q*std::pow(16.f,-y));
            else
                band.gain=jlimit(-18.f,18.f,std::round((down.gain-y*36.f)*10.f)*.1f);
            if(!e.mods.isAltDown())
                band.hz=std::round(toHz(toX(down.hz)+factor*e.getDistanceFromDragStartX()));
        });
    }
    void mouseUp(const MouseEvent&) override {endGesture();}
    void mouseMove(const MouseEvent& e) override {
        const int next=hit(e.position);
        if(hover==next)return;
        hover=next;
        setMouseCursor(next>=0?MouseCursor::DraggingHandCursor:MouseCursor::NormalCursor);
        repaint();
    }
    void mouseExit(const MouseEvent&) override {hover=-1;repaint();}
    void mouseWheelMove(const MouseEvent& e,const MouseWheelDetails& wheel) override {
        if(dragging||studio.busy()||!current()||!plot.expanded(12.f).contains(e.position)||wheel.deltaY==0)return;
        int i=hit(e.position);
        if(i>=0&&i!=selected){endGesture();select(i);}
        if(!wheelUntil)beginGesture();
        wheelUntil=Time::getMillisecondCounterHiRes()+360.;
        edit([&](EqSettings& settings){
            auto& band=settings.bands[selected];
            band.q=jlimit(.25f,12.f,band.q*std::pow(2.f,wheel.deltaY*(e.mods.isShiftDown()?.25f:1.f)));
        });
    }
    bool keyPressed(const KeyPress& key) override {
        if(studio.busy())return false;
        endGesture();
        const int code=key.getKeyCode();
        if(key.getModifiers().isCommandDown() && (code=='Z'||code=='z')){
            if(key.getModifiers().isShiftDown())studio.redo();else studio.undo();
            return true;
        }
        if(code==KeyPress::spaceKey){studio.togglePlayback();return true;}
        if(code>='1'&&code<='6'){select(code-'1');return true;}
        if(code==KeyPress::leftKey||code==KeyPress::rightKey||code==KeyPress::upKey||code==KeyPress::downKey){
            edit([&](EqSettings& settings){
                auto& b=settings.bands[selected];
                if(code==KeyPress::leftKey||code==KeyPress::rightKey)
                    b.hz=jlimit(20.f,20000.f,b.hz*(code==KeyPress::leftKey?.98f:1.0204082f));
                else {
                    const float step=(code==KeyPress::upKey?1.f:-1.f)*(key.getModifiers().isShiftDown()?.1f:.5f);
                    if(hasGain(b.type))b.gain=jlimit(-18.f,18.f,b.gain+step);
                    else b.q=jlimit(.25f,12.f,b.q+step*.2f);
                }
            });
            return true;
        }
        return false;
    }
private:
    Studio& studio;
    const bool master;
    EqSpectrum& monitor;
    LiveSpectrum analyzer;
    TextButton bypass{"Bypass"},spectrum{"Spectrum"},reset{ko("초기화")},enabled{"On"};
    ComboBox shape;
    Slider hz,gain,q;
    Rectangle<float> plot;
    std::array<Rectangle<int>,6> tabs;
    int selected=2,hover=-1,monitorIndex=-1;
    EqBand down;
    bool dragging=false,gesture=false,checkpointed=false;
    String targetId;
    double wheelUntil=0;
    uint64_t lastRevision=0;
    bool previousInactive=false;
    EqSettings* current() const {
        if(master)return &studio.project.masterEq;
        if(auto* t=studio.mixerTrack())return &t->parametricEq;
        return nullptr;
    }
    String identity() const {
        if(master)return "Master";
        if(auto* t=studio.mixerTrack())return t->id;
        return {};
    }
    void beginGesture(){gesture=true;checkpointed=false;targetId=identity();lastRevision=studio.revision();}
    void endGesture(){dragging=gesture=checkpointed=false;wheelUntil=0;}
    void select(int index){selected=index;sync();repaint();}
    void toggleBand(){edit([&](EqSettings& s){auto& b=s.bands[selected];b.enabled=!b.enabled;});}
    template<typename F> void edit(F fn){
        auto* target=current();
        if(!target||studio.busy())return;
        if(gesture&&(targetId!=identity()||lastRevision!=studio.revision())){endGesture();sync();return;}
        EqSettings updated=*target;
        fn(updated);
        if(updated==*target)return;
        if(!gesture||!checkpointed)studio.checkpoint();
        checkpointed=gesture;
        *target=updated;
        studio.mixerChanged();
        lastRevision=studio.revision();
        sync();
        repaint();
    }
    void configure(Slider& slider,const String& title,double lo,double hi,double step,double mid) {
        slider.setName(title);
        slider.setSliderStyle(Slider::LinearHorizontal);
        slider.setTextBoxStyle(Slider::TextBoxBelow,false,98,22);
        slider.setRange(lo,hi,step);
        if(mid>lo&&mid<hi)slider.setSkewFactorFromMidPoint(mid);
        slider.setScrollWheelEnabled(false);
        slider.onDragStart=[this]{endGesture();beginGesture();};
        slider.onDragEnd=[this]{endGesture();};
        slider.onValueChange=[this,&slider]{
            if(wheelUntil)endGesture();
            edit([&](EqSettings& e){
                auto& band=e.bands[selected];
                const auto value=(float)slider.getValue();
                if(&slider==&hz)band.hz=value;
                if(&slider==&gain)band.gain=value;
                if(&slider==&q)band.q=value;
            });
        };
        addAndMakeVisible(slider);
    }
    void sync(){
        auto* state=current();
        for(auto* button:{&bypass,&reset,&enabled})button->setEnabled(state!=nullptr);
        shape.setEnabled(state!=nullptr);
        hz.setEnabled(state!=nullptr);
        q.setEnabled(state!=nullptr);
        gain.setEnabled(state&&hasGain(state->bands[selected].type));
        targetId=identity();
        lastRevision=studio.revision();
        if(!state)return;
        const EqBand& b=state->bands[selected];
        enabled.setToggleState(b.enabled,dontSendNotification);
        enabled.setButtonText(b.enabled?"On":"Off");
        bypass.setToggleState(state->bypass,dontSendNotification);
        shape.setSelectedItemIndex(b.type,dontSendNotification);
        auto set=[](Slider& slider,double value){
            if(!slider.isMouseButtonDown()&&!slider.hasKeyboardFocus(true))
                slider.setValue(value,dontSendNotification);
        };
        set(hz,b.hz);set(gain,b.gain);set(q,b.q);
    }
    void timerCallback() override {
        if(const double rate=monitor.rate();rate>=1000 && analyzer.rate!=rate) {
            analyzer.clear();
            analyzer.rate=rate;
            repaint();
        }
        if(wheelUntil && Time::getMillisecondCounterHiRes()>=wheelUntil)endGesture();
        auto* t=studio.mixerTrack();
        const bool inactive=master?studio.project.listenReference:(!t||t->fxBypass);
        const int index=(isShowing()&&spectrum.getToggleState()&&!inactive&&!studio.busy())?
            (master?0:studio.mixerRow()):-1;
        const bool changed=targetId!=identity();
        if(changed||index!=monitorIndex){
            monitor.source.store(-1);
            monitor.discard();
            analyzer.clear();
            monitorIndex=index;
            monitor.source.store(index);
            repaint();
        }
        if(changed||studio.revision()!=lastRevision||inactive!=previousInactive){
            endGesture();
            previousInactive=inactive;
            sync();repaint();
        }
        if(index>=0&&analyzer.update(monitor))repaint(plot.toNearestInt().expanded(12));
    }
    static void text(Graphics& g,Rectangle<int> bounds,const String& value,Colour colour,int height,
                     Justification where=Justification::centred,bool bold=false) {
        g.setColour(colour);
        g.setFont(FontOptions((float)height,bold?Font::bold:Font::plain));
        g.drawText(value,bounds,where,true);
    }
    float topHz() const {return (float)jmin(20000.,analyzer.rate*.49);}
    float toX(float freq) const {
        return plot.getX()+plot.getWidth()*std::log(jlimit(20.f,topHz(),freq)/20.f)/std::log(topHz()/20.f);
    }
    float toHz(float x) const {
        return 20.f*std::pow(topHz()/20.f,jlimit(0.f,1.f,(x-plot.getX())/plot.getWidth()));
    }
    float toY(float amount) const {return plot.getCentreY()-amount*plot.getHeight()/36.f;}
    Point<float> position(const EqBand& b) const {return {toX(b.hz),toY(hasGain(b.type)?b.gain:0)};}
    int hit(Point<float> point) const {
        const auto* settings=current();
        if(!settings)return -1;
        float best=14.f;
        int chosen=-1;
        for(int i=0;i<6;++i){
            auto dist=point.getDistanceFrom(position(settings->bands[i]));
            if(dist<best||(dist==best && i==selected)){best=dist;chosen=i;}
        }
        return chosen;
    }
    void drawGrid(Graphics& g) {
        for(int j=-18;j<=18;j+=6){
            int y=roundToInt(toY((float)j));
            g.setColour(j==0?muted.withAlpha(.5f):line.withAlpha(.7f));
            g.drawHorizontalLine(y,plot.getX(),plot.getRight());
            text(g,{13,y-8,36,16},(j>0?"+":String())+String(j),j==0?ink:muted,12);
        }
        for(int freq:{20,30,40,50,60,80,100,150,200,300,400,500,600,800,1000,1500,
                       2000,3000,4000,5000,6000,8000,10000,15000,20000}){
            if(freq>topHz())continue;
            int x=roundToInt(toX((float)freq));
            const bool label=(freq==20||freq==50||freq==100||freq==200||freq==500||freq==1000
                              ||freq==2000||freq==5000||freq==10000||freq==20000);
            g.setColour(line.withAlpha(label?.8f:.33f));
            g.drawVerticalLine(x,plot.getY(),plot.getBottom());
            if(label)text(g,{x-21,(int)plot.getBottom()+8,42,18},
                          freq>=1000?String(freq/1000)+"k":String(freq),ink.withAlpha(.82f),13);
        }
        if(spectrum.getToggleState())for(int db=0;db<=90;db+=15){
            int y=roundToInt(plot.getY()+db*plot.getHeight()/90.f);
            text(g,{roundToInt(plot.getRight()+4),y-8,36,16},String(-db),trackColour(2),12);
        }
    }
    void drawSpectrum(Graphics& g) {
        Path trace;
        for(int i=0;i<LiveSpectrum::bins;++i){
            float x=plot.getX()+plot.getWidth()*i/(LiveSpectrum::bins-1);
            float y=plot.getY()-jlimit(-90.f,0.f,analyzer.db[(size_t)i])*plot.getHeight()/90.f;
            if(i==0)trace.startNewSubPath(x,y);else trace.lineTo(x,y);
        }
        g.setColour(trackColour(2).withAlpha(.85f));
        g.strokePath(trace,PathStrokeType(1.2f));
        trace.lineTo(plot.getBottomRight());trace.lineTo(plot.getBottomLeft());trace.closeSubPath();
        g.setGradientFill(ColourGradient(trackColour(2).withAlpha(.42f),0,plot.getY(),
                                         trackColour(2).withAlpha(.06f),0,plot.getBottom(),false));
        g.fillPath(trace);
    }
    void drawResponse(Graphics& g,const EqSettings& settings,bool bypassed) {
        Path sum,single;
        std::array<Coeff,6> filters;
        for(int i=0;i<6;++i)filters[i]=design(settings.bands[i],analyzer.rate);
        const auto colour=bandInk(selected);
        const int width=roundToInt(plot.getWidth());
        for(int px=0;px<=width;++px){
            const float x=plot.getX()+px;
            const double omega=MathConstants<double>::twoPi*toHz(x)/analyzer.rate;
            auto c=std::cos(omega),s=std::sin(omega);
            float total=0,picked=0;
            for(int i=0;i<6;++i)if(active(settings.bands[i])){
                float v=(float)response(filters[i],c,s);
                total+=v;
                if(i==selected)picked=v;
            }
            if(px==0){sum.startNewSubPath(x,toY(total));single.startNewSubPath(x,toY(picked));}
            else {sum.lineTo(x,toY(total));single.lineTo(x,toY(picked));}
        }
        single.lineTo(plot.getRight(),toY(0));single.lineTo(plot.getX(),toY(0));single.closeSubPath();
        g.setColour(colour.withAlpha(bypassed?.055f:.21f));g.fillPath(single);
        g.setColour(bypassed?ink.withAlpha(.36f):accent);g.strokePath(sum,PathStrokeType(2.f));
    }
    void drawNode(Graphics& g,const EqSettings& settings,int index){
        const auto& band=settings.bands[index];
        auto p=position(band);
        const bool picked=selected==index;
        auto bounds=Rectangle<float>(20,20).withCentre(p);
        const auto colour=bandInk(index);
        if(picked||hover==index){
            g.setColour(picked?ink:colour);
            g.drawEllipse(bounds.expanded(2.5f),1.5f);
        }
        g.setColour(band.enabled?colour:bg);g.fillEllipse(bounds);
        g.setColour(colour);g.drawEllipse(bounds,1.2f);
        text(g,bounds.toNearestInt(),String(index+1),band.enabled?bg:colour,13,Justification::centred,true);
    }
};
}

std::unique_ptr<Component> createEqPanel(Studio& studio,bool master) {
    return std::make_unique<EqPanel>(studio,master);
}

bool verifyEq09() {
    // Isolated test impulses only. The transfer estimate includes the entire
    // impulse response and is independent of the graph drawing code.
    constexpr int n=8192;
    AudioBuffer<float> block(2,n);
    EqSettings settings;
    auto& band=settings.bands[2];
    band.hz=1500;
    band.gain=9;
    band.q=.8f;
    ParametricEq eq;
    auto impulse=[&](int type,double frequency){
        band.type=type;
        block.clear();block.setSample(0,0,1);
        eq.reset();eq.process(block,settings,48000);
        double re=0,im=0;
        for(int i=0;i<n;++i){
            const float y=block.getSample(0,i);
            const double a=frequency*MathConstants<double>::twoPi*i/48000.;
            re+=y*std::cos(a);im+=y*std::sin(a);
        }
        return Decibels::gainToDecibels(std::hypot(re,im));
    };
    if(std::abs(impulse(EqBand::Bell,1500)-9.)>.01 || block.getMagnitude(1,0,n)!=0 ||
       std::abs(impulse(EqBand::LowShelf,0)-9.)>.01 ||
       std::abs(impulse(EqBand::HighShelf,24000)-9.)>.01 ||
       impulse(EqBand::LowCut,40)>-45. || impulse(EqBand::HighCut,16000)>-35. ||
       impulse(EqBand::Notch,1500)>-75.)return false;
    band.enabled=false;
    if(std::abs(impulse(EqBand::Bell,1500))>.0001)return false;
    band.enabled=true;
    settings.bypass=true;
    if(std::abs(impulse(EqBand::Bell,1500))>.0001)return false;
    settings.bypass=false;
    // Changing parameters at a fixed sample index must be block-size independent.
    auto render=[&](int chunk){
        eq.reset();
        block.clear();
        block.setSample(0,0,1);block.setSample(1,2060,.5f);
        for(int i=0;i<n;){
            band.hz=i<2048?20.f:20000.f;
            band.q=12;
            const int count=jmin(chunk,(i<2048?2048:n)-i);
            AudioBuffer<float> part(block.getArrayOfWritePointers(),2,i,count);
            eq.process(part,settings,32000);
            i+=count;
        }
    };
    render(8192);
    AudioBuffer<float> baseline;baseline.makeCopyOf(block);
    render(47);
    for(int ch=0;ch<2;++ch)for(int i=0;i<n;++i){
        auto sample=block.getSample(ch,i);
        if(!std::isfinite(sample)||std::abs(sample-baseline.getSample(ch,i))>1.e-6)return false;
    }
    Project p;
    p.tracks.emplace_back();
    const auto stamp=freezeSignature(p,p.tracks.front());
    p.tracks.front().parametricEq=settings;
    p.masterEq.bands[1]={EqBand::LowCut,45,0,.707f};
    if(stamp!=freezeSignature(p,p.tracks.front()))return false;
    auto encoded=encode(p);
    Project restored;
    if(decode(encoded,restored).failed() || restored.tracks.empty() ||
       restored.tracks.front().parametricEq!=settings || restored.masterEq!=p.masterEq)return false;
    encoded.getDynamicObject()->setProperty("masterEq",42);
    if(decode(encoded,restored).wasOk())return false;
    auto tap=std::make_unique<EqSpectrum>();
    std::array<float,EqSpectrum::size> left{},right{};
    double sr=0;
    tap->source=2;
    tap->push(block,1,32000);
    if(tap->consume(left.data(),right.data(),sr))return false;
    block.setSample(1,n-1,.625f);
    tap->push(block,2,32000);
    if(tap->consume(left.data(),right.data(),sr)!=EqSpectrum::size || sr!=32000 || right.back()!=.625f)return false;
    auto analyzer=std::make_unique<LiveSpectrum>();
    block.setSample(0,n-2048,1);
    block.setSample(1,n-2048,-1);
    tap->push(block,2,48000);
    if(!analyzer->update(*tap) || *std::max_element(analyzer->db.begin(),analyzer->db.end())<=-85)
        return false;

    // Test the actual mixer path, including the pre-fader freeze and stem taps.
    auto engine=std::make_unique<AudioEngine>();
    engine->prepare(48000,512);
    Project graph;
    graph.loop=false;graph.panLaw=0;graph.protectOutput=false;
    auto& track=graph.tracks.emplace_back();
    track.instrument="audio";track.gain=1;track.space=0;
    auto signal=std::make_shared<AudioAsset>();
    signal->samples.setSize(1,n);
    signal->samples.clear();signal->samples.setSample(0,0,.125f);
    AudioClip clip;
    clip.file=File::getSpecialLocation(File::tempDirectory).getChildFile(Uuid().toString()+".wav").getFullPathName();
    clip.duration=signal->duration();clip.fadeIn=clip.fadeOut=0;
    engine->assets[clip.file]=signal;
    track.audioClips.push_back(clip);
    if(engine->setProject(graph,true).isNotEmpty())return false;
    auto mixed=[&](float expected){
        engine->updateMixer(graph);
        engine->seek(0);engine->setPlaying(true);
        engine->process(block,3,4096);
        for(int ch=0;ch<2;++ch){
            double area=0;
            for(int i=3;i<4099;++i)area+=block.getSample(ch,i);
            if(!std::isfinite(area)||std::abs(area-expected)>.0001)return false;
        }
        return true;
    };
    if(!mixed(.125f))return false;
    track.parametricEq.bands.front()={EqBand::LowShelf,1200,6.0206f,.707f};
    if(!mixed(.25f))return false;
    graph.masterEq=track.parametricEq;
    if(!mixed(.5f))return false;
    engine->setStemOutput(0);
    if(!mixed(.25f))return false;
    engine->setStemOutput(-1);
    track.fxBypass=true;
    if(!mixed(.25f))return false;
    track.fxBypass=false;
    engine->preFader=true;
    return mixed(.125f);
}
}
#include "OutputAnalysis.inc"
