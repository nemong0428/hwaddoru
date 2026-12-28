#pragma once
#include "AudioTools12.h"
#include "EditorStyle21.h"
#include "Editors.h"

namespace hw::cliptools {
// Edit against a stable source snapshot. The UI never processes a long clip in
// a control callback, and a cancelled job cannot write over a later selection.
class TimePitchPanel22 final:public Component,private Timer {
    static String tr22(const char* s){return String::fromUTF8(s);}
    Studio& studio;
    ThreadPool pool{1};
    AudioClip base,draft;
    std::shared_ptr<const AudioAsset> source;
    int track=-1,part=-1;
    uint64_t revision=0;
    uint64 previewToken=0;
    double previewRate=0,cursor=0,head=-1,heardLength=0;
    bool updating=false;
    struct Render {
        std::atomic<bool> cancel{false},done{false};
        bool commit=false,success=false,original=false;
        std::shared_ptr<AudioAsset> audio;
        AudioBuffer<float> preview;
    };
    std::shared_ptr<Render> running;
    Slider ratio,pitch,formant;
    TextEditor beats;
    ComboBox mode;
    TextButton preserve{tr22("Formant 유지")},natural{tr22("원래 길이")},reset{tr22("초기화")},
        apply{tr22("적용")},cancel{tr22("취소")},preview{tr22("변경 후")},dry{tr22("변경 전")};
    String status;
    bool current()const{
        return source&&studio.selectedTrack==track&&studio.selectedAudio==part&&studio.audioClip()&&
            studio.revision()==revision&&studio.audio.asset(base.file)==source&&!studio.busy()&&
            !studio.audio.isRecording()&&!studio.audio.midiRecording();
    }
    bool valid()const{
        if(!current()||!validFileRegion(studio.project,draft,*source))return false;
        auto scale=span(studio.project,draft)/draft.duration;
        return std::isfinite(scale)&&scale>=.24999999&&scale<=4.00000001;
    }
    bool altered()const{
        return base.stretchBeats!=draft.stretchBeats||base.transpose!=draft.transpose||
            base.formant!=draft.formant||base.preserveFormant!=draft.preserveFormant||base.stretchMode!=draft.stretchMode;
    }
    Rectangle<int> wave()const{return {26,47,getWidth()-52,getHeight()-327};}
    void stop(){
        if(running)running->cancel=true;
        running.reset();
        if(previewToken)studio.audio.stopSamplePreview(previewToken);
        previewToken=0;head=-1;
        dry.setToggleState(false,dontSendNotification);preview.setToggleState(false,dontSendNotification);
        status.clear();
    }
    void refresh(){
        const bool good=valid();
        apply.setEnabled(good&&altered()&&!running);
        preview.setEnabled(good&&(!running||!running->commit));
        dry.setEnabled(current()&&(!running||!running->commit));
        if(!good)status=tr22("길이 25~400%와 처리 용량 128 MiB 한도를 확인하세요.");
        repaint();
    }
    void sync(){
        const ScopedValueSetter<bool> lock(updating,true);
        ratio.setValue(100.*span(studio.project,draft)/draft.duration,dontSendNotification);
        beats.setText(String(studio.project.audioLength(draft),5),false);
        pitch.setValue(draft.transpose,dontSendNotification);
        formant.setValue(draft.formant,dontSendNotification);
        mode.setSelectedId(draft.stretchMode+1,dontSendNotification);
        preserve.setToggleState(draft.preserveFormant,dontSendNotification);
        refresh();
    }
    bool applyBeats(){
        if(updating||!current())return false;
        auto text=beats.getText().trim();
        if(text==String(studio.project.audioLength(draft),5))return true;
        stop();
        auto candidate=draft;
        auto value=text.getDoubleValue();
        if(text.isEmpty()||!text.containsOnly("0123456789.")||text.indexOfChar('.')!=text.lastIndexOfChar('.')||
           !std::isfinite(value)||value<=0||value>65536.-candidate.start){
            refresh();status=tr22("Beat 길이를 양수로 입력하세요.");return false;
        }
        candidate.stretchBeats=value;
        double ratioValue=span(studio.project,candidate)/candidate.duration;
        if(ratioValue<.24999999||ratioValue>4.00000001){
            refresh();status=tr22("길이는 원본의 25~400% 안에서 지정하세요.");return false;
        }
        draft=candidate;sync();return true;
    }
    void change(){
        if(updating||!current())return;
        stop();draft.formant=(float)formant.getValue();draft.transpose=(float)pitch.getValue();
        draft.preserveFormant=preserve.getToggleState();draft.stretchMode=mode.getSelectedId()-1;
        refresh();
    }
    void commit(const std::shared_ptr<AudioAsset>& rendered){
        if(!valid()||!altered()||(draft.needsStretch()&&!rendered))return;
        if(rendered){
            const double seconds=draft.stretchBeats>0?span(studio.project,draft):draft.duration;
            studio.audio.cacheEditedAudio(draft,seconds,rendered);
        }
        studio.checkpoint();*studio.audioClip()=draft;studio.changed(true);
        if(exitPanel)exitPanel();
    }
    void startJob(bool write,bool original=false){
        if(!current())return;
        const bool halt=!write&&(original?dry:preview).getToggleState();
        stop();if(halt){refresh();return;}
        if(!original&&!valid()){refresh();return;}
        if(write&&!draft.needsStretch()){commit({});return;}
        if(!write){
            if(studio.audio.isPlaying())studio.audio.setPlaying(false);
            previewToken=studio.audio.requestSamplePreview(previewRate);
            if(!previewToken)return;
            (original?dry:preview).setToggleState(true,dontSendNotification);
        }
        auto job=std::make_shared<Render>();running=job;
        job->commit=write;job->original=original;
        auto edited=original?base:draft;
        Project timeline;
        timeline.bpm=studio.project.bpm;timeline.tempos=studio.project.tempos;
        const auto seconds=edited.stretchBeats>0?span(timeline,edited):edited.duration;
        if(cursor>.999)cursor=0;
        heardLength=seconds;
        pool.addJob([job,media=source,edited,seconds,timeline=std::move(timeline),from=cursor,rate=previewRate]{
            try{
                if(job->commit){
                    job->audio=stretchAsset(*media,edited,seconds,&job->cancel);
                    job->success=job->audio!=nullptr;
                }else if(!job->cancel){
                    const auto start=timeline.secondsAt(edited.start);
                    job->success=cliptools::preview(timeline,{edited},{{edited.file,media}},
                        start+from*seconds,start+seconds,rate,job->preview,job->cancel);
                }
            }catch(...){job->success=false;}
            job->done=true;
        });
        status=write?tr22("오디오 처리 중…"):tr22("미리 듣기 준비 중…");refresh();
    }
    void timerCallback()override{
        if(!current()){if(exitPanel)exitPanel();return;}
        if(running){
            if(!running->done.load())return;
            auto job=std::move(running);
            if(!job->success){
                stop();status=job->commit?tr22("처리 실패 · 원본 유지됨"):tr22("미리 들을 수 있는 소리가 없습니다.");refresh();return;
            }
            if(job->commit){commit(job->audio);return;}
            if(!studio.audio.playSamplePreview(previewToken,job->preview,previewRate)){stop();refresh();return;}
            status=job->original?tr22("변경 전 재생 중"):tr22("변경 후 재생 중");refresh();
        }
        if(previewToken){
            const int i=studio.audio.samplePreviewPosition(previewToken);
            if(i<0){stop();refresh();return;}
            head=jmin(1.,cursor+i/(previewRate*heardLength));repaint(wave());
        }
    }
public:
    std::function<void()> exitPanel;
    explicit TimePitchPanel22(Studio& s):studio(s){
        setComponentID("timePitchPanel");setWantsKeyboardFocus(true);setOpaque(true);
        auto slider=[&](Slider& v,String id,double lo,double hi,double initial,String suffix){
            addAndMakeVisible(v);editor21::style(v);v.setComponentID(id);
            v.setSliderStyle(Slider::LinearHorizontal);v.setTextBoxStyle(Slider::TextBoxRight,false,98,26);
            v.setRange(lo,hi,.01);v.setDoubleClickReturnValue(true,initial);v.setScrollWheelEnabled(false);
            v.setTextValueSuffix(suffix);v.setWantsKeyboardFocus(false);
        };
        slider(ratio,"stretchRatio",25.,400.,100.," %");
        slider(pitch,"stretchPitch",-24.,24.,0.," st");
        slider(formant,"stretchFormant",-12.,12.,0.," st");
        pitch.onValueChange=formant.onValueChange=[this]{change();};
        ratio.onValueChange=[this]{
            if(updating||!current())return;
            stop();
            auto& p=studio.project;
            const double value=ratio.getValue();
            draft.stretchBeats=value==100.?0:p.beatAtSeconds(p.secondsAt(draft.start)+draft.duration*value*.01)-draft.start;
            beats.setText(String(p.audioLength(draft),5),false);refresh();
        };
        addAndMakeVisible(beats);editor21::style(beats);
        beats.setComponentID("stretchBeats");beats.setInputRestrictions(12,"0123456789.");
        beats.onReturnKey=[this]{if(applyBeats()&&isShowing())grabKeyboardFocus();};
        beats.onFocusLost=[this]{if(isVisible())applyBeats();};
        beats.onEscapeKey=[this]{sync();if(isShowing())grabKeyboardFocus();};
        addAndMakeVisible(mode);editor21::style(mode);mode.setComponentID("stretchMode");
        mode.addItemList({"Balanced","Percussion","Sustained"},1);mode.setScrollWheelEnabled(false);
        mode.onChange=[this]{change();};
        for(auto* b:{&preserve,&natural,&reset,&apply,&cancel,&dry,&preview}){
            addAndMakeVisible(b);b->setWantsKeyboardFocus(false);editor21::style(*b,b==&reset||b==&cancel?"text":"field");
        }
        apply.setComponentID("stretchApply");cancel.setComponentID("stretchCancel");
        preserve.setComponentID("stretchPreserve");preserve.setClickingTogglesState(true);
        preserve.setTooltip(tr22("Pitch를 바꿀 때 원래 공명 대역 유지\nFormant 값으로 추가 조절"));
        preserve.onClick=[this]{change();};
        natural.onClick=[this]{stop();draft.stretchBeats=0;sync();};
        reset.onClick=[this]{stop();draft=base;draft.transpose=draft.formant=0;draft.stretchBeats=0;
            draft.preserveFormant=false;draft.stretchMode=0;sync();};
        apply.onClick=[this]{if(applyBeats())startJob(true);};
        dry.onClick=[this]{startJob(false,true);};preview.onClick=[this]{if(applyBeats())startJob(false);};
        cancel.onClick=[this]{if(exitPanel)exitPanel();};
    }
    ~TimePitchPanel22()override{hide();}
    void hide(){stopTimer();setVisible(false);stop();source.reset();}
    bool show(){
        auto* c=studio.audioClip();auto* t=studio.track();
        if(!t||!c||studio.busy()||studio.audio.isRecording()||studio.audio.midiRecording())return false;
        source=studio.audio.asset(c->file);
        if(!source||!validFileRegion(studio.project,*c,*source))return false;
        track=studio.selectedTrack;part=studio.selectedAudio;revision=studio.revision();
        cursor=0;base=draft=*c;stop();sync();setVisible(true);toFront(false);startTimerHz(24);
        if(isShowing())grabKeyboardFocus();
        return true;
    }
    void resized()override{
        int w=getWidth(),h=getHeight();
        dry.setBounds(w-228,8,97,29);preview.setBounds(w-125,8,99,29);
        const int x=w/2+23;
        ratio.setBounds(134,h-254,w/2-159,32);
        pitch.setBounds(134,h-202,w/2-159,32);
        formant.setBounds(134,h-150,w/2-159,32);
        beats.setBounds(x+82,h-252,w-x-248,28);natural.setBounds(w-156,h-253,130,30);
        mode.setBounds(x+82,h-202,w-x-108,31);
        preserve.setBounds(x+82,h-150,w-x-108,31);
        reset.setBounds(w-324,h-50,90,30);cancel.setBounds(w-226,h-50,90,30);apply.setBounds(w-128,h-50,102,30);
    }
    void paint(Graphics& g)override{
        const int w=getWidth(),h=getHeight(),x=w/2+23;
        using namespace studio_ui;
        auto label=[&](String text,int left,int y,int width,Colour col=ink){
            g.setColour(col);g.setFont(FontOptions(14.f));
            g.drawText(text,left,y,width,26,Justification::centredLeft,true);
        };
        g.fillAll(editor21::base);
        if(!source)return;
        const auto& p=studio.project;
        double length=span(p,draft);
        label("Time Stretch     "+String(base.duration,3)+" s    →    "+String(length,3)+" s      "+
            String(p.audioLength(draft),3)+" beats",26,10,w-268,accent);
        auto bounds=wave();g.setColour(editor21::inset);g.fillRect(bounds);
        drawWave(g,*source,bounds.toFloat().reduced(0,4),base.sourceOffset,base.duration,accent,base.reversed);
        g.setColour(editor21::divider);
        for(int i=1;i<8;++i)g.drawVerticalLine(bounds.getX()+bounds.getWidth()*i/8,bounds.getY(),bounds.getBottom());
        g.setColour(ink);
        g.drawVerticalLine(bounds.getX()+roundToInt(bounds.getWidth()*(head<0?cursor:head)),bounds.getY(),bounds.getBottom());
        g.setColour(editor21::divider);g.drawVerticalLine(w/2,h-254,h-120);g.drawHorizontalLine(h-63,0.f,float(w));
        label(tr22("길이 비율"),26,h-251,100,editor21::secondary);
        label("Pitch",26,h-199,100,editor21::secondary);
        label("Formant",26,h-147,100,editor21::secondary);
        label("Beats",x,h-251,78,editor21::secondary);
        label(tr22("분석 모드"),x,h-199,78,editor21::secondary);
        label(tr22("공명"),x,h-147,78,editor21::secondary);
        const char* descriptions[]={"Balanced    일반적인 오디오에 알맞습니다.",
            "Percussion    짧은 분석 구간으로 타격음의 어택을 살립니다.",
            "Sustained    긴 분석 구간으로 지속음의 주파수를 세밀하게 분리합니다."};
        label(tr22(descriptions[jlimit(0,2,draft.stretchMode)]),26,h-103,w-52,editor21::secondary);
        label(status.isEmpty()?tr22("파형을 클릭해 미리 듣기 위치를 정하세요."):status,26,h-48,w-360,status.isEmpty()?editor21::secondary:accent);
    }
    void mouseDown(const MouseEvent& e)override{
        auto area=wave();if(!area.contains(e.getPosition())||!current())return;
        stop();cursor=(e.x-area.getX())/(double)area.getWidth();refresh();
    }
    bool keyPressed(const KeyPress& key)override{
        if(key==KeyPress::escapeKey){if(running||previewToken){stop();refresh();}else if(exitPanel)exitPanel();return true;}
        if(key==KeyPress::returnKey){if(apply.isEnabled())startJob(true);return true;}
        if(key==KeyPress::spaceKey){if(preview.isEnabled())startJob(false);return true;}
        return false;
    }
};
}
