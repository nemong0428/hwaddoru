#include "EditorStyle21.h"
#include "Editors.h"
#include "AudioEdits.h"
#include "AudioToolPanel.h"
#include "TimePitchPanel22.h"
#include "SpectralPanel23.h"

namespace hw {
using namespace juce;
// The Playlist only needs the progressive thumbnail for streamed material.
// The editor refines that overview with signed extrema on a background job.
// Paint only the invalidated pixels when advancing the transport.
void drawWave(Graphics& g,const AudioAsset& a,Rectangle<float> r,double start,double duration,Colour colour,bool reversed) {
    if(r.getWidth()<1||r.getHeight()<1||a.duration()<=0||duration<=0||a.frames()<1)return;
    const double spp=duration*a.sampleRate/r.getWidth();
    const auto bounds=g.getClipBounds().getIntersection(r.getSmallestIntegerContainer());
    const int count=a.frames(), bins=(int)a.peaks.size();
    const float radius=.475f*r.getHeight(),middle=r.getCentreY();
    g.setColour(colour);
    for(int x=bounds.getX();x<bounds.getRight();++x){
        const double px=reversed?r.getRight()-x-1:x-r.getX();
        const int frame=jlimit(0,count-1,(int)(start*a.sampleRate+px*spp));
        const int n=jlimit(1,count-frame,(int)std::ceil(spp));
        float lo=0,hi=0;
        if(a.stream||spp>2048){
            const int left=(int)((int64_t)frame*bins/count),right=(int)((int64_t)(frame+n-1)*bins/count);
            for(int j=left;j<=right;++j)hi=jmax(hi,a.peakAt(j));
            lo=-hi;
        }else{
            for(int ch=0;ch<a.samples.getNumChannels();++ch){
                const auto m=a.samples.findMinMax(ch,frame,n);
                lo=jmin(lo,m.getStart());hi=jmax(hi,m.getEnd());
            }
        }
        g.drawVerticalLine(x,middle-jmin(1.f,hi)*radius-.5f,middle-jmax(-1.f,lo)*radius+.5f);
    }
}
namespace {
using namespace studio_ui;
String ko(const char* t){return String::fromUTF8(t);}
class CrossfadePanel final : public Component {
    Studio& studio;
    CrossfadePlan plan;
    int track=-1,part=-1,drag=-1;
    uint64_t revision=0;
    String trackId;
    Slider fadeOut,fadeIn;
    ComboBox shape;
    TextButton link{ko("비율 연동")},reset{ko("초기화")},apply{ko("적용")},cancel{ko("취소")};
    Rectangle<float> graph()const{return {22.f,85.f,float(getWidth()-44),float(getHeight()-239)};}
    bool ready()const{
        return plan.valid()&&studio.revision()==revision&&studio.selectedTrack==track&&
            studio.selectedAudio==part&&studio.track()&&studio.track()->id==trackId&&
            !studio.busy()&&!studio.audio.isRecording()&&!studio.audio.midiRecording();
    }
    void update(){
        const bool ok=ready()&&plan.adjust(shape.getSelectedId()-1,fadeOut.getValue(),fadeIn.getValue());
        apply.setEnabled(ok&&plan.differs(*studio.track()));
        repaint();
    }
    void defaults(){
        link.setToggleState(true,dontSendNotification);
        shape.setSelectedId(2,dontSendNotification);
        fadeOut.setValue(100,dontSendNotification);fadeIn.setValue(100,dontSendNotification);
        update();
    }
    void commit(){
        if(!ready()){exitPanel();return;}
        update();
        if(!apply.isEnabled())return;
        studio.checkpoint();
        plan.write(*studio.track());
        studio.changed(true);
        exitPanel();
    }
    Point<float> handle(bool out)const{
        const auto r=graph();
        const double f=out?1.-fadeOut.getValue()*.01:fadeIn.getValue()*.01;
        return {r.getX()+(float)f*r.getWidth(),r.getY()+(out?9.f:24.f)};
    }
    static void label(Graphics& g,const String& s,Rectangle<int> area,Colour colour=ink,int align=Justification::centredLeft){
        g.setFont(FontOptions(14));g.setColour(colour);g.drawText(displayText(s),area,align,true);
    }
    static String clipName(const AudioClip& c){return c.name.isNotEmpty()?c.name:File(c.file).getFileName();}
public:
    std::function<void()> exitPanel;
    explicit CrossfadePanel(Studio& s):studio(s){
        setComponentID("crossfadePanel");
        setOpaque(true);setWantsKeyboardFocus(true);
        for(auto* b:{&link,&reset,&apply,&cancel}){
            addAndMakeVisible(b);b->setWantsKeyboardFocus(false);
        }
        link.setComponentID("crossfadeLink");reset.setComponentID("crossfadeReset");
        link.setClickingTogglesState(true);
        apply.setComponentID("crossfadeApply");cancel.setComponentID("crossfadeCancel");
        apply.setColour(TextButton::buttonColourId,accent);apply.setColour(TextButton::textColourOffId,keyBlack);
        shape.setComponentID("crossfadeShape");shape.setTitle(ko("페이드 곡선"));
        shape.addItemList({"Linear","Equal Power","Exponential"},1);
        shape.setScrollWheelEnabled(false);addAndMakeVisible(shape);
        for(auto* slider:{&fadeOut,&fadeIn}){
            addAndMakeVisible(slider);
            slider->setSliderStyle(Slider::LinearHorizontal);
            slider->setTextBoxStyle(Slider::TextBoxRight,false,66,26);
            slider->setScrollWheelEnabled(false);
            slider->setRange(1.,100.,.1);slider->setTextValueSuffix("%");
            slider->setDoubleClickReturnValue(true,100);
            slider->setWantsKeyboardFocus(false);
            const bool out=slider==&fadeOut;
            slider->setComponentID(out?"crossfadeOut":"crossfadeIn");
            slider->setTitle(out?"Fade Out":"Fade In");
            slider->setColour(Slider::trackColourId,out?warning:accent);
            slider->setTooltip(ko("겹친 시간에 대한 페이드 길이\n더블클릭하면 100%로 복원"));
            slider->onValueChange=[this,out]{
                if(link.getToggleState())(out?fadeIn:fadeOut).setValue((out?fadeOut:fadeIn).getValue(),dontSendNotification);
                update();
            };
        }
        shape.onChange=[this]{update();};
        link.onClick=[this]{
            if(link.getToggleState())fadeIn.setValue(fadeOut.getValue(),dontSendNotification);
            update();
        };
        link.setTooltip(ko("비율을 연동하면 Fade In을 Fade Out에 맞춥니다."));
        reset.onClick=[this]{defaults();};
        apply.onClick=[this]{commit();};cancel.onClick=[this]{exitPanel();};
    }
    void start(CrossfadePlan next){
        plan=std::move(next);
        track=studio.selectedTrack;part=studio.selectedAudio;revision=studio.revision();
        trackId=studio.track()->id;drag=-1;defaults();
        // Return to the current settings for an already-edited pair.
        const auto& a=studio.track()->audioClips[(size_t)plan.left];
        const auto& b=studio.track()->audioClips[(size_t)plan.right];
        const double x=100.*a.fadeOut/plan.fullOut,y=100.*b.fadeIn/plan.fullIn;
        if(a.fadeShape==b.fadeShape&&x>=1&&y>=1&&x<=100.001&&y<=100.001&&
           (a.fadeShape!=0||a.fadeOut>.005||b.fadeIn>.005)){
            shape.setSelectedId(a.fadeShape+1,dontSendNotification);
            fadeOut.setValue(x,dontSendNotification);fadeIn.setValue(y,dontSendNotification);
            link.setToggleState(fadeOut.getValue()==fadeIn.getValue(),dontSendNotification);
        }
        update();setVisible(true);toFront(false);
        if(isShowing())grabKeyboardFocus();
    }
    void sync(){if(isVisible()&&!ready())exitPanel();}
    void resized()override{
        const int w=getWidth(),h=getHeight();
        shape.setBounds(22,10,170,29);link.setBounds(202,10,104,29);
        reset.setBounds(w-277,h-46,77,29);cancel.setBounds(w-190,h-46,75,29);apply.setBounds(w-105,h-46,83,29);
        fadeOut.setBounds(117,h-112,w/2-144,29);
        fadeIn.setBounds(w/2+99,h-112,w/2-121,29);
    }
    void paint(Graphics& g)override{
        g.fillAll(bg);if(!plan.valid())return;
        const int w=getWidth(),h=getHeight();
        label(g,ko("겹친 구간  ")+String(plan.overlap,3)+" s",{w-324,10,302,29},ink,Justification::centredRight);
        label(g,"A    "+clipName(plan.before),{22,49,w/2-38,26},warning);
        label(g,"B    "+clipName(plan.after),{w/2+4,49,w/2-26,26},accent,Justification::centredRight);
        auto r=graph();g.setColour(keyBlack);g.fillRoundedRectangle(r,3.f);
        const auto bounds=r.reduced(0,9);
        g.setColour(line);
        for(int i=1;i<4;++i){
            g.drawHorizontalLine(roundToInt(bounds.getY()+bounds.getHeight()*i/4),r.getX(),r.getRight());
            g.drawVerticalLine(roundToInt(r.getX()+r.getWidth()*i/4),r.getY(),r.getBottom());
        }
        for(int pass=0;pass<2;++pass){
            const auto tint=pass?accent:warning;
            Path path;
            for(int x=0;x<=int(r.getWidth());++x){
                const double f=x/(double)r.getWidth();
                const float level=pass?audioFade(plan.after,f*plan.fullIn)
                    :audioFade(plan.before,plan.before.duration-(1.-f)*plan.fullOut);
                const auto y=bounds.getBottom()-level*bounds.getHeight();
                if(x==0)path.startNewSubPath(r.getX(),y);else path.lineTo(r.getX()+x,y);
            }
            g.setColour(tint);g.strokePath(path,PathStrokeType(2.1f));
            path.lineTo(r.getBottomRight());path.lineTo(r.getBottomLeft());path.closeSubPath();
            g.setColour(tint.withAlpha(.08f));g.fillPath(path);
            const auto handlePos=handle(!pass);
            g.setColour(tint.withAlpha(.7f));g.drawVerticalLine(roundToInt(handlePos.x),r.getY(),r.getBottom());
            g.setColour(tint);g.fillEllipse(handlePos.x-5,handlePos.y-5,10,10);
        }
        label(g,"0 s",{22,h-151,110,26},keyWhite);
        label(g,String(plan.overlap*.5,3)+" s",{w/2-80,h-151,160,26},keyWhite,Justification::centred);
        label(g,String(plan.overlap,3)+" s",{w-182,h-151,160,26},keyWhite,Justification::centredRight);
        label(g,"Fade Out",{22,h-112,92,29},warning);
        label(g,"Fade In",{w/2+10,h-112,88,29},accent);
        label(g,String(plan.overlap*fadeOut.getValue()*.01,4)+" s",{22,h-86,w/2-40,24},keyWhite);
        label(g,String(plan.overlap*fadeIn.getValue()*.01,4)+" s",{w/2+10,h-86,w/2-36,24},keyWhite);
        g.setColour(line);g.drawHorizontalLine(h-57,0,(float)w);
        label(g,ko("곡선은 두 파트의 반대쪽 페이드에도 적용됩니다."),{22,h-46,w-326,29},keyWhite);
    }
    void mouseDown(const MouseEvent& e)override{
        if(!ready())return;
        const float a=e.position.getDistanceFrom(handle(true)),b=e.position.getDistanceFrom(handle(false));
        if(jmin(a,b)>15)return;
        drag=a<b?0:1;grabKeyboardFocus();
    }
    void mouseDrag(const MouseEvent& e)override{
        if(drag<0||!ready())return;
        const auto r=graph();
        const double f=jlimit(0.,1.,(e.position.x-r.getX())/(double)r.getWidth());
        (drag?fadeIn:fadeOut).setValue(100*(drag?f:1.-f),sendNotificationSync);
    }
    void mouseUp(const MouseEvent&)override{drag=-1;}
    bool keyPressed(const KeyPress& key)override{
        if(key==KeyPress::escapeKey){exitPanel();return true;}
        if(key==KeyPress::returnKey){commit();return true;}
        return false;
    }
};

class AudioEditor final : public Component,public TooltipClient,private Timer {
    Studio& studio;
    ThreadPool workers{1};
    cliptools::WaveDetail detail;
    struct GainScan {
        std::shared_ptr<const AudioAsset> source;
        int track=-1,part=-1;
        uint64_t generation=0;
        std::atomic<bool> cancel{false},done{false};
        float peak=0;
        void run(int first,int count){
            AudioBuffer<float> page;
            for(int i=0;i<count&&!cancel;i+=cliptools::scanFrames){
                int n=jmin(cliptools::scanFrames,count-i);
                if(!source->readRegion(first+i,n,page)){peak=-1;return;}
                peak=jmax(peak,page.getMagnitude(0,n));
            }
        }
    };
    std::shared_ptr<GainScan> gainScan;
    bool streaming=false,awaitingOverview=false;
    int overviewTick=0;
    std::array<Slider,6> values;
    TextButton play{ko("재생")},reverse{"Reverse"},normalise{"Normalize"},split{ko("나누기")},crop{ko("선택만 유지")};
    TextButton cross{"Crossfade"},silence{ko("음소거")},minus{"-"},plus{"+"},fit{ko("전체")};
    ComboBox curve;
    using Tools=cliptools::ToolPanel;
    TextButton basicTab{ko("기본")},warpTab{"Warp"},compTab{"Comp"};
    Tools tools;
    TextButton crossTab{ko("페이드 연결")};
    CrossfadePanel crossPanel{studio};
    TextButton pitchTab{ko("Time · Pitch")};
    cliptools::TimePitchPanel22 pitchPanel{studio};
    TextButton spectralTab{ko("스펙트럼")};
    spectral23::Panel spectralPanel{studio};
    CrossfadePlan currentPair()const{
        auto* t=studio.track();
        if(!t||!clip()||studio.busy()||studio.audio.isRecording()||studio.audio.midiRecording())return {};
        const auto plan=planCrossfade(studio.project,*t,studio.selectedAudio);
        if(!plan.valid()||!studio.audio.asset(plan.before.file)||!studio.audio.asset(plan.after.file))return {};
        return plan;
    }
    void setMode(Tools::Mode mode,bool pair=false,bool pitch=false,bool spectral=false){
        const bool basic=mode==Tools::basic&&!pair&&!pitch&&!spectral;
        spectralTab.setToggleState(spectral,dontSendNotification);
        if(!spectral)spectralPanel.hide();
        pitchTab.setToggleState(pitch,dontSendNotification);
        if(!pitch)pitchPanel.hide();
        if(!basic){detail.clear();stopGainScan();}
        crossTab.setToggleState(pair,dontSendNotification);
        if(!pair)crossPanel.setVisible(false);
        for(auto* b:{&play,&reverse,&normalise,&split,&crop,&cross,&silence,&minus,&plus,&fit})b->setVisible(basic);
        for(auto& v:values)v.setVisible(basic);
        curve.setVisible(basic);
        basicTab.setToggleState(basic,dontSendNotification);
        warpTab.setToggleState(mode==Tools::timing,dontSendNotification);
        compTab.setToggleState(mode==Tools::takes,dontSendNotification);
        tools.show(mode);
        if(basic&&isShowing())grabKeyboardFocus();
        repaint();
    }
    Range<double> visible{0,1},selectionRange;
    double anchor=0,dragX=0,dragOffset=0,lastHead=-1;
    uint64_t seen=0;
    enum Gesture {none,range,slide,fadeIn,fadeOut} gesture=none;
    bool fadeChanged=false;
    int editing=-1;
    bool updating=false,blocked=false;
    bool isBlocked()const{return studio.busy()||studio.audio.isRecording()||studio.audio.midiRecording();}
    String file;
    int track=-1,part=-1;
    Rectangle<float> wave()const{return {22,191,(float)getWidth()-44,(float)getHeight()-274};}
    Rectangle<float> map()const{return {22,(float)getHeight()-62,(float)getWidth()-44,40};}
    AudioClip* clip() const{return studio.audioClip();}
    double beat(double f)const{
        auto* c=clip();if(!c)return 0;
        const auto& p=studio.project;
        const double t=p.secondsAt(c->start);
        return p.beatAtSeconds(t+f*(p.secondsAt(c->start+p.audioLength(*c))-t));
    }
    double fraction(double position)const{
        auto* c=clip();if(!c)return -1;
        const auto& p=studio.project;
        const double t=p.secondsAt(c->start);
        return (p.secondsAt(position)-t)/jmax(.000001,p.secondsAt(c->start+p.audioLength(*c))-t);
    }
    float xAt(double f)const{return wave().getX()+wave().getWidth()*(f-visible.getStart())/visible.getLength();}
    double at(float x)const{return jlimit(0.,1.,visible.getStart()+visible.getLength()*(x-wave().getX())/wave().getWidth());}
    void caption(Graphics& g,String text,Rectangle<int> bounds,Colour colour=ink,Justification align=Justification::centredLeft)const{
        g.setFont(FontOptions(14));g.setColour(colour);g.drawText(displayText(text),bounds,align,true);
    }
    void zoom(double factor,double where){
        const double len=jlimit(.001,1.,visible.getLength()*factor);
        const double pos=jlimit(0.,1.-len,where-(where-visible.getStart())*len/visible.getLength());
        visible={pos,pos+len};repaint();
    }
    void scrollBy(double amount){
        const double len=visible.getLength(),pos=jlimit(0.,1.-len,visible.getStart()-amount*len*.5);
        if(pos!=visible.getStart()){visible={pos,pos+len};repaint();}
    }
    void commit(){
        studio.changed(true);sync();repaint();
    }
    void stopGainScan(){
        if(!gainScan)return;
        gainScan->cancel=true;gainScan.reset();
        normalise.setButtonText("Normalize");
    }
    void applyNormalise(float peak){
        auto* c=clip();
        if(!c||isBlocked())return;
        if(!std::isfinite(peak)||peak<0){studio.showError(ko("오디오 파일을 읽지 못했습니다."));return;}
        if(!peak){studio.showStatus(ko("선택한 파트에 소리가 없습니다."));return;}
        const float gain=jmin(4.f,.95f/peak);
        if(c->gain==gain)return;
        studio.checkpoint();c->gain=gain;commit();
    }
    void normalisePart(){
        if(gainScan){stopGainScan();return;}
        const auto* c=clip();if(!c||isBlocked())return;
        auto source=studio.audio.asset(c->file);
        if(!source||source->frames()<1)return;
        const int start=jlimit(0,source->frames()-1,roundToInt(c->sourceOffset*source->sampleRate));
        const int n=jlimit(1,source->frames()-start,roundToInt(c->duration*source->sampleRate));
        if(!source->stream){applyNormalise(source->samples.getMagnitude(start,n));return;}
        gainScan=std::make_shared<GainScan>();
        gainScan->source=std::move(source);
        gainScan->track=studio.selectedTrack;gainScan->part=studio.selectedAudio;
        gainScan->generation=studio.revision();
        normalise.setButtonText(ko("분석 취소"));
        workers.addJob([job=gainScan,start,n]{
            try{job->run(start,n);}catch(...){job->peak=-1;}
            job->done=true;
        });
    }
    void pollSource(){
        if(spectralPanel.isVisible()||pitchPanel.isVisible()||tools.isVisible()||crossPanel.isVisible())return;
        if(!streaming&&!gainScan)return;
        const auto* current=clip();
        auto source=current?studio.audio.asset(current->file):nullptr;
        if(gainScan){
            if(gainScan->source!=source||isBlocked()||gainScan->generation!=studio.revision()||
               studio.selectedTrack!=gainScan->track||studio.selectedAudio!=gainScan->part)
                stopGainScan();
            else if(gainScan->done.load()&&editing<0&&gesture==none){
                const float peak=gainScan->peak;
                stopGainScan();applyNormalise(peak);return;
            }
        }
        if(!source||!source->stream){detail.clear();return;}
        if(awaitingOverview&&++overviewTick%6==0){
            awaitingOverview=!source->thumbnailReady();
            if(!awaitingOverview)repaint(364,0,getWidth()-364,44);
            repaint(wave().getSmallestIntegerContainer());repaint(map().getSmallestIntegerContainer());
        }
        const double segment=current->reversed?1-visible.getEnd():visible.getStart();
        if(detail.poll(workers,source,current->sourceOffset+current->duration*segment,
                       current->duration*visible.getLength(),roundToInt(wave().getWidth())))
            repaint(wave().getSmallestIntegerContainer());
    }
    bool validLength(const AudioClip& c)const{
        const double seconds=studio.project.secondsAt(c.start+studio.project.audioLength(c))-studio.project.secondsAt(c.start);
        auto source=studio.audio.asset(c.file);
        return source&&seconds>=.001&&c.duration>=.001&&c.sourceOffset>=0&&c.sourceOffset+c.duration<=source->duration()+1.e-6
            &&(!c.needsStretch()||seconds*source->sampleRate*source->channels()*sizeof(float)<=128.*1024*1024);
    }
    void adjust(int index){
        auto* c=clip();if(!c||updating)return;
        AudioClip candidate=*c;
        const auto a=studio.audio.asset(c->file);if(!a)return;
        const double v=values[index].getValue();
        switch(index){
            case 0:candidate.sourceOffset=jlimit(0.,jmax(0.,a->duration()-.001),v);
                candidate.duration=jmin(candidate.duration,a->duration()-candidate.sourceOffset);break;
            case 1:candidate.duration=jmin(v,a->duration()-candidate.sourceOffset);break;
            case 2:candidate.fadeIn=v;break;
            case 3:candidate.fadeOut=v;break;
            case 4:candidate.gain=(float)v;break;
            case 5:candidate.transpose=(float)v;break;
        }
        if(!validLength(candidate)){sync();return;}
        candidate.fadeIn=jmin(candidate.fadeIn,candidate.duration);
        candidate.fadeOut=jmin(candidate.fadeOut,candidate.duration);
        studio.checkpoint();*c=candidate;
        if(index<2)selectionRange={};
        commit();
    }
    void sync(){
        if(updating||gesture!=none||editing>=0)return;
        const ScopedValueSetter<bool> lock(updating,true);
        blocked=isBlocked();
        seen=studio.revision();auto* c=clip();
        auto source=c?studio.audio.asset(c->file):nullptr;
        streaming=source&&source->stream;
        if(!streaming)detail.clear();
        awaitingOverview=streaming&&!source->thumbnailReady();
        const bool ok=c&&source;
        for(auto* b:{&play,&reverse,&normalise,&split,&crop,&cross,&silence,&minus,&plus,&fit})b->setEnabled(ok);
        for(auto& s:values)s.setEnabled(ok);
        curve.setEnabled(ok);
        pitchTab.setEnabled(ok&&!blocked);spectralTab.setEnabled(ok&&!blocked);
        if(!ok){crossTab.setEnabled(false);repaint();return;}
        if(c->file!=file||studio.selectedTrack!=track||part!=studio.selectedAudio){
            track=studio.selectedTrack;part=studio.selectedAudio;file=c->file;visible={0,1};selectionRange={};anchor=0;
        }
        values[0].setRange(0,jmax(.001,source->duration()-.001),.001);
        values[1].setRange(.001,jmax(.002,source->duration()-c->sourceOffset),.001);
        values[2].setRange(0,jmax(.001,c->duration),.001);
        values[3].setRange(0,jmax(.001,c->duration),.001);
        const double v[]{c->sourceOffset,c->duration,c->fadeIn,c->fadeOut,c->gain,c->transpose};
        for(int i=0;i<6;++i)values[i].setValue(v[i],dontSendNotification);
        reverse.setToggleState(c->reversed,dontSendNotification);silence.setToggleState(c->muted,dontSendNotification);
        curve.setSelectedId(c->fadeShape+1,dontSendNotification);
        const bool eligible=currentPair().valid();
        cross.setEnabled(eligible);
        crossTab.setEnabled(eligible);
        crossTab.setTooltip(ko(eligible?"겹친 구간의 두 페이드 비율과 곡선 편집":
                                "같은 트랙의 두 오디오 파트가 끝에서만 1 ms 이상 겹쳐야 합니다."));
        crop.setEnabled(selectionRange.getLength()*c->duration>=.001);
        repaint();
    }
    void timerCallback()override{
        crossPanel.sync();
        if(seen!=studio.revision()||studio.selectedTrack!=track||studio.selectedAudio!=part||
           blocked!=isBlocked())sync();
        pollSource();
        const double head=studio.audio.position();
        const bool playing=studio.audio.isPlaying();
        play.setToggleState(playing,dontSendNotification);
        play.setButtonText(playing?ko("일시정지"):ko("재생"));
        if(!spectralPanel.isVisible()&&!pitchPanel.isVisible()&&!tools.isVisible()&&!crossPanel.isVisible()&&head!=lastHead){
            for(double b:{lastHead,head})if(b>=0){
                const double f=fraction(b);if(f>=0&&f<=1)repaint(roundToInt(xAt(f))-2,160,5,getHeight()-220);
            }
            lastHead=head;
        }
    }
public:
    explicit AudioEditor(Studio& s):studio(s),tools(s){
        setOpaque(true);
        addChildComponent(tools);addChildComponent(crossPanel);addChildComponent(pitchPanel);
        addChildComponent(spectralPanel);
        spectralTab.setComponentID("audioSpectral23");
        spectralTab.setTooltip(ko("주파수 대역과 파형 편집 · 노이즈 감소"));
        spectralTab.onClick=[this]{
            if(spectralPanel.isVisible())return;
            if(!spectralPanel.show(selectionRange)){
                studio.showStatus(ko("원본을 확인하세요. 128 MiB를 넘는 파트는 먼저 나누세요."));return;
            }
            setMode(Tools::basic,false,false,true);
        };
        spectralPanel.exitPanel=[this]{setMode(Tools::basic);sync();};
        pitchTab.setComponentID("audioTimePitch");
        pitchTab.setTooltip(ko("길이 비율 · Beats · Pitch · Formant"));
        pitchTab.onClick=[this]{
            if(pitchPanel.isVisible())return;
            if(!pitchPanel.show()){studio.showStatus(ko("오디오 원본과 길이를 확인하세요."));return;}
            setMode(Tools::basic,false,true);
        };
        pitchPanel.exitPanel=[this]{setMode(Tools::basic);sync();};
        editor21::style(play,"play");
        play.setTitle(ko("재생 · 일시정지"));
        play.setTooltip(ko("선택 구간 시작점부터 재생 · 일시정지   Space"));
        editor21::style(curve);
        curve.setScrollWheelEnabled(false);
        for(auto& value:values)editor21::style(value);
        for(auto* action:{&reverse,&normalise,&split,&crop,&cross,&silence,&minus,&plus,&fit})editor21::style(*action);
        minus.setTooltip(ko("파형 축소"));plus.setTooltip(ko("파형 확대"));fit.setTooltip(ko("전체 파형 보기"));
        for(auto* tab:{&basicTab,&warpTab,&compTab,&crossTab,&pitchTab,&spectralTab}){
            editor21::style(*tab,"nav");
            tab->setWantsKeyboardFocus(false);addAndMakeVisible(tab);
        }
        basicTab.setToggleState(true,dontSendNotification);
        basicTab.onClick=[this]{setMode(Tools::basic);};
        warpTab.onClick=[this]{setMode(Tools::timing);};
        compTab.onClick=[this]{setMode(Tools::takes);};
        basicTab.setComponentID("audioBasic");warpTab.setComponentID("audioWarp");compTab.setComponentID("audioComp");reverse.setComponentID("audioReverse");crop.setComponentID("audioCrop");fit.setComponentID("audioFit");crossTab.setComponentID("crossfadeTab");
        crossTab.onClick=[this]{
            if(crossPanel.isVisible())return;
            auto pair=currentPair();
            if(!pair.valid())return;
            setMode(Tools::basic,true);
            crossPanel.start(std::move(pair));
        };
        crossPanel.exitPanel=[this]{setMode(Tools::basic);sync();};
        tools.exitToBasic=[this]{visible={0,1};selectionRange={};anchor=0;setMode(Tools::basic);sync();};
        setWantsKeyboardFocus(true);
        const StringArray titles{"Offset (s)","Length (s)","Fade in (s)","Fade out (s)","Gain","Pitch (st)"};
        for(int i=0;i<6;++i){
            auto& v=values[i];addAndMakeVisible(v);v.setTitle(titles[i]);
            v.setSliderStyle(Slider::LinearHorizontal);v.setTextBoxStyle(Slider::TextBoxRight,false,62,24);
            v.setScrollWheelEnabled(false);v.setWantsKeyboardFocus(false);
            v.onDragStart=[this,i]{editing=i;};
            v.onDragEnd=[this,i]{if(editing==i){editing=-1;adjust(i);}};
            v.onValueChange=[this,i]{if(editing<0)adjust(i);};
        }
        values[4].setRange(0,4,.01);values[4].setDoubleClickReturnValue(true,1);
        values[5].setRange(-24,24,.01);values[5].setDoubleClickReturnValue(true,0);
        values[5].setTooltip(ko("음높이 · 반음 단위, 0.01은 1 cent\n더블클릭하면 원래 음높이로 복원"));
        addAndMakeVisible(curve);curve.addItemList({"Linear","Equal Power","Exponential"},1);
        curve.onChange=[this]{if(auto* c=clip()){studio.checkpoint();c->fadeShape=curve.getSelectedItemIndex();commit();}};
        for(auto* b:{&play,&reverse,&normalise,&split,&crop,&cross,&silence,&minus,&plus,&fit}){
            b->setWantsKeyboardFocus(false);addAndMakeVisible(b);
        }
        reverse.onClick=[this]{if(auto* c=clip()){studio.checkpoint();c->reversed=!c->reversed;commit();}};
        silence.onClick=[this]{if(auto* c=clip()){studio.checkpoint();c->muted=!c->muted;commit();}};
        play.onClick=[this]{if(!studio.audio.isPlaying()&&clip())studio.audio.seek(beat(selectionRange.isEmpty()?anchor:selectionRange.getStart()));studio.togglePlayback();};
        normalise.setComponentID("audioNormalize");
        normalise.onClick=[this]{normalisePart();};
        split.onClick=[this]{studio.splitPart(studio.audio.position());visible={0,1};selectionRange={};sync();};
        crop.onClick=[this]{
            auto* c=clip();if(!c||selectionRange.isEmpty())return;
            auto copy=*c;
            if(!trimAudio(studio.project,copy,beat(selectionRange.getStart()),beat(selectionRange.getEnd())))return;
            studio.checkpoint();*c=copy;visible={0,1};selectionRange={};commit();
        };
        crop.setTooltip(ko("파형을 드래그해 선택한 구간만 유지\n원본 파일은 그대로 보존"));
        cross.setTooltip(ko("같은 트랙에서 양 끝이 겹치는 두 파트를 Equal Power로 연결"));
        cross.onClick=[this]{
            const auto plan=currentPair();
            if(!plan.valid()||!plan.differs(*studio.track()))return;
            studio.checkpoint();plan.write(*studio.track());commit();
        };
        fit.onClick=[this]{visible={0,1};repaint();};
        minus.onClick=[this]{zoom(2,(visible.getStart()+visible.getEnd())*.5);};plus.onClick=[this]{zoom(.5,(visible.getStart()+visible.getEnd())*.5);};
        setSize(1100,620);sync();startTimerHz(24);
    }
    ~AudioEditor()override{stopTimer();stopGainScan();detail.clear();}
    void resized() override {
        const int w=(getWidth()-36)/6;
        for(int i=0;i<6;i++)values[i].setBounds(16+i*w,65,w-8,28);
        basicTab.setBounds(22,7,68,28);warpTab.setBounds(95,7,71,28);compTab.setBounds(171,7,73,28);
        crossTab.setBounds(249,7,111,28);pitchTab.setBounds(365,7,121,28);spectralTab.setBounds(491,7,101,28);
        tools.setBounds(0,44,getWidth(),getHeight()-44);
        crossPanel.setBounds(tools.getBounds());pitchPanel.setBounds(tools.getBounds());spectralPanel.setBounds(tools.getBounds());
        int x=22;
        auto place=[&](Component& c,int width){c.setBounds(x,110,width,29);x+=width+6;};
        place(play,35);x+=8;
        place(split,64);place(crop,99);x+=10;
        place(reverse,78);place(normalise,91);place(silence,71);x+=10;
        place(cross,94);place(curve,146);
        x=getWidth()-144;place(minus,29);place(fit,51);place(plus,29);
    }
    String getTooltip()override{
        auto pos=getMouseXYRelative();
        if(pos.y<44&&pos.x>=596)if(auto* c=clip())return displayText(c->name)+"\n"+displayText(c->file);
        return {};
    }
    void paint(Graphics& g) override{
        g.fillAll(editor21::base);
        g.setColour(editor21::surface);g.fillRect(0,0,getWidth(),43);
        g.setColour(editor21::divider);g.drawHorizontalLine(43,0.f,(float)getWidth());
        auto* c=clip();auto source=c?studio.audio.asset(c->file):nullptr;
        if(!source){caption(g,ko("오디오 원본을 찾을 수 없습니다"),getLocalBounds(),muted,Justification::centred);return;}

        const double length=studio.project.secondsAt(beat(1))-studio.project.secondsAt(c->start);
        const auto badge=source->stream?(source->thumbnailReady()?String("Stream    "):ko("파형 읽는 중    ")):String();
        const auto summary=badge+String(length,3)+" s    "+String(studio.project.audioLength(*c),2)+" beats    "+String(source->sampleRate/1000.,1)+" kHz";
        const int right=getWidth()-22;
        const int summaryWidth=jmin(right-662,roundToInt(GlyphArrangement::getStringWidth(Font{FontOptions(14.f)},summary))+8);
        caption(g,c->name,{602,9,right-summaryWidth-610,25},ink);
        caption(g,summary,{right-summaryWidth,9,summaryWidth,25},editor21::secondary,Justification::centredRight);
        if(spectralPanel.isVisible()||pitchPanel.isVisible()||tools.isVisible()||crossPanel.isVisible())return;
        g.setColour(editor21::surface);g.fillRect(0,101,getWidth(),47);
        g.setColour(editor21::divider);
        for(auto* item:{&play,&crop,&silence})g.drawVerticalLine(item->getRight()+8,115,134);
        for(auto& v:values)caption(g,v.getTitle(),v.getBounds().translated(5,-24),editor21::secondary);
        auto r=wave(),m=map();
        g.setColour(editor21::inset);g.fillRect(r);g.fillRect(m);
        g.setColour(editor21::divider);
        for(int i=0;i<=8;++i){
            const float x=r.getX()+i*r.getWidth()/8.f;g.drawVerticalLine(roundToInt(x),r.getY(),r.getBottom());
            if(i<8)caption(g,String((visible.getStart()+visible.getLength()*i/8.)*length,3)+" s",
                        {roundToInt(x)+4,159,100,24},keyWhite);
        }
        g.setColour(editor21::divider);g.drawHorizontalLine(roundToInt(r.getCentreY()),r.getX(),r.getRight());
        const double segment=c->reversed?1-visible.getEnd():visible.getStart();
        detail.draw(g,*source,r,c->sourceOffset+c->duration*segment,c->duration*visible.getLength(),c->muted?keyWhite:accent,c->reversed);
        drawWave(g,*source,m,c->sourceOffset,c->duration,keyWhite,c->reversed);
        g.setColour(accent.withAlpha(.2f));g.fillRect(m.withX(m.getX()+visible.getStart()*m.getWidth()).withWidth(visible.getLength()*m.getWidth()));
        g.setColour(accent);g.drawRect(m.withX(m.getX()+visible.getStart()*m.getWidth()).withWidth(visible.getLength()*m.getWidth()),1.f);
        g.saveState();g.reduceClipRegion(r.toNearestInt());
        if(!selectionRange.isEmpty()){
            g.setColour(accent.withAlpha(.22f));g.fillRect(xAt(selectionRange.getStart()),r.getY(),xAt(selectionRange.getEnd())-xAt(selectionRange.getStart()),r.getHeight());
        }
        g.setColour(warning);
        const auto redraw=g.getClipBounds();
        if(redraw.isEmpty()){g.restoreState();return;}
        Path fades;
        const int from=jmax((int)r.getX(),redraw.getX()-2),to=jmin((int)r.getRight(),redraw.getRight()+2);
        for(int x=from;x<=to;++x){
            float y=r.getBottom()-audioFade(*c,c->duration*at(x))*(r.getHeight()-6);
            if(x==from)fades.startNewSubPath(x,y);else fades.lineTo(x,y);
        }
        g.strokePath(fades,PathStrokeType(1.6f));
        for(double f:{c->fadeIn/c->duration,1.-c->fadeOut/c->duration})g.fillEllipse(xAt(f)-5,r.getY()+1,11,11);
        g.setColour(ink);g.drawVerticalLine(roundToInt(xAt(fraction(studio.audio.position()))),r.getY(),r.getBottom());
        g.restoreState();
    }
    void mouseDown(const MouseEvent& e)override{
        if(spectralPanel.isVisible()||pitchPanel.isVisible()||crossPanel.isVisible()||tools.isVisible())return;
        grabKeyboardFocus();auto* c=clip();if(!c)return;
        if(map().contains(e.position)){gesture=slide;dragX=e.x;dragOffset=visible.getStart();return;}
        if(!wave().contains(e.position))return;
        anchor=at(e.position.x);
        if(e.y<wave().getY()+23){
            if(std::abs(xAt(c->fadeIn/c->duration)-e.x)<14)gesture=fadeIn;
            else if(std::abs(xAt(1.-c->fadeOut/c->duration)-e.x)<14)gesture=fadeOut;
            if(gesture!=none){fadeChanged=false;return;}
        }
        gesture=range;selectionRange={};studio.audio.seek(beat(anchor));repaint();
    }
    void mouseDrag(const MouseEvent& e)override{
        auto* c=clip();if(!c)return;
        const double current=at(e.position.x);
        if(spectralPanel.isVisible()||pitchPanel.isVisible()||tools.isVisible()||crossPanel.isVisible())return;
        if(gesture==range)selectionRange={jmin(anchor,current),jmax(anchor,current)};
        else if(gesture==slide){
            const double off=jlimit(0.,1.-visible.getLength(),dragOffset+(e.x-dragX)/map().getWidth());
            visible={off,off+visible.getLength()};
        }else if(gesture==fadeIn||gesture==fadeOut){
            auto& value=gesture==fadeIn?c->fadeIn:c->fadeOut;
            const double next=(gesture==fadeIn?current:1.-current)*c->duration;
            if((!fadeChanged&&current==anchor)||next==value)return;
            if(!fadeChanged){studio.checkpoint();fadeChanged=true;}
            value=next;
        }
        repaint();
    }
    void mouseUp(const MouseEvent&)override{
        const bool update=fadeChanged;
        gesture=none;fadeChanged=false;
        if(update)commit();else sync();
    }
    void mouseWheelMove(const MouseEvent& e,const MouseWheelDetails& w)override{
        if(spectralPanel.isVisible()||pitchPanel.isVisible()||tools.isVisible()||crossPanel.isVisible())return;
        if(e.mods.isCommandDown()){
            if(w.deltaY!=0&&!w.isInertial)zoom(std::exp(-1.55*w.deltaY),at(e.position.x));
        }else scrollBy(std::abs(w.deltaX)>std::abs(w.deltaY)?w.deltaX:w.deltaY);
    }
    bool keyPressed(const KeyPress& key)override{
        if(spectralPanel.isVisible())return spectralPanel.keyPressed(key);
        if(pitchPanel.isVisible())return pitchPanel.keyPressed(key);
        if(crossPanel.isVisible())return crossPanel.keyPressed(key);
        if(tools.isVisible())return tools.keyPressed(key);
        if(key.getKeyCode()==KeyPress::spaceKey){play.triggerClick();return true;}
        if(key.getKeyCode()==KeyPress::escapeKey){
            if(!selectionRange.isEmpty()){selectionRange={};sync();return true;}
            if(auto* win=findParentComponentOfClass<DocumentWindow>())win->closeButtonPressed();
            return true;
        }
        if((key.getKeyCode()==KeyPress::deleteKey||key.getKeyCode()==KeyPress::backspaceKey)&&!selectionRange.isEmpty()){
            studio.showStatus(ko("구간만 지우려면 ‘나누기’로 자른 뒤 Playlist에서 삭제하세요."));return true;
        }
        return studio.keyPressed(key);
    }
};
}
Component* makeAudioEditor(Studio& studio){return new AudioEditor(studio);}
}

