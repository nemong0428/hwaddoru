#include "Reference.h"
#include "Studio.h"
#include <cmath>
#include <numeric>

namespace hw {
using namespace juce;

void ReferenceMonitor::prepare(double sampleRate,int blockSize) {
    rate=sampleRate;
    aLow=1.-std::exp(-MathConstants<double>::twoPi*250./jmax(1.,rate));
    aHigh=1.-std::exp(-MathConstants<double>::twoPi*4000./jmax(1.,rate));
    second.setSize(2,blockSize);
    bucketSize=jmax(1,roundToInt(rate*.1));
    crossfade.reset(rate,.006);
    for(int side=0;side<2;++side) {
        meters[side].spectrum.setRate(rate);
        trim[side].reset(rate,.018);
    }
    clear();
}
void ReferenceMonitor::clear() noexcept {
    // PDC also clears meters on Play/Stop. A passage armed before Play
    // must survive that boundary, and Stop must leave its final reading
    // available to the panel. Source changes cancel in activate().

    restart.store(false);
    frame=head=history=0;
    for(int side=0;side<2;++side) {
        accumulators[side]={};
        meters[side].rms.store(-100);
        meters[side].peak.store(-100);
        trim[side].setCurrentAndTargetValue(Decibels::decibelsToGain(trimDb[side].load()));
    }
    crossfade.setCurrentAndTargetValue(listenB.load()?1.f:0.f);
    measuredMs.store(0);
}
void ReferenceMonitor::Integrator::add(float l,float r,float master,double a,double b) noexcept {
    if(!std::isfinite(l)||!std::isfinite(r)||!std::isfinite(master))return;
    const double pair[]{double(l)*master,double(r)*master};
    for(int ch=0;ch<2;++ch){
        const auto x=pair[ch];
        // Approximate three broad, overlapping frequency bands. These
        // are trend indicators, not brick-wall filters or loudness units.
        lp[ch]+=a*(x-lp[ch]);wide[ch]+=b*(x-wide[ch]);
        const double band=wide[ch]-lp[ch],top=x-wide[ch];
        sums[Passage::rms]+=.5*x*x;
        sums[Passage::peak]=std::max(sums[Passage::peak],std::abs(x));
        sums[Passage::low]+=.5*lp[ch]*lp[ch];
        sums[Passage::mid]+=.5*band*band;
        sums[Passage::high]+=.5*top*top;
    }
    const auto side=(pair[0]-pair[1])*.5;
    sums[Passage::side]+=side*side;
}
void ReferenceMonitor::beginPassage() noexcept {
    if(++counter==0)++counter;
    requested.store(counter);
}
void ReferenceMonitor::publishPassage() noexcept {
    finished.stamp.fetch_add(1); // odd until both channels are complete
    for(int i=0;i<2;++i)for(int j=0;j<Passage::count;++j)
        finished.energy[i][j].store(passage[i].sums[j],std::memory_order_relaxed);
    finished.token.store(working,std::memory_order_relaxed);
    finished.samples.store(integrated,std::memory_order_relaxed);
    finished.seconds.store(integrated/rate,std::memory_order_relaxed);
    finished.stamp.fetch_add(1);
}
ReferenceMonitor::Passage ReferenceMonitor::endPassage() noexcept {
    const unsigned key=requested.exchange(0);
    if(!key)return {};
    // At most one block can still be completing this request. Copy a
    // coherent pair, using the last complete block as the end boundary.
    for(int pass=0;pass<16;++pass){
        const auto stamp=finished.stamp.load();
        if(stamp%2)continue;
        const auto token=finished.token.load(std::memory_order_relaxed);
        const auto n=finished.samples.load(std::memory_order_relaxed);
        Passage p;
        p.seconds=finished.seconds.load(std::memory_order_relaxed);
        double raw[2][Passage::count]{};
        for(int i=0;i<2;++i)for(int j=0;j<Passage::count;++j)
            raw[i][j]=finished.energy[i][j].load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if(finished.stamp.load()!=stamp)continue;
        if(token!=key||!n)return {};
        for(int i=0;i<2;++i)for(int j=0;j<Passage::count;++j){
            auto x=raw[i][j];
            if(j==Passage::side)p.values[i][j]=raw[i][Passage::rms]>1.e-12?float(100.*x/raw[i][Passage::rms]):-1.f;
            else p.values[i][j]=float(Decibels::gainToDecibels(j==Passage::peak?x:std::sqrt(x/n),-100.));
        }
        return p;
    }
    return {};
}
void ReferenceMonitor::publish() noexcept {
    history=jmin(history+1,30);
    for(int side=0;side<2;++side){
        auto& m=accumulators[side];
        m.energy[head]=m.sum/bucketSize;
        m.peak[head]=m.high;
        m.sum=0;m.high=0;
        const auto power=std::accumulate(m.energy.begin(),m.energy.end(),0.)/history;
        const auto peak=*std::max_element(m.peak.begin(),m.peak.end());
        meters[side].rms.store(Decibels::gainToDecibels((float)std::sqrt(power),-100.f));
        meters[side].peak.store(Decibels::gainToDecibels(peak,-100.f));
    }
    frame=0;
    head=(head+1)%30;
    measuredMs.store(history*100);
}
void ReferenceMonitor::process(AudioBuffer<float>& output,int offset,int count,float master,bool measure) noexcept {
    if(restart.exchange(false)) {
        // Restart only the measurement window, not the smooth output transition.
        frame=head=history=0;
        for(int side=0;side<2;++side){
            accumulators[side]={};
            meters[side].rms.store(-100);
            meters[side].peak.store(-100);
        }
        measuredMs.store(0);
    }
    if(measure && meters[0].spectrum.source.load(std::memory_order_relaxed)==0){
        AudioBuffer<float> a(output.getArrayOfWritePointers(),jmin(2,output.getNumChannels()),offset,count);
        AudioBuffer<float> b(second.getArrayOfWritePointers(),2,count);
        meters[0].spectrum.push(a,0,rate);
        meters[1].spectrum.push(b,0,rate);
    }
    crossfade.setTargetValue(listenB.load()?1.f:0.f);
    for(int side=0;side<2;++side)
        trim[side].setTargetValue(Decibels::decibelsToGain(trimDb[side].load()));
    auto* left=output.getWritePointer(0,offset);
    auto* right=output.getNumChannels()>1?output.getWritePointer(1,offset):nullptr;
    const auto* refL=second.getReadPointer(0);
    const auto* refR=second.getReadPointer(1);
    const auto collecting=measure?requested.load(std::memory_order_relaxed):0u;
    if(collecting&&working!=collecting){
        working=collecting;integrated=0;passage={};
    }
    for(int i=0;i<count;++i){
        const float aL=left[i],aR=right?right[i]:aL,bL=refL[i],bR=refR[i];
        if(measure){
            auto add=[&](Meter& meter,float l,float r){
                if(!std::isfinite(l)||!std::isfinite(r))return;
                const double x=l*master,y=r*master;
                meter.sum+=(x*x+y*y)*.5;
                meter.high=jmax(meter.high,master*jmax(std::abs(l),std::abs(r)));
            };
            add(accumulators[0],aL,aR);
            add(accumulators[1],bL,bR);
            if(collecting){
                passage[0].add(aL,aR,master,aLow,aHigh);
                passage[1].add(bL,bR,master,aLow,aHigh);
            }
            if(++frame==bucketSize)publish();
        }
        const float amount=crossfade.getNextValue();
        const float a=(1.f-amount)*trim[0].getNextValue(),b=amount*trim[1].getNextValue();
        left[i]=(a==0?0:aL*a)+(b==0?0:bL*b);
        if(right)right[i]=(a==0?0:aR*a)+(b==0?0:bR*b);
    }
    if(collecting){integrated+=(uint64_t)count;publishPassage();}
}
void ReferenceMonitor::unmatch() noexcept {
    trimDb[0].store(0);trimDb[1].store(0);
}
bool ReferenceMonitor::match() noexcept {
    if(!available.load()||measuredMs.load()<500)return false;
    const auto a=meters[0].rms.load(),b=meters[1].rms.load();
    if(!std::isfinite(a)||!std::isfinite(b)||jmin(a,b)<-75.f)return false;
    // Fixed offset, never a feedback normalizer. Only attenuate the louder side.
    const auto delta=jlimit(-36.f,36.f,a-b);
    trimDb[0].store(jmin(0.f,-delta));
    trimDb[1].store(jmin(0.f,delta));
    return true;
}

namespace {
using namespace studio_ui;
String ko(const char* s){return String::fromUTF8(s);}
String db(float value,bool sign=false) {
    if(value<=-99.99f||!std::isfinite(value))return ko("−∞");
    return (sign&&value>.05f?"+":String())+String(value,1);
}
Colour sideColour(int side){return side?warning:accent;}

// The analyzer works on copies supplied by SPSC queues. Keep separate stereo
// power to avoid cancelling material with opposite channel polarity.
class SpectrumPair {
public:
    static constexpr int bins=192,frames=EqSpectrum::size;
    std::array<float,bins> display[2]{};
    void reset(){
        for(auto& f:display)f.fill(-96);
        for(auto& channel:history)channel.fill(0);
    }
    SpectrumPair(){reset();}
    void update(ReferenceMonitor& monitor){
        for(int side=0;side<2;++side){
            double sr=48000;
            const int n=monitor.meters[side].spectrum.consume(input[0].data(),input[1].data(),sr);
            if(!n)continue;
            for(int ch=0;ch<2;++ch){
                auto& samples=history[side*2+ch];
                auto& f=work[ch];
                std::move(samples.begin()+n,samples.end(),samples.begin());
                std::copy_n(input[ch].begin(),n,samples.end()-n);
                std::copy(samples.begin(),samples.end(),f.begin());
                window.multiplyWithWindowingTable(f.data(),frames);
                fft.performFrequencyOnlyForwardTransform(f.data(),true);
            }
            for(int i=0;i<bins;++i){
                auto bin=[&](double p){
                    return jlimit(1,frames/2,roundToInt(20.*std::pow(1000.,p/(bins-1))*frames/sr));
                };
                float power=0;
                for(int k=bin(i-.5);k<=bin(i+.5);++k){
                    float l=work[0][k],r=work[1][k];
                    power=jmax(power,(l*l+r*r)*.5f);
                }
                float target=Decibels::gainToDecibels(std::sqrt(power)*(2.f/frames),-96.f);
                auto& y=display[side][i];
                y=target>y?target:jmax(target,y-2.3f);
            }
        }
    }
private:
    dsp::FFT fft{12};
    dsp::WindowingFunction<float> window{frames,dsp::WindowingFunction<float>::hann,true};
    std::array<float,frames> input[2]{},history[4]{};
    std::array<float,frames*2> work[2]{};
};

class ComparisonPanel final : public Component, private Timer {
public:
    explicit ComparisonPanel(Studio& owner):studio(owner),monitor(owner.audio.referenceMeter()) {
        generation=++monitor.panelGeneration;
        setOpaque(true);
        setWantsKeyboardFocus(true);
        for(auto* b:{&a,&bSide,&match,&reset,&measure,&spectrum,&range,&historyButton}){
            addAndMakeVisible(*b);
            b->setWantsKeyboardFocus(false);
        }
        a.onClick=[this]{choose(false);};
        bSide.onClick=[this]{choose(true);};
        a.setTooltip(ko("A 키 · Master EQ와 Insert를 거친 작업 중인 믹스"));
        bSide.setTooltip(ko("B 키 · 같은 위치의 레퍼런스를 Master FX 없이 모니터링"));
        match.setTooltip(ko("최근 최대 3초간의 RMS 차이만큼 더 큰 쪽을 낮춥니다. 최대 36 dB"));
        reset.setTooltip(ko("비교용 보정값만 0 dB로 되돌립니다."));
        measure.setTooltip(ko("누적된 RMS와 Peak를 지우고 현재 위치부터 측정합니다."));
        range.setComponentID("refRange");historyButton.setComponentID("refHistory");
        range.setTooltip(ko("재생 중인 구간의 두 신호를 동시에 측정합니다.\n다시 누르거나 재생을 멈추면 표에 저장됩니다."));
        historyButton.setTooltip(ko("이 창에서 측정한 최근 12개 구간\n다시 누르면 실시간 화면으로 돌아갑니다."));
        range.onClick=[this]{togglePassage();};
        historyButton.onClick=[this]{showTable(!showing);};
        addChildComponent(saved);saved.setComponentID("refSaved");saved.setScrollWheelEnabled(false);
        saved.onChange=[this]{repaint();};
        saved.setTooltip(ko("측정 당시의 마커와 마디 · 레퍼런스 · 길이"));
        spectrum.setToggleState(true,dontSendNotification);
        spectrum.onClick=[this]{
            if(showing){showTable(false);spectrum.setToggleState(true,dontSendNotification);setSpectrum(true);return;}
            spectrum.setToggleState(!spectrum.getToggleState(),dontSendNotification);
            setSpectrum(spectrum.getToggleState());repaint();
        };
        match.onClick=[this]{
            if(monitor.match()){
                const auto delta=std::abs(monitor.meters[0].rms.load()-monitor.meters[1].rms.load());
                status=delta>36?ko("보정 한도 36 dB에 도달했습니다."):ko("보정값을 고정했습니다. 다른 구간에서는 다시 맞출 수 있습니다.");
            } else status=ko("두 소리가 모두 들리는 구간을 0.5초 이상 재생하세요.");
            refresh();
        };
        reset.onClick=[this]{monitor.unmatch();status={};refresh();};
        measure.onClick=[this]{
            showTable(false);
            monitor.restart.store(true);
            setSpectrum(spectrum.getToggleState());
            status={};refresh();
        };
        addAndMakeVisible(source);
        source.setTextWhenNothingSelected(ko("지정된 레퍼런스 없음"));
        source.onChange=[this]{
            const auto index=source.getSelectedId()-1;
            if(!isPositiveAndBelow(index,ids.size()))return;
            selected=ids[index];
            activate(monitor.listenB.load());
        };
        setSize(818,482);
        monitor.endPassage();
        rebuildSources(studio.project.listenReference);
        startTimerHz(22);
    }
    ~ComparisonPanel() override {
        stopTimer();
        // A replacement panel can be constructed before the old one is released.
        if(generation!=monitor.panelGeneration)return;
        cancelPassage();
        setSpectrum(false);
        studio.audio.monitorReference(false);
    }
    void resized() override {
        auto row=Rectangle<int>(18,14,getWidth()-36,32);
        const bool narrow=getWidth()<765;
        spectrum.setBounds(row.removeFromRight(narrow?87:99));
        row.removeFromRight(6);
        historyButton.setBounds(row.removeFromRight(narrow?79:86));row.removeFromRight(6);
        range.setBounds(row.removeFromRight(narrow?87:101));row.removeFromRight(10);
        row.removeFromLeft(narrow?147:166);
        source.setBounds(row);
        saved.setBounds(18,getHeight()-87,jmax(260,getWidth()-368),28);
        const int half=(getWidth()-48)/2;
        const int w=half-26;
        a.setBounds(31,71,w,34);
        bSide.setBounds(31+half+12,71,w,34);
        auto footer=Rectangle<int>(18,getHeight()-52,getWidth()-36,34);
        reset.setBounds(footer.removeFromRight(99));
        footer.removeFromRight(7);
        match.setBounds(footer.removeFromRight(124));
        footer.removeFromRight(7);
        measure.setBounds(footer.removeFromRight(113));
    }
    bool keyPressed(const KeyPress& key) override {
        if(studio.busy()||key.getModifiers().isAnyModifierKeyDown())return false;
        const auto code=key.getKeyCode();
        if(code==KeyPress::escapeKey&&measuring){cancelPassage();refresh();return true;}
        if(code==KeyPress::escapeKey&&showing){showTable(false);return true;}
        if(code=='A'||code=='a'){choose(false);return true;}
        if(code=='B'||code=='b'){choose(true);return true;}
        if(code==KeyPress::spaceKey){studio.togglePlayback();return true;}
        return false;
    }
    void paint(Graphics& g) override {
        g.fillAll(bg);
        text(g,{18,10,179,40},"A/B   Reference",accent,17,Justification::centredLeft,true);
        const int half=(getWidth()-48)/2;
        meterCard(g,0,{18,59,half,140});
        meterCard(g,1,{30+half,59,half,140});
        auto chart=Rectangle<int>(18,211,getWidth()-36,getHeight()-306);
        g.setColour(bg.darker(.2f));g.fillRoundedRectangle(chart.toFloat(),6.f);
        const bool ready=monitor.available.load();
        if(showing)drawPassage(g,chart);
        else if(!ready){
            text(g,chart.withSizeKeepingCentre(chart.getWidth()-30,32).translated(0,-12),
                 ids.isEmpty()?ko("도구 메뉴에서 비교할 트랙을 레퍼런스로 지정하세요."):
                               ko("선택한 레퍼런스가 음소거 상태입니다."),warning,16);
            text(g,chart.withSizeKeepingCentre(chart.getWidth()-30,28).translated(0,17),
                 ko("작업 중인 믹스와 같은 위치에서 비교할 수 있습니다."),muted,14);
        }else if(spectrum.getToggleState())drawSpectrum(g,chart);
        else {
            text(g,chart.withSizeKeepingCentre(chart.getWidth()-28,36).translated(0,-14),
                 ko("RMS 차이   ")+difference(),ink,22,Justification::centred,true);
            text(g,chart.withSizeKeepingCentre(chart.getWidth()-28,25).translated(0,20),
                 ko("보정 전 A − B"),muted,14);
        }
        if(showing){
            text(g,{saved.getRight()+12,getHeight()-88,getWidth()-saved.getRight()-30,29},
                 ko("보정 전 dBFS   ·   Side는 신호 에너지 비율"),keyWhite,13,Justification::centredRight);
        }else{
            const auto hint=measuring?ko("구간 측정 중    ·    다시 누르면 완료    Esc로 취소"):
                status.isNotEmpty()?status:ko("A와 B 키로 전환 · 보정은 이 창에서만 적용되며 내보내기에 포함되지 않습니다.");
            text(g,{18,getHeight()-91,getWidth()-36,31},hint,measuring?accent:ink.withAlpha(.79f),14,Justification::centredLeft);
        }
        const auto measured=monitor.measuredMs.load();
        auto caption=measured?ko("측정 ")+String(measured*.001,1)+ko("초   A − B  ")+difference():
                               ko("두 소리를 재생하면 측정이 시작됩니다.");
        text(g,{18,getHeight()-52,measure.getX()-24,34},caption,muted,14,Justification::centredLeft);
    }
private:
    Studio& studio;
    ReferenceMonitor& monitor;
    TextButton a{ko("A   ·   내 믹스")},bSide{ko("B   ·   레퍼런스")};
    TextButton match{ko("레벨 맞추기")},reset{ko("보정 해제")},measure{ko("다시 측정")},spectrum{"Spectrum"};
    TextButton range{ko("구간 측정")},historyButton{ko("측정표")};
    ComboBox source,saved;
    struct Take {String label; ReferenceMonitor::Passage reading;};
    std::vector<Take> history;
    int sequence=0;
    String section;
    bool showing=false,measuring=false,ran=false;
    StringArray ids,names;
    String selected,status;
    SpectrumPair analyzer;
    uint64_t revision=0;
    unsigned generation=0;
    int lastMeasurement=0;
    bool lastPlaying=false;
    void cancelPassage(){
        if(!measuring)return;
        monitor.endPassage();measuring=ran=false;
        status=ko("구간 측정 취소됨");
    }
    void showTable(bool on){
        showing=on&&!history.empty();saved.setVisible(showing);
        historyButton.setToggleState(showing,dontSendNotification);
        if(showing)setSpectrum(false);else setSpectrum(spectrum.getToggleState());
        refresh();
    }
    void togglePassage(){
        if(studio.busy()||generation!=monitor.panelGeneration)return;
        if(measuring){
            const auto stats=monitor.endPassage();
            measuring=ran=false;
            if(stats.seconds<=0){
                status=ko("구간을 측정하려면 재생한 뒤 측정을 마치세요.");
                refresh();return;
            }
            const auto title=String(++sequence).paddedLeft('0',2)+ko("   ·   ")+section+ko("   ·   ")+
                source.getText()+ko("   ·   ")+String(stats.seconds,stats.seconds<.1?3:1)+ko("초");
            history.insert(history.begin(),{title,stats});
            if(history.size()>12)history.pop_back();
            saved.clear(dontSendNotification);
            int item=0;
            for(const auto& row:history)saved.addItem(row.label,++item);
            saved.setSelectedId(1,dontSendNotification);
            status={};showTable(true);
            return;
        }
        if(!monitor.available.load())return;
        if(showing)showTable(false);
        const auto at=studio.audio.position();
        const auto bar=studio.project.barNumber(at);
        section=String(bar)+ko("마디");
        double latest=-1;
        for(const auto& marker:studio.project.markers)
            if(marker.beat<=at&&marker.beat>=latest&&marker.name.isNotEmpty()){
                latest=marker.beat;
                section=displayText(marker.name)+ko("  ·  ")+String(bar)+ko("마디");
            }
        monitor.beginPassage();measuring=true;ran=studio.audio.isPlaying();status={};
        refresh();
    }
    void drawPassage(Graphics& g,Rectangle<int> chart){
        const int index=saved.getSelectedItemIndex();
        if(!isPositiveAndBelow(index,(int)history.size()))return;
        const auto& reading=history[(size_t)index].reading;
        auto table=chart.withSizeKeepingCentre(chart.getWidth()-12,jmin(chart.getHeight()-6,163));
        const int row=table.getHeight()/4, title=90, w=(table.getWidth()-title)/6;
        const char* names[]{"RMS","Peak","< 250 Hz","중역","> 4 kHz","Side %"};
        for(int i=0;i<4;++i){
            auto strip=table.removeFromTop(row);
            auto tone=i==1?sideColour(0):i==2?sideColour(1):i==3?ink:keyWhite;
            if(i==3){g.setColour(control.withAlpha(.75f));g.fillRect(strip);}
            const char* labels[]{"","A   믹스","B   참조","A − B"};
            text(g,strip.removeFromLeft(title),ko(labels[i]),tone,14,Justification::centred,i==3);
            for(int j=0;j<6;++j){
                String number;
                const auto a=reading.values[0][j],b=reading.values[1][j];
                const bool width=j==ReferenceMonitor::Passage::side;
                if(i==0)number=ko(names[j]);
                else if(i==3) {
                    if(jmin(a,b)<(width?0.f:-99.99f))number="--";
                    else number=String(a-b>.05f?"+":"")+String(a-b,1)+(width?" pp":"");
                } else {
                    const float v=i==1?a:b;
                    number=width?(v<0?String("--"):String(v,1)+"%"):db(v);
                }
                text(g,strip.removeFromLeft(w),number,tone,i==0?13:15,Justification::centred,i==3);
            }
        }
    }
    void choose(bool second) {
        if(second&&!monitor.available.load())return;
        monitor.listenB.store(second);
        refresh();
    }
    void setSpectrum(bool on) {
        for(auto& side:monitor.meters){
            side.spectrum.source.store(-1);
            side.spectrum.discard();
            if(on)side.spectrum.source.store(0);
        }
        analyzer.reset();
    }
    void activate(bool hearB){
        cancelPassage();
        status={};
        studio.audio.monitorReference(true,selected,hearB);
        setSpectrum(!showing&&spectrum.getToggleState());
        refresh();
    }
    void rebuildSources(bool hearB){
        revision=studio.revision();
        StringArray nextIds,nextNames;
        for(const auto& t:studio.project.tracks)if(t.reference){
            nextIds.add(t.id);
            nextNames.add(displayText(t.name)+(t.mute?ko("   ·   음소거"):String()));
        }
        if(nextIds.size()>1){
            nextIds.insert(0,{});
            nextNames.insert(0,ko("레퍼런스 전체"));
        }
        if(ids==nextIds&&names==nextNames&&initialised)return;
        initialised=true;
        ids=nextIds;names=nextNames;
        source.clear(dontSendNotification);
        for(int i=0;i<ids.size();++i)source.addItem(names[i].isEmpty()?"Reference "+String(i+1):names[i],i+1);
        source.setEnabled(!ids.isEmpty());
        if(!ids.contains(selected))selected=ids.isEmpty()?String():ids[0];
        source.setSelectedId(ids.indexOf(selected)+1,dontSendNotification);
        activate(hearB);
    }
    bool initialised=false;
    String difference() const {
        const float left=monitor.meters[0].rms.load(),right=monitor.meters[1].rms.load();
        return jmin(left,right)<-75?String("--"):db(left-right,true)+" dB";
    }
    void refresh(){
        bool ready=monitor.available.load();
        bool listen=ready&&monitor.listenB.load();
        a.setToggleState(!listen,dontSendNotification);
        bSide.setToggleState(listen,dontSendNotification);
        bSide.setEnabled(ready);
        match.setEnabled(ready&&monitor.measuredMs.load()>=500&&
                         jmin(monitor.meters[0].rms.load(),monitor.meters[1].rms.load())>=-75);
        reset.setEnabled(monitor.trimDb[0].load()!=0||monitor.trimDb[1].load()!=0);
        measure.setEnabled(ready&&!measuring);
        range.setEnabled(ready||measuring);
        range.setToggleState(measuring,dontSendNotification);
        range.setButtonText(ko(measuring?"측정 완료":"구간 측정"));
        historyButton.setEnabled(!history.empty()&&!measuring);
        repaint();
    }
    void timerCallback() override {
        if(studio.busy())return;
        if(studio.revision()!=revision)rebuildSources(monitor.listenB.load());
        const bool playing=studio.audio.isPlaying();
        if(measuring){
            if(!monitor.measuringPassage()||!monitor.available.load()){
                cancelPassage();refresh();
            }else if(playing)ran=true;
            else if(ran)togglePassage();
        }
        if(playing && !showing && monitor.available.load() && spectrum.getToggleState())analyzer.update(monitor);
        if(playing||lastPlaying||bSide.isEnabled()!=monitor.available.load()||
           lastMeasurement!=monitor.measuredMs.load()){
            lastMeasurement=monitor.measuredMs.load();
            refresh();
        }
        lastPlaying=playing;
    }
    static void text(Graphics& g,Rectangle<int> r,const String& value,Colour c,int size,
                     Justification where=Justification::centred,bool bold=false) {
        g.setColour(c);g.setFont(FontOptions((float)size,bold?Font::bold:Font::plain));
        g.drawText(value,r,where,true);
    }
    void meterCard(Graphics& g,int side,Rectangle<int> bounds){
        const bool selectedSide=(monitor.available.load()&&monitor.listenB.load())==(side!=0);
        const auto colour=sideColour(side);
        g.setColour(panel);g.fillRoundedRectangle(bounds.toFloat(),6);
        g.setColour(selectedSide?colour:line);g.drawRoundedRectangle(bounds.toFloat().reduced(.75f),6,1.5f);
        auto area=bounds.reduced(14,0).withTrimmedTop(54);
        auto values=area.removeFromTop(46);
        const bool hasValue=monitor.available.load()&&monitor.measuredMs.load()>0;
        const float rms=monitor.meters[side].rms.load();
        const float peak=monitor.meters[side].peak.load();
        const float trim=monitor.trimDb[side].load();
        int w=values.getWidth()/3;
        auto stat=[&](String name,String value,Colour c){
            auto box=values.removeFromLeft(w);
            text(g,box.removeFromTop(18),name,ink.withAlpha(.72f),13);
            text(g,box,value,c,18,Justification::centred,true);
        };
        stat("RMS",hasValue?db(rms):"--",ink);
        stat("Peak",hasValue?db(peak):"--",peak>=0?trackColour(3):ink);
        stat("Trim",db(trim,true)+" dB",colour);
        auto bar=area.withTrimmedTop(8).withHeight(7).toFloat();
        g.setColour(keyBlack);g.fillRoundedRectangle(bar,3.f);
        auto width=[&](float level){return bar.getWidth()*jlimit(0.f,1.f,1.f+level/60.f);};
        if(hasValue){
            g.setColour(colour);g.fillRoundedRectangle(bar.withWidth(width(rms+trim)),3.f);
            if(peak+trim>-60){
                g.setColour(peak+trim>=0?trackColour(3):ink);
                g.fillRect(bar.getX()+width(peak+trim)-1,bar.getY()-2.f,2.f,11.f);
            }
        }
        for(int level=-60;level<=0;level+=15){
            auto x=roundToInt(bar.getX()+width((float)level));
            text(g,{x-15,(int)bar.getBottom()+3,30,16},String(level),ink.withAlpha(.62f),11);
        }
    }
    void drawSpectrum(Graphics& g,Rectangle<int> chart){
        auto plot=chart.reduced(45,0).withTrimmedTop(15).withTrimmedBottom(27).toFloat();
        for(int level=-90;level<=0;level+=15){
            auto y=roundToInt(plot.getY()-level*plot.getHeight()/90);
            g.setColour(line.withAlpha(.6f));g.drawHorizontalLine(y,plot.getX(),plot.getRight());
            text(g,{chart.getX()+5,y-9,34,18},String(level),muted,12);
        }
        for(int frequency:{20,50,100,200,500,1000,2000,5000,10000,20000}){
            auto x=roundToInt(plot.getX()+plot.getWidth()*std::log10(frequency/20.f)/3.f);
            g.setColour(line.withAlpha(.6f));g.drawVerticalLine(x,plot.getY(),plot.getBottom());
            auto title=frequency>=1000?String(frequency/1000)+"k":String(frequency);
            text(g,{x-22,(int)plot.getBottom()+4,44,20},title,ink.withAlpha(.72f),12);
        }
        const float output=Decibels::gainToDecibels(studio.project.master.gain);
        for(int side=0;side<2;++side){
            const float trim=monitor.trimDb[side].load();
            Path path;
            for(int bin=0;bin<SpectrumPair::bins;++bin){
                const auto x=plot.getX()+bin*plot.getWidth()/(SpectrumPair::bins-1);
                const float y=plot.getY()-jlimit(-90.f,0.f,analyzer.display[side][bin]+trim+output)*plot.getHeight()/90;
                if(bin==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
            }
            auto colour=sideColour(side);
            g.setColour(colour.withAlpha(.95f));g.strokePath(path,PathStrokeType(1.65f));
            path.lineTo(plot.getBottomRight());path.lineTo(plot.getBottomLeft());path.closeSubPath();
            g.setColour(colour.withAlpha(.075f));g.fillPath(path);
        }
    }
};
}
Component* makeReferencePanel(Studio& studio){return new ComparisonPanel(studio);}

// Synthetic constant levels and two isolated one-frame markers, with no
// device, external plug-in, saved project, media files or user data.
bool verifyReference10(){
    auto engine=std::make_unique<AudioEngine>();
    engine->prepare(48000,512);
    Project p;
    p.loop=false;p.bpm=120;p.panLaw=0;p.master.gain=.5f;p.protectOutput=false;
    std::array<std::shared_ptr<AudioAsset>,3> data;
    for(int side=0;side<3;++side){
        auto& t=p.tracks.emplace_back();
        t.instrument="audio";t.reference=side!=0;t.space=0;t.gain=1;
        auto signal=std::make_shared<AudioAsset>();
        signal->samples.setSize(1,96000);
        std::fill_n(signal->samples.getWritePointer(0),96000,side==0?.125f:side==1?.5f:.25f);
        AudioClip clip;
        clip.file=File::getSpecialLocation(File::tempDirectory).getChildFile(Uuid().toString()+".wav").getFullPathName();
        clip.duration=2.;clip.fadeIn=clip.fadeOut=0;
        engine->assets[clip.file]=signal;
        data[side]=signal;
        t.audioClips.push_back(clip);
    }
    // A reference cannot leak into the main output through sends, even if
    // the track was marked as a reference after configuring its bus routes.
    p.tracks[1].bus=1;p.tracks[1].send=.6f;p.tracks[1].busSends[1]=1;
    if(engine->setProject(p,true).isNotEmpty())return false;
    const auto original=JSON::toString(encode(p));
    auto& monitor=engine->referenceMeter();
    engine->monitorReference(true,p.tracks[1].id);
    if(engine->isPlaying()||monitor.match()||!monitor.available.load())return false;
    engine->setPlaying(true);
    AudioBuffer<float> block(2,25032);
    auto process=[&](int count){
        block.clear();
        engine->process(block,9,count);
    };
    auto sample=[&](int pos,float expected){
        return std::abs(block.getSample(0,9+pos)-expected)<.00002f &&
               std::abs(block.getSample(1,9+pos)-expected)<.00002f;
    };
    monitor.beginPassage();
    process(24000);
    const auto captured=monitor.endPassage();
    if(std::abs(captured.seconds-.5)>.000001||monitor.measuringPassage()||
       std::abs(captured.values[0][ReferenceMonitor::Passage::rms]+24.0824f)>.002f||
       std::abs(captured.values[1][ReferenceMonitor::Passage::peak]+12.0412f)>.002f||
       captured.values[1][ReferenceMonitor::Passage::side]!=0.f||
       captured.values[0][ReferenceMonitor::Passage::low]<=captured.values[0][ReferenceMonitor::Passage::high])return false;
    monitor.beginPassage();
    if(monitor.endPassage().seconds!=0)return false;
    if(!sample(20000,.0625f)||!sample(23999,.0625f)||monitor.measuredMs.load()!=500)return false;
    if(std::abs(monitor.meters[0].rms.load()+24.0824f)>.002f ||
       std::abs(monitor.meters[1].peak.load()+12.0412f)>.002f)return false;
    // A switch never rewinds or advances either source. Both use the next
    // exact PCM sample, including when the initiating callback has an offset.
    data[1]->samples.setSample(0,24400,.375f);
    monitor.listenB.store(true);
    process(512);
    if(!sample(399,.25f)||!sample(400,.1875f)||!sample(401,.25f) ||
       std::abs(engine->position()-24512./24000.)>1.e-6)return false;
    if(!monitor.match()||monitor.trimDb[0].load()!=0||
       std::abs(monitor.trimDb[1].load()+12.0412f)>.002f)return false;
    process(1200);
    if(!sample(1199,.0625f))return false;
    monitor.listenB.store(false);
    data[0]->samples.setSample(0,26112,.1f);
    process(512);
    if(!sample(399,.0625f)||!sample(400,.05f)||!sample(401,.0625f))return false;
    engine->monitorReference(true,p.tracks[2].id,true);
    process(128);
    if(!sample(100,.125f)||monitor.measuredMs.load()!=0)return false;
    engine->monitorReference(true,{},true);
    process(128);
    if(!sample(100,.375f))return false;
    engine->offline=true;
    process(512);
    if(!sample(100,.0625f)||monitor.available.load())return false;
    engine->offline=false;
    engine->monitorReference(false);
    process(128);
    if(!sample(100,.0625f)||original!=JSON::toString(encode(p)))return false;
    // A quiet or muted reference cannot trigger a correction.
    p.tracks[1].mute=true;
    engine->updateMixer(p);
    engine->monitorReference(true,p.tracks[1].id,true);
    process(256);
    if(monitor.available.load()||monitor.match()||!sample(100,.0625f))return false;
    data[2]->samples.clear();
    engine->monitorReference(true,p.tracks[2].id,false);
    process(24000);
    return monitor.measuredMs.load()==500&&!monitor.match()&&sample(20000,.0625f);
}
}
