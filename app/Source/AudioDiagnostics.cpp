#include "AudioDiagnostics.h"
#include "Studio.h"
#include <cmath>
#include <limits>

namespace hw {
namespace {
using namespace juce;
using namespace studio_ui;
String ko(const char* text) {return String::fromUTF8(text);}
const String unavailable = "--";
constexpr int period = 200;
constexpr double historyMs = 30000.0;

struct Device {
    String type, input, output;
    int ins=0, outs=0, block=0, inputLatency=-1, outputLatency=-1;
    double rate=0;
    bool open=false, active=false;

    bool operator==(const Device&) const = default;
    String status() const {
        if(!open)return ko("장치 연결 안 됨");
        return active?ko("연결됨"):ko("장치 중지됨");
    }
    String hz() const {return rate>0?String(rate,rate==std::floor(rate)?0:1)+" Hz":unavailable;}
    String duration(int frames) const {
        return frames>=0&&rate>0?String(1000.*frames/rate,2)+" ms":unavailable;
    }
    String latency(bool in) const {
        if((in?ins:outs)==0)return unavailable;
        return duration(in?inputLatency:outputLatency);
    }
    String buffer() const {
        if(block<=0)return unavailable;
        return String(block)+" smp"+(rate>0?"   "+duration(block):String());
    }
    String channels(bool in) const {
        return open?String(in?ins:outs)+" ch":unavailable;
    }
    // Only fixed backend labels are shared. Endpoint names stay on screen.
    String driver() const {
        if(!open)return unavailable;
        if(type=="Windows Audio")return "WASAPI";
        if(type=="Windows Audio (Low Latency Mode)")return "WASAPI Low Latency";
        if(type=="Windows Audio (Exclusive Mode)")return "WASAPI Exclusive";
        if(type=="ASIO" || type=="DirectSound" || type=="CoreAudio")return type;
        return unavailable;
    }
};

// Read endpoint and latency properties on the message thread only. Never keep
// a device pointer across timer ticks or install another audio callback.
Device deviceInfo(AudioDeviceManager& manager) {
    Device d;
    auto* current=manager.getCurrentAudioDevice();
    if(!current || !current->isOpen())return d;
    d.open=true;
    d.active=current->isPlaying();
    d.type=current->getTypeName();
    const auto cfg=manager.getAudioDeviceSetup();
    d.ins=current->getActiveInputChannels().countNumberOfSetBits();
    d.outs=current->getActiveOutputChannels().countNumberOfSetBits();
    auto name=[&](const String& endpoint) {
        return displayText((endpoint.isNotEmpty()?endpoint:current->getName()).replaceCharacters("\r\n\t","   "));
    };
    if(d.ins){d.input=name(cfg.inputDeviceName);d.inputLatency=current->getInputLatencyInSamples();}
    if(d.outs){d.output=name(cfg.outputDeviceName);d.outputLatency=current->getOutputLatencyInSamples();}
    const auto rate=current->getCurrentSampleRate();
    if(std::isfinite(rate)&&rate>=1.0&&rate<1.e7)d.rate=rate;
    d.block=jmax(0,current->getCurrentBufferSizeSamples());
    return d;
}

struct Reading {
    double cpu=-1.;
    int xruns=-1, pdc=-1;
    unsigned misses=0;
    bool exceeded=false;
    double slow=0,slowPlugin=0,slowTime=0;
};

struct Meter {
    struct Point { double time=0, load=0; };
    std::array<Point,(int)historyMs/period+2> points{};
    size_t next=0,count=0;
    Device device;
    Reading current;
    int initialXR=-1;
    unsigned initialMisses=0;
    double began=0,now=0,peak=-1;
    bool haveReading=false;

