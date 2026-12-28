#include "Fami.h"
#include "Audio.h"
#include "Appearance.h"
#include "FamiProtocol.h"
#include <map>
#include <optional>
#include <string_view>
#if JUCE_MAC
#include <sys/socket.h>
#include <sys/wait.h>
#include <spawn.h>
#include <poll.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <cerrno>
#include <limits>
extern char** environ;
#endif
namespace hw {
using namespace juce;
#if JUCE_MAC
// Each user fetches the instrument from its maker. A private build may carry its own copy.
File famiFolder(){
    const auto own=File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Hwaddoru/FAMISYNTH-II");
    if(own.getChildFile("FAMISYNTH-II.component").isDirectory())return own;
    return File::getSpecialLocation(File::currentExecutableFile).getParentDirectory().getParentDirectory().getChildFile("Resources/FAMISYNTH-II");
}
namespace {
class FamiConnection {
    int fd=-1;pid_t child=-1;
    bool transfer(void*data,size_t size,bool write,double deadline){
        auto*p=(char*)data;
        while(size){const double remaining=deadline-Time::getMillisecondCounterHiRes();if(remaining<=0)return false;
            pollfd ready{fd,(short)(write?POLLOUT:POLLIN),0};int result=poll(&ready,1,(int)std::ceil(remaining));
            if(result<0&&errno==EINTR)continue;if(result<=0)return false;
            auto count=write ? ::send(fd,p,size,0) : ::recv(fd,p,size,0);
            if(count<0&&(errno==EAGAIN||errno==EINTR))continue;if(count<=0)return false;p+=count;size-=count;
        }return true;
    }
public:
    std::atomic<bool> healthy{false};std::vector<uint8_t> reply;
    FamiConnection(const File& helper,const File& component){
        reply.reserve(fami::maxFrames*8);int ends[2];if(socketpair(AF_UNIX,SOCK_STREAM,0,ends))return;
        for(int s:ends){fcntl(s,F_SETFD,FD_CLOEXEC);int yes=1;setsockopt(s,SOL_SOCKET,SO_NOSIGPIPE,&yes,sizeof(yes));}
        posix_spawn_file_actions_t actions;posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addclose(&actions,ends[0]);posix_spawn_file_actions_adddup2(&actions,ends[1],3);
        if(ends[1]!=3)posix_spawn_file_actions_addclose(&actions,ends[1]);
        posix_spawn_file_actions_addopen(&actions,0,"/dev/null",O_RDONLY,0);
        posix_spawn_file_actions_addopen(&actions,1,"/dev/null",O_WRONLY,0);
        posix_spawn_file_actions_addopen(&actions,2,"/dev/null",O_WRONLY,0);
        auto executable=helper.getFullPathName().toStdString(),plugin=component.getFullPathName().toStdString();
        char*argv[]{executable.data(),(char*)"3",plugin.data(),nullptr};
        const int result=posix_spawn(&child,executable.c_str(),&actions,nullptr,argv,environ);
        posix_spawn_file_actions_destroy(&actions);close(ends[1]);
        if(result){close(ends[0]);child=-1;return;}fd=ends[0];fcntl(fd,F_SETFL,fcntl(fd,F_GETFL)|O_NONBLOCK);healthy=true;
    }
    ~FamiConnection(){
        if(fd>=0){shutdown(fd,SHUT_RDWR);close(fd);}if(child>0){
            if(waitpid(child,nullptr,WNOHANG)==0){kill(child,SIGTERM);for(int i=0;i<20;++i){if(waitpid(child,nullptr,WNOHANG)!=0)return;Thread::sleep(5);}kill(child,SIGKILL);waitpid(child,nullptr,0);}
        }
    }
    void interrupt(){if(child>0)kill(child,SIGKILL);}
    bool call(uint32_t op,const void*data=nullptr,size_t size=0,int timeout=5000){
        if(!healthy||size>fami::maxPayload)return false;fami::Header h;h.op=op;h.size=(uint32_t)size;const double deadline=Time::getMillisecondCounterHiRes()+timeout;
        bool ok=transfer(&h,sizeof(h),true,deadline)&&transfer((void*)data,size,true,deadline)&&transfer(&h,sizeof(h),false,deadline);
        ok=ok&&h.tag==fami::magic&&h.op==op&&h.size<=fami::maxPayload;
        if(ok){reply.resize(h.size);ok=transfer(reply.data(),reply.size(),false,deadline);}
        if(!ok){healthy=false;if(fd>=0)shutdown(fd,SHUT_RDWR);return false;}return h.status==0;
    }
};
class FamiProcessor;
class FamiEditor : public AudioProcessorEditor,private Timer {
    FamiProcessor& processor;Theme theme;
    ComboBox presets;TextButton preview{String::fromUTF8("소리 확인")};
    Label presetLabel,stateLabel;Viewport viewport;Component controls;
    struct Control{Label label;Slider slider;ComboBox choice;AudioParameterFloat*parameter=nullptr;float minimum=0;};
    std::vector<std::unique_ptr<Control>> rows;
    void timerCallback()override;
public:
    explicit FamiEditor(FamiProcessor&);~FamiEditor()override{stopTimer();setLookAndFeel(nullptr);}
    void paint(Graphics&)override;void resized()override;
};
class FamiProcessor : public AudioProcessor {
public:
    struct Param {int id;String name;float minimum,maximum,last=std::numeric_limits<float>::quiet_NaN();AudioParameterFloat*value;};
    std::unique_ptr<FamiConnection> connection;std::vector<Param> params;Array<File> presets;std::map<int,String> handles;int program=18;
    mutable CriticalSection lock;MidiBuffer previewMidi;int previewRemaining=0;String error;std::atomic<bool> modified{false},renderHealthy{true},previewRequested{false};
    FamiProcessor(double rate,int block):AudioProcessor(BusesProperties().withOutput("Output",AudioChannelSet::stereo(),true)){
        auto contents=File::getSpecialLocation(File::currentExecutableFile).getParentDirectory().getParentDirectory();
        auto resources=famiFolder();auto helper=contents.getChildFile("Helpers/FamiEngine");auto component=resources.getChildFile("FAMISYNTH-II.component");
        if(!helper.existsAsFile()||!component.isDirectory()){error=String::fromUTF8("창 → 플러그인 셋업에서 FAMISYNTH-II를 받은 뒤 다시 선택하세요.");return;}
        connection=std::make_unique<FamiConnection>(helper,component);fami::Init cfg{rate,(uint32_t)jlimit(1,(int)fami::maxFrames,block),0};
        if(!connection->call(fami::init,&cfg,sizeof(cfg),15000)){error=String::fromUTF8("FAMISYNTH-II 원본 AU 시작 실패");if(!connection->reply.empty())error+=String::fromUTF8(" · ")+String::fromUTF8((const char*)connection->reply.data(),(int)connection->reply.size());return;}
        presets=resources.getChildFile("Presets").findChildFiles(File::findFiles,false,"*.aupreset");presets.sort();
        if(presets.size()>program){
            MemoryBlock state;presets[program].loadFileAsData(state);
            if(connection->call(fami::setState,state.getData(),state.getSize()))savedPreset=state;
        }
        if(savedPreset.isEmpty()&&connection->call(fami::getState))savedPreset.replaceAll(connection->reply.data(),connection->reply.size());
        if(!connection->call(fami::parameters)){error=String::fromUTF8("FAMISYNTH-II 설정을 읽을 수 없습니다.");return;}
        auto metadata=JSON::parse(String::fromUTF8((char*)connection->reply.data(),(int)connection->reply.size()));
        if(auto*list=metadata.getArray())for(const auto&item:*list){int id=(int)item["id"];float lo=(float)item["min"],hi=(float)item["max"],value=(float)item["value"];if(hi<=lo)continue;
            auto*p=new AudioParameterFloat(ParameterID("fami_"+String(id),1),item["name"].toString(),NormalisableRange<float>(lo,hi,id==16?.001f:1.f),jlimit(lo,hi,value));addParameter(p);params.push_back({id,item["name"].toString(),lo,hi,std::numeric_limits<float>::quiet_NaN(),p});
        }
        if(auto graph=parseXML(component.getChildFile("Contents/Resources/dsp.se.xml"))){
            std::function<void(const XmlElement&)> visit=[&](const XmlElement& e){if(e.hasTagName("Parameter")&&e.hasAttribute("Index"))handles[e.getIntAttribute("Index")]=e.getStringAttribute("Handle");for(auto*child=e.getFirstChildElement();child;child=child->getNextElement())visit(*child);};visit(*graph);
        }
        if(isPositiveAndBelow(program,presets.size()))applyPresetValues(presets[program]);
        if(params.empty())error=String::fromUTF8("FAMISYNTH-II 설정 항목이 비어 있습니다.");previewMidi.ensureSize(1024);setRateAndBufferSizeDetails(rate,block);
    }
    double nextRetry=0;MemoryBlock savedPreset;
    bool reconnect(){
        if(isNonRealtime()||Time::getMillisecondCounterHiRes()<nextRetry)return false;
        nextRetry=Time::getMillisecondCounterHiRes()+1000;
        auto contents=File::getSpecialLocation(File::currentExecutableFile).getParentDirectory().getParentDirectory();
        connection=std::make_unique<FamiConnection>(contents.getChildFile("Helpers/FamiEngine"),famiFolder().getChildFile("FAMISYNTH-II.component"));
        fami::Init init{getSampleRate(),(uint32_t)getBlockSize(),0};
        if(!connection->call(fami::init,&init,sizeof(init)))return false;
        if(!savedPreset.isEmpty())connection->call(fami::setState,savedPreset.getData(),savedPreset.getSize());
        for(auto& p:params)p.last=std::numeric_limits<float>::quiet_NaN();
        return connection->healthy;
    }
    bool ready()const{const ScopedLock guard(lock);return error.isEmpty()&&connection&&connection->healthy;}
    const String getName()const override{return "FAMISYNTH-II";}
    void prepareToPlay(double rate,int block)override{const ScopedLock guard(lock);if(!connection)return;fami::Init cfg{rate,(uint32_t)jlimit(1,(int)fami::maxFrames,block),0};if(!connection->call(fami::init,&cfg,sizeof(cfg)))connection->healthy=false;for(auto&p:params)p.last=std::numeric_limits<float>::quiet_NaN();}
    void releaseResources()override{}
    uint32_t collect(fami::Parameter*out){uint32_t n=0;for(auto&p:params){float v=p.value->get();if(v!=p.last&&n<fami::maxParams){out[n++]={(uint32_t)p.id,v};p.last=v;}}return n;}
    void processBlock(AudioBuffer<float>&buffer,MidiBuffer&midi)override{
        const ScopedLock guard(lock);buffer.clear();if(!ready()&&!reconnect()){renderHealthy=false;return;}renderHealthy=true;previewRequested=false;if(!ready()||buffer.getNumSamples()>(int)fami::maxFrames)return;
        midi.addEvents(previewMidi,0,buffer.getNumSamples(),0);previewMidi.clear();
        if(previewRemaining>0){previewRemaining-=buffer.getNumSamples();if(previewRemaining<=0)midi.addEvent(MidiMessage::noteOff(1,72),buffer.getNumSamples()-1);}
        fami::Render q;q.frames=(uint32_t)buffer.getNumSamples();q.paramCount=collect(q.params);
        if(auto*head=getPlayHead())if(auto pos=head->getPosition()){q.tempo=pos->getBpm().orFallback(120.);q.beat=pos->getPpqPosition().orFallback(0.);q.playing=pos->getIsPlaying();q.sample=(double)pos->getTimeInSamples().orFallback(0);q.cycling=pos->getIsLooping();if(auto loop=pos->getLoopPoints()){q.loopStart=loop->ppqStart;q.loopEnd=loop->ppqEnd;}}
        std::vector<fami::Midi> extra;
        for(auto e:midi){
            const auto m=e.getMessage();int size=m.getRawDataSize();if(size<1||size>3)continue;
            const auto* v=m.getRawData();fami::Midi event{(uint32_t)jlimit(0,(int)q.frames-1,e.samplePosition),v[0],(uint8_t)(size>1?v[1]:0),(uint8_t)(size>2?v[2]:0),0};
            if(q.midiCount<fami::maxMidi)q.midi[q.midiCount]=event;else extra.push_back(event);
            ++q.midiCount;
        }
        MemoryBlock payload;const void* bytes=&q;size_t size=sizeof(q);
        if(!extra.empty()){payload.append(&q,size);payload.append(extra.data(),extra.size()*sizeof(fami::Midi));bytes=payload.getData();size=payload.getSize();}
        if(!connection->call(fami::render,bytes,size,isNonRealtime()?5000:1000)||connection->reply.size()!=q.frames*8){renderHealthy=false;connection->healthy=false;return;}
        for(int ch=0;ch<jmin(2,buffer.getNumChannels());++ch)memcpy(buffer.getWritePointer(ch),connection->reply.data()+ch*q.frames*4,q.frames*4);
    }
    void previewNote(){const ScopedLock guard(lock);previewRequested=true;previewMidi.addEvent(MidiMessage::noteOff(1,72),0);previewMidi.addEvent(MidiMessage::noteOn(1,72,.8f),1);previewRemaining=(int)(getSampleRate()*.4);}
    bool acceptsMidi()const override{return true;}bool producesMidi()const override{return false;}double getTailLengthSeconds()const override{return 5.;}
    bool hasEditor()const override{return true;}AudioProcessorEditor*createEditor()override{return new FamiEditor(*this);}
    int getNumPrograms()override{return jmax(1,presets.size());}int getCurrentProgram()override{return program;}
    const String getProgramName(int i)override{return isPositiveAndBelow(i,presets.size())?presets[i].getFileNameWithoutExtension():"Default";}void changeProgramName(int,const String&)override{}
    void applyPresetValues(const File& file){
        auto plist=parseXML(file);if(!plist)return;auto*dict=plist->getChildByName("dict");if(!dict)return;
        for(auto*key=dict->getFirstChildElement();key;key=key->getNextElement())if(key->hasTagName("key")&&key->getAllSubText()=="SEPRESET"){
            auto*value=key->getNextElement();if(!value)return;auto patch=parseXML(value->getAllSubText());if(!patch)return;
            for(auto*item=patch->getFirstChildElement();item;item=item->getNextElement())for(auto&p:params)if(item->getStringAttribute("id")==handles[p.id]){
                *p.value=jlimit(p.minimum,p.maximum,(float)item->getDoubleAttribute("val"));p.last=std::numeric_limits<float>::quiet_NaN();
            }return;
        }
    }
    void refreshParameters(){if(!connection->call(fami::parameters))return;auto metadata=JSON::parse(String::fromUTF8((char*)connection->reply.data(),(int)connection->reply.size()));if(auto*list=metadata.getArray())for(const auto&item:*list)for(auto&p:params)if(p.id==(int)item["id"]){const float v=jlimit(p.minimum,p.maximum,(float)item["value"]);p.value->setValueNotifyingHost(p.value->convertTo0to1(v));p.last=v;}}
    void setCurrentProgram(int i)override{const ScopedLock guard(lock);if(!ready()||!isPositiveAndBelow(i,presets.size()))return;MemoryBlock state;presets[i].loadFileAsData(state);if(connection->call(fami::setState,state.getData(),state.getSize())){savedPreset=state;program=i;applyPresetValues(presets[i]);modified=false;}}
    void getStateInformation(MemoryBlock&dest)override{const ScopedLock guard(lock);if(!ready())return;fami::Parameter changes[fami::maxParams];auto count=collect(changes);if(count&&!connection->call(fami::setParameters,changes,count*sizeof(changes[0])))return;if(!connection->call(fami::getState))return;
        savedPreset.replaceAll(connection->reply.data(),connection->reply.size());cachedState25(dest);
    }
    // The UI owns the last loaded native preset. All exposed controls are
    // overlaid by setStateInformation, including edits not yet sent to the AU.
    // Do not wait for the render helper or acquire its lock during autosave.
    void cachedState25(MemoryBlock& dest)const{
        if(savedPreset.isEmpty())return;
        var v(new DynamicObject());v.getDynamicObject()->setProperty("format","HwaddoruFamiAU1");v.getDynamicObject()->setProperty("program",program);v.getDynamicObject()->setProperty("modified",modified.load());
        var values(new DynamicObject());for(auto&p:params)values.getDynamicObject()->setProperty(Identifier("p"+String(p.id)),p.value->get());v.getDynamicObject()->setProperty("values",values);v.getDynamicObject()->setProperty("state",savedPreset.toBase64Encoding());auto json=JSON::toString(v);dest.replaceAll(json.toRawUTF8(),json.getNumBytesAsUTF8());}
    void setStateInformation(const void*data,int size)override{const ScopedLock guard(lock);if(!ready()||size<1||size>(int)fami::maxPayload)return;auto v=parseJSON(String::fromUTF8((const char*)data,size));MemoryBlock raw;if(v["format"].toString()!="HwaddoruFamiAU1"||!raw.fromBase64Encoding(v["state"].toString()))return;
        if(connection->call(fami::setState,raw.getData(),raw.getSize())){savedPreset=raw;program=jlimit(0,jmax(0,presets.size()-1),(int)v["program"]);refreshParameters();auto values=v["values"];for(auto&p:params)if(values.hasProperty(Identifier("p"+String(p.id)))){*p.value=jlimit(p.minimum,p.maximum,(float)values[Identifier("p"+String(p.id))]);p.last=std::numeric_limits<float>::quiet_NaN();}modified=(bool)v["modified"];}}
};
FamiEditor::FamiEditor(FamiProcessor&p):AudioProcessorEditor(p),processor(p){
    setLookAndFeel(&theme);setSize(960,680);addAndMakeVisible(presets);addAndMakeVisible(preview);addAndMakeVisible(presetLabel);addAndMakeVisible(stateLabel);addAndMakeVisible(viewport);viewport.setViewedComponent(&controls,false);viewport.setScrollBarsShown(true,false);
    presetLabel.setText("Preset",dontSendNotification);for(int i=0;i<p.getNumPrograms();++i)presets.addItem(p.getProgramName(i),i+1);presets.setSelectedId(p.program+1,dontSendNotification);
    presets.onChange=[this]{processor.setCurrentProgram(presets.getSelectedId()-1);timerCallback();};preview.onClick=[this]{processor.previewNote();};
    std::map<int,StringArray>choices{{20,{"Sine","Saw","Triangle","Square","Noise"}},{4,{"8-bit","4-bit"}},{9,{"On","Off"}},{10,{"MIDI Sync","Variable"}},{11,{"Sine","Saw","Ramp","Triangle","Square"}},{17,{"Off","On"}},{33,{"Off","On"}},{18,{"-4 oct","-3 oct","-2 oct","-1 oct","0","+1 oct","+2 oct","+3 oct","+4 oct"}},{2,{"4 beat","2 beat","1 beat","2/1 beat","1/1 beat","1/2 beat","1/4 beat","1/8 beat","1/12 beat","1/16 beat"}}};
    choices[13].add("All");for(int channel=1;channel<=16;++channel)choices[13].add(String(channel));
    const int order[]{20,39,4,38,18,36,19,1,5,35,31,9,17,30,33,3,13,10,11,37,2,14,15,16,12,8,32,7,6};
    for(int id:order)for(auto&param:p.params)if(param.id==id){auto row=std::make_unique<Control>();auto*r=row.get();r->parameter=param.value;r->minimum=param.minimum;
        controls.addAndMakeVisible(r->label);r->label.setText(param.name,dontSendNotification);r->label.setFont(FontOptions(14));
        if(auto found=choices.find(id);found!=choices.end()){
            controls.addAndMakeVisible(r->choice);int n=1;for(auto&name:found->second)r->choice.addItem(name,n++);r->choice.onChange=[this,r]{r->parameter->beginChangeGesture();*r->parameter=(float)(r->choice.getSelectedId()-1)+r->minimum;r->parameter->endChangeGesture();processor.modified=true;};
        }else{controls.addAndMakeVisible(r->slider);r->slider.setSliderStyle(Slider::LinearHorizontal);r->slider.setTextBoxStyle(Slider::TextBoxRight,false,55,26);r->slider.setRange(param.minimum,param.maximum,id==16?.01:1.);if(id==19||id==36){r->slider.textFromValueFunction=[](double v){int n=roundToInt(v)-12;return (n>0?String("+"):String())+String(n);};r->slider.valueFromTextFunction=[](const String&v){return v.getDoubleValue()+12.;};}r->slider.onDragStart=[r]{r->parameter->beginChangeGesture();};r->slider.onDragEnd=[r]{r->parameter->endChangeGesture();};r->slider.onValueChange=[this,r]{*r->parameter=(float)r->slider.getValue();processor.modified=true;};}
        rows.push_back(std::move(row));
    }resized();timerCallback();startTimerHz(8);
}
void FamiEditor::timerCallback(){presets.setSelectedId(processor.program+1,dontSendNotification);for(auto&r:rows){r->choice.setSelectedId((int)(r->parameter->get()-r->minimum)+1,dontSendNotification);if(!r->slider.isMouseButtonDown())r->slider.setValue(r->parameter->get(),dontSendNotification);}stateLabel.setText(processor.ready()?(processor.modified?String::fromUTF8("편집한 음색"):String::fromUTF8("원본 프리셋")):String::fromUTF8("엔진 응답 대기 · 재연결 중"),dontSendNotification);}
void FamiEditor::paint(Graphics&g){g.fillAll(studio_ui::bg);g.setColour(studio_ui::panel);g.fillRect(0,0,getWidth(),72);g.setColour(studio_ui::ink);g.setFont(FontOptions(20,Font::bold));g.drawText("FAMISYNTH-II",22,12,350,28,Justification::centredLeft);g.setColour(studio_ui::muted);g.setFont(FontOptions(13));g.drawText("mu-station  /  UI by nemong",23,42,400,20,Justification::centredLeft);g.drawText(String::fromUTF8("원본 엔진 · FAMISYNTH-II 3.0.4"),22,getHeight()-28,600,22,Justification::centredLeft);g.drawText("Hwaddoru",getWidth()-120,getHeight()-28,98,22,Justification::centredRight);}
void FamiEditor::resized(){presetLabel.setBounds(22,84,58,28);presets.setBounds(85,84,330,30);preview.setBounds(430,84,100,30);stateLabel.setBounds(548,84,getWidth()-570,30);viewport.setBounds(18,128,getWidth()-36,getHeight()-164);const int colWidth=(viewport.getWidth()-18)/3;const int rowCount=((int)rows.size()+2)/3;controls.setSize(viewport.getWidth()-18,rowCount*47);for(size_t i=0;i<rows.size();++i){auto&r=*rows[i];int col=(int)i/rowCount,row=(int)i%rowCount,x=col*colWidth+6,y=row*47;r.label.setBounds(x,y,colWidth-18,19);r.slider.setBounds(x,y+20,colWidth-18,25);r.choice.setBounds(x,y+20,colWidth-18,25);}}
}
// Amplitude of one frequency through a Hann window. Peak level alone cannot
// tell a playing oscillator from the slow drift left by a missing module.
static double toneLevel(const std::vector<float>& x,double hz,double rate){
    double re=0,im=0;const double n=(double)x.size();
    for(size_t i=0;i<x.size();++i){
        const double w=.5-.5*std::cos(MathConstants<double>::twoPi*(double)i/n),a=MathConstants<double>::twoPi*hz*(double)i/rate;
        re+=x[i]*w*std::cos(a);im+=x[i]*w*std::sin(a);
    }
    return std::hypot(re,im)*4./n;
}
static StringArray missingFamiModules(){
    auto resources=famiFolder();
    StringArray lines,missing;int listed=0;resources.getChildFile("sem list.txt").readLines(lines);
    for(const auto& line:lines){
        const auto name=line.trim().upToFirstOccurrenceOf(" ",false,false);if(!name.endsWith(".sem"))continue;++listed;
        if(!resources.getChildFile("FAMISYNTH-II.component/Contents/PlugIns/"+name+"/Contents/MacOS/"+name.dropLastCharacters(4)).existsAsFile())missing.add(name);
    }
    if(!listed)missing.add("sem list.txt");
    return missing;
}
static void checkFamiPitch(AudioPluginFormatManager& formats,const std::function<void(bool,const String&)>& check){
    constexpr double rate=48000;constexpr int block=512;String error;
    auto synth=createFamiInstrument(rate,block,formats,error);
    if(!synth){check(false,"Pitch check instance initializes: "+error);return;}
    synth->prepareToPlay(rate,block);
    for(int program:{15,17,18})for(int note:{60,72}){
        synth->setCurrentProgram(program);
        AudioBuffer<float> audio(2,block);MidiBuffer midi;std::vector<float> held;float after=0;
        midi.addEvent(MidiMessage::noteOn(1,note,.8f),0);
        for(int i=0;i<72;++i){
            if(i==32)midi.addEvent(MidiMessage::noteOff(1,note),0);
            synth->processBlock(audio,midi);midi.clear();
            if(i>=16&&i<32)held.insert(held.end(),audio.getReadPointer(0),audio.getReadPointer(0)+block);
            if(i>=64)after=jmax(after,audio.getMagnitude(0,block));
        }
        const double hz=MidiMessage::getMidiNoteInHertz(note),level=toneLevel(held,hz,rate),
            octaves=jmax(toneLevel(held,hz/2,rate),toneLevel(held,hz*2,rate));
        const auto name=synth->getProgramName(program)+(note==60?" C4":" C5");
        check(level>.03&&level>octaves*4,name+" sounds at "+String(hz,1)+" Hz; level "+String(level,4)+", nearest octave "+String(octaves,4));
        check(after<level*.05,name+" stops after note-off; residue "+String(after,5));
    }
}
bool runFamiTests(const File& dir){
    dir.createDirectory();StringArray report;int failures=0;auto check=[&](bool pass,const String&name){report.add((pass?"PASS  ":"FAIL  ")+name);if(!pass)++failures;};
    const auto missing=missingFamiModules();check(missing.isEmpty(),"All original sound modules are bundled "+missing.joinIntoString(", "));
    AudioPluginFormatManager formats;addDefaultFormatsToManager(formats);String error;
    checkFamiPitch(formats,check);
    auto first=createFamiInstrument(48000,512,formats,error);check(first!=nullptr,"Original Intel FAMISYNTH-II initializes inside bundled helper: "+error);
    if(first){
        first->prepareToPlay(48000,512);MidiBuffer burst;AudioBuffer<float> block(2,512);
        for(int i=0;i<800;++i)burst.addEvent(MidiMessage::controllerEvent(1,1,i%128),i%500);
        burst.addEvent(MidiMessage::noteOn(1,72,.75f),500);first->processBlock(block,burst);
        check(famiRuntimeError(first.get()).isEmpty(),"A block with more than 512 MIDI events leaves the original helper responsive");
        if(auto* bridge=dynamic_cast<FamiProcessor*>(first.get())){
            bridge->connection->interrupt();Thread::sleep(30);MidiBuffer empty;first->processBlock(block,empty);
            first->processBlock(block,empty);check(bridge->ready(),"Real-time helper reconnects after an interrupted connection");
        }
        check(first->getParameters().size()==39&&first->getNumPrograms()==20,"39 original parameters and 20 factory presets discovered");
        check(std::abs(first->getParameters()[19]->getValue()-.75f)<.01f,"SquareBasic preset exposes the original Square oscillator value");
        AudioBuffer<float> audio(2,512);MidiBuffer midi;float peak=0;bool finite=true;
        midi.addEvent(MidiMessage::noteOn(1,72,.8f),128);
        const double began=Time::getMillisecondCounterHiRes();
        for(int i=0;i<200;++i){if(i==100)midi.addEvent(MidiMessage::noteOff(1,72),0);first->processBlock(audio,midi);midi.clear();peak=jmax(peak,audio.getMagnitude(0,512));for(int c=0;c<2;++c)for(int n=0;n<512;++n)finite&=std::isfinite(audio.getSample(c,n));}
        check(peak>.001f&&finite,"Original preset renders non-silent finite stereo audio through bridge");
        check(Time::getMillisecondCounterHiRes()-began<200*512*1000./48000.,"200 blocks render faster than realtime");
        auto* oscillator=first->getParameters()[19];oscillator->setValueNotifyingHost(.25f);MemoryBlock state;first->getStateInformation(state);dir.getChildFile("edited-fami-state.json").replaceWithData(state.getData(),state.getSize());check(state.getSize()>500,"Edited original patch captured with project state");
        auto second=createFamiInstrument(48000,512,formats,error);check(second!=nullptr,"Second independent original-engine instance initializes");
        if(second){second->setStateInformation(state.getData(),(int)state.getSize());check(std::abs(second->getParameters()[19]->getValue()-.25f)<.01f,"Oscillator edit survives save and fresh-instance restore");std::vector<float> configured;for(auto*parameter:first->getParameters())configured.push_back(parameter->getValue());first=createFamiInstrument(48000,512,formats,error);if(!first)return false;for(int i=0;i<first->getParameters().size();++i)first->getParameters()[i]->setValueNotifyingHost(configured[(size_t)i]);
            AudioBuffer<float> a(2,512),b(2,512),steadyA(1,2048),steadyB(1,2048);MidiBuffer ma,mb;ma.addEvent(MidiMessage::noteOn(1,69,.8f),0);mb=ma;
            for(int block=0;block<48;++block){first->processBlock(a,ma);second->processBlock(b,mb);ma.clear();mb.clear();steadyA.copyFrom(0,(block%4)*512,a,0,0,512);steadyB.copyFrom(0,(block%4)*512,b,0,0,512);}
            float fa[4096]{},fb[4096]{};std::copy_n(steadyA.getReadPointer(0),2048,fa);std::copy_n(steadyB.getReadPointer(0),2048,fb);dsp::WindowingFunction<float> window(2048,dsp::WindowingFunction<float>::hann);window.multiplyWithWindowingTable(fa,2048);window.multiplyWithWindowingTable(fb,2048);dsp::FFT fft(11);fft.performFrequencyOnlyForwardTransform(fa);fft.performFrequencyOnlyForwardTransform(fb);double delta=0,total=0;for(int n=1;n<1024;++n){delta+=std::abs(fa[n]-fb[n]);total+=fa[n];}
            check(total>.001&&delta/total<.08,"Restored patch retains steady spectrum and level (independent oscillator phase); relative difference "+String(delta/jmax(.001,total),5));
            for(auto item:{std::pair<const char*,AudioProcessor*>("reference-native.plist",first.get()),std::pair<const char*,AudioProcessor*>("restored-native.plist",second.get())})if(auto*f=dynamic_cast<FamiProcessor*>(item.second)){if(f->connection->call(fami::getState))dir.getChildFile(item.first).replaceWithData(f->connection->reply.data(),f->connection->reply.size());}
            MemoryBlock cached;
            auto* edited=second->getParameters()[19];
            edited->setValueNotifyingHost(.5f);
            saveFamiPatch(*second,cached,true);
            edited->setValueNotifyingHost(0.f);
            loadFamiPatch(*second,cached);
            check(!cached.isEmpty()&&std::abs(edited->getValue()-.5f)<.01f,"Control changed before next render survives a cached recovery round trip");
            second->setCurrentProgram(15);check(std::abs(second->getParameters()[19]->getValue())<.01f,"SineBasic preset restores the original Sine oscillator value");check(first->getCurrentProgram()!=second->getCurrentProgram(),"Factory preset selection is independent per track");}
        for(double rate:{44100.,96000.}){first->setRateAndBufferSizeDetails(rate,512);first->prepareToPlay(rate,512);midi.addEvent(MidiMessage::noteOn(1,64,.8f),0);float value=0;for(int i=0;i<20;++i){first->processBlock(audio,midi);midi.clear();value=jmax(value,audio.getMagnitude(0,512));}check(value>.001f,"Sound after audio-device rate change to "+String((int)rate));}
        auto*bridge=dynamic_cast<FamiProcessor*>(first.get());if(bridge){bridge->connection->interrupt();Thread::sleep(30);const auto start=Time::getMillisecondCounterHiRes();first->processBlock(audio,midi);check(!bridge->connection->healthy&&audio.getMagnitude(0,512)==0&&Time::getMillisecondCounterHiRes()-start<100,"Helper failure returns silence promptly and leaves host running");}
    }
    if(first){
        AudioEngine engine;engine.prepare(48000,512);auto project=emptyProject();project.loop=false;project.tracks[0].instrument="fami";project.tracks[0].clips[0].length=4;project.tracks[0].clips[0].notes={{0,1,60,.7f}};
        auto err=engine.setProject(project,true);auto result=err.isEmpty()?engine.exportWav(dir.getChildFile("FAMISYNTH-II-check.wav"),4):Result::fail(err);
        WavAudioFormat wav;std::unique_ptr<AudioFormatReader>reader(wav.createReaderFor(dir.getChildFile("FAMISYNTH-II-check.wav").createInputStream().release(),true));
        bool valid=result.wasOk()&&reader&&reader->sampleRate==48000&&reader->bitsPerSample==24&&reader->numChannels==2;
        if(valid){AudioBuffer<float>b(2,48000);reader->read(&b,0,48000,0,true,true);valid=b.getMagnitude(0,48000)>.001f;}
        check(valid,"DAW exports non-silent 48 kHz / 24-bit stereo WAV with original FAMISYNTH-II");
        engine.captureStates(project);check(writeProject(dir.getChildFile("FAMISYNTH-II-check.hwaddoru"),project).wasOk()&&project.tracks[0].pluginState.isNotEmpty(),"DAW project stores FAMISYNTH-II instrument and edited patch state");
        if(auto*bridge=dynamic_cast<FamiProcessor*>(engine.processor(0))){bridge->connection->interrupt();Thread::sleep(30);auto result=engine.exportWav(dir.getChildFile("failed-export.wav"),4);check(result.failed()&&!dir.getChildFile("failed-export.wav").existsAsFile(),"Export reports helper failure instead of delivering a silent WAV");}
    }
    report.add("\n"+String(report.size())+" FAMISYNTH checks; "+String(failures)+" failed.");dir.getChildFile("famisynth-verification.txt").replaceWithText(report.joinIntoString("\n"));return failures==0;
}
namespace {

}
#endif
namespace {
String patchPlatform(){
#if JUCE_MAC
    return "AU";
#else
    return "VST3";
#endif
}
String patchKey(AudioProcessorParameter& p){return p.getName(128).trim().toLowerCase();}
}
namespace {
struct FamiControl {int id;const char* handle;const char* name;float lo,hi;};
// Vendor 3.0.4 sound parameters; virtual keyboard buttons aren't patch data.
constexpr FamiControl controls[]={
    {1,"424296112","Attack Time",0,8},
    {2,"1300710630","Beat Select",0,9},
    {3,"2093800150","Bend Range",0,12},
    {4,"1650580802","Bit Rate",0,1},
    {5,"646080913","Decay Time",0,8},
    {6,"2036244661","Echo Level",0,8},
    {7,"1119665929","Filter EG",0,8},
    {8,"593942149","HPFilter Freq",0,8},
    {9,"745161425","Key Velocity",0,1},
    {10,"385351507","LFO Src",0,1},
    {11,"623433391","LFO Wave",0,4},
    {12,"1050757213","LPFilter Freq",0,8},
    {13,"1483542572","MIDI Channel",-1,15},
    {14,"1582270807","Mod Delay",0,8},
    {15,"303352443","Mod Depth",0,15},
    {16,"720514915","Modulation Wheel CC",0,1},
    {17,"631866250","Mono/Porta",0,1},
    {18,"1964286321","Octave",0,8},
    {19,"1223646740","Osc Detune",0,24},
    {20,"105515409","Osc.Wave",0,4},
    {30,"496289775","Porta.Time",0,8},
    {31,"1265683570","Release Time",0,8},
    {32,"1243428621","Resonance",0,8},
    {33,"1233892070","Retrigger",0,1},
    {35,"2049333967","Sustain Level",0,8},
    {36,"219535000","Transpose",0,24},
    {37,"405112247","Vari. Speed",0,24},
    {38,"1239507941","Volume",0,8},
    {39,"1395105995","Wave Shape",0,8},
};
void applyLegacyFami(AudioProcessor& synth,const var& au,const MemoryBlock& vst){
    std::unique_ptr<XmlElement> preset;
    if(!au.isObject()){
        auto envelope=AudioProcessor::getXmlFromBinary(vst.getData(),(int)vst.getSize());
        if(!envelope)return;
        auto* component=envelope->getChildByName("IComponent");MemoryBlock chunk;
        if(!component||!chunk.fromBase64Encoding(component->getAllSubText()))return;
        auto* data=(const char*)chunk.getData();if(!data)return;
        std::string_view content(data,chunk.getSize());auto a=content.find("<Preset "),b=content.find("</Preset>",a);
        if(a==content.npos||b==content.npos)return;
        preset=parseXML(String::fromUTF8(data+a,(int)(b+9-a)));
    }
    for(auto spec:controls){
        std::optional<float> value;
        if(au.isObject()){
            auto key=Identifier("p"+String(spec.id));if(au["values"].hasProperty(key))value=(float)au["values"][key];
        }else if(preset){
            for(auto* child=preset->getFirstChildElement();child;child=child->getNextElement())if(child->getStringAttribute("id")==spec.handle){value=(float)child->getDoubleAttribute("val");break;}
        }
        if(value&&spec.hi>spec.lo)for(auto* param:synth.getParameters())if(param->getName(128).equalsIgnoreCase(spec.name)){
            param->setValueNotifyingHost(jlimit(0.f,1.f,(*value-spec.lo)/(spec.hi-spec.lo)));break;
        }
    }
}
}
void saveFamiPatch(AudioProcessor& synth,MemoryBlock& result,bool cached25){
    MemoryBlock native;
    #if JUCE_MAC
    auto* local=cached25?dynamic_cast<FamiProcessor*>(&synth):nullptr;
    if(local)local->cachedState25(native);else
    #else
    ignoreUnused(cached25);
    #endif
    synth.getStateInformation(native);
    var data(new DynamicObject());auto& obj=*data.getDynamicObject();
    obj.setProperty("format","HwaddoruFami2");obj.setProperty("platform",patchPlatform());obj.setProperty("native",native.toBase64Encoding());
    Array<var> values;
    for(auto* p:synth.getParameters()){
        if(p->isMetaParameter())continue;
        var item(new DynamicObject());item.getDynamicObject()->setProperty("name",patchKey(*p));item.getDynamicObject()->setProperty("normal",p->getValue());values.add(item);
    }
    obj.setProperty("parameters",values);auto json=JSON::toString(data);result.replaceAll(json.toRawUTF8(),json.getNumBytesAsUTF8());
}
void loadFamiPatch(AudioProcessor& synth,const MemoryBlock& bytes){
    const auto* ptr=static_cast<const char*>(bytes.getData());
    auto v=bytes.getSize()&&ptr[0]=='{'?parseJSON(String::fromUTF8(ptr,(int)bytes.getSize())):var();
    if(v["format"].toString()!="HwaddoruFami2"){
        bool isAU=v["format"].toString()=="HwaddoruFamiAU1";
        if((patchPlatform()=="AU")==isAU)synth.setStateInformation(bytes.getData(),(int)bytes.getSize());
        else applyLegacyFami(synth,v,bytes);
        return;
    }
    MemoryBlock raw;
    if(v["platform"].toString()==patchPlatform()&&raw.fromBase64Encoding(v["native"].toString())&&!raw.isEmpty()){
        synth.setStateInformation(raw.getData(),(int)raw.getSize());return;
    }
    if(auto* values=v["parameters"].getArray())for(auto* p:synth.getParameters())
        for(const auto& item:*values)if(item["name"].toString()==patchKey(*p)){p->setValueNotifyingHost(jlimit(0.f,1.f,(float)item["normal"]));break;}
}
bool famiRenderHealthy(const AudioProcessor* p){
#if JUCE_MAC
    if(auto* f=dynamic_cast<const FamiProcessor*>(p))return f->renderHealthy.load();
#endif
    return true;
}
bool famiPreviewPending(const AudioProcessor* p){
#if JUCE_MAC
    if(auto* f=dynamic_cast<const FamiProcessor*>(p))return f->previewRequested.load();
#endif
    return false;
}
String famiRuntimeError(const AudioProcessor* processor){
#if JUCE_MAC
    if(auto*fami=dynamic_cast<const FamiProcessor*>(processor);fami&&!fami->ready())return String::fromUTF8("FAMISYNTH-II가 응답하지 않아 렌더링을 중단했습니다.");
#endif
    return {};
}
std::unique_ptr<AudioProcessor> createFamiInstrument(double rate,int block,AudioPluginFormatManager& formats,String&error){
#if JUCE_MAC
    auto result=std::make_unique<FamiProcessor>(rate,block);if(!result->ready()){error=result->error.isNotEmpty()?result->error:String::fromUTF8("FAMISYNTH-II 엔진 연결 실패");return nullptr;}return result;
#elif JUCE_WINDOWS
    auto root=File::getSpecialLocation(File::currentExecutableFile).getParentDirectory().getChildFile("Instruments/FAMISYNTH-II");
    auto file=root.getChildFile("FAMISYNTH-II.vst3");
    if(!file.exists()){error=String::fromUTF8("창 → 플러그인 셋업에서 FAMISYNTH-II를 받은 뒤 다시 선택하세요.");return {};}
    for(auto* format:formats.getFormats())if(format->fileMightContainThisPluginType(file.getFullPathName())){
        OwnedArray<PluginDescription> found;format->findAllTypesForFile(found,file.getFullPathName());
        for(auto* d:found)if(d->isInstrument){
            auto p=formats.createPluginInstance(*d,rate,block,error);
            if(p){MemoryBlock patch;if(auto* client=p->getVST3Client();client!=nullptr&&root.getChildFile("Presets/19SquareBasic.vstpreset").loadFileAsData(patch))client->setPreset(patch);return p;}
        }
    }
    if(error.isEmpty())error=String::fromUTF8("FAMISYNTH-II VST3를 열 수 없음 · x64 C++ 런타임을 확인하세요");return {};

#else
    error="FAMISYNTH-II is unavailable on this platform.";return nullptr;
#endif
}
}
