#include "LoudnessTarget23.h"
#include "EditorStyle21.h"
// Shared spectrum engine with the Parametric EQ. All visual analysis runs on the UI timer.
namespace hw {
namespace {
struct StereoFrame {
    float mid=-100,side=-100,correlation=0,loss=0,peak=-100;
    bool active=false,paired=false;
    void measure(const float* l,const float* r,int n){
        double ll=0,rr=0,lr=0;
        float mx=0;
        for(int i=0;i<n;++i){
            const double x=l[i],y=r[i];
            if(!std::isfinite(x)||!std::isfinite(y))continue;
            ll+=x*x;rr+=y*y;lr+=x*y;
            mx=jmax(mx,std::abs(l[i]),std::abs(r[i]));
        }
        auto db=[](double sq){return Decibels::gainToDecibels((float)std::sqrt(jmax(0.,sq)),-100.f);};
        const auto sum=ll+rr;
        active=sum>n*1.e-10;paired=active&&ll*rr>1.e-20;
        correlation=paired?jlimit(-1.f,1.f,(float)(lr/std::sqrt(ll*rr))):0;
        loss=active?db((sum+2*lr)/(2*sum)):0;
        mid=db((sum+2*lr)/(4*n));side=db((sum-2*lr)/(4*n));
        peak=Decibels::gainToDecibels(mx,-100.f);
    }
};
class OutputAnalysis final:public Component,private Timer{
    Studio& studio;
    EqSpectrum& tap;
    LiveSpectrum spectrum;
    StereoFrame frame;
    TextButton hold{"Hold"},peakHold{"Peak Hold"},reset{ko("초기화")};
    std::array<float,LiveSpectrum::bins> peaks;
    float peakDb=-100;
    uint32_t generation=0;
    int unavailable=0;
    Point<float> probe{-1,-1};
    Rectangle<int> plot,scope;
    TextButton timing{ko("음량")},applyGain{ko("Master 조절")};
    Slider goal,ceiling;
    struct Point23{float m,s;};
    std::array<Point23,300> levels{};
    int written=0,next=0;
    uint64_t frames=0;
    String message;
    bool loudPage()const{return timing.getToggleState();}
    void selectPage(){
        for(auto* c:{(Component*)&applyGain,(Component*)&goal,(Component*)&ceiling})c->setVisible(loudPage());
        peakHold.setVisible(!loudPage());hold.setVisible(!loudPage());
        reset.setButtonText(loudPage()?ko("재측정"):ko("초기화"));
        reset.setTooltip(loudPage()?ko("미터를 초기화하고 다음 재생부터 다시 측정합니다."):ko("스펙트럼과 피크 초기화"));
        if(loudPage()){hold.setToggleState(false,dontSendNotification);measure();}
        repaint();
    }
    loudness23::Suggestion suggestion()const{
        auto& meter=studio.audio.loudness;
        return loudness23::target(studio.project.master.gain,meter.integrated.load(),meter.truePeak.load(),
                                  (float)goal.getValue(),(float)ceiling.getValue());
    }
    String condition()const{
        if(studio.busy()||studio.audio.isRecording()||studio.audio.midiRecording()||studio.audio.isPlaying())
            return ko("재생과 녹음을 멈춘 후 적용하세요.");
        if(studio.project.listenReference)return ko("Reference 듣기를 끈 후 다시 측정하세요.");
        if(loudness23::automated(studio.project.master))return ko("Master Level 자동화가 켜져 있습니다.");
        if(studio.project.master.gain<=0)return ko("Master 페이더를 올린 후 다시 측정하세요.");
        auto delta=suggestion();
        if(!delta.valid)return ko("Master 출력을 재생해 음량을 측정하세요.");
        if(std::abs(delta.change)<.01f)return ko("추가 조절이 필요 없습니다.");
        return {};
    }
    void clearMeter(){
        if(studio.busy())return;
        studio.audio.resetMeters();written=next=0;frames=0;message.clear();measure();repaint();
    }
    void adjust(){
        if(condition().isNotEmpty())return;
        auto delta=suggestion();
        if(!delta.valid||std::abs(delta.change)<.01f)return;
        studio.checkpoint();studio.project.master.gain=delta.gain;studio.mixerChanged();clearMeter();
        message=ko("Master ")+(delta.change>0?"+":"")+String(delta.change,2)+ko(" dB 적용됨 · 다시 재생해 확인하세요.");
    }
    void measure(){
        auto& meter=studio.audio.loudness;
        auto captured=meter.measuredFrames.load();
        if(captured<frames){written=next=0;message.clear();}
        bool changed=captured!=frames;
        if(changed&&captured){
            levels[next]={meter.momentary.load(),meter.shortTerm.load()};
            next=(next+1)%(int)levels.size();
            written=jmin(written+1,(int)levels.size());message.clear();
        }
        frames=captured;
        if(loudPage()){
            bool enabled=condition().isEmpty();
            if(enabled!=applyGain.isEnabled())changed=true;
            applyGain.setEnabled(enabled);reset.setEnabled(!studio.busy());
            if(changed)repaint();
        }
    }
    void drawLevels(Graphics& g){
        auto& m=studio.audio.loudness;
        int w=getWidth(),h=getHeight();
        auto meter=[&](int i,String title,float value,String unit,Colour color){
            const int width=(w-32)/5,x=18+i*width;
            text(g,{x,63,width-5,20},title,keyWhite,13);
            text(g,{x,88,width-5,26},std::isfinite(value)?String(value,1)+" "+unit:String("--"),color,15,Justification::centredLeft,true);
        };
        meter(0,"M   400 ms",m.momentary.load(),"LUFS",accent);
        meter(1,"S   3 s",m.shortTerm.load(),"LUFS",warning);
        meter(2,"Integrated",m.integrated.load(),"LUFS",ink);
        meter(3,"LRA",m.rangeLu.load(),"LU",ink);
        const auto peak=m.truePeak.load();
        const float db=peak>0?Decibels::gainToDecibels(peak):-INFINITY;
        meter(4,"True Peak",db,"dBTP",db>ceiling.getValue()?warning:ink);
        auto rect=Rectangle<int>(58,133,w-81,h-296);
        g.setColour(keyBlack);g.fillRect(rect);
        auto y=[&](float value){return rect.getY()+rect.getHeight()*jlimit(0.f,1.f,-value/48.f);};
        for(int i=0;i<=48;i+=12){
            int r=roundToInt(y(-float(i)));g.setColour(line);
            g.drawHorizontalLine(r,(float)rect.getX(),(float)rect.getRight());
            text(g,{12,r-10,36,20},String(-i),muted,12,Justification::centredRight);
        }
        const float targetY=y((float)goal.getValue());
        g.setColour(ink.withAlpha(.5f));
        for(int i=rect.getX();i<rect.getRight()-5;i+=10)g.drawHorizontalLine(roundToInt(targetY),(float)i,i+5.f);
        for(int k=0;k<2;++k){
            Path path;
            for(int i=written;i>0;--i){
                auto p=levels[(next+(int)levels.size()-i)%levels.size()];
                float x=rect.getRight()-1-(i-1)*(rect.getWidth()-1)/float(levels.size()-1);
                auto r=y(k?p.s:p.m);
                if(i==written)path.startNewSubPath(x,r);else path.lineTo(x,r);
            }
            g.setColour(k?warning:accent);g.strokePath(path,PathStrokeType(k?1.9f:1.25f));
        }
        int b=rect.getBottom()+7;
        text(g,{58,b,285,22},ko("최근 측정  ·  점선은 목표 LUFS"),muted,13);
        text(g,{w-260,b,237,22},ko("측정 시간  ")+String(double(frames)/jmax(1,m.rateHz.load()),1)+" s",muted,13,Justification::centredRight);
        text(g,{18,h-121,60,29},ko("목표"),keyWhite);
        text(g,{w/2+8,h-121,74,29},ko("TP 상한"),keyWhite);
        auto delta=suggestion();
        String info=condition();
        if(message.isNotEmpty())info=message;
        if(info.isEmpty())info=ko("Master 예상 조절량   ")+(delta.change>0?"+":"")+String(delta.change,2)+" dB"+
            (delta.byPeak?ko("    ·    TP 상한 우선"):delta.byFader?ko("    ·    페이더 최대치"):String());
        text(g,{18,h-78,w-188,27},info,accent);
        text(g,{18,h-49,w-188,26},ko("전체 믹스를 측정하세요. 적용 후 실제 LUFS와 True Peak를 다시 확인하세요."),muted,13);
    }
    void timerCallback()override{
        measure();
        if(loudPage()){tap.discard();return;}
        if(hold.getToggleState())return;
        update();
    }
    void update(){
        const double rate=tap.rate();
        if(rate!=spectrum.rate){spectrum.clear();peaks.fill(-90);}
        spectrum.update(tap);
        frame.measure(spectrum.samples(0).data(),spectrum.samples(1).data(),LiveSpectrum::count);
        for(size_t i=0;i<peaks.size();++i)peaks[i]=jmax(peaks[i],spectrum.db[i]);
        peakDb=jmax(peakDb,frame.peak);
        if(frame.active||unavailable<48)repaint();
        unavailable=jmin(48,unavailable+1);
        if(frame.active)unavailable=0;
    }
    void text(Graphics& g,Rectangle<int> area,String name,Colour colour,int size=14,int justify=Justification::centredLeft,bool bold=false){
        g.setColour(colour);g.setFont(FontOptions((float)size,bold?Font::bold:Font::plain));
        g.drawText(name,area,justify,true);
    }
    void drawSpectrum(Graphics& g){
        float width=(float)plot.getWidth(),height=(float)plot.getHeight();
        const float top=(float)plot.getY(),left=(float)plot.getX();
        auto y=[&](float db){return top+height*jlimit(0.f,1.f,-db/90.f);};
        const auto ceiling=jmin(20000.,spectrum.rate*.49);
        auto x=[&](float hz){return left+width*(float)(std::log(hz/20.)/std::log(ceiling/20.));};
        for(int i=0;i<=90;i+=15){
            int pos=roundToInt(y((float)-i));g.setColour(line);g.drawHorizontalLine(pos,left,left+width);
            text(g,{plot.getX()-39,pos-10,32,20},String(-i),keyWhite,12,Justification::centredRight);
        }
        int previous=-100;
        for(int hz:{20,50,100,200,500,1000,2000,5000,10000,20000}){
            if(hz>ceiling)break;
            int px=roundToInt(x((float)hz));g.setColour(line);g.drawVerticalLine(px,top,top+height);
            if(px-previous>=30){
                text(g,{px-21,plot.getBottom()+4,42,20},hz>=1000?String(hz/1000)+"k":String(hz),keyWhite,12,Justification::centred);
                previous=px;
            }
        }
        Path current,history;
        for(int i=0;i<LiveSpectrum::bins;++i){
            float px=left+i*width/(LiveSpectrum::bins-1);
            if(i){current.lineTo(px,y(spectrum.db[i]));history.lineTo(px,y(peaks[i]));}
            else{current.startNewSubPath(px,y(spectrum.db[i]));history.startNewSubPath(px,y(peaks[i]));}
        }
        if(peakHold.getToggleState()){g.setColour(warning.withAlpha(.87f));g.strokePath(history,PathStrokeType(1.15f));}
        g.setColour(accent);g.strokePath(current,PathStrokeType(1.7f));
        current.lineTo(left+width,top+height);current.lineTo(left,top+height);current.closeSubPath();
        g.setColour(accent.withAlpha(.12f));g.fillPath(current);
        if(plot.toFloat().contains(probe)){
            const auto f=(probe.x-left)/width;
            const auto db=spectrum.db[(size_t)roundToInt(f*(LiveSpectrum::bins-1))];
            g.setColour(ink);g.drawVerticalLine((int)probe.x,top,top+height);
            String info=frequencyText((float)(20.*std::pow(ceiling/20.,f)))+"    "+String(db,1)+" dB";
            text(g,{plot.getRight()-196,plot.getY()-34,196,23},info,warning,13,Justification::centredRight);
        }
    }
    void drawScope(Graphics& g){
        const auto centre=scope.toFloat().getCentre();const auto radius=jmin(scope.getWidth(),scope.getHeight())*.45f;
        float x=centre.x,y=centre.y;
        g.setColour(line);
        for(auto r:{radius*.5f,radius})g.drawEllipse(x-r,y-r,2*r,2*r,1);
        g.drawLine(x,y-radius,x,y+radius);g.drawLine(x-radius,y,x+radius,y);
        for(float sign:{1.f,-1.f})g.drawLine(x-radius*.7f,y+sign*radius*.7f,x+radius*.7f,y-sign*radius*.7f);
        text(g,{scope.getX()+3,scope.getY(),25,21},"L",muted);
        text(g,{scope.getRight()-16,scope.getY(),16,21},"R",muted);
        text(g,{scope.getCentreX()-20,scope.getY()-8,40,20},"M",ink,12,Justification::centred);
        if(!frame.active)return;
        const auto scale=radius*.48f/jmax(.02f,Decibels::decibelsToGain(frame.peak));
        const auto& l=spectrum.samples(0);const auto& r=spectrum.samples(1);
        g.setColour(frame.correlation<0?warning.withAlpha(.52f):accent.withAlpha(.5f));
        for(int i=0;i<LiveSpectrum::count;i+=2){
            if(!std::isfinite(l[i])||!std::isfinite(r[i]))continue;
            g.fillRect(x+(r[i]-l[i])*scale,y-(l[i]+r[i])*scale,1.55f,1.55f);
        }
    }
public:
    explicit OutputAnalysis(Studio& s):studio(s),tap(s.audio.outputScope()){
        generation=++tap.generation;
        timing.setComponentID("loudnessPage23");applyGain.setComponentID("loudnessGain23");
        reset.setComponentID("meterReset23");
        addAndMakeVisible(timing);timing.setClickingTogglesState(true);timing.setWantsKeyboardFocus(false);
        timing.onClick=[this]{selectPage();};
        addChildComponent(applyGain);applyGain.onClick=[this]{adjust();};
        applyGain.setTooltip(ko("통합 음량과 True Peak를 기준으로 Master 페이더를 한 번 조절합니다."));
        for(auto* slider:{&goal,&ceiling}){
            const bool isGoal=slider==&goal;
            addChildComponent(slider);editor21::style(*slider);
            slider->setTitle(isGoal?ko("목표 음량"):ko("True Peak 상한"));
            slider->setComponentID(isGoal?"meterGoal23":"meterCeiling23");
            slider->setSliderStyle(Slider::LinearHorizontal);slider->setTextBoxStyle(Slider::TextBoxRight,false,100,25);
            slider->setRange(isGoal?-36.:-12.,isGoal?-5.:0.,.1);slider->setValue(isGoal?-14.:-1.,dontSendNotification);
            slider->setDoubleClickReturnValue(true,isGoal?-14.:-1.);slider->setScrollWheelEnabled(false);
            slider->setTextValueSuffix(isGoal?" LUFS":" dBTP");slider->onValueChange=[this]{message.clear();measure();repaint();};
        }
        for(auto* b:{&hold,&peakHold,&reset}){addAndMakeVisible(b);b->setWantsKeyboardFocus(false);}
        hold.setClickingTogglesState(true);peakHold.setClickingTogglesState(true);
        hold.onClick=[this]{tap.discard();repaint();};
        peakHold.onClick=[this]{repaint();};
        reset.onClick=[this]{if(loudPage()){clearMeter();return;}tap.discard();peaks.fill(-90);peakDb=-100;spectrum.clear();frame={};repaint();};
        setSize(892,514);peaks.fill(-90);tap.discard();tap.source=0;setWantsKeyboardFocus(true);
        startTimerHz(30);
    }
    ~OutputAnalysis()override{stopTimer();if(tap.generation==generation)tap.source=-1;}
    bool keyPressed(const KeyPress& k)override{
        if(k==KeyPress::spaceKey){studio.togglePlayback();return true;}return false;
    }
    void mouseMove(const MouseEvent& e)override{probe=e.position;repaint();}
    void mouseExit(const MouseEvent&)override{probe={-1,-1};repaint();}
    void resized()override{
        int w=getWidth(),h=getHeight(),side=jlimit(238,460,w/3);
        timing.setBounds(w-376,14,74,29);
        applyGain.setBounds(w-156,h-72,134,36);goal.setBounds(76,h-121,w/2-98,29);
        ceiling.setBounds(w/2+80,h-121,w/2-100,29);
        reset.setBounds(w-100,14,82,29);peakHold.setBounds(w-217,14,110,29);hold.setBounds(w-294,14,70,29);
        plot={59,104,w-side-103,h-233};scope={w-side+2,103,side-34,h-251};
    }
    void paint(Graphics& g)override{
        g.fillAll(bg);const int w=getWidth(),h=getHeight();
        text(g,{18,10,119,36},ko("출력 분석"),ink,18,Justification::centredLeft,true);
        if(loudPage()){text(g,{134,11,w-526,35},ko("Master   ·   LUFS"),muted);drawLevels(g);return;}
        text(g,{134,11,w-526,35},String(spectrum.rate/1000.,1)+ko(" kHz   ·   Master"),muted);
        auto area=[&](int x,int width,String title){
            g.setColour(panel.darker(.22f));g.fillRoundedRectangle((float)x,58.f,(float)width,h-151.f,5);
            text(g,{x+15,64,width-30,26},title,accent,15,Justification::centredLeft,true);
        };
        area(14,plot.getRight()+12,"Spectrum");area(scope.getX()-15,w-scope.getX(),"Stereo Image");
        drawSpectrum(g);drawScope(g);
        const int x=scope.getX(),y=h-126,bar=scope.getWidth();
        g.setColour(line);g.fillRoundedRectangle((float)x,(float)y,(float)bar,5,2);
        if(frame.paired){
            float cursor=x+bar*(frame.correlation+1)*.5f;
            g.setColour(frame.correlation<0?warning:accent);g.fillRect(cursor-2,y-4.f,4.f,13.f);
        }
        text(g,{x,y+6,bar,20},"-1",keyWhite,12);
        text(g,{x,y+6,bar,20},frame.paired?String(frame.correlation,2):"--",ink,14,Justification::centred);
        text(g,{x,y+6,bar,20},"+1",keyWhite,12,Justification::centredRight);
        const int span=(w-32)/5;
        auto field=[&](int index,String title,String value,Colour c){
            const int pos=18+span*index;
            text(g,{pos,h-81,span-6,24},title,keyWhite,13);
            text(g,{pos,h-55,span-6,30},value,c,16,Justification::centredLeft,true);
        };
        auto db=[](float v){return v<=-99.99f?String("--"):String(v,1)+" dB";};
        field(0,"Peak   dBFS",peakDb<=-99.99f?String("--"):String(peakDb,1),peakDb>0?warning:ink);
        field(1,"Mid   RMS",db(frame.mid),ink);
        field(2,"Side   RMS",db(frame.side),ink);
        field(3,ko("Mono 합산 변화"),frame.loss<=-99.9?ko("상쇄"):frame.active?db(frame.loss):String("--"),frame.loss< -6?warning:accent);
        const float integrated=studio.audio.loudness.integrated.load();
        field(4,"Integrated",std::isfinite(integrated)?String(integrated,1)+" LUFS":String("--"),ink);
    }
};
}
Component* makeAnalysis(Studio& s){return new OutputAnalysis(s);}
bool verifyMixTools12(){
    std::array<float,8> a{1,-1,1,-1,1,-1,1,-1},b=a;
    StereoFrame test;
    test.measure(a.data(),b.data(),8);
    if(test.correlation!=1||test.loss!=0||test.side!=-100)return false;
    for(auto& f:b)f=-f;
    test.measure(a.data(),b.data(),8);
    if(test.correlation!=-1||test.loss!=-100||test.mid!=-100)return false;
    b.fill(0);test.measure(a.data(),b.data(),8);
    if(test.paired||std::abs(test.loss+3.0103f)>.001f)return false;
    a.fill(0);test.measure(a.data(),b.data(),8);
    if(test.active||test.paired)return false;
    auto tap=std::make_unique<EqSpectrum>();
    auto spectrum=std::make_unique<LiveSpectrum>();
    AudioBuffer<float> impulse(2,4096);impulse.clear();
    impulse.setSample(0,2048,1.f);impulse.setSample(1,2048,-1.f);
    tap->source=0;tap->push(impulse,0,48000);
    return spectrum->update(*tap)&&*std::max_element(spectrum->db.begin(),spectrum->db.end())>-90;
}
}