    // A new device, stream restart, or native counter reset starts a new
    // interval. Counters in AudioEngine and AudioDeviceManager are read-only.
    void observe(const Device& info,Reading r,double time,bool reset=false) {
        if(!info.active)r=Reading{};
        if(!std::isfinite(r.cpu)||r.cpu<0||r.cpu>1)r.cpu=-1;
        if(reset || !haveReading || info!=device || time<now ||
           r.xruns<current.xruns || r.misses<current.misses) {
            device=info;
            initialXR=r.xruns;initialMisses=r.misses;
            next=count=0;peak=-1;began=time;
        }
        if(initialXR<0)initialXR=r.xruns;
        current=r;now=time;haveReading=true;
        if(!info.active)return;
        peak=jmax(peak,r.cpu);
        points[next]={time,r.cpu};
        next=(next+1)%points.size();
        count=jmin(count+1,points.size());
    }
    const Point& at(size_t i) const {return points[(next+points.size()-count+i)%points.size()];}
    int xruns() const {return initialXR<0?-1:current.xruns-initialXR;}
    unsigned misses() const {return current.misses-initialMisses;}
    String xrText() const {return xruns()<0?unavailable:String(xruns());}
    String engineText() const {return device.active?String(misses()):unavailable;}
    String elapsed() const {
        if(!device.active)return unavailable;
        const auto seconds=(int64)((now-began)*.001);
        return String(seconds/60).paddedLeft('0',2)+":"+String(seconds%60).paddedLeft('0',2);
    }
    String pdc() const {
        if(current.exceeded)return ko("보정 한도 초과");
        return device.duration(current.pdc);
    }
    bool late() const {
        return device.active&&device.rate>0&&current.slowTime>=began&&current.slow>1000.*device.block/device.rate;
    }
    // When it happened tells a cold start from a stall in the middle of a song.
    String slowest() const {
        if(!device.active||current.slow<=0||current.slowTime<began)return unavailable;
        const auto seconds=jmax(0.,(current.slowTime-began)*.001);
        auto s=String(current.slow,2)+" ms   ("+String((int)seconds/60)+":"+String(std::fmod(seconds,60.),1).paddedLeft('0',4)+")";
        if(current.slowPlugin>0)s+=ko("   플러그인 대기 ")+String(current.slowPlugin,2)+" ms";
        return s;
    }
    static String percent(double value) {return value<0?unavailable:String(100*value,1)+"%";}
    String report() const {
        StringArray lines;
        lines.add("Hwaddoru "+String(JUCE_APPLICATION_VERSION_STRING)+ko(" · 오디오 진단"));
        lines.add(device.driver()+"  "+device.status());
        lines.add("Sample Rate   "+device.hz());
        lines.add("Buffer   "+device.buffer());
        lines.add(ko("입력   ")+device.channels(true)+"   "+device.latency(true));
        lines.add(ko("출력   ")+device.channels(false)+"   "+device.latency(false));
        lines.add("PDC   "+pdc());
        lines.add(ko("측정 시간   ")+elapsed());
        lines.add("Audio CPU   "+percent(current.cpu)+"   Peak   "+percent(peak));
        lines.add(ko("측정 중 XRuns   ")+xrText()+ko("   엔진 누락   ")+engineText());
        lines.add(ko("가장 긴 처리   ")+slowest());
        return lines.joinIntoString("\n");
    }
};

class DiagnosticPanel final : public Component, private Timer {
    AudioEngine& engine;
    Meter meter;
    int streamFiles=0,streamBase=0,streamMisses=0;
    String streamReport()const{
        return "Stream  "+String(streamFiles)+ko("개   ·   읽기 지연  ")+String(streamMisses)+ko("회");
    }
    TextButton reset{ko("측정 초기화")},copy{ko("보고서 복사")};
    double refreshed=-1000, copiedUntil=0;
    void poll(bool restart) {
        const auto time=Time::getMillisecondCounterHiRes();
        if(restart)engine.slowBlock.clear();
        Device info=meter.device;
        if(restart || time-refreshed>=1000){
            info=deviceInfo(engine.devices);
            refreshed=time;
        }
        Reading r;
        if(info.active){
            r.cpu=engine.devices.getCpuUsage();
            r.xruns=engine.devices.getXRunCount();
            r.misses=engine.dropouts.load(std::memory_order_relaxed);
            r.pdc=engine.latencySamples();
            r.exceeded=engine.latencyExceeded();
            // The audio thread writes ms last, so read it first.
            r.slow=engine.slowBlock.ms;r.slowTime=engine.slowBlock.time;r.slowPlugin=engine.slowBlock.plugin;
        }
        const auto drops=engine.streamUnderflows.load();
        if(restart||info!=meter.device||drops<streamBase)streamBase=drops;
        auto count=engine.streamCount();
        const bool full=restart||info!=meter.device||r.pdc!=meter.current.pdc||r.exceeded!=meter.current.exceeded||
                        count!=streamFiles||streamMisses!=drops-streamBase;
        streamFiles=count;streamMisses=drops-streamBase;
        meter.observe(info,r,time,restart);
        // A block that began before this interval would hide the shorter ones after it.
        if(r.slow>0&&r.slowTime<meter.began)engine.slowBlock.clear();
        if(full)repaint();
        else if(info.active)repaint(0,196,getWidth(),getHeight()-196);
    }
    void timerCallback()override{
        if(!isShowing())return;
        if(copiedUntil>0&&Time::getMillisecondCounterHiRes()>=copiedUntil){
            copy.setButtonText(ko("보고서 복사"));copiedUntil=0;
        }
        poll(false);
    }
    static void draw(Graphics& g,const String& text,int x,int y,int w,Colour colour,
                     int size=14,bool bold=false,int align=Justification::centredLeft){
        g.setFont(FontOptions((float)size,bold?Font::bold:Font::plain));
        g.setColour(colour);
        g.drawText(text,x,y,w,24,align,true);
    }
    void graph(Graphics& g,Rectangle<int> r) const {
        g.setColour(keyBlack);g.fillRoundedRectangle(r.toFloat(),4);
        const auto left=r.getX()+51,right=r.getRight()-12;
        const auto top=r.getY()+16,bottom=r.getBottom()-29;
        auto y=[&](double amount){return bottom-roundToInt(amount*(bottom-top));};
        for(int i=0;i<=2;++i){
            g.setColour(line.withAlpha(i==1?.8f:.5f));
            g.drawHorizontalLine(y(i*.5),(float)left,(float)right);
            draw(g,String(i*50)+"%",r.getX()+6,y(i*.5)-12,38,keyWhite,13,false,Justification::centredRight);
        }
        for(int i=0;i<=6;++i){
            g.setColour(line.withAlpha(.5f));
            g.drawVerticalLine(left+(right-left)*i/6,(float)top,(float)bottom);
        }
        draw(g,ko("30초 전"),left,bottom+2,74,keyWhite,13);
        draw(g,ko("현재"),right-66,bottom+2,66,keyWhite,13,false,Justification::centredRight);
        if(meter.peak<0){
            const auto message=meter.device.open?ko("측정 대기 중"):ko("오디오 설정에서 장치를 선택하세요");
            draw(g,message,left,(top+bottom)/2-12,right-left,ink,14,false,Justification::centred);
            return;
        }
        Path trace;
        bool previous=false;
        double last=0;
        for(size_t i=0;i<meter.count;++i){
            const auto& point=meter.at(i);
            const double age=meter.now-point.time;
            if(age>historyMs || point.load<0){previous=false;continue;}
            const float x=(float)(right-(right-left)*age/historyMs);
            if(previous&&point.time-last<period*3)trace.lineTo(x,(float)y(point.load));
            else trace.startNewSubPath(x,(float)y(point.load));
            previous=true;last=point.time;
        }
        g.setColour(accent);g.strokePath(trace,PathStrokeType(2.f));
        if(meter.current.cpu>=0){
            if(meter.current.cpu>=.9)g.setColour(warning);
            g.fillEllipse((float)right-3.f,(float)y(meter.current.cpu)-3.f,6.f,6.f);
        }
    }
public:
    explicit DiagnosticPanel(Studio& s):engine(s.audio){
        setOpaque(true);setComponentID("audioDiagnostics");
        reset.setComponentID("diagnosticsReset");copy.setComponentID("diagnosticsCopy");
        for(auto* b:{&reset,&copy})addAndMakeVisible(b);
        reset.setTooltip(ko("이 창의 CPU 기록과 끊김 횟수만 새로 측정"));
        copy.setTooltip(ko("장치 이름과 프로젝트 정보를 제외한 측정값 복사"));
        reset.onClick=[this]{poll(true);};
        copy.onClick=[this]{
            SystemClipboard::copyTextToClipboard(meter.report()+"\n"+streamReport());
            copy.setButtonText(ko("복사됨"));copiedUntil=Time::getMillisecondCounterHiRes()+1600;
        };
        setSize(720,460);poll(true);startTimer(period);
    }
    ~DiagnosticPanel()override{stopTimer();}
    void resized()override{
        reset.setBounds(getWidth()-244,13,108,32);copy.setBounds(getWidth()-128,13,110,32);
    }
    void paint(Graphics& g)override{
        const int w=getWidth(),h=getHeight();
        const auto& d=meter.device;
        g.fillAll(bg);
        draw(g,d.open?d.driver():"AUDIO",18,17,186,accent,17,true);
        draw(g,d.status(),210,17,w-462,d.active?trackColour(4):warning);
        g.setColour(panel);g.fillRoundedRectangle(14.f,56.f,(float)w-28,132.f,4);
        const int col=(w-40)/3;
        const String titles[]{ "Sample Rate","Buffer","PDC" };
        const String values[]{ d.hz(),d.buffer(),meter.pdc() };
        for(int i=0;i<3;++i){
            const int x=30+col*i;
            draw(g,titles[i],x,62,col-18,muted);
            draw(g,values[i],x,87,col-18,i==2&&meter.current.exceeded?warning:ink,15);
            if(i){g.setColour(line);g.drawVerticalLine(x-15,67.f,108.f);}
        }
        g.setColour(line);g.drawHorizontalLine(117,28.f,(float)w-28);
        for(int i=0;i<2;++i){
            int y=125+28*i;
            const auto& name=i?d.output:d.input;
            draw(g,i?ko("출력"):ko("입력"),30,y,56,muted);
            draw(g,name.isNotEmpty()?name:unavailable,90,y,w-313,ink);
            draw(g,d.channels(!i),w-212,y,64,keyWhite,14,false,Justification::centredRight);
            draw(g,d.latency(!i),w-132,y,102,ink,14,false,Justification::centredRight);
        }
        draw(g,"Audio CPU",18,199,106,accent,15,true);
        draw(g,Meter::percent(meter.current.cpu),128,199,75,meter.current.cpu>=.9?warning:ink,15);
        draw(g,"Peak",211,199,52,keyWhite);
        draw(g,Meter::percent(meter.peak),273,199,78,meter.peak>=.9?warning:ink);
        draw(g,ko("악기 ")+String(engine.parallelChannels22.load())+"  FX "+String(engine.parallelEffects23.load()),353,199,124,accent,12);
        draw(g,ko("측정 시간")+"   "+meter.elapsed(),w-197,199,179,keyWhite,14,false,Justification::centredRight);
        graph(g,{18,233,w-36,h-328});
        const int y=h-81;
        draw(g,"XRuns",18,y,65,muted);
        draw(g,meter.xrText(),88,y,81,meter.xruns()>0?warning:ink,15);
        draw(g,ko("엔진 누락"),177,y,88,muted);
        draw(g,meter.engineText(),268,y,95,meter.misses()>0?warning:ink,15);
        draw(g,streamFiles||streamMisses?streamReport():ko("이 창에서 측정한 횟수"),w-263,y,245,streamMisses?warning:keyWhite,13,false,Justification::centredRight);
        draw(g,ko("가장 긴 처리"),18,h-53,96,muted);
        draw(g,meter.slowest(),118,h-53,w-136,meter.late()?warning:ink);
        g.setColour(line);g.drawHorizontalLine(h-85,18.f,(float)w-18);
    }
};
}

Component* makeAudioDiagnostics(Studio& s){return new DiagnosticPanel(s);}
bool verifyAudioDiagnostics(){
    Meter meter;
    Device d;
    meter.observe(d,{.7,12,240,15},0);
    if(meter.count||meter.xrText()!=unavailable||meter.engineText()!=unavailable||meter.peak>=0)return false;
    d.type="ASIO";d.output="C:\\Users\\DO-NOT-SHARE";d.outs=2;
    d.rate=48000;d.block=480;d.outputLatency=240;d.open=d.active=true;
    meter.observe(d,{.125,5,96,10},200);
    meter.observe(d,{.5,7,96,11},400);
    if(meter.peak!=.5||meter.xruns()!=2||meter.misses()!=1||meter.count!=2||meter.pdc()!="2.00 ms"
       ||d.latency(true)!=unavailable||d.latency(false)!="5.00 ms"||!d.buffer().contains("10.00 ms"))return false;
    Reading slow{.5,7,96,11};slow.slow=12.345;slow.slowPlugin=11.9;slow.slowTime=62500;
    meter.observe(d,slow,400);
    if(!meter.slowest().startsWith("12.3")||!meter.slowest().contains("(1:02.3)")||!meter.slowest().contains("11.90 ms")||!meter.late())return false;
    slow.slowTime=100;meter.observe(d,slow,400);
    if(meter.slowest()!=unavailable||meter.late())return false;
    const auto report=meter.report();
    if(report.contains("DO-NOT-SHARE")||!report.contains("ASIO")||!report.contains("50.0%"))return false;
    meter.observe(d,{.25,7,96,11},600,true);
    if(meter.count!=1||meter.peak!=.25||meter.xruns()!=0||meter.misses()!=0)return false;
    for(int i=1;i<=300;++i)meter.observe(d,{.25,7,96,11},600+period*i);
    if(meter.count!=meter.points.size()||meter.at(meter.count-1).time!=meter.now||meter.elapsed()!="01:00")return false;
    meter.observe(d,{.125,1,96,1},61000);
    if(meter.count!=1||meter.xruns()!=0||meter.misses()!=0)return false;
    d.type="CoreAudio";d.rate=0;
    meter.observe(d,{std::numeric_limits<double>::quiet_NaN(),-1,0,3},62000);
    if(meter.peak>=0||meter.pdc()!=unavailable||meter.xrText()!=unavailable||d.hz()!=unavailable)return false;
    d.active=false;
    meter.observe(d,{.75,2,30,4},63000);
    return meter.count==0&&meter.peak<0&&meter.engineText()==unavailable;
}
}
