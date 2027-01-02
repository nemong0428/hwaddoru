#include "SetupScan.h"
#include "Isolated22.h"
#include "Workspace20.h"
#include "TextInput.h"
#include "AudioThread.h"
#include <atomic>
#include <thread>
#include <cmath>
#if JUCE_MAC
 #include <semaphore.h>
 #include <fcntl.h>
 #include <unistd.h>
 #include <signal.h>
 #define Point CarbonPoint // JUCE has a Point too
 #include <CoreGraphics/CoreGraphics.h>
 #undef Point
#elif JUCE_WINDOWS
 #include <windows.h>
#endif

namespace hw::isolate22 {
using namespace juce;
namespace {
// Each external processor owns a separate worker. A single producer and
// consumer exchange one bounded block through a private, disposable map.
constexpr int frames=8192, channels=32, maxParameters=16384, events=16384;
constexpr int maxState=24*1024*1024-16;
constexpr int warming=3; // Shared::processor: 0 free, 1 block sent, 2 block done, 3 warming up
enum Command {idle, prepare, capture, restore, release, clearTail, quit};
constexpr double replyMs=5000.;
struct Event {int sample;uint8 len,bytes[3];};
struct Param {std::atomic<float> desired{0},actual{0};std::atomic<int> dirty{0},gesture{0};};
struct Shared {
    std::atomic<int> ready{0},processor{0},job{idle},failed{0},stop{0},editor{0},raise{0},pid{0};
    int n=0,inputs=0,outputs=0,keys=0,rateBlock=512,messages=0,count=0,stateSize=0,hostPid=0;
    std::atomic<int> latency{0};
    std::atomic<uint64> edits25{0};
    std::atomic<int> prepared{0};
    int den=4,num=4;
    bool offline=false,playing=false,live=false;
    double rate=48000,bpm=120,ppq=0,bar=0,seconds=0,tail=0;
    int64 samples=0;
    Param knobs[maxParameters];
    Event midi[events];
    float audio[channels][frames];
    char state[maxState];
    int others=0;
    char title[256]{};
};
static_assert(std::atomic<int>::is_always_lock_free&&std::atomic<float>::is_always_lock_free);
struct Signal {
   #if JUCE_MAC
    sem_t* handle=SEM_FAILED;String key;
    bool open(String uid,bool owner){
        key="/hw"+uid.substring(0,24);
        handle=owner?sem_open(key.toRawUTF8(),O_CREAT|O_EXCL,0600,0):sem_open(key.toRawUTF8(),0);
        if(!owner&&handle!=SEM_FAILED)sem_unlink(key.toRawUTF8());
        return handle!=SEM_FAILED;
    }
    void signal(){if(handle!=SEM_FAILED)sem_post(handle);}
    void wait(){while(sem_wait(handle)!=0&&errno==EINTR){}}
    ~Signal(){if(handle!=SEM_FAILED){sem_close(handle);sem_unlink(key.toRawUTF8());}}
   #else
    HANDLE handle=nullptr;
    bool open(String uid,bool owner){
        auto name="Local\\Hwaddoru-"+uid;
        handle=owner?CreateEventW(nullptr,FALSE,FALSE,name.toWideCharPointer()):OpenEventW(SYNCHRONIZE|EVENT_MODIFY_STATE,FALSE,name.toWideCharPointer());
        return handle!=nullptr;
    }
    void signal(){if(handle)SetEvent(handle);}
    void wait(){WaitForSingleObject(handle,INFINITE);}
    ~Signal(){if(handle)CloseHandle(handle);}
   #endif
};
void removeWorkerFiles(const File& dir){
    if(dir==File()||dir.isSymbolicLink())return;
    for(auto* name:{"plugin.xml","info.xml","audio.map"})dir.getChildFile(name).deleteFile();
    dir.deleteFile();
}
// A busy message thread or a sleeping computer is not evidence that the host has died.
struct HostWatch final:private Thread {
    File dir;
    int parent;
    std::atomic<bool> lost{false};
    HostWatch(File folder,int pid):Thread("VST3 host watch"),dir(std::move(folder)),parent(pid){
        if(parent>0)startThread(Priority::low);
    }
    ~HostWatch()override{stopThread();}
    void run()override{
       #if JUCE_WINDOWS
        const auto host=OpenProcess(SYNCHRONIZE,FALSE,(DWORD)parent);
        if(host){
            DWORD result=WAIT_TIMEOUT;
            while(result==WAIT_TIMEOUT&&!threadShouldExit())result=WaitForSingleObject(host,250);
            CloseHandle(host);
            if(result!=WAIT_OBJECT_0)return;
        }else if(GetLastError()!=ERROR_INVALID_PARAMETER)return;
       #else
        while(getppid()==parent&&!threadShouldExit())wait(250);
       #endif
        if(threadShouldExit())return;
        lost=true;
        // Normally the worker exits its dispatch loop and unmaps the file first.
        // A stuck plug-in may still be holding its own modal loop or audio thread.
        if(wait(3000)||threadShouldExit())return;
        removeWorkerFiles(dir);
       #if JUCE_WINDOWS
        TerminateProcess(GetCurrentProcess(),0);
       #else
        _exit(0);
       #endif
    }
};
struct Head : AudioPlayHead{
    Shared& shared;
    explicit Head(Shared& h):shared(h){}
    Optional<PositionInfo> getPosition()const override{
        PositionInfo p;p.setTimeInSamples(shared.samples);p.setTimeInSeconds(shared.seconds);
        p.setPpqPosition(shared.ppq);p.setPpqPositionOfLastBarStart(shared.bar);
        p.setBpm(shared.bpm);p.setIsPlaying(shared.playing);p.setTimeSignature(TimeSignature{shared.num,shared.den});return p;
    }
};
struct ChildEditor final:DocumentWindow,private Timer{
    Shared& h;
    bool settled=false,refused=false;
    juce::Rectangle<int> before;
    ChildEditor(AudioProcessor& p,Shared& s,std::optional<Point<int>> last):DocumentWindow(s.title[0]?String::fromUTF8(s.title):p.getName(),Colour(0xff302e3c),closeButton),h(s){
        setUsingNativeTitleBar(true);
        auto* editor=p.createEditorAndMakeActive();
        if(!editor)editor=new GenericAudioProcessorEditor(p);
        setContentOwned(editor,true);centreWithSize(getWidth(),getHeight());
        setVisible(true);
       #if JUCE_WINDOWS
        // The plug-in learns the display scale a moment later. Its size is not final before that.
        fit(false);
       #else
        fit(true);
       #endif
        // Reopen where it was closed. Otherwise do not cover the plug-in windows already open.
        const auto wanted=last?*last:getPosition().translated(24*(h.others%8),24*(h.others%8));
        const auto moved=getBounds().withPosition(wanted);
        for(const auto& d:Desktop::getInstance().getDisplays().displays)
            if(d.userBounds.toNearestInt().contains(moved)){setTopLeftPosition(wanted);break;}
        present();startTimer(250);
    }
    // Some editors change size on their own, just after opening or from their own menu.
    void childBoundsChanged(Component* child)override{
        if(!isTimerRunning())before=getBounds();
        DocumentWindow::childBoundsChanged(child);
        if(isVisible())startTimer(250);
    }
    static bool mouseDown(){
       #if JUCE_MAC
        // JUCE does not see a drag that starts inside the plug-in's own view.
        return CGEventSourceButtonState(kCGEventSourceStateCombinedSessionState,kCGMouseButtonLeft);
       #else
        return ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown();
       #endif
    }
    void timerCallback()override{
        if(mouseDown())return;
        stopTimer();
        const auto* display=Desktop::getInstance().getDisplays().getDisplayForRect(getBounds());
        if(!display||isMinimised()||!isVisible())return;
        const auto frame=getPeer()?getPeer()->getFrameSize():BorderSize<int>();
        const auto usable=display->userBounds.toNearestInt();
        const auto wanted=keepEditor(usable,frame,getBounds(),before.getWidth(),before.getHeight());
        // Shrink it only once, after opening. Later sizes are the user's choice.
        const bool first=!std::exchange(settled,true);
        if(first&&!frame.subtractedFrom(usable).contains(getBounds()))fit(true);
        // Leave it where the user dropped it if it was moved meanwhile. Scaling may round by a pixel.
        else if(wanted!=getBounds()&&getPosition().getDistanceFrom(before.getPosition())<=2)setTopLeftPosition(wanted.getPosition());
    }
    // Large editors on a scaled display must not open with the title bar off screen.
    void fit(bool shrink){
        const auto* display=Desktop::getInstance().getDisplays().getDisplayForRect(getBounds());
        auto* editor=dynamic_cast<AudioProcessorEditor*>(getContentComponent());
        if(!display||!editor)return;
        const auto frame=getPeer()?getPeer()->getFrameSize():BorderSize<int>();
        const auto usable=display->userBounds.toNearestInt();
        const auto wanted=placeEditor(usable,frame,getWidth(),getHeight(),shrink&&!refused&&editor->isResizable());
        if(wanted.getWidth()!=getWidth()||wanted.getHeight()!=getHeight()){
            editor->setSize(wanted.getWidth(),wanted.getHeight());
            // Some plug-ins ignore a size from the host and would be cut off.
            // This makes the window ask for their real size and follow it.
            editor->setScaleFactor(1.f);
            refused=getWidth()>wanted.getWidth()+2||getHeight()>wanted.getHeight()+2;
        }
        setTopLeftPosition(placeEditor(usable,frame,getWidth(),getHeight(),false).getPosition());
    }
    void present(){
        setMinimised(false);toFront(true);
       #if JUCE_WINDOWS
        // Allowed because the main process hands over the right on the user's click.
        if(auto* peer=getPeer())SetForegroundWindow((HWND)peer->getNativeHandle());
       #endif
    }
    ~ChildEditor()override{
        if(auto* editor=dynamic_cast<AudioProcessorEditor*>(getContentComponent()))
            editor->getAudioProcessor()->editorBeingDeleted(editor);
    }
    void closeButtonPressed()override{h.editor=0;setVisible(false);}
};
struct Child final:private Thread,private AudioProcessorListener,private Timer {
    AudioPluginInstance& plugin;Shared& h;Signal& wake;Head head;
    MidiBuffer midi;
    std::unique_ptr<ChildEditor> editor;
    std::optional<Point<int>> last;
    std::atomic<bool> listening25{false};
    bool serving=false,awaitingFlush=false;
    std::atomic<bool> flush{false};
    Child(AudioPluginInstance& p,Shared& shared,Signal& sem):Thread("VST3 render"),plugin(p),h(shared),wake(sem),head(h){
        midi.ensureSize(events*12);
        plugin.setPlayHead(&head);plugin.addListener(this);
    }
    ~Child()override{
        stopTimer();signalThreadShouldExit();wake.signal();stopThread(-1);
        editor.reset();plugin.removeListener(this);plugin.setPlayHead(nullptr);
    }
    void audioProcessorChanged(AudioProcessor* p,const ChangeDetails& details)override{
        if(listening25&&h.editor>0&&(details.programChanged||details.nonParameterStateChanged))++h.edits25;
        if(details.latencyChanged&&p)h.latency=jmax(0,p->getLatencySamples());
    }
    void audioProcessorParameterChanged(AudioProcessor*,int i,float v)override{
        if(isPositiveAndBelow(i,h.count)&&std::isfinite(v)){
            auto& knob=h.knobs[i];
            const auto prev=knob.actual.exchange(v);
            if(prev!=v&&listening25&&h.editor>0&&(knob.gesture||!knob.dirty||v!=knob.desired.load()))++h.edits25;
        }
    }
    void audioProcessorParameterChangeGestureBegin(AudioProcessor*,int i) override {if(isPositiveAndBelow(i,h.count))h.knobs[i].gesture=1;}
    void audioProcessorParameterChangeGestureEnd(AudioProcessor*,int i) override {if(isPositiveAndBelow(i,h.count))h.knobs[i].gesture=0;}
    void publish(){
        for(int i=0;i<h.count;++i)h.knobs[i].actual=plugin.getParameters()[i]->getValue();
        h.latency=plugin.getLatencySamples();h.tail=plugin.getTailLengthSeconds();
    }
    void applyParameters(){
        for(int i=0;i<h.count;++i)if(h.knobs[i].dirty.load(std::memory_order_relaxed)&&h.knobs[i].dirty.exchange(0)){
            auto v=h.knobs[i].desired.load();
            if(std::isfinite(v)){h.knobs[i].actual=v;plugin.getParameters()[i]->setValue(v);}
        }
    }
    bool command(int op){
        if(op==capture){
            if(!h.prepared&&h.processor==0)applyParameters();
            MemoryBlock state;
            plugin.getStateInformation(state);
            if(state.getSize()>maxState)return false;
            h.stateSize=(int)state.getSize();
            if(h.stateSize)std::memcpy(h.state,state.getData(),state.getSize());
        }else if(op==restore){
            if(h.stateSize<=0||h.stateSize>maxState)return false;
            plugin.setStateInformation(h.state,h.stateSize);publish();
        }else if(op==clearTail){
            plugin.reset();
        }else if(op==release){
            plugin.releaseResources();h.prepared=0;
        }else if(op==prepare){
            auto layout=plugin.getBusesLayout();
            if(!plugin.acceptsMidi()||!layout.inputBuses.isEmpty()){
                if(!layout.inputBuses.isEmpty())layout.inputBuses.set(0,h.inputs>0?AudioChannelSet::stereo():AudioChannelSet::disabled());
                for(int i=1;i<layout.inputBuses.size();++i)
                    layout.inputBuses.set(i,i==1&&h.keys>0?AudioChannelSet::canonicalChannelSet(h.keys):AudioChannelSet::disabled());
            }
            int remaining=h.outputs;
            for(int i=0;i<layout.outputBuses.size();++i){
                int n=jmin(remaining,2);
                layout.outputBuses.set(i,n?AudioChannelSet::canonicalChannelSet(n):AudioChannelSet::disabled());remaining-=n;
            }
            if(!plugin.setBusesLayout(layout)||plugin.getTotalNumOutputChannels()!=h.outputs||plugin.getTotalNumInputChannels()!=h.inputs)return false;
            plugin.setNonRealtime(h.offline);plugin.setRateAndBufferSizeDetails(h.rate,h.rateBlock);
            plugin.prepareToPlay(h.rate,h.rateBlock);publish();
            h.prepared=1;
            return h.offline||warmUp();
        }
        return true;
    }
    // The first block after preparing takes a plug-in many times longer than the rest, and
    // joining the audio class takes time too. Do both before the audio callback waits for them.
    // Exports have no deadline and skip this, so their result does not change.
    bool warmUp(){
        h.playing=false;h.processor=warming;wake.signal();
        const auto deadline=Time::getMillisecondCounterHiRes()+4000;
        while(h.processor.load()==warming){
            if(h.failed||h.stop||Time::getMillisecondCounterHiRes()>deadline)return false;
            // Some plug-ins need their message thread while they process.
            if(!MessageManager::getInstance()->runDispatchLoopUntil(1))return false;
        }
        return !h.failed;
    }
    void renderSilence(){
        const auto width=jmax(h.inputs,h.outputs);
        if(width<1||width>channels||h.rateBlock<1||h.rateBlock>frames)throw 1;
        float* ptr[channels];
        for(int c=0;c<width;++c)ptr[c]=h.audio[c];
        for(int k=0;k<2;++k){
            AudioBuffer<float> b(ptr,width,h.rateBlock);
            b.clear();midi.clear();plugin.processBlock(b,midi);
        }
    }
    void serveCommand(int op){
        if(op==idle||serving)return;
        // JUCE forwards VST3 parameter edits on processBlock. If transport stopped
        // before that happened, flush once on the render thread without moving time.
        if(op==capture&&h.prepared){
            if(flush)return;
            if(!awaitingFlush&&std::any_of(h.knobs,h.knobs+h.count,[](const Param& k){return k.dirty.load()!=0;})){
                awaitingFlush=true;flush=true;wake.signal();return;
            }
            awaitingFlush=false;
        }
        const ScopedValueSetter<bool> once(serving,true);
        try{
            if(command(op)){h.job=idle;return;}
        }catch(...){}
        h.failed=1;
    }
    // Native file dialogs and menus may dispatch messages without returning to tick().
    // Only read state in a nested loop. Leave editor and lifecycle changes to tick().
    void timerCallback()override{
        if(!h.stop&&!h.failed&&h.job==capture)serveCommand(capture);
    }
    bool tick(){
        if(h.stop||h.failed||h.job==quit)return false;
        serveCommand(h.job.load());
        if(h.failed)return false;
        if(h.editor>0&&!editor){editor=std::make_unique<ChildEditor>(plugin,h,last);listening25=true;}
        if(h.editor==0&&editor){listening25=false;last=editor->getPosition();editor.reset();}
        if(h.raise.exchange(0)&&editor)editor->present();
        return true;
    }
    void run()override{
        ScopedNoDenormals denormals;
        AudioThreadClass priority;
        while(!threadShouldExit()){
            wake.wait();
            if(threadShouldExit()||h.stop)break;
            if(h.processor.load()==warming){
                priority.live(true);
                try{renderSilence();h.processor=0;}catch(...){h.failed=1;return;}
                continue;
            }
            if(flush){
                try{
                    const auto width=jmax(h.inputs,h.outputs);
                    if(width<1||width>channels)throw 1;
                    float silence[channels]{},*ptr[channels];
                    for(int c=0;c<width;++c)ptr[c]=silence+c;
                    AudioBuffer<float> empty(ptr,width,0);
                    midi.clear();applyParameters();plugin.processBlock(empty,midi);
                    flush=false;
                }catch(...){h.failed=1;return;}
            }
            if(h.processor.load()!=1)continue;
            priority.live(h.live);
            try{
                if(h.n<1||h.n>frames||h.inputs<0||h.inputs>channels||h.outputs<1||h.outputs>channels||h.messages<0||h.messages>events)
                    throw 1;
                float* ptr[channels];const auto width=jmax(h.inputs,h.outputs);
                for(int c=0;c<width;++c)ptr[c]=h.audio[c];
                AudioBuffer<float> b(ptr,width,h.n);
                midi.clear();
                for(int k=0;k<h.messages;++k){
                    const auto& m=h.midi[k];
                    if(m.len<1||m.len>3||!isPositiveAndBelow(m.sample,h.n))throw 1;
                    midi.addEvent(m.bytes,m.len,m.sample);
                }
                applyParameters();plugin.processBlock(b,midi);
                if(b.getNumSamples()!=h.n||b.getNumChannels()<h.outputs)throw 1;
                h.processor=2;
            }catch(...){h.failed=1;return;}
        }
    }
    int serve(const HostWatch& host){
        publish();
       #if JUCE_WINDOWS
        h.pid=(int)GetCurrentProcessId();
       #endif
        if(!startThread(Priority::high))return 4;
        h.ready=1;startTimer(40);
        while(!host.lost&&tick())
            if(!MessageManager::getInstance()->runDispatchLoopUntil(3))break;
        return 0;
    }
};
struct Link {
    File dir;Signal wake;ChildProcess child;
    std::unique_ptr<MemoryMappedFile> mapping;
    Shared* h=nullptr;
    ~Link(){
        if(h)h->stop=1;
        wake.signal();
        if(child.isRunning()&&!child.waitForProcessToFinish(200)){child.kill();child.waitForProcessToFinish(500);}
        mapping.reset();
        removeWorkerFiles(dir);
    }
    bool create(const PluginDescription& d,double rate,int blockSize){
        auto uid=Uuid().toString();
        auto target=File::getSpecialLocation(File::tempDirectory).getChildFile("hw-vst-"+uid);
        if(target.exists()||target.isSymbolicLink()||target.createDirectory().failed())return false;
        dir=target;
        auto map=dir.getChildFile("audio.map");
        {
            auto out=map.createOutputStream();
            if(!out||!out->setPosition(sizeof(Shared)-1)||!out->writeByte(0))return false;
        }
        mapping=std::make_unique<MemoryMappedFile>(map,MemoryMappedFile::readWrite);
        if(!mapping->getData()||mapping->getSize()!=sizeof(Shared)||!wake.open(uid,true))return false;
        h=new(mapping->getData()) Shared;
        h->rate=rate;h->rateBlock=blockSize;
       #if JUCE_WINDOWS
        h->hostPid=(int)GetCurrentProcessId();
       #else
        h->hostPid=(int)getpid();
       #endif
        if(!d.createXml()->writeTo(dir.getChildFile("plugin.xml")))return false;
        const auto exe=File::getSpecialLocation(File::currentExecutableFile);
        if(!child.start(StringArray{exe.getFullPathName(),command,uid},0))return false;
        auto deadline=Time::getMillisecondCounterHiRes()+16000;
        while(!h->ready&&child.isRunning()&&Time::getMillisecondCounterHiRes()<deadline)Thread::sleep(3);
        return h->ready==1;
    }
    // Only the host control thread owns this mailbox. Audio has its own
    // independent request flag. Recovery reads never wait on the worker.
    uint64 pending=0,completed=0;
    double until=0;
    String cached;
    void forget(){pending=completed=0;cached.clear();}
    bool answered(double deadline,bool required){
        while(h->job!=idle&&!h->failed){
            if(!child.isRunning())h->failed=1;
            else if(Time::getMillisecondCounterHiRes()<=deadline)Thread::sleep(1);
            else if(required)h->failed=1;
            else return false;
        }
        return !h->failed;
    }
    bool drain(bool required=true){
        if(!pending)return !h->failed;
        if(!answered(required?Time::getMillisecondCounterHiRes()+replyMs:until,required))return false;
        forget();return true;
    }
    Read23 poll(uint64 ticket,String& result){
        if(h->failed)return Read23::unavailable;
        if(completed==ticket){result=cached;return Read23::ready;}
        if(pending){
            if(h->job!=idle){
                if(Time::getMillisecondCounterHiRes()<=until)return Read23::pending;
                if(child.isRunning())return Read23::late;
                h->failed=1;return Read23::unavailable;
            }
            if(pending==ticket){
                const int length=h->stateSize;
                if(length<0||length>maxState){h->failed=1;return Read23::unavailable;}
                cached=length?MemoryBlock(h->state,(size_t)length).toBase64Encoding():String();
                result=cached;completed=ticket;pending=0;return Read23::ready;
            }
            forget();
        }
        if(h->job!=idle)return Read23::pending;
        pending=ticket;until=Time::getMillisecondCounterHiRes()+replyMs;
        h->job=capture;
        return Read23::pending;
    }
    bool call(int op){
        const bool required=op!=capture;
        if(!drain(required))return false;
        forget();
        until=Time::getMillisecondCounterHiRes()+replyMs;
        h->job=op;
        if(answered(until,required))return true;
        // The worker still owns the state buffer until the delayed capture completes.
        if(!required)pending=(std::numeric_limits<uint64>::max)();
        return false;
    }
};
class RemoteParameter final:public HostedAudioProcessorParameter{
    Param& p;
    String id,name,label;
    float initial;
    bool automated;
    int steps;
    bool gesture=false;
    float sent;
public:
    RemoteParameter(Param& ref,const XmlElement& e):p(ref),id(e.getStringAttribute("id")),name(e.getStringAttribute("name")),label(e.getStringAttribute("label")),
         initial((float)e.getDoubleAttribute("initial")),automated(e.getBoolAttribute("auto")),steps(e.getIntAttribute("steps")),sent(ref.actual.load()){}
    String getParameterID()const override{return id;}
    String getName(int len)const override{return name.substring(0,len);}
    String getLabel()const override{return label;}
    float getDefaultValue()const override{return initial;}
    bool isAutomatable()const override{return automated;}
    int getNumSteps()const override{return steps;}
    float getValue()const override{return p.dirty?p.desired.load():p.actual.load();}
    void setValue(float v)override{p.desired=v;p.dirty=1;}
    float getValueForText(const String& text)const override{return jlimit(0.f,1.f,text.getFloatValue());}
    void poll(){
        bool moving=p.gesture!=0;const auto v=getValue();
        if(moving&&!gesture)beginChangeGesture();
        if((moving||gesture)&&sent!=v){sent=v;sendValueChangedMessageToListeners(v);}
        if(!moving&&gesture)endChangeGesture();
        gesture=moving;
    }
};
class Remote final:public AudioPluginInstance,private Timer {
    std::unique_ptr<Link> link;
    PluginDescription desc;
    int keyWidth;
    int checks=0;
    bool wasOpen=false;
    std::vector<RemoteParameter*> params;
    std::array<String,128> pitchNames;
    // No allocation in the audio callback. Preserve note-offs from skipped live blocks.
    std::vector<Event> carried{(size_t)events};
    int waiting=0;
    bool behind=false;
    // The worker is clearing its sound after a stop, see processBlock().
    bool clearing=false;
    const bool vial;
    std::array<float,channels> lastSample{};
    unsigned lastGap=0;
    std::atomic<double> missedAt{0};
public:
    std::atomic<double> lateAt12{0};
private:
    static bool overdue(double since){return since>0&&Time::getMillisecondCounterHiRes()-since>1000.;}
    static bool starts(const Event* list,int count){
        return std::any_of(list,list+count,[](const Event& e){return e.len==3&&(e.bytes[0]&0xf0)==0x90&&e.bytes[2]>0;});
    }
    static BusesProperties buses(const XmlElement& info){
        BusesProperties b;
        if(info.getBoolAttribute("input"))b.addBus(true,"Input",AudioChannelSet::stereo());
        const int key=info.getIntAttribute("key");
        if(key)b.addBus(true,"Sidechain",AudioChannelSet::canonicalChannelSet(key),false);
        for(int n=0;n<info.getIntAttribute("pairs");++n)b.addBus(false,"Output "+String(n+1),AudioChannelSet::stereo(),n==0);
        return b;
    }
    void timerCallback()override{
        auto& h=*link->h;
        if(++checks%20==0&&!link->child.isRunning())h.failed=1;
        const auto missed=missedAt.load();
        if(overdue(missed)&&h.processor==1&&missedAt.load()==missed)h.failed=1;
        if(h.failed){
            stopTimer();
            if(link->child.isRunning())link->child.kill();
            return;
        }
        const int currentLatency=h.latency.load();
        if(getLatencySamples()!=currentLatency)setLatencySamples(currentLatency);
        const bool open=h.editor>0;
        if(open||wasOpen)for(auto* p:params)p->poll();
        wasOpen=open;
    }
    // The plug-in draws its window in its own process. The window that holds this
    // panel stays hidden, and closes together with the one the user sees.
    class Panel final:public AudioProcessorEditor,private Timer {
        Remote& owner;bool opened=false;
    public:
        explicit Panel(Remote& remote):AudioProcessorEditor(remote),owner(remote){setSize(360,128);startTimerHz(10);}
        ~Panel()override{stopTimer();owner.link->h->editor=0;}
        void timerCallback()override{
            if(owner.windowOpen()){opened=true;return;}
            if(!std::exchange(opened,false))return;
            if(auto* window=findParentComponentOfClass<DocumentWindow>())window->closeButtonPressed();
        }
    };
public:
    Remote(std::unique_ptr<Link> l,const PluginDescription& d,const XmlElement& info)
        :AudioPluginInstance(buses(info)),link(std::move(l)),desc(d),keyWidth(info.getIntAttribute("key")),vial(setup::bundledVial(d)){
        for(int n=0;n<128;++n)pitchNames[(size_t)n]=info.getStringAttribute("note"+String(n)).substring(0,96);
        for(auto* knob:info.getChildIterator()){
            auto param=std::make_unique<RemoteParameter>(link->h->knobs[params.size()],*knob);
            params.push_back(param.get());addHostedParameter(std::move(param));
        }
        setLatencySamples(link->h->latency);startTimerHz(40);
    }
    ~Remote()override{stopTimer();}
    std::optional<String> getNameForMidiNoteNumber(int n,int) override {
        if(isPositiveAndBelow(n,128)&&pitchNames[(size_t)n].isNotEmpty())return pitchNames[(size_t)n];
        return std::nullopt;
    }
    Read23 poll(uint64 ticket,String& result){return link->poll(ticket,result);}
    uint64 edits25()const noexcept{return link->h->edits25.load();}
    bool broken()const{return link->h->failed!=0;}
    bool windowOpen()const{return !broken()&&link->h->editor>0;}
    void showWindow(const String& title,int others){
        auto& h=*link->h;
        if(broken())return;
        if(h.editor==0){title.copyToUTF8(h.title,sizeof(h.title));h.others=others;}
       #if JUCE_WINDOWS
        if(const auto pid=h.pid.load())AllowSetForegroundWindow((DWORD)pid);
       #endif
        h.editor=1;h.raise=1;
    }
    void disconnect(){link->child.kill();link->child.waitForProcessToFinish(500);}
    void fillInPluginDescription(PluginDescription& d)const override{d=desc;}
    const String getName()const override{return desc.name;}
    bool hasEditor()const override{return true;}
    AudioProcessorEditor* createEditor()override{return new Panel(*this);}
    bool acceptsMidi()const override{return desc.isInstrument;}
    bool producesMidi()const override{return false;}
    double getTailLengthSeconds()const override{return link->h->tail;}
    int getNumPrograms()override{return 1;}
    int getCurrentProgram()override{return 0;}
    void setCurrentProgram(int)override{}
    const String getProgramName(int)override{return {};}
    void changeProgramName(int,const String&)override{}
    bool isBusesLayoutSupported(const BusesLayout& layout)const override{
        if(layout.getMainOutputChannels()!=2||layout.getMainInputChannels()!=(getBusCount(true)?2:0))return false;
        if(layout.inputBuses.size()>1&&layout.getNumChannels(true,1)>0&&layout.getNumChannels(true,1)!=keyWidth)return false;
        for(auto& b:layout.outputBuses)if(b.size()!=0&&b.size()!=2)return false;
        return true;
    }
    // Configuration can start just after a live callback left a late block with the worker.
    bool settle(){
        auto& h=*link->h;
        const auto limit=Time::getMillisecondCounterHiRes()+1000.;
        while(h.processor==1&&!h.failed){
            if(!link->child.isRunning()||Time::getMillisecondCounterHiRes()>limit)h.failed=1;
            else Thread::sleep(1);
        }
        if(h.failed)return false;
        h.processor=0;missedAt=0;behind=clearing=false;waiting=0;lastSample.fill(0);
        return true;
    }
    // exportMix calls reset before each offline pass. Never block a live callback here.
    void reset()override{
        if(isNonRealtime()&&!broken()&&settle())link->call(clearTail);
    }
    void prepareToPlay(double sr,int block)override{
        auto& h=*link->h;
        if(block>frames||block<1||!settle()||!link->drain())throw 1;
        h.rate=sr;h.rateBlock=block;h.offline=isNonRealtime();
        h.inputs=getTotalNumInputChannels();h.outputs=getTotalNumOutputChannels();
        h.keys=getBusCount(true)>1?getChannelCountOfBus(true,1):0;
        h.prepared=0;
        if(h.inputs>channels||h.outputs>channels)throw 1;
        // A plug-in that only fails to warm up stays in the project as a broken one. If it were
        // dropped here, every edit would start it again.
        if(!link->call(prepare)&&!h.prepared)throw 1;
        setLatencySamples(h.latency);
    }
    void releaseResources()override{if(!broken()&&settle())link->call(release);}
    void setStateInformation(const void* src,int len)override{
        if(len<=0||len>maxState||broken()||!link->drain())throw 1;
        auto& h=*link->h;std::memcpy(h.state,src,(size_t)len);h.stateSize=len;
        if(!link->call(restore))throw 1;
    }
    void getStateInformation(MemoryBlock& out)override{
        if(!link->call(capture)){
            if(broken())throw 1;
            throw CaptureTimeout{};
        }
        auto& h=*link->h;
        const int length=h.stateSize;
        if(length<0||length>maxState)throw 1;
        if(length>0)out.replaceAll(h.state,(size_t)length);
    }
    void processBlock(AudioBuffer<float>& buffer,MidiBuffer& midi)override{
        auto& h=*link->h;
        const auto len=buffer.getNumSamples(),ins=getTotalNumInputChannels(),outs=getTotalNumOutputChannels();
        if(len==0)return;
        if(h.failed||len>frames||ins>channels||outs>channels||ins!=h.inputs||outs!=h.outputs||
           buffer.getNumChannels()<jmax(ins,outs))throw 1;
        const bool live=!isNonRealtime();
        auto store=[&](Event* list,int& used,bool immediate){
            for(const auto e:midi){
                if(!isPositiveAndBelow(e.samplePosition,len)||e.numBytes>3||e.numBytes<1)continue;
                if(used==events){h.failed=1;throw 1;}
                auto& event=list[used++];event.sample=immediate?0:e.samplePosition;event.len=uint8(e.numBytes);
                std::memcpy(event.bytes,e.data,(size_t)e.numBytes);
            }
        };
        // The worker owns all audio/MIDI fields while processor is 1. A late result (2)
        // belongs to the previous block and can be discarded before the next submission.
        if(h.processor==1){
            if(!live||overdue(missedAt.load())){h.failed=1;throw 1;}
            store(carried.data(),waiting,true);
            clearing=clearing&&!starts(carried.data(),waiting);
            buffer.clear();lastSample.fill(0);
            if(!clearing){missedBlocks.fetch_add(1,std::memory_order_relaxed);lateAt12=Time::getMillisecondCounterHiRes();}
            return;
        }
        if(h.processor==2){h.processor=0;missedAt=0;clearing=false;}
        if(h.processor!=0)throw 1;
        h.n=len;h.live=live;
        int used=std::exchange(waiting,0);
        std::copy_n(carried.data(),used,h.midi);
        store(h.midi,used,false);
        if(auto* ph=getPlayHead())if(auto p=ph->getPosition()){
            h.samples=p->getTimeInSamples().orFallback(0);h.seconds=p->getTimeInSeconds().orFallback(0);
            h.bpm=p->getBpm().orFallback(120);h.ppq=p->getPpqPosition().orFallback(0);
            h.bar=p->getPpqPositionOfLastBarStart().orFallback(0);h.playing=p->getIsPlaying();
            if(auto meter=p->getTimeSignature()){h.num=meter->numerator;h.den=meter->denominator;}
        }
        h.messages=used;
        for(int k=0;k<ins;++k)std::memcpy(h.audio[k],buffer.getReadPointer(k),len*sizeof(float));
        for(int k=ins;k<outs;++k)FloatVectorOperations::clear(h.audio[k],len);
        // Vial needs longer than a short buffer to clear its effects after All Sound Off.
        // Nothing should sound then, so end with a short fade instead of making the audio
        // device wait. The worker finishes meanwhile and its result is not used.
        const bool stop=vial&&live&&!starts(h.midi,used)&&std::any_of(h.midi,h.midi+used,[](const Event& e){return e.len==3&&(e.bytes[0]&0xf0)==0xb0&&e.bytes[1]==120;});
        h.processor=1;link->wake.signal();
        if(stop){
            missedAt=Time::getMillisecondCounterHiRes();clearing=true;
            // After a silent block there is nothing left to fade.
            if(gaps.load(std::memory_order_relaxed)!=lastGap)lastSample.fill(0);
            const int fade=jmin(len,128);
            for(int k=0;k<outs;++k){
                auto* out=buffer.getWritePointer(k);
                for(int i=0;i<len;++i)out[i]=i<fade?lastSample[(size_t)k]*square(1.f-(i+1)/(float)fade):0.f;
            }
            lastSample.fill(0);return;
        }
        const auto began=Time::getMillisecondCounterHiRes(),length=len*1000./jmax(1.,getSampleRate());
        const auto deadline=began+(!live?replyMs:behind?jlimit(1.,100.,length):jlimit(8.,100.,length*2));
        auto note=[&]{
            const auto waited=Time::getMillisecondCounterHiRes()-began;
            for(auto old=longestWait.load(std::memory_order_relaxed);waited>old&&!longestWait.compare_exchange_weak(old,waited,std::memory_order_relaxed);){}
        };
        while(h.processor.load()!=2){
            const auto now=Time::getMillisecondCounterHiRes();
            if(h.failed||(!live&&now>deadline)){h.failed=1;note();throw 1;}
            if(now>deadline){
                note();behind=true;missedAt=now;lateAt12=now;
                buffer.clear();lastSample.fill(0);missedBlocks.fetch_add(1,std::memory_order_relaxed);return;
            }
            Thread::yield();
        }
        note();behind=false;
        for(int k=0;k<outs;++k){buffer.copyFrom(k,0,h.audio[k],len);lastSample[(size_t)k]=h.audio[k][len-1];}
        lastGap=gaps.load(std::memory_order_relaxed);
        h.processor=0;
    }
};
}
int run(const StringArray& args){
    if(args.size()!=2||args[1].length()!=32||!args[1].containsOnly("0123456789abcdef"))return 2;
    const auto dir=File::getSpecialLocation(File::tempDirectory).getChildFile("hw-vst-"+args[1]);
    const auto map=dir.getChildFile("audio.map"),meta=dir.getChildFile("plugin.xml");
    if(dir.isSymbolicLink()||map.isSymbolicLink()||meta.isSymbolicLink()||map.getSize()!=sizeof(Shared)||meta.getSize()>1024*1024)return 2;
    bool orphaned=false;
    const ScopeGuard cleanup{[&]{if(orphaned)removeWorkerFiles(dir);}};
    MemoryMappedFile memory(map,MemoryMappedFile::readWrite);
    Signal wake;
    if(!memory.getData()||memory.getSize()!=sizeof(Shared)||!wake.open(args[1],false))return 2;
    auto& h=*static_cast<Shared*>(memory.getData());
    HostWatch host(dir,h.hostPid);
    const ScopeGuard note{[&]{orphaned=host.lost.load();}};
    try{
        auto xml=parseXML(meta);PluginDescription d;
        if(!xml||!d.loadFromXml(*xml)||d.pluginFormatName!="VST3"||!File::isAbsolutePath(d.fileOrIdentifier)
           ||!File(d.fileOrIdentifier).hasFileExtension("vst3")||!File(d.fileOrIdentifier).exists())return 3;
        AudioPluginFormatManager formats;addDefaultFormatsToManager(formats);
        String error;auto p=formats.createPluginInstance(d,h.rate,h.rateBlock,error);
        if(!p||p->getBusCount(false)<1||p->getParameters().size()>maxParameters)return 3;
        auto layout=p->getBusesLayout();
        XmlElement info("REMOTE");
        // JUCE VST3 exposes names from program 0 independent of channel.
        // Read once in the child, never query a plug-in from a UI paint or audio block.
        if(d.isInstrument)for(int n=0;n<128;++n){
            if(auto label=p->getNameForMidiNoteNumber(n,1);label&&label->trim().isNotEmpty()){
                auto s=label->trim().substring(0,96);
                if(!s.containsAnyOf("\r\n\t")&&std::none_of(s.begin(),s.end(),[](auto c){return c<32;}))
                    info.setAttribute("note"+String(n),s);
            }
        }
        info.setAttribute("input",p->getBusCount(true)>0);
        info.setAttribute("pairs",jmin(16,p->getBusCount(false)));
        if(p->getBusCount(true)>1&&!d.isInstrument){
            for(int width:{2,1}){
                layout.inputBuses.set(0,AudioChannelSet::stereo());
                layout.inputBuses.set(1,AudioChannelSet::canonicalChannelSet(width));
                if(p->checkBusesLayoutSupported(layout)){info.setAttribute("key",width);break;}
            }
        }
        h.count=p->getParameters().size();
        for(auto* param:p->getParameters()){
            auto* row=info.createNewChildElement("P");
            if(auto* hosted=dynamic_cast<HostedAudioProcessorParameter*>(param))row->setAttribute("id",hosted->getParameterID());
            row->setAttribute("label",param->getLabel());row->setAttribute("name",param->getName(128));
            row->setAttribute("initial",double(param->getDefaultValue()));row->setAttribute("auto",param->isAutomatable());
            row->setAttribute("steps",param->getNumSteps());
        }
        if(!info.writeTo(dir.getChildFile("info.xml")))return 3;
        Child client(*p,h,wake);
        return client.serve(host);
    }catch(...){h.failed=1;return 4;}
}
std::unique_ptr<AudioPluginInstance> open(const PluginDescription& d,double rate,int blockSize,String& error){
    error=String::fromUTF8("독립 VST3 호스트를 시작하지 못했습니다.");
    auto link=std::make_unique<Link>();
    if(!link->create(d,rate,blockSize))return {};
    auto path=link->dir.getChildFile("info.xml");
    if(path.isSymbolicLink()||path.getSize()>8*1024*1024)return {};
    auto info=parseXML(path);
    if(!info||!info->hasTagName("REMOTE")||info->getNumChildElements()>maxParameters||info->getNumChildElements()!=link->h->count||
       !isPositiveAndBelow(info->getIntAttribute("pairs")-1,16)||!isPositiveAndBelow(info->getIntAttribute("key"),3))return {};
    error.clear();return std::make_unique<Remote>(std::move(link),d,*info);
}
Read23 pollState23(AudioProcessor* proc,uint64 ticket,String& result){
    if(ticket)if(auto* remote=dynamic_cast<Remote*>(proc))return remote->poll(ticket,result);
    return Read23::local;
}
uint64 editSerial25(const AudioProcessor* p) noexcept{
    if(auto* r=dynamic_cast<const Remote*>(p))return r->edits25();
    return 0;
}
bool remote23(const AudioProcessor* p) noexcept{return dynamic_cast<const Remote*>(p)!=nullptr;}
bool late12(const AudioProcessor* p) noexcept{
    const auto* r=dynamic_cast<const Remote*>(p);
    const double at=r?r->lateAt12.load(std::memory_order_relaxed):0;
    return at>0&&Time::getMillisecondCounterHiRes()-at<5000;
}
bool failed(const AudioProcessor* p) noexcept{
    if(auto* x=dynamic_cast<const Remote*>(p))return x->broken();
    return false;
}
void showEditor(AudioProcessor* p,const String& title,int others){
    if(auto* x=dynamic_cast<Remote*>(p))x->showWindow(title,others);
}
bool editorOpen(const AudioProcessor* p) noexcept{
    auto* x=dynamic_cast<const Remote*>(p);
    return x&&x->windowOpen();
}
juce::Rectangle<int> placeEditor(juce::Rectangle<int> usable,BorderSize<int> frame,int width,int height,bool canResize){
    const auto area=frame.subtractedFrom(usable);
    if(canResize&&width>0&&height>0&&(width>area.getWidth()||height>area.getHeight())){
        const auto scale=jmin(area.getWidth()/(double)width,area.getHeight()/(double)height);
        width=(int)(width*scale);height=(int)(height*scale);
    }
    // Centre it. If it still cannot fit, keep the top left corner and title bar reachable.
    return {jmax(area.getX(),area.getCentreX()-width/2),jmax(area.getY(),area.getCentreY()-height/2),width,height};
}
juce::Rectangle<int> keepEditor(juce::Rectangle<int> usable,BorderSize<int> frame,juce::Rectangle<int> bounds,int oldWidth,int oldHeight){
    const auto area=frame.subtractedFrom(usable);
    if(bounds.getRight()>area.getRight()&&bounds.getX()+oldWidth<=area.getRight())
        bounds.setX(jmax(area.getX(),area.getRight()-bounds.getWidth()));
    if(bounds.getBottom()>area.getBottom()&&bounds.getY()+oldHeight<=area.getBottom())
        bounds.setY(jmax(area.getY(),area.getBottom()-bounds.getHeight()));
    return bounds;
}
void letRunningCopyForward(){
   #if JUCE_WINDOWS
    struct Search{DWORD main=0;bool starting=false;} found;
    EnumWindows([](HWND window,LPARAM data)->BOOL{
        auto& search=*reinterpret_cast<Search*>(data);
        DWORD pid=0;GetWindowThreadProcessId(window,&pid);
        if(pid==0||pid==GetCurrentProcessId())return TRUE;
        wchar_t title[16]{};GetWindowTextW(window,title,16);
        const bool shown=IsWindowVisible(window)&&wcscmp(title,L"Hwaddoru")==0;
        if(!shown&&search.starting)return TRUE;
        auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
        if(!process)return TRUE;
        wchar_t path[2048]{};DWORD size=2048;
        const bool named=QueryFullProcessImageNameW(process,0,path,&size)!=0;
        CloseHandle(process);
        // A folder window can have the same title.
        const auto own=File::getSpecialLocation(File::currentExecutableFile).getFileName();
        if(!named||!String(path).fromLastOccurrenceOf("\\",false,false).equalsIgnoreCase(own))return TRUE;
        if(shown){search.main=pid;return FALSE;}
        search.starting=true;return TRUE;
    },(LPARAM)&found);
    // A copy that is still starting has only hidden windows and is hard to tell from a
    // plug-in process. This right ends with the user's next click elsewhere.
    if(found.main)AllowSetForegroundWindow(found.main);
    else if(found.starting)AllowSetForegroundWindow(ASFW_ANY);
   #endif
}
void bringForward(DocumentWindow& main){
    // Raising the main window alone would cover the app's other windows.
    std::vector<Component::SafePointer<Component>> above;
    auto& desktop=Desktop::getInstance();
    bool found=false;
    for(int i=0;i<desktop.getNumComponents();++i){
        auto* c=desktop.getComponent(i);
        if(c==&main)found=true;
        else if(auto* w=dynamic_cast<DocumentWindow*>(c);found&&w&&w->isVisible()&&!w->isMinimised())above.push_back(w);
    }
    main.setVisible(true);main.toFront(true);
   #if JUCE_WINDOWS
    if(auto* peer=main.getPeer())SetForegroundWindow((HWND)peer->getNativeHandle());
   #endif
    for(auto& window:above)if(window)window->toFront(true);
    // The plug-ins' own windows belong to other processes. Leave out those the user closed.
    for(int i=0;i<desktop.getNumComponents();++i)
        if(auto* w=dynamic_cast<DocumentWindow*>(desktop.getComponent(i)))
            if(auto* editor=dynamic_cast<AudioProcessorEditor*>(w->getContentComponent()))
                if(auto* remote=dynamic_cast<Remote*>(editor->getAudioProcessor());remote&&remote->windowOpen())remote->showWindow({},0);
}
bool verifyEditorPlacement(){
    const juce::Rectangle<int> laptop(0,0,1536,824);const BorderSize<int> frame(31,8,8,8); // 1920x1080 at 125 %
    const auto vial=placeEditor(laptop,frame,1400,820,true),fixed=placeEditor(laptop,frame,1400,820,false);
    const auto compact=placeEditor(laptop,frame,236,220,true);
    const auto second=placeEditor(laptop.translated(-1536,200),frame,1400,1200,false);
    const juce::Rectangle<int> inside(100,60,700,410),parked(1200,600,700,410),above(-90,-20,700,410);
    // Vial at 100 %, enlarged from a window near the middle of the laptop's screen.
    if(keepEditor(laptop,frame,{346,172,1400,820},980,574)!=juce::Rectangle<int>(128,31,1400,820)||
       keepEditor(laptop,frame,{900,60,700,410},400,234)!=juce::Rectangle<int>(828,60,700,410))return false;
    // A window the user parked across an edge stays there, whether it shrinks or grows.
    if(keepEditor(laptop,frame,inside,400,234)!=inside||keepEditor(laptop,frame,parked,900,527)!=parked||
       keepEditor(laptop,frame,parked,400,234)!=parked||keepEditor(laptop,frame,above,400,234)!=above)return false;
    return frame.subtractedFrom(laptop).contains(vial)&&std::abs(vial.getWidth()*820-vial.getHeight()*1400)<=1400&&
           fixed.getY()==31&&fixed.getWidth()==1400&&fixed.getHeight()==820&&
           compact.getWidth()==236&&compact.getHeight()==220&&frame.subtractedFrom(laptop).contains(compact)&&
           second.getY()==231&&second.getX()>=-1528;
}
#if JUCE_WINDOWS
// Activates a window the way Windows does for a click on its title bar.
bool verifyTitleClickFocus(){
    struct View:Component{
        int keys=0;
        View(){setWantsKeyboardFocus(true);setSize(240,160);}
        bool keyPressed(const KeyPress&)override{++keys;return true;}
    };
    struct Test final:ViewWindow{
        View view;
        Test():ViewWindow("Focus check",Colours::black,0){setUsingNativeTitleBar(true);setContentNonOwned(&view,true);setVisible(true);}
        ~Test()override{clearContentComponent();}
        HWND handle()const{return (HWND)getWindowHandle();}
    };
    const auto wait=[]{MessageManager::getInstance()->runDispatchLoopUntil(200);};
    Test first,second;wait();
    const auto click=[&](Test& w){
        SendMessageW(w.handle(),WM_MOUSEACTIVATE,(WPARAM)w.handle(),MAKELPARAM(HTCAPTION,WM_LBUTTONDOWN));
        SetActiveWindow(w.handle());SetFocus(w.handle());
        return GetFocus()==w.handle();
    };
    // A key that arrives at once must reach the view, and so must one that arrives later.
    if(!click(first)||!first.getPeer()->handleKeyPress(KeyPress(KeyPress::F9Key))||first.view.keys!=1)return false;
    if(!click(second))return false;
    wait();
    if(!second.view.hasKeyboardFocus(false)||!second.getPeer()->handleKeyPress(KeyPress(KeyPress::F9Key))||second.view.keys!=1||first.view.keys!=1)return false;
    // Coming back to a half-typed name must not select it, or the next key would replace it.
    TextInput input;TextEditor name;
    first.view.addAndMakeVisible(name);name.setBounds(10,10,200,28);name.setSelectAllWhenFocused(true);
    if(!click(first))return false;
    name.grabKeyboardFocus();wait();name.setText("Lead",false);name.moveCaretToEnd();
    if(!click(second))return false;
    wait();
    if(name.hasKeyboardFocus(true)||!click(first))return false;
    wait();
    const bool kept=name.hasKeyboardFocus(true)&&first.getPeer()->handleKeyPress(KeyPress('a',{},'A'))&&name.getText()=="LeadA";
    // Moving between fields of one window still selects everything.
    first.view.grabKeyboardFocus();wait();name.grabKeyboardFocus();wait();
    const bool selected=name.getHighlightedText()=="LeadA";
    // Rename selects the old name on purpose, also when it is called from another window.
    name.moveCaretToEnd();
    if(!click(second))return false;
    wait();name.grabKeyboardFocus();name.selectAll();wait();
    const bool renamed=name.hasKeyboardFocus(true)&&name.getHighlightedText()=="LeadA";
    // The same holds between two fields in different windows.
    TextEditor other;second.view.addAndMakeVisible(other);other.setBounds(10,10,200,28);
    name.moveCaretToEnd();
    if(!click(second))return false;
    other.grabKeyboardFocus();wait();
    if(!other.hasKeyboardFocus(true)||!click(first))return false;
    wait();
    const bool both=name.hasKeyboardFocus(true)&&name.getHighlightedRegion().isEmpty()&&name.getCaretPosition()==5;
    name.giveAwayKeyboardFocus();wait();
    return kept&&selected&&renamed&&both;
}
#endif
bool testDisconnect(AudioProcessor* p){
    if(auto* x=dynamic_cast<Remote*>(p)){x->disconnect();return true;}
    return false;
}
}
