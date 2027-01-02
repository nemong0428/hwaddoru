#include "AudioSettings28.h"
#include "Cues12.h"
#include "Studio.h"
#include "EditorStyle21.h"

namespace hw {
using namespace juce;
using out12::State;
using out12::Jack;

AudioEngine::CueView12 AudioEngine::cueView12(int k)const{
    const ScopedLock lock(guard);
    if(!isPositiveAndBelow(k,cues12->count))return {};
    const auto& m=cues12->mix[(size_t)k];
    return {(int)m.route.state,out12::nameOf(cues12->map.cue(cues12->device,m.name)),cues12->peaks[(size_t)k].load()};
}
String AudioEngine::mainJack12()const{
    const ScopedLock lock(guard);
    return out12::nameOf(cues12->map.main(cues12->device,cues12->active));
}
StringArray AudioEngine::outputNames12()const{
    auto* device=devices.getCurrentAudioDevice();
    auto names=device?device->getOutputChannelNames():StringArray();
    if(const int own=separate12;own>0&&names.size()>own)names.removeRange(own,names.size()-own);
    return names;
}
void AudioEngine::saveOutputs12(){
    String text;
    {const ScopedLock lock(guard);text=cues12->map.save();}
    if(outputFile12!=File())outputFile12.replaceWithText(text);
}
Result AudioEngine::openOutputs12(int left,int right){
    auto* device=devices.getCurrentAudioDevice();
    if(!device)return Result::fail(String::fromUTF8("오디오 설정에서 출력 장치를 켜세요."));
    if(isRecording()||midiRecording()||monitoring())return Result::fail(String::fromUTF8("녹음과 입력 모니터를 끝낸 뒤 바꿀 수 있습니다."));
    if(jmax(left,right)>=outputNames12().size())return Result::fail(String::fromUTF8("이 장치에 없는 출력입니다."));
    const auto on=device->getActiveOutputChannels();
    if(on[left]&&(right<0||on[right]))return Result::ok();
    const auto before=devices.getAudioDeviceSetup();
    auto setup=before;
    setup.useDefaultOutputChannels=false;setup.outputChannels=on;
    setup.outputChannels.setBit(left);if(right>=0)setup.outputChannels.setBit(right);
    auto error=devices.setAudioDeviceSetup(setup,true);
    device=devices.getCurrentAudioDevice();
    const auto now=device?device->getActiveOutputChannels():BigInteger();
    if(error.isEmpty()&&now[left]&&(right<0||now[right]))return Result::ok();
    devices.setAudioDeviceSetup(before,true);
    return Result::fail(error.isEmpty()?String::fromUTF8("장치가 이 출력을 열지 못했습니다."):error);
}
Result AudioEngine::connectCue12(const String& name,int left,int right){
    if(left>=0){
        {
            // Main stays where it is when lower channels are opened.
            const ScopedLock lock(guard);
            const auto main=cues12->map.main(cues12->device,cues12->active);
            if(main.overlaps({left,right}))return Result::fail(String::fromUTF8("메인이 쓰는 출력입니다."));
            cues12->map.setMain(cues12->device,main);
        }
        if(const auto r=openOutputs12(left,right);r.failed())return r;
    }
    {
        const ScopedLock lock(guard);
        cues12->map.assign(cues12->device,name,{left,right});cues12->resolve();
    }
    saveOutputs12();
    return Result::ok();
}
Result AudioEngine::connectMain12(int left,int right){
    if(const auto r=openOutputs12(left,right);r.failed())return r;
    {
        const ScopedLock lock(guard);
        cues12->map.setMain(cues12->device,{left,right});cues12->resolve();
    }
    saveOutputs12();
    return Result::ok();
}
void AudioEngine::releaseCue12(const String& name){
    const ScopedLock lock(guard);cues12->map.release(name);cues12->resolve();
}
void AudioEngine::renameCue12(const String& from,const String& to){
    {const ScopedLock lock(guard);cues12->map.rename(from,to);}
    saveOutputs12();
}
void AudioEngine::watchOutputs12(){
    if(devices.getCurrentAudioDevice())return;
    const ScopedLock lock(guard);
    if(cues12->active.isZero())return;
    cues12->active.clear();cues12->map.deviceLost();cues12->resolve();
}

namespace {
String ko(const char* s){return String::fromUTF8(s);}
using namespace studio_ui;

class CuePanel final:public Component,private ListBoxModel,private Timer {
    Studio& studio;
    ComboBox main,jack;
    TextButton add{"+"},remove{ko("삭제")},reopen{ko("다시 켜기")},copy{ko("메인 값 가져오기")},device{ko("오디오 설정…")};
    std::array<TextButton,limits21::cues> tabs;
    Label name;
    ToggleButton mute{"Mute"},click{ko("클릭")};
    Slider level,clickLevel;
    ListBox list{{},this};
    int chosen=0;
    uint64_t revision=0;
    bool started=false,dragging=false;
    String shownState,problem;
    StringArray outputs;
    float meter=0;
    std::vector<Jack> choices;
    bool locked()const{return studio.busy()||studio.audio.isRecording()||studio.audio.midiRecording();}
    CueMix* cue(){return isPositiveAndBelow(chosen,(int)studio.project.cues.size())?&studio.project.cues[(size_t)chosen]:nullptr;}
    void begin(){if(!dragging||!started){studio.checkpoint();started=true;}}
    void done(){studio.mixerChanged();revision=studio.revision();}

