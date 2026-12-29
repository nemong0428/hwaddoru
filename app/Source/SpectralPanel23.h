#pragma once
#include "Spectral23.h"
#include "EditorStyle21.h"
#include "Studio.h"
namespace hw::spectral23 {
using namespace studio_ui;
class Panel final:public Component,private Timer {
    static String tr23(const char* s){return String::fromUTF8(s);}
    Studio& studio;
    ThreadPool pool{1};
    AudioClip base;
    Crop crop;
    std::shared_ptr<const AudioAsset> source;
    int track=-1,part=-1;
    uint64_t revision=0;
    double rate=0,listenRate=0;
    uint64 token=0;
    Range<int> view;
    Edit edit;
    String message;
    int anchor=-1;
    float anchorHz=-1;
    bool discard=false,scanned=false;
    TextButton all{tr23("전체")},noise{tr23("노이즈 학습")},zoom{tr23("선택 확대")},
        dry{tr23("변경 전")},wet{tr23("변경 후")},cancel{tr23("취소")},apply{tr23("적용")};
    ComboBox mode,channel;
    Slider db;
    std::array<TextEditor,4> fields;
    struct Source {
        AudioBuffer<float> wave;
        Image graph;
        Range<int> view;
        std::vector<Range<float>> envelope;
        std::atomic<bool> stop{false},done{false};
        bool ok=false;
        static float toHz(double nyquist,float y){
            return float(40.*(std::pow(1.+nyquist/40.,1.-y)-1.));
        }
        // Compact logarithmic spectrogram. Keep narrow peaks visible even
        // when a screen row spans several FFT bins. Do not sum stereo phase.
        bool compute(const AudioAsset& asset,Crop region,bool reverse,int selected){
            if(!region.read(asset,wave,stop))return false;
            region.orient(wave,reverse);
            // Keep repaint/selection drags independent of the source size.
            constexpr int width=768,height=288;
            const int columns=jmin(4096,view.getLength());
            envelope.resize((size_t)columns);
            for(int x=0;x<columns;++x){
                if(stop)return false;
                int first=view.getStart()+int(int64(x)*view.getLength()/columns);
                int end=view.getStart()+int(int64(x+1)*view.getLength()/columns);
                float lo=0,hi=0;
                for(int c=0;c<wave.getNumChannels();++c)if(selected<0||selected==c){
                    auto r=wave.findMinMax(c,region.prefix+first,end-first);
                    lo=jmin(lo,r.getStart());hi=jmax(hi,r.getEnd());
                }
                envelope[(size_t)x]={lo,hi};
            }
            graph=Image(Image::RGB,width,height,true,SoftwareImageType());
            Image::BitmapData pixels(graph,Image::BitmapData::writeOnly);
            auto fft=std::make_unique<Transform>();
            std::array<int,height+1> bounds{};
            for(int y=0;y<=height;++y)bounds[y]=jlimit(0,bins-1,roundToInt(toHz(asset.sampleRate*.5,y/float(height))*size/asset.sampleRate));
            std::array<Colour,256> palette{};
            for(int i=0;i<256;++i){
                const float t=i/255.f;
                palette[i]=t<.45f?keyBlack.interpolatedWith(Colour(0xff5f4b8b),t/.45f):
                    t<.83f?Colour(0xff5f4b8b).interpolatedWith(accent,(t-.45f)/.38f):
                            accent.interpolatedWith(warning,(t-.83f)/.17f);
            }
            for(int x=0;x<width;++x){
                if(stop)return false;
                const int start=view.getStart()+int(int64(x)*view.getLength()/width)-size/2;
                Curve powerByBin{};
                for(int i=0;i<wave.getNumChannels();++i)if(selected<0||selected==i){
                    fft->analyse(wave.getReadPointer(i,region.prefix),region.length,start);
                    for(int k=0;k<bins;++k)powerByBin[k]=jmax(powerByBin[k],fft->level(k));
                }
                for(int y=0;y<height;++y){
                    auto high=*std::max_element(powerByBin.begin()+bounds[y+1],powerByBin.begin()+bounds[y]+1);
                    auto d=Decibels::gainToDecibels(std::sqrt(high)*3.141593f/size,-90.f);
                    pixels.setPixelColour(x,y,palette[jlimit(0,255,roundToInt(255*(d+90)/90))]);
                }
            }
            region.orient(wave,reverse);
            return true;
        }
    };
    struct Render {
        std::atomic<bool> stop{false},done{false};
        File dest;
        bool saved=false,ok=false,write=false;
        AudioBuffer<float> preview;
        ~Render(){if(saved)dest.deleteFile();}
    };
    std::shared_ptr<Source> data;
    std::shared_ptr<Render> running;
    bool current()const{
        auto* c=studio.audioClip();
        return source&&studio.selectedTrack==track&&studio.selectedAudio==part&&c&&c->file==base.file&&
            studio.revision()==revision&&studio.audio.asset(base.file)==source&&!studio.busy()&&
            !studio.audio.isRecording()&&!studio.audio.midiRecording();
    }
    bool ready()const{return data&&data->done&&data->ok;}
    Rectangle<int> waveRect()const{return {60,54,getWidth()-82,jmax(51,(getHeight()-210)/3)};}
    Rectangle<int> graphRect()const{
        auto top=waveRect().getBottom()+3;
        return {60,top,getWidth()-82,getHeight()-top-154};
    }
    int xAt(int t)const{
        auto r=waveRect();return r.getX()+roundToInt(double(t-view.getStart())*r.getWidth()/view.getLength());
    }
    int at(int x)const{
        auto r=waveRect();return view.getStart()+roundToInt(double(view.getLength())*jlimit(0.,1.,double(x-r.getX())/r.getWidth()));
    }
    float hz(int y)const{
        auto r=graphRect();
        return jlimit(0.f,float(rate*.5),Source::toHz(rate*.5,jlimit(0.f,1.f,float(y-r.getY())/r.getHeight())));
    }
    int yAt(float frequency)const{
        auto r=graphRect();return r.getBottom()-roundToInt(r.getHeight()*std::log1p(frequency/40.)/std::log1p(rate/80.));
    }
    void stop(){
        if(running)running->stop=true;
        running.reset();
        if(token)studio.audio.stopSamplePreview(token);
        token=0;message.clear();
        dry.setToggleState(false,dontSendNotification);wet.setToggleState(false,dontSendNotification);
    }
    void scan(){
        if(!source)return;
        stop();anchor=-1;scanned=false;
        if(data)data->stop=true;
        data=std::make_shared<Source>();data->view=view;
        pool.addJob([job=data,asset=source,region=crop,reverse=base.reversed,selected=edit.channel]{
            try{job->ok=job->compute(*asset,region,reverse,selected);}catch(...){job->ok=false;}
            job->done=true;
        });
        refresh();
    }
    bool spectral()const{return edit.action==band||edit.action==denoise;}
    void refresh(){
        const bool available=ready()&&current(),canWrite=available&&edit.valid(crop.length,rate,source->channels());
        apply.setEnabled(canWrite&&!running);dry.setEnabled(available&&(!running||!running->write));
        wet.setEnabled(canWrite&&(!running||!running->write));
        noise.setEnabled(available&&edit.region.getLength()>=rate*.02);
        zoom.setEnabled(available&&edit.region.getLength()<view.getLength());
        fields[2].setEnabled(spectral());fields[3].setEnabled(spectral());
        db.setEnabled(edit.action!=repair);
        repaint();
    }
    void sync(){
        fields[0].setText(String(edit.region.getStart()),false);fields[1].setText(String(edit.region.getEnd()),false);
        fields[2].setText(String(edit.low,1),false);fields[3].setText(String(edit.high,1),false);
        refresh();
    }
    void readField(int i){
        if(discard||!isVisible()||!current())return;
        auto t=fields[i].getText().trim();
        if(t.isEmpty()||!t.containsOnly(i<2?"0123456789":"0123456789.")||t=="."||t.indexOfChar('.')!=t.lastIndexOfChar('.')){
            sync();return;
        }
        const double value=t.getDoubleValue();
        if(!std::isfinite(value)){sync();return;}
        stop();
        int frame=roundToInt(jlimit(0.,double(crop.length),value));
        if(i==0)edit.region.setStart(jmin(frame,edit.region.getEnd()-1));
        else if(i==1)edit.region.setEnd(jmax(frame,edit.region.getStart()+1));
        else if(i==2)edit.low=jlimit(0.f,jmax(0.f,edit.high-.1f),(float)value);
        else edit.high=jlimit(jmin(float(rate*.5),edit.low+.1f),float(rate*.5),(float)value);
        if(!view.contains(edit.region)){view={0,crop.length};scan();}
        sync();
    }
    void render(bool write,bool original=false){
        if(!ready()||!current())return;
        const bool halt=!write&&(original?dry:wet).getToggleState();
        stop();
        if(halt||(!original&&!edit.valid(crop.length,rate,source->channels()))){refresh();return;}
        if(!write){
            if(studio.audio.isPlaying())studio.audio.setPlaying(false);
            token=studio.audio.requestSamplePreview(listenRate);
            if(!token)return;
            (original?dry:wet).setToggleState(true,dontSendNotification);
        }
        running=std::make_shared<Render>();running->write=write;
        if(write)running->dest=studio.editMediaFolder23().getChildFile(Uuid().toString()+".wav");
        Project timeline;timeline.bpm=studio.project.bpm;timeline.tempos=studio.project.tempos;
        pool.addJob([job=running,capture=data,region=crop,settings=edit,clip=base,rateHz=rate,output=listenRate,
                     original,timeline=std::move(timeline)]()mutable{
            auto run=[&]() -> bool {
                if(job->stop)return false;
                auto audio=std::make_shared<AudioAsset>();audio->sampleRate=rateHz;
                audio->samples.makeCopyOf(capture->wave);
                if(!original&&!process(audio->samples,region,clip.reversed,rateHz,settings,job->stop))return false;
                if(job->write){
                    job->saved=spectral23::save(job->dest,audio->samples,rateHz,job->stop);
                    return job->saved;
                }
                clip.sourceOffset=jmax(0.,clip.sourceOffset-region.offset/rateHz);
                const auto length=cliptools::span(timeline,clip),start=timeline.secondsAt(clip.start);
                const auto begin=jmax(0.,length*settings.region.getStart()/region.length-.15);
                const auto end=jmin(length,length*settings.region.getEnd()/region.length+.15);
                const float boost=settings.action==repair?1.f:Decibels::decibelsToGain(jmax(0.f,settings.db));
                const float referencePeak=capture->wave.getMagnitude(region.prefix,region.length)*clip.gain*boost;
                const float sharedGain=jmin(.7f,.5f/jmax(1.e-9f,referencePeak));
                return cliptools::preview(timeline,{clip},{{clip.file,audio}},start+begin,start+end,output,job->preview,job->stop,sharedGain);
            };
            try{job->ok=run();}catch(...){job->ok=false;}
            job->done=true;
        });
        refresh();
    }
    void timerCallback()override{
        if(!current()){if(exitPanel)exitPanel();return;}
        if(data&&data->done&&!scanned){scanned=true;refresh();}
        if(running){
            if(!running->done)return;
            auto job=std::move(running);
            if(!job->ok){stop();message=tr23("처리할 수 없습니다. 원본을 유지합니다.");refresh();return;}
            if(job->write){
                auto error=studio.audio.importAsset(job->dest);
                if(error.failed()){message=error.getErrorMessage();refresh();return;}
                auto result=base;result.sourceOffset=jmax(0.,base.sourceOffset-crop.offset/rate);
                result.file=job->dest.getFullPathName();
                studio.checkpoint();*studio.audioClip()=result;job->saved=false;
                studio.changed(true);
                if(exitPanel)exitPanel();
                return;
            }
            if(!studio.audio.playSamplePreview(token,job->preview,listenRate)){stop();refresh();return;}
            refresh();
        }
        if(token&&studio.audio.samplePreviewPosition(token)<0){stop();refresh();}
    }
public:
    std::function<void()> exitPanel;
    explicit Panel(Studio& s):studio(s){
        setComponentID("spectrumPanel23");setWantsKeyboardFocus(true);setOpaque(true);
        for(auto* b:{&all,&noise,&zoom,&dry,&wet,&cancel,&apply}){
            addAndMakeVisible(b);b->setWantsKeyboardFocus(false);editor21::style(*b,b==&cancel?"text":"field");
        }
        all.setComponentID("spectrumAll23");noise.setComponentID("spectrumNoise23");zoom.setComponentID("spectrumZoom23");
        apply.getProperties().remove("hwTool");apply.setColour(TextButton::buttonColourId,studio_ui::accent);apply.setColour(TextButton::textColourOffId,studio_ui::keyBlack);
        apply.setComponentID("spectrumApply23");cancel.setComponentID("spectrumCancel23");
        dry.setComponentID("spectrumBefore23");wet.setComponentID("spectrumAfter23");
        for(auto* b:{&mode,&channel}){addAndMakeVisible(b);editor21::style(*b);b->setScrollWheelEnabled(false);}
        mode.setComponentID("spectrumMode23");channel.setComponentID("spectrumChannel23");
        mode.addItemList({tr23("대역 Gain"),tr23("노이즈 감소"),tr23("구간 Gain"),tr23("클릭 복구")},1);
        mode.onChange=[this]{stop();edit.action=(Action)mode.getSelectedId();
            if(edit.action==denoise&&edit.db>=0){edit.db=-12;db.setValue(-12,dontSendNotification);}refresh();};
        channel.onChange=[this]{edit.channel=channel.getSelectedId()-2;scan();};
        all.onClick=[this]{stop();edit.region={0,crop.length};edit.low=0;edit.high=float(rate*.5);
            if(view!=edit.region){view=edit.region;scan();}sync();};
        zoom.onClick=[this]{view=edit.region;scan();};
        noise.onClick=[this]{stop();edit.noise=edit.region;mode.setSelectedId(denoise,sendNotificationSync);
            edit.region={0,crop.length};edit.low=0;edit.high=float(rate*.5);
            if(view!=edit.region){view=edit.region;scan();}
            message=tr23("학습 구간 지정됨 · 줄일 영역을 선택하세요.");sync();};
        noise.setTooltip(tr23("잡음만 있는 구간을 20 ms 이상 선택하세요.\n학습한 대역별 잡음을 기준으로 감쇠합니다."));
        all.setTooltip(tr23("전체 시간과 주파수 범위 선택"));
        for(int i=0;i<4;++i){
            auto& f=fields[i];addAndMakeVisible(f);editor21::style(f);f.setComponentID("spectrumField"+String(i));
            f.setInputRestrictions(i<2?9:10,i<2?"0123456789":"0123456789.");f.setSelectAllWhenFocused(true);
            f.onReturnKey=[this,i]{readField(i);if(isShowing())grabKeyboardFocus();};
            f.onFocusLost=[this,i]{readField(i);};f.onEscapeKey=[this]{sync();if(isShowing())grabKeyboardFocus();};
            f.setTitle(tr23(i==0?"시작 샘플":i==1?"끝 샘플 직전까지":i==2?"하한 Hz":"상한 Hz"));
        }
        addAndMakeVisible(db);editor21::style(db);db.setComponentID("spectrumDb23");
        db.setSliderStyle(Slider::LinearHorizontal);db.setTextBoxStyle(Slider::TextBoxRight,false,84,26);
        db.setRange(-96.,18.,.1);db.setDoubleClickReturnValue(true,-12);db.setTextValueSuffix(" dB");db.setScrollWheelEnabled(false);
        db.onValueChange=[this]{stop();edit.db=(float)db.getValue();refresh();};
        apply.onClick=[this]{render(true);};cancel.onClick=[this]{if(exitPanel)exitPanel();};
        dry.onClick=[this]{render(false,true);};wet.onClick=[this]{render(false);};
    }
    ~Panel()override{hide();}
    void hide(){
        discard=true;stopTimer();stop();if(data)data->stop=true;
        data.reset();source.reset();setVisible(false);
    }
    bool show(Range<double> selection){
        auto* c=studio.audioClip();
        if(!c||studio.busy()||studio.audio.isRecording()||studio.audio.midiRecording())return false;
        source=studio.audio.asset(c->file);
        if(!source||!crop.init(*source,*c)){source.reset();return false;}
        rate=source->sampleRate;track=studio.selectedTrack;part=studio.selectedAudio;revision=studio.revision();
        base=*c;view={0,crop.length};edit={};edit.region=view;edit.high=float(rate*.5);
        if(!selection.isEmpty()){
            int i=jlimit(0,crop.length-1,roundToInt(selection.getStart()*crop.length));
            int j=jlimit(i+1,crop.length,roundToInt(selection.getEnd()*crop.length));edit.region={i,j};
        }
        channel.clear(dontSendNotification);channel.addItem(source->channels()==2?"Stereo":"Mono",1);
        if(source->channels()==2)channel.addItemList({"L","R"},2);
        channel.setSelectedId(1,dontSendNotification);channel.setEnabled(source->channels()==2);
        mode.setSelectedId(band,dontSendNotification);db.setValue(edit.db,dontSendNotification);
        discard=false;scan();sync();setVisible(true);toFront(false);startTimerHz(24);
        if(isShowing())grabKeyboardFocus();return true;
    }
    void resized()override{
        const int w=getWidth(),h=getHeight();
        mode.setBounds(18,10,140,28);channel.setBounds(165,10,91,28);noise.setBounds(265,10,119,28);
        zoom.setBounds(394,10,97,28);all.setBounds(498,10,72,28);
        dry.setBounds(w-224,10,99,28);wet.setBounds(w-117,10,99,28);
        const int fieldWidth=jmin(148,(w-314)/4);
        for(int i=0;i<4;++i)fields[i].setBounds(18+i*fieldWidth,h-96,fieldWidth-10,26);
        db.setBounds(18+4*fieldWidth,h-96,w-36-4*fieldWidth,26);
        cancel.setBounds(w-220,h-46,95,29);apply.setBounds(w-114,h-46,96,29);
    }
    void paint(Graphics& g)override{
        g.fillAll(editor21::base);if(!source)return;
        const int w=getWidth(),h=getHeight();
        auto label=[&](String t,int x,int y,int width,Colour c,int sz=13,int just=Justification::centredLeft){
            g.setColour(c);g.setFont(FontOptions((float)sz));g.drawText(t,x,y,width,22,just,true);
        };
        auto spec=graphRect(),wave=waveRect();
        g.setColour(editor21::inset);g.fillRect(spec);g.fillRect(wave);
        if(ready()){
            g.drawImage(data->graph,spec.toFloat(),RectanglePlacement::stretchToFit);
            const auto mid=wave.getCentreY();
            g.setColour(line);g.drawHorizontalLine(mid,(float)wave.getX(),(float)wave.getRight());
            int count=(int)data->envelope.size(),width=wave.getWidth();
            for(int i=0;i<width;++i){
                auto frame=[&](int n){return int(int64(count)*n/width);};
                int from=frame(i),to=jmax(from+1,frame(i+1));
                float low=0,high=0;
                for(int k=from;k<to;++k){
                    const auto range=data->envelope[(size_t)k];
                    low=jmin(low,range.getStart());high=jmax(high,range.getEnd());
                }
                const float radius=wave.getHeight()*.46f;
                g.setColour(accent);g.drawVerticalLine(wave.getX()+i,mid-jmin(1.f,high)*radius-.5f,mid-jmax(-1.f,low)*radius+.5f);
            }
            auto marker=[&](int from,int to,Colour c){
                int x=xAt(edit.region.getStart()),width=jmax(1,xAt(edit.region.getEnd())-x);
                auto box=Rectangle<int>(x,from,width,jmax(1,to-from)).getIntersection(wave.getUnion(spec));
                g.setColour(c.withAlpha(.14f));g.fillRect(box);g.setColour(c);g.drawRect(box,1);
            };
            marker(wave.getY(),wave.getBottom(),accent);
            if(spectral())marker(yAt(edit.high),yAt(edit.low),warning);
            if(edit.action==denoise&&!edit.noise.isEmpty()){
                int a=jmax(wave.getX(),xAt(edit.noise.getStart())),b=jmin(wave.getRight(),xAt(edit.noise.getEnd()));
                if(b>a){g.setColour(warning);g.fillRect(a,wave.getY(),b-a,3);}
            }
        }
        label("Hz",10,spec.getY()-22,40,muted,12,Justification::centredRight);
        int last=spec.getBottom()+24;
        for(int hz:{0,100,500,2000,8000,20000,40000}){
            if(hz>rate*.5)break;
            int y=yAt((float)hz);
            if(last-y<19)continue;last=y;
            label(hz>999?String(hz/1000)+"k":String(hz),4,y-11,46,muted,12,Justification::centredRight);
        }
        for(int i=0;i<=5;++i){
            int x=spec.getX()+spec.getWidth()*i/5;
            if(i>0&&i<5){g.setColour(ink.withAlpha(.12f));g.drawVerticalLine(x,float(spec.getY()),float(spec.getBottom()));}
            label(String(at(x)/rate,view.getLength()/rate<1.?4:2)+" s",x-(i==0?0:i==5?113:55),h-151,113,muted,12,
                i==0?Justification::centredLeft:i==5?Justification::centredRight:Justification::centred);
        }
        for(int i=0;i<4;++i){
            auto r=fields[i].getBounds();
            label(tr23(i==0?"시작 · 샘플":i==1?"끝 · 샘플":i==2?"하한 · Hz":"상한 · Hz"),r.getX(),r.getY()-24,r.getWidth(),i<2?accent:spectral()?warning:muted);
        }
        label(tr23(edit.action==denoise?"감쇠량":edit.action==repair?"보간 복구":"Gain"),db.getX(),h-120,db.getWidth(),ink);
        g.setColour(line);g.drawHorizontalLine(h-58,0.f,float(w));
        String info=message;
        if(!data||!data->done)info=tr23("스펙트럼 분석 중…");
        else if(!data->ok)info=tr23("원본을 읽지 못했습니다.");
        else if(running)info=tr23("처리 중…   Esc로 취소");
        else if(token)info=tr23("미리 듣는 중   ·   Space로 정지");
        else if(info.isEmpty()){
            if(!edit.valid(crop.length,rate,source->channels()))
                info=edit.action==repair?tr23("양쪽에 원본이 남도록 50 ms 이하의 구간을 선택하세요."):
                    edit.action==denoise&&edit.noise.isEmpty()?tr23("잡음만 있는 구간을 20 ms 이상 선택하고 ‘노이즈 학습’을 누르세요."):
                    edit.action==denoise?tr23("감쇠량을 음수로 설정하세요."):tr23("적용할 Gain과 주파수 범위를 확인하세요.");
            else info=String(1000.*edit.region.getLength()/rate,2)+tr23(" ms   ·   ")+
                (spectral()?tr23("스펙트럼을 드래그해 시간과 대역을 선택하세요."):tr23("파형 드래그로 구간 선택 · 방향키로 한 샘플씩 이동"));
        }
        label(info,18,h-43,w-258,accent);
    }
    void mouseDown(const MouseEvent& e)override{
        if(!ready()||!current())return;
        if(isShowing())grabKeyboardFocus();
        if(!waveRect().contains(e.getPosition())&&!graphRect().contains(e.getPosition()))return;
        stop();anchor=jmin(at(e.x),view.getEnd()-1);
        anchorHz=graphRect().contains(e.getPosition())&&spectral()?hz(e.y):-1;
        mouseDrag(e);
    }
    void mouseDrag(const MouseEvent& e)override{
        if(anchor<0||!ready()||!current())return;
        int end=at(e.x);edit.region={jmin(anchor,end),jmax(anchor+1,end)};
        if(anchorHz>=0){
            const auto b=hz(e.y),nyquist=float(rate*.5);
            edit.low=jmin(anchorHz,b,nyquist-1);edit.high=jmax(anchorHz,b,edit.low+1);
        }
        sync();
    }
    void mouseUp(const MouseEvent&)override{anchor=-1;}
    bool keyPressed(const KeyPress& k)override{
        if(k==KeyPress::escapeKey){
            if(token||running){stop();refresh();}else if(exitPanel)exitPanel();
            return true;
        }
        if(k==KeyPress::spaceKey){if(token){stop();refresh();}else render(false);return true;}
        const int delta=k.getKeyCode()==KeyPress::leftKey?-1:k.getKeyCode()==KeyPress::rightKey?1:0;
        if(delta&&source){
            stop();
            if(k.getModifiers().isShiftDown())edit.region.setEnd(jlimit(edit.region.getStart()+1,crop.length,edit.region.getEnd()+delta));
            else edit.region=edit.region.movedToStartAt(jlimit(0,crop.length-edit.region.getLength(),edit.region.getStart()+delta));
            if(!view.contains(edit.region)){view={0,crop.length};scan();}
            sync();return true;
        }
        return false;
    }
};
}