namespace hw {
bool verifyStreamEdits19(const AudioAsset& source){
    // The large-file test uses two isolated boundary markers. Address both
    // ends without materialising any part other than a bounded working page.
    using namespace cliptools;
    if(!source.stream||source.frames()<scanFrames+4096||source.channels()!=2||source.sampleRate!=48000)return false;
    auto close=[](double a,double b){return std::abs(a-b)<1.e-5;};
    if(!close(source.magnitude(0,256),.25f)||!close(source.magnitude(source.frames()-256,256),.5f))return false;
    Project p;p.bpm=120;p.rebuildTimeline();
    AudioClip clip;clip.file="stream-fixture";clip.start=.125;clip.duration=source.duration();clip.fadeIn=clip.fadeOut=0;
    if(!validFileRegion(p,clip,source))return false;
    const auto ref=std::shared_ptr<const AudioAsset>(&source,[](const AudioAsset*){});
    Assets media{{clip.file,ref}};
    AudioBuffer<float> output;
    std::atomic<bool> cancelled=false;
    // Give the marker 62.5 ms of leading silence to avoid preview ramps.
    if(!preview(p,{clip},media,0,.125,48000,output,cancelled)||
       !close(output.getSample(0,3000),.25*.7)||!close(output.getSample(1,3000),-.125*.7))return false;
    clip.reversed=true;
    if(!preview(p,{clip},media,0,.125,48000,output,cancelled)||
       !close(output.getSample(0,3000),-.5*.7)||!close(output.getSample(1,3000),.125*.7))return false;
    if(!preview(p,{clip},media,0,.125,44100,output,cancelled)||output.getMagnitude(0,output.getNumSamples())<.01f)return false;
    constexpr int count=scanFrames+2048;
    clip.sourceOffset=(source.frames()-count)/source.sampleRate;
    clip.duration=count/source.sampleRate;
    auto rev=detect(source,clip,cancelled);
    if(rev.empty()||rev.front().at!=0)return false;
    clip.reversed=false;auto fwd=detect(source,clip,cancelled);
    if(fwd.empty()||!close(fwd.back().at*count,count-1))return false;
    auto stretched=stretchAsset(source,clip,clip.duration);
    return stretched&&stretched->frames()==count&&std::isfinite(stretched->samples.getMagnitude(0,count));
}

bool verifyAudioEditor12(){
    using namespace cliptools;
    Project p;p.bpm=120;p.tempos={{2,60}};p.rebuildTimeline();
    {
        // Overlap starts before the tempo change and ends afterwards.
        Track pair;pair.instrument="audio";pair.audioClips.resize(2);
        auto& a=pair.audioClips[1];auto& b=pair.audioClips[0];
        a.duration=4;a.start=0;a.stretchBeats=3;a.fadeIn=.017;a.reversed=true;
        b.duration=1.5;b.start=1;b.stretchBeats=4;b.fadeOut=.04;
        auto plan=planCrossfade(p,pair,0);
        if(!plan.valid()||plan.left!=1||plan.right!=0||std::abs(plan.overlap-1.5)>1.e-8||
           std::abs(plan.fullOut-3.)>1.e-8||std::abs(plan.fullIn-1.5*1.5/3.5)>1.e-8)return false;
        if(plan.adjust(3,20,40)||plan.adjust(1,0,100)||plan.adjust(1,40,101))return false;
        if(!plan.adjust(2,50.,25.)||!plan.differs(pair)||a.fadeOut!=.005||b.fadeIn!=.005)return false;
        plan.write(pair);
        if(plan.differs(pair)||a.fadeOut!=1.5||std::abs(b.fadeIn-plan.fullIn*.25)>1.e-8||
           a.fadeShape!=2||b.fadeShape!=2||a.fadeIn!=.017||b.fadeOut!=.04||!a.reversed||
           std::abs(audioFade(a,a.duration-a.fadeOut*.5)-.25f)>1.e-6f)return false;
        if(!plan.adjust(0,100.,100.)||std::abs(audioFade(plan.after,plan.fullIn*.5)-.5f)>1.e-6f)return false;
        if(!crossfadeAudio(p,pair,1)||a.fadeShape!=1||b.fadeShape!=1||a.fadeOut!=3.)return false;
        pair.frozenFile="frozen";if(planCrossfade(p,pair,0).valid())return false;
        pair.frozenFile.clear();b.muted=true;if(planCrossfade(p,pair,1).valid())return false;
        b.muted=false;b.stretchBeats=.5;if(planCrossfade(p,pair,1).valid())return false;
        b.stretchBeats=4;auto third=b;third.start=2;pair.audioClips.push_back(third);
        if(planCrossfade(p,pair,0).valid()||planCrossfade(p,pair,1).valid())return false;
    }
    auto data=std::make_shared<AudioAsset>();data->sampleRate=48000;
    data->samples.setSize(2,144000);data->samples.clear();
    data->samples.setSample(0,2400,1.f); // Outside the source crop.
    data->samples.setSample(0,48000,.8f);
    data->samples.setSample(1,72000,.7f);
    data->samples.setSample(0,96000,.025f);
    std::atomic<bool> cancel{false};
    AudioClip base;base.file="pin-test.wav";base.duration=2;base.sourceOffset=.5;
    base.stretchBeats=3;base.fadeIn=.005;base.fadeOut=.009;
    auto almost=[](double a,double b){return std::abs(a-b)<1.e-6;};
    auto onsets=detect(*data,base,cancel);
    auto result=filter(onsets,50,base.duration);
    if(result.size()!=2||!almost(result[0],.25)||!almost(result[1],.5)||filter(onsets,100,2).size()!=3)return false;
    cancel=true;if(!detect(*data,base,cancel).empty())return false;cancel=false;
    base.reversed=true;
    auto rev=filter(detect(*data,base,cancel),50,2);
    if(rev.size()!=2||!almost(rev[0],.5-1./96000)||!almost(rev[1],.75-1./96000))return false;
    Pins pins{{.25,.5},{.6,.7}};
    Pieces pieces;
    if(!warp(p,base,pins,pieces)||pieces.size()!=3||!almost(pieces[0].sourceOffset,2)||
       !almost(pieces[0].duration,.5)||!almost(pieces[1].start,2)||
       !almost(pieces.back().sourceOffset,.5)||!almost(endOf(p,pieces.back()),3)||
       !pieces.back().reversed||pieces.back().fadeOut!=.009||pieces.front().fadeIn!=.005)return false;
    for(double f:{0.,.16,.42,.6,.83,1.})
        if(!almost(f,mapFraction(pins,mapFraction(pins,f),true)))return false;
    if(warp(p,base,{{.7,.75},{.76,.6}},pieces)||warp(p,base,{{.2,.003}},pieces)||pieces.size()!=3)return false;
    base.reversed=false;base.stretchBeats=0;
    if(!warp(p,base,{{.25,.25},{.5,.5}},pieces)||pieces.size()!=3||
       pieces[0].fadeOut!=0||pieces[1].fadeIn!=0||pieces[1].stretchBeats!=0||
       !almost(pieces[2].sourceOffset,1.5)||!almost(endOf(p,pieces.back()),3))return false;
    auto other=base;other.sourceOffset=1;other.duration=1.5;other.reversed=true;other.muted=true;
    std::vector<Lane> lanes{{0,"Base",base,data,0,1},{1,"Other",other,data,0,.75}};
    const auto marks=choose({{}},1,.25,.6);
    if(marks.size()!=3||choose(marks,0,.2,.7)!=Cuts{{}}||
       choose(marks,1,.4,.65).size()!=3||choose(marks,0,.4,.5).size()!=5)return false;
    if(!comp(p,lanes,marks,.01,pieces)||pieces.size()!=3||
       !almost(pieces[1].sourceOffset,1.295)||!almost(pieces[1].duration,.71)||
       !almost(pieces[0].fadeOut,.01)||!almost(pieces[1].fadeIn,.01)||
       !almost(pieces[2].fadeIn,.01)||!almost(endOf(p,pieces.back()),3)||
       pieces[1].muted||!pieces[1].reversed||!other.muted)return false;
    if(comp(p,lanes,choose({{}},1,.5,.8),.01,pieces)||comp(p,lanes,{{7,0,1}},.01,pieces))return false;
    AudioBuffer<float> out;
    if(!preview(p,pieces,{{base.file,data}},0,2,48000,out,cancel)||out.getNumSamples()!=96000||
       out.getMagnitude(0,96000)>.51f)return false;
    AudioClip cut=base;cut.duration=.024;cut.sourceOffset=.99;
    auto stretched=stretchAsset(*data,cut,.036);
    if(!stretched||stretched->samples.getNumSamples()!=1728||!std::isfinite(stretched->samples.getMagnitude(0,1728)))return false;
    auto& track=p.tracks.emplace_back();track.instrument="audio";track.audioClips=pieces;
    Project loaded;if(decode(encode(p),loaded).failed())return false;
    return loaded.tracks.front().audioClips.size()==3&&loaded.tracks.front().audioClips[1].reversed;
}
}