    struct Row final:Component {
        CuePanel& owner;String id;
        Label title;Slider gain,pan;
        explicit Row(CuePanel& p):owner(p){
            addAndMakeVisible(title);title.setMinimumHorizontalScale(1);title.setInterceptsMouseClicks(false,false);
            for(auto* s:{&gain,&pan}){
                addAndMakeVisible(s);s->setSliderStyle(Slider::LinearHorizontal);s->setScrollWheelEnabled(false);
                s->setTextBoxStyle(Slider::TextBoxRight,false,64,24);
                s->onDragStart=[this]{owner.dragging=true;owner.started=false;};
                s->onDragEnd=[this]{owner.dragging=owner.started=false;};
                s->onValueChange=[this]{store();};
            }
            dbScale(gain);
            pan.setRange(-100,100,1);pan.setDoubleClickReturnValue(true,0);pan.setTitle("Pan");
            pan.textFromValueFunction=[](double v){return v==0?String("C"):(v<0?"L":"R")+String(std::abs(roundToInt(v)));};
            pan.valueFromTextFunction=[](const String& s){
                const auto t=s.trim().toUpperCase();const double v=t.retainCharacters("0123456789.").getDoubleValue();
                return t.startsWithChar('L')||t.startsWithChar('-')?-v:v;
            };
        }
        void show(const Track& t,const CueLevel& v,bool enabled){
            id=t.id;title.setText(t.name,dontSendNotification);
            if(!gain.isMouseButtonDown())gain.setValue(toDb(v.gain),dontSendNotification);
            if(!pan.isMouseButtonDown())pan.setValue(v.pan*100,dontSendNotification);
            gain.updateText();pan.updateText();
            gain.setTitle(t.name+ko(" 양"));pan.setTitle(t.name+" Pan");
            gain.setEnabled(enabled);pan.setEnabled(enabled);
        }
        void store(){
            auto* c=owner.cue();if(!c||owner.locked())return;
            const CueLevel next{fromDb(gain.getValue()),(float)pan.getValue()/100.f};
            const auto it=c->tracks.find(id);
            if((it==c->tracks.end()?CueLevel{}:it->second)==next)return;
            owner.begin();
            owner.cue()->tracks[id]=next;owner.done();
        }
        void resized()override{
            auto r=getLocalBounds().reduced(8,3);
            title.setBounds(r.removeFromLeft(jmin(200,r.getWidth()/4)));
            pan.setBounds(r.removeFromRight(jmax(150,r.getWidth()*2/5)));r.removeFromRight(10);gain.setBounds(r);
        }
    };
    static double toDb(float v){return v<=.001f?-60.:Decibels::gainToDecibels((double)v);}
    static float fromDb(double v){return v<=-60.?0.f:(float)jmin(1.5,Decibels::decibelsToGain(v));}
    static void dbScale(Slider& s){
        s.setRange(-60,3.5,.1);s.setSkewFactorFromMidPoint(-12);s.setDoubleClickReturnValue(true,0);
        s.textFromValueFunction=[](double v){return v<=-60?String(ko("−∞")):String(v,1)+" dB";};
        s.valueFromTextFunction=[](const String& t){return t.containsAnyOf("0123456789")?t.replace(ko("−"),"-").getDoubleValue():-60.;};
    }
    // Tracks a player can hear: no reference songs.
    std::vector<int> shown()const{
        std::vector<int> rows;
        for(size_t i=0;i<studio.project.tracks.size();++i)if(!studio.project.tracks[i].reference)rows.push_back((int)i);
        return rows;
    }
    int getNumRows()override{return cue()?(int)shown().size():0;}
    void paintListBoxItem(int row,Graphics& g,int w,int h,bool)override{
        g.fillAll(row%2?panel:panel.brighter(.03f));ignoreUnused(w,h);
    }
    Component* refreshComponentForRow(int index,bool,Component* old)override{
        const auto rows=shown();auto* c=cue();
        if(!c||!isPositiveAndBelow(index,(int)rows.size())){delete old;return nullptr;}
        auto* row=dynamic_cast<Row*>(old);if(!row){delete old;row=new Row(*this);}
        const auto& t=studio.project.tracks[(size_t)rows[(size_t)index]];
        const auto it=c->tracks.find(t.id);
        row->show(t,it==c->tracks.end()?CueLevel{}:it->second,!locked());
        return row;
    }
    String unusedName(const String& base,const CueMix* except=nullptr)const{
        const auto taken=[&](const String& s){return s==ko("메인")||std::any_of(studio.project.cues.begin(),studio.project.cues.end(),[&](const CueMix& c){return &c!=except&&c.name==s;});};
        if(!taken(base))return base;
        for(int n=2;;++n)if(const auto s=base+" "+String(n);!taken(s))return s;
    }
    void takeMain(CueMix& c){
        c.tracks.clear();
        for(const auto& t:studio.project.tracks)if(!t.reference)c.tracks[t.id]={jlimit(0.f,1.5f,t.gain),jlimit(-1.f,1.f,t.pan)};
    }
    void create(){
        if(locked()||studio.project.cues.size()>=limits21::cues)return;
        static constexpr const char* names[]{"가수","연주자","드럼","헤드폰"};
        String title;
        for(auto* s:names)if(const auto n=ko(s);unusedName(n)==n){title=n;break;}
        studio.checkpoint();
        CueMix c;c.name=title.isEmpty()?unusedName(ko("헤드폰")):title;takeMain(c);
        studio.project.cues.push_back(std::move(c));chosen=(int)studio.project.cues.size()-1;
        done();sync();
    }
    void fillJacks(){
        outputs=studio.audio.outputNames12();choices.clear();
        const int n=outputs.size();
        for(int ch=0;ch+1<n;ch+=2)choices.push_back({ch,ch+1});
        for(int ch=0;ch<n;++ch)choices.push_back({ch,-1});
        main.clear(dontSendNotification);jack.clear(dontSendNotification);
        jack.addItem(ko("없음"),1);
        for(size_t i=0;i<choices.size();++i){
            const auto& given=outputs[choices[i].left];
            const auto label=out12::nameOf(choices[i])+(given.containsOnly("0123456789 ")?String():"   "+given);
            main.addItem(label,(int)i+2);jack.addItem(label,(int)i+2);
        }
    }
    void choose(ComboBox& box,const String& label){
        int id=label.isEmpty()?1:0;
        for(size_t i=0;i<choices.size();++i)if(out12::nameOf(choices[i])==label)id=(int)i+2;
        if(id>1||(&box==&jack&&id==1))box.setSelectedId(id,dontSendNotification);
        else box.setText(label,dontSendNotification);
    }
    String stateText(State s)const{
        if(outputs.isEmpty())return ko("출력 장치 없음 · 음소거");
        if(outputs.size()<=2&&(s==State::none||s==State::lost))return ko("독립 출력 불가 · 이 장치의 출력이 한 쌍뿐");
        if(s==State::none)return ko("출력 미지정 · 음소거");
        if(s==State::lost)return ko("출력 사라짐 · 음소거 · 다시 지정하세요");
        if(s==State::held)return ko("출력 복원됨 · 음소거");
        if(s==State::shared)return ko("다른 출력과 겹침 · 음소거");
        const auto* c=isPositiveAndBelow(chosen,(int)studio.project.cues.size())?&studio.project.cues[(size_t)chosen]:nullptr;
        return c&&c->mute?ko("연결됨 · Mute"):ko("연결됨");
    }
    void sync(){
        revision=studio.revision();
        if(outputs!=studio.audio.outputNames12()||choices.empty())fillJacks();
        chosen=jlimit(0,jmax(0,(int)studio.project.cues.size()-1),chosen);
        const bool free=!locked();auto* c=cue();
        for(int k=0;k<(int)tabs.size();++k){
            const bool on=k<(int)studio.project.cues.size();
            tabs[(size_t)k].setVisible(on);
            if(on)tabs[(size_t)k].setButtonText(studio.project.cues[(size_t)k].name);
            tabs[(size_t)k].setToggleState(k==chosen,dontSendNotification);
        }
        add.setEnabled(free&&studio.project.cues.size()<limits21::cues);
        choose(main,studio.audio.mainJack12());main.setEnabled(free&&outputs.size()>2);
        for(auto* x:std::initializer_list<Component*>{&jack,&remove,&copy,&name,&mute,&click,&level,&clickLevel}){x->setVisible(c!=nullptr);x->setEnabled(free);}
        list.setVisible(c!=nullptr);
        if(c){
            name.setText(c->name,dontSendNotification);
            mute.setToggleState(c->mute,dontSendNotification);click.setToggleState(c->click,dontSendNotification);
            if(!level.isMouseButtonDown())level.setValue(toDb(c->level),dontSendNotification);
            if(!clickLevel.isMouseButtonDown())clickLevel.setValue(toDb(c->clickLevel),dontSendNotification);
            level.updateText();clickLevel.updateText();
        }
        list.updateContent();
        for(int i=0;i<getNumRows();++i)if(auto* r=dynamic_cast<Row*>(list.getComponentForRowNumber(i)))refreshComponentForRow(i,false,r);
        state();resized();repaint();
    }
    void state(){
        const auto view=studio.audio.cueView12(chosen);
        auto* c=cue();
        if(c)choose(jack,view.jack);
        const auto text=!c?String():problem.isNotEmpty()?problem:stateText((State)view.state);
        const bool held=c&&view.state==(int)State::held;
        if(reopen.isVisible()!=held)reopen.setVisible(held);
        if(text!=shownState){shownState=text;repaint();}
    }
    void timerCallback()override{
        if(revision!=studio.revision()||outputs!=studio.audio.outputNames12()||add.isEnabled()!=(!locked()&&studio.project.cues.size()<limits21::cues))sync();
        else state();
        const float now=cue()?studio.audio.cueView12(chosen).peak:0;
        if(std::abs(now-meter)>1.e-4f){meter=now;repaint(meterArea());}
    }
    Rectangle<int> meterArea()const{return {18,152,getWidth()-36,8};}
    void report(const Result& r){problem=r.getErrorMessage();if(r.wasOk())studio.audio.saveDevice(studio.audioFile12());sync();}
public:
    explicit CuePanel(Studio& s):studio(s){
        setOpaque(true);setWantsKeyboardFocus(true);setComponentID("cues12");
        for(auto* x:std::initializer_list<Component*>{&main,&jack,&add,&remove,&copy,&device,&name,&mute,&click,&level,&clickLevel,&list})addAndMakeVisible(x);
        addChildComponent(reopen);
        for(size_t k=0;k<tabs.size();++k){
            addChildComponent(tabs[k]);tabs[k].setWantsKeyboardFocus(false);
            tabs[k].onClick=[this,k]{chosen=(int)k;problem.clear();sync();};
        }
        main.setTitle(ko("메인 출력"));jack.setTitle(ko("헤드폰 출력"));add.setTitle(ko("헤드폰 믹스 추가"));add.setTooltip(ko("헤드폰 믹스 추가"));
        level.setTitle(ko("전체 음량"));clickLevel.setTitle(ko("클릭 음량"));name.setTitle(ko("이름"));
        copy.setTooltip(ko("믹서의 Level과 Pan을 모든 트랙에 복사"));
        add.onClick=[this]{create();};
        device.onClick=[this]{studio.audioSettings();};
        remove.onClick=[this]{
            if(!cue()||locked())return;
            studio.checkpoint();studio.project.cues.erase(studio.project.cues.begin()+chosen);problem.clear();done();sync();
        };
        copy.onClick=[this]{if(!cue()||locked())return;studio.checkpoint();takeMain(*cue());done();sync();};
        reopen.onClick=[this]{if(auto* c=cue())studio.audio.releaseCue12(c->name);sync();};
        name.setEditable(true);name.setFont(FontOptions(16.f,Font::bold));
        name.onTextChange=[this]{
            auto* c=cue();if(!c||locked()){sync();return;}
            const auto text=name.getText().trim().substring(0,64);
            if(text.isEmpty()||text==c->name){sync();return;}
            const auto next=unusedName(text,c);
            studio.audio.renameCue12(c->name,next);
            studio.checkpoint();cue()->name=next;done();sync();
        };
        for(auto* b:{&mute,&click})b->onClick=[this,b]{
            auto* c=cue();if(!c||locked()){sync();return;}
            studio.checkpoint();c=cue();(b==&mute?c->mute:c->click)=b->getToggleState();done();sync();
        };
        for(auto* s:{&level,&clickLevel}){
            s->setSliderStyle(Slider::LinearHorizontal);s->setScrollWheelEnabled(false);s->setTextBoxStyle(Slider::TextBoxRight,false,70,26);dbScale(*s);
            s->onDragStart=[this]{dragging=true;started=false;};s->onDragEnd=[this]{dragging=started=false;};
            s->onValueChange=[this,s]{
                auto* c=cue();if(!c||locked())return;
                const float next=fromDb(s->getValue());
                if((s==&level?c->level:c->clickLevel)==next)return;
                begin();c=cue();(s==&level?c->level:c->clickLevel)=next;done();
            };
        }
        main.onChange=[this]{
            const int i=main.getSelectedId()-2;if(!isPositiveAndBelow(i,(int)choices.size()))return;
            report(studio.audio.connectMain12(choices[(size_t)i].left,choices[(size_t)i].right));
        };
        jack.onChange=[this]{
            auto* c=cue();if(!c)return;
            const int i=jack.getSelectedId()-2;
            const auto j=isPositiveAndBelow(i,(int)choices.size())?choices[(size_t)i]:Jack{};
            report(studio.audio.connectCue12(c->name,j.left,j.right));
        };
        list.setRowHeight(36);list.setColour(ListBox::backgroundColourId,panel);list.setTitle(ko("트랙별 양과 Pan"));
        setSize(760,560);sync();startTimerHz(20);
    }
    bool keyPressed(const KeyPress& key)override{
        if(key==KeyPress::spaceKey&&!locked()){studio.togglePlayback();return true;}
        if(key.getModifiers().isCommandDown()&&key.getKeyCode()=='Z'&&!locked()){
            if(key.getModifiers().isShiftDown())studio.redo();else studio.undo();
            sync();return true;
        }
        return false;
    }
    void resized()override{
        const int w=getWidth();
        main.setBounds(66,12,jmin(300,w-220),30);device.setBounds(w-134,12,116,30);
        int x=18;
        for(auto& t:tabs)if(t.isVisible()){t.setBounds(x,54,jmin(130,(w-80)/4),30);x=t.getRight()+6;}
        add.setBounds(x,54,34,30);
        name.setBounds(14,92,150,30);jack.setBounds(170,92,jmax(120,w-170-324),30);
        copy.setBounds(w-316,92,140,30);remove.setBounds(w-168,92,150,30);
        reopen.setBounds(w-168,124,150,24);
        const int half=(w-36)/2;
        mute.setBounds(18,168,76,28);level.setBounds(96,168,half-90,28);
        click.setBounds(18+half+8,168,76,28);clickLevel.setBounds(18+half+86,168,half-86,28);
        list.setBounds(18,206,w-36,jmax(60,getHeight()-224));
    }
    void paint(Graphics& g)override{
        g.fillAll(bg);const int w=getWidth();
        g.setFont(FontOptions(14.f));g.setColour(ink);
        g.drawText(ko("메인"),18,12,46,30,Justification::centredLeft);
        if(studio.project.cues.empty()){
            g.setColour(muted);g.drawText(ko("헤드폰 믹스 없음"),18,100,w-36,40,Justification::centredLeft);return;
        }
        const bool ok=shownState.startsWith(ko("연결됨"));
        g.setColour(ok?muted:warning);g.drawText(shownState,18,124,w-196,24,Justification::centredLeft,true);
        const auto r=meterArea();
        g.setColour(keyBlack);g.fillRect(r);
        const float db=jlimit(0.f,1.f,(60.f+Decibels::gainToDecibels(meter,-60.f))/60.f);
        g.setColour(accent);g.fillRect(r.withWidth(roundToInt((float)r.getWidth()*db)));
    }
};
}
void Studio::openCues12(){
    if(busy()||raiseUtility(ko("헤드폰 믹스")))return;
    openUtility(ko("헤드폰 믹스"),new CuePanel(*this));settingsWindow->setResizeLimits(680,360,1600,1400);
}
File Studio::audioFile12()const{return studioData("audio-v1.xml");}
}
