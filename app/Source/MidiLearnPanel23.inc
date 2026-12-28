// Included once, after SampleBrowser.cpp.
namespace hw {
using namespace juce;
bool MidiLearn23::load(const File& file){
    if(!file.exists()){install({},false);return true;}
    if(file.isSymbolicLink()||file.getSize()>65536)return false;
    const auto root=JSON::parse(file.loadFileAsString());
    if(!root.isObject()||!root["version"].isInt()||(int)root["version"]!=1||!root["enabled"].isBool())return false;
    const auto* rows=root["bindings"].getArray();
    if(!rows||rows->size()!=count)return false;
    Map next{};
    for(int i=0;i<count;++i){
        const auto& r=rows->getReference(i);
        if(!r.isObject()||!r["code"].isInt()||!r["reverse"].isBool())return false;
        next[i]={(int)r["code"],(bool)r["reverse"]};
        if(next[i].reverse&&(!next[i].code||i>=mute))return false;
    }
    if(!valid(next))return false;
    install(next,(bool)root["enabled"]);
    return true;
}

bool MidiLearn23::save(const File& file,const Map& m,bool on){
    if(!valid(m)||file==File()||file.isSymbolicLink()||file.getParentDirectory().createDirectory().failed())return false;
    var root(new DynamicObject());
    root.getDynamicObject()->setProperty("version",1);
    root.getDynamicObject()->setProperty("enabled",on);
    Array<var> rows;
    for(int i=0;i<count;++i){
        if(m[i].reverse&&(!m[i].code||i>=mute))return false;
        var row(new DynamicObject());
        row.getDynamicObject()->setProperty("code",m[i].code);
        row.getDynamicObject()->setProperty("reverse",m[i].reverse);
        rows.add(row);
    }
    root.getDynamicObject()->setProperty("bindings",var(rows));
    TemporaryFile stage(file);
    if(!stage.getFile().replaceWithText(JSON::toString(root,true))||!stage.overwriteTargetFileWithTemporary())return false;
    install(m,on);
    return true;
}

namespace learn23 {
using namespace studio_ui;
using Learn=MidiLearn23;
static String str(const char* s){return String::fromUTF8(s);}
static String title(int i){
    static const char* const names[Learn::count]={"Level","Pan","Reverb Send","Reverb","Delay Mix","High-pass","Master Level","Mute","Solo","재생 · 일시정지","메트로놈"};
    return str(names[i]);
}
static String input(int code){
    if(!code)return str("미지정");
    return "Ch "+String(Learn::channel(code))+"    CC "+String(Learn::number(code));
}
static float* param(Studio& s,int i){
    if(i==Learn::master)return &s.project.master.gain;
    auto* t=s.track();if(!t)return nullptr;
    switch(i){
        case Learn::level:return &t->gain;
        case Learn::pan:return &t->pan;
        case Learn::send:return &t->send;
        case Learn::reverb:return &t->space;
        case Learn::delay:return &t->delayMix;
        case Learn::highPass:return &t->highPassHz;
        default:return nullptr;
    }
}
static float scale(int target,int raw){
    const float unit=raw*(1.f/127.f);
    switch(target){
        case Learn::level:case Learn::master:return 1.5f*unit*unit;
        case Learn::pan:return (raw-64)/(raw>64?63.f:64.f);
        case Learn::highPass:return 1000.f*unit*unit;
        default:return unit;
    }
}
class Panel final:public Component,private Timer {
    Studio& studio;
    Learn& link;
    File storage;
    ComboBox target,channel,controller;
    ToggleButton active,reverse;
    TextButton learn,assign,erase;
    String status,source;
    bool failed=false,listening=false;
    int row()const{return target.getSelectedId()-1;}
    int code()const{return Learn::key(channel.getSelectedId(),controller.getSelectedId()-1);}
    void message(String text,bool error=false){failed=error;status=text;repaint();}
    void endLearn(){
        listening=false;link.cancel();learn.setButtonText("MIDI Learn");
        learn.setToggleState(false,dontSendNotification);
    }
    void select(){
        endLearn();
        auto b=link.bindings()[row()];
        const int code=b.code?b.code:Learn::key(1,16+row());
        channel.setSelectedId(Learn::channel(code),dontSendNotification);
        controller.setSelectedId(Learn::number(code)+1,dontSendNotification);
        reverse.setToggleState(b.reverse,dontSendNotification);
        reverse.setEnabled(row()<Learn::mute);erase.setEnabled(b.code!=0);
        message(row()<Learn::mute?str("노브나 페이더를 움직이거나 Ch와 CC를 직접 선택하세요."):str("버튼을 누를 때 값이 64 이상이면 한 번 전환합니다."));
    }
    bool commit(const Learn::Map& m,bool on){
        endLearn();
        if(!link.save(storage,m,on)){
            active.setToggleState(link.enabled(),dontSendNotification);
            message(str("설정 저장 실패 · 기존 연결은 유지됩니다."),true);return false;
        }
        active.setToggleState(on,dontSendNotification);select();return true;
    }
    void timerCallback()override{
        auto observed=link.learned();
        if(listening&&observed>0){
            // Keep suppressing the learned CC until Apply, Cancel, or close.
            channel.setSelectedId(Learn::channel(observed),dontSendNotification);
            controller.setSelectedId(Learn::number(observed)+1,dontSendNotification);
            listening=false;learn.setButtonText(str("다시 인식"));learn.setToggleState(false,dontSendNotification);
            message(input(observed)+str(" 인식됨 · ‘연결’로 저장하세요. Esc로 취소할 수 있습니다."));
        }
        String t=studio.track()?studio.track()->name:str("선택 없음");
        if(source!=t){source=t;repaint();}
    }
public:
    Panel(Studio& s,File file):studio(s),link(s.audio.midiLearn23),storage(file){
        setOpaque(true);setWantsKeyboardFocus(true);
        for(auto* c:{&target,&channel,&controller}){
            editor21::style(*c);addAndMakeVisible(c);c->setScrollWheelEnabled(false);
        }
        for(auto* b:{&learn,&assign,&erase}){
            editor21::style(*b,"field");addAndMakeVisible(b);
        }
        addAndMakeVisible(active);addAndMakeVisible(reverse);
        target.setComponentID("learnTarget");channel.setComponentID("learnChannel");controller.setComponentID("learnCC");
        active.setComponentID("learnActive");reverse.setComponentID("learnReverse");
        learn.setComponentID("learnListen");assign.setComponentID("learnBind");erase.setComponentID("learnErase");
        target.setTitle(str("조절할 항목"));channel.setTitle(str("MIDI 채널"));controller.setTitle("MIDI CC");
        for(int i=0;i<Learn::count;++i)target.addItem(title(i),i+1);
        for(int i=1;i<=16;++i)channel.addItem("Ch "+String(i),i);
        for(int i=0;i<120;++i)if(Learn::allowed(i))controller.addItem("CC "+String(i),i+1);
        target.setSelectedId(1,dontSendNotification);
        active.setButtonText(str("매핑 사용"));reverse.setButtonText(str("방향 반전"));
        active.setToggleState(link.enabled(),dontSendNotification);
        learn.setClickingTogglesState(false);
        learn.setTooltip(str("오디오 설정에서 MIDI 입력을 먼저 켜세요.\n페달, Bank, RPN과 채널 모드 CC는 학습 대상에서 제외됩니다."));
        active.setTooltip(str("끄면 연결된 CC도 그대로 악기와 녹음으로 전달합니다."));
        assign.setButtonText(str("연결"));erase.setButtonText(str("연결 해제"));
        assign.setColour(TextButton::buttonColourId,accent);
        assign.setColour(TextButton::textColourOffId,bg);
        target.onChange=[this]{select();};
        auto manual=[this]{endLearn();message(str("‘연결’을 누르면 이 컴퓨터에 저장합니다."));};
        channel.onChange=manual;controller.onChange=manual;
        learn.onClick=[this]{
            if(listening){select();return;}
            link.arm();listening=true;learn.setButtonText(str("인식 취소"));learn.setToggleState(true,dontSendNotification);
            message(str("입력 대기 중 · MIDI 장치에서 노브나 버튼을 움직이세요."));
        };
        active.onClick=[this]{
            const bool on=active.getToggleState();
            if(commit(link.bindings(),on))message(on?str("매핑 켜짐"):str("매핑 꺼짐 · 모든 CC가 악기로 전달됩니다."));
        };
        assign.onClick=[this]{
            if(listening){message(str("CC를 입력하거나 인식을 취소하세요."),true);return;}
            auto m=link.bindings();
            for(int k=0;k<Learn::count;++k)
                if(k!=row()&&m[k].code==code()){
                    message(title(k)+str("에 연결된 CC입니다. 기존 연결을 먼저 해제하세요."),true);
                    return;
                }
            m[row()]={code(),reverse.getToggleState()&&row()<Learn::mute};
            if(commit(m,true))message(input(code())+str(" 연결됨 · ")+title(row()));
        };
        erase.onClick=[this]{
            auto m=link.bindings();m[row()]={};
            if(commit(m,link.enabled()))message(str("연결 해제됨 · ")+title(row()));
        };
        select();timerCallback();setSize(644,530);startTimerHz(12);
    }
    ~Panel()override{stopTimer();link.cancel();}
    bool keyPressed(const KeyPress& key)override{
        if(key.getKeyCode()==KeyPress::escapeKey&&link.learned()!=0){select();return true;}
        return false;
    }
    void resized()override{
        int w=getWidth();
        active.setBounds(w-142,12,128,30);
        target.setBounds(18,57,w-423,34);channel.setBounds(w-395,57,95,34);
        controller.setBounds(w-292,57,112,34);learn.setBounds(w-172,57,154,34);
        reverse.setBounds(16,100,134,31);erase.setBounds(w-272,100,125,31);assign.setBounds(w-139,100,121,31);
    }
    int height()const{return jlimit(21,37,(getHeight()-223)/Learn::count);}
    void mouseDown(const MouseEvent& e)override{
        if(e.y<188||e.y>=188+Learn::count*height())return;
        target.setSelectedId(1+(e.y-188)/height(),sendNotificationSync);
    }
    void paint(Graphics& g)override{
        int w=getWidth(),h=getHeight();
        g.fillAll(editor21::base);
        g.setColour(editor21::surface);g.fillRect(0,0,w,139);
        auto label=[&](String text,int x,int y,int width,Colour col,int size=14){
            g.setColour(col);g.setFont(FontOptions((float)size));g.drawText(text,x,y,width,22,Justification::centredLeft,true);
        };
        label("MIDI Learn",19,15,147,accent,18);
        label(str("선택 트랙   ")+source,171,15,w-335,keyWhite);
        label(status,20,145,w-40,failed?warning:accent);
        g.setColour(editor21::divider);g.drawHorizontalLine(177,18.f,(float)w-18);
        int step=height();
        for(int i=0;i<Learn::count;++i){
            int top=188+i*step,y=top+(step-22)/2;
            if(i==row()){g.setColour(selection);g.fillRect(16,top,w-32,step);}
            else if(i%2){g.setColour(editor21::surface);g.fillRect(16,top,w-32,step);}
            auto b=link.bindings()[i];
            label(title(i),26,y,w-413,i==row()?accent:ink);
            label(input(b.code),w-379,y,133,b.code?ink:editor21::secondary);
            label(i>=Learn::mute?str("버튼"):b.reverse?str("반전"):str("노브"),w-212,y,69,editor21::secondary,13);
            label(i==Learn::master||i>=Learn::play?str("프로젝트"):str("선택 트랙"),w-127,y,102,keyWhite,13);
        }
        label(str("오디오 설정에서 MIDI 입력을 켜세요. 연결된 CC는 악기와 녹음에서 제외됩니다."),18,h-31,w-36,editor21::secondary,13);
    }
};
}

void Studio::openMidiLearn23(){
    if(busy())return;
    openUtility(String::fromUTF8("MIDI Learn · 컨트롤러"),new learn23::Panel(*this,studioData("midi-learn-v1.json")));
    settingsWindow->setResizeLimits(584,474,1400,1080);
}
void Studio::pollMidiLearn23(){
    using L=MidiLearn23;
    auto& state=audio.midiLearn23;
    if(!state.enabled())return;
    for(int i=0;i<L::count;++i){
        int raw=state.consume(i);
        if(raw<0||busy()||audio.isRecording()||audio.midiRecording()||Component::getCurrentlyModalComponent()!=nullptr)continue;
        if(i>=L::mute){
            state.resetUndo();
            if(i==L::mute)toggleTrackMute();
            else if(i==L::solo)toggleTrackSolo();
            else if(i==L::play)togglePlayback();
            else if(i==L::metronome){checkpoint();project.metronome=!project.metronome;mixerChanged();}
            continue;
        }
        auto* dest=learn23::param(*this,i);
        if(!dest)continue;
        auto value=learn23::scale(i,raw);
        if(*dest==value)continue;
        const String id=i==L::master?project.master.id:track()->id;
        double now=Time::getMillisecondCounterHiRes();
        if(state.lastTarget!=i||state.lastGeneration!=revision()||state.lastTrack!=id||now-state.lastTime>450.)
            checkpoint();
        *dest=value;mixerChanged();
        state.lastTime=now;state.lastTarget=i;state.lastGeneration=revision();state.lastTrack=id;
    }
}
}
