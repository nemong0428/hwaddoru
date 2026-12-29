// Audio devices that exist only in this test.
struct TestDevice28 final:AudioIODevice {
    int size=512;double rate=48000;BigInteger ins,outs;bool on=false,off=false;
    TestDevice28(const String& name,const String& type):AudioIODevice(name,type){}
    StringArray getOutputChannelNames()override{return {"L","R"};}
    StringArray getInputChannelNames()override{return {"In"};}
    Array<double> getAvailableSampleRates()override{return {44100.,48000.};}
    Array<int> getAvailableBufferSizes()override{return {256,512,1024};}
    int getDefaultBufferSize()override{return 512;}
    String open(const BigInteger& i,const BigInteger& o,double r,int n)override{if(off)return "The driver does not answer";ins=i;outs=o;rate=r;size=n;on=true;return {};}
    void close()override{on=false;}
    bool isOpen()override{return on;}
    void start(AudioIODeviceCallback*)override{}
    void stop()override{}
    bool isPlaying()override{return on;}
    String getLastError()override{return {};}
    int getCurrentBufferSizeSamples()override{return size;}
    double getCurrentSampleRate()override{return rate;}
    int getCurrentBitDepth()override{return 24;}
    BigInteger getActiveOutputChannels()const override{return outs;}
    BigInteger getActiveInputChannels()const override{return ins;}
    int getOutputLatencyInSamples()override{return 0;}
    int getInputLatencyInSamples()override{return 0;}
};
struct TestType28 final:AudioIODeviceType {
    StringArray names,microphones;int preferred;bool driver=false;
    TestType28(const String& type,StringArray list,int index):AudioIODeviceType(type),names(std::move(list)),preferred(index){}
    void scanForDevices()override{}
    StringArray getDeviceNames(bool input)const override{return driver?names:input?microphones:names;}
    int getDefaultDeviceIndex(bool input)const override{return input&&!driver?-1:preferred;}
    int getIndexOfDevice(AudioIODevice* d,bool)const override{return d?names.indexOf(d->getName()):-1;}
    bool hasSeparateInputsAndOutputs()const override{return !driver;}
    AudioIODevice* createDevice(const String& out,const String&)override{if(!names.contains(out))return nullptr;auto* d=new TestDevice28(out,getTypeName());d->off=driver&&out.endsWith("off");return d;}
};
struct TestDevices28 final:AudioDeviceManager {
    StringArray names,microphones,drivers;int preferred;DeviceMemory28 memory;
    TestDevices28(StringArray list,int index):names(std::move(list)),preferred(index){}
    void createAudioDeviceTypes(OwnedArray<AudioIODeviceType>& types)override{
        types.add(new TestType28("First",{"Built-in"},0));
        auto* second=new TestType28("Second",names,preferred);second->microphones=microphones;types.add(second);
        if(!drivers.isEmpty()){auto* t=new TestType28("Driver",drivers,0);t->driver=true;types.add(t);}
    }
};
template<typename Check> void testAudioSettings28(const File& folder,Check&& check){
    const auto file=folder.getChildFile("audio-test.xml"),mark=devicememory::startMark(file);
    file.deleteFile();mark.deleteFile();
    const auto now=[](AudioDeviceManager& d){const auto s=d.getAudioDeviceSetup();return d.getCurrentAudioDeviceType()+"/"+s.outputDeviceName+"/"+String(s.bufferSize)+"/"+String((int)s.sampleRate);};
    const auto choose=[&](const String& name,int size,double rate){
        TestDevices28 d({"Speakers","Interface"},0);d.memory.start(d,file);
        d.setCurrentAudioDeviceType("Second",true);
        auto s=d.getAudioDeviceSetup();s.outputDeviceName=name;s.bufferSize=size;s.sampleRate=rate;
        const auto error=d.setAudioDeviceSetup(s,true);d.memory.save(d,file);return error.isEmpty();
    };
    const auto again=[&](StringArray names,int preferred){TestDevices28 d(std::move(names),preferred);d.memory.start(d,file);return now(d);};
    const bool fresh=again({"Speakers","Interface"},0).startsWith("First/Built-in/");
    bool kept=choose("Interface",1024,44100)&&again({"Speakers","Interface"},0)=="Second/Interface/1024/44100";
    kept=kept&&again({"Speakers"},0).isNotEmpty()&&!again({"Speakers"},0).contains("Interface")&&file.existsAsFile()&&
         again({"Speakers","Interface"},0)=="Second/Interface/1024/44100";
    check(fresh&&kept,"The chosen audio device and buffer return at the next start, and an unplugged one falls back");
    const bool follows=choose("Speakers",256,48000)&&again({"Speakers","Headphones"},1)=="Second/Headphones/256/48000";
    mark.replaceWithText("1");
    const bool safe=again({"Speakers"},0).startsWith("First/")&&!mark.existsAsFile()&&again({"Speakers"},0).startsWith("Second/");
    file.replaceWithText("<DEVICESETUP");
    check(follows&&safe&&again({"Speakers"},0).startsWith("First/"),"The default output is followed, and a driver that crashed is skipped once");
    file.deleteFile();
    {
        // Only the microphone is gone: the chosen output stays.
        const auto start=[&](TestDevices28& d){d.memory.start(d,file);return now(d)+(d.memory.usesSubstitute()?"/other":"");};
        const auto pick=[&](TestDevices28& d,const String& type,const String& out,const String& in){
            d.setCurrentAudioDeviceType(type,true);auto s=d.getAudioDeviceSetup();s.outputDeviceName=out;s.inputDeviceName=in;s.bufferSize=1024;
            const auto e=d.setAudioDeviceSetup(s,true);d.memory.save(d,file);return e.isEmpty();
        };
        bool ok=false;
        {TestDevices28 d({"Speakers","Interface"},0);d.microphones={"Mic"};start(d);ok=pick(d,"Second","Interface","Mic");}
        {TestDevices28 d({"Speakers","Interface"},0);ok=ok&&start(d)=="Second/Interface/1024/48000";auto s=d.getAudioDeviceSetup();s.sampleRate=44100;d.setAudioDeviceSetup(s,true);d.memory.save(d,file);}
        // The interface goes while the settings are open: its choice waits for its return.
        {TestDevices28 d({"Speakers"},0);ok=ok&&start(d).endsWith("/other");auto s=d.getAudioDeviceSetup();s.bufferSize=512;s.sampleRate=44100;d.setAudioDeviceSetup(s,true);d.memory.save(d,file);}
        {TestDevices28 d({"Speakers","Interface"},0);d.microphones={"Mic"};ok=ok&&start(d)=="Second/Interface/1024/44100"&&d.getAudioDeviceSetup().inputDeviceName=="Mic";
        // An input borrowed for monitoring is not stored, but a new buffer is.
        const auto original=d.getAudioDeviceSetup();auto borrowed=original;borrowed.useDefaultInputChannels=false;borrowed.inputChannels.setRange(0,1,true);
        d.setAudioDeviceSetup(borrowed,true);borrowed=d.getAudioDeviceSetup();auto s=borrowed;s.bufferSize=256;d.setAudioDeviceSetup(s,true);
        d.memory.save(d,file,&original,&borrowed);}
        {TestDevices28 d({"Speakers","Interface"},0);d.microphones={"Mic"};ok=ok&&start(d)=="Second/Interface/256/44100"&&d.getAudioDeviceSetup().inputChannels.isZero();}
        check(ok,"An unplugged microphone or interface and a borrowed input do not change the chosen device");
        // A driver whose interface is off stays listed. Another type plays, and the choice remains.
        {TestDevices28 d({"Speakers"},0);d.drivers={"Studio"};start(d);ok=pick(d,"Driver","Studio","Studio");}
        const auto kept=file.loadFileAsString();
        {TestDevices28 d({"Speakers"},0);d.drivers={"Another","Studio"};ok=ok&&start(d)=="Driver/Studio/1024/48000";}
        auto xml=parseXML(file);if(xml){xml->setAttribute(devicememory::outputName,"Studio off");xml->writeTo(file);}
        // Settings made for the substitute are used again, also without losing the driver.
        {TestDevices28 d({"Speakers"},0);d.drivers={"Studio off"};ok=ok&&start(d)=="First/Built-in/512/48000/other"&&d.getCurrentAudioDevice()!=nullptr;
        auto s=d.getAudioDeviceSetup();s.bufferSize=256;d.setAudioDeviceSetup(s,true);d.memory.save(d,file);}
        {TestDevices28 d({"Speakers"},0);d.drivers={"Studio off"};ok=ok&&start(d)=="First/Built-in/256/48000/other";}
        check(ok&&!kept.contains(devicememory::follows)&&parseXML(file)->getStringAttribute(devicememory::outputName)=="Studio off","A driver that does not open is replaced for this start only");
        // Channels 3 and 4 of an interface do not exist on the new default output.
        {TestDevices28 d({"Speakers"},0);start(d);pick(d,"Second","Speakers","");}
        if(auto old=parseXML(file)){old->setAttribute(devicememory::outputs,"1100");old->writeTo(file);}
        {TestDevices28 d({"Speakers","Headphones"},1);start(d);const auto s=d.getAudioDeviceSetup();
        check(s.outputDeviceName=="Headphones"&&s.outputChannels[0]&&s.outputChannels[1],"A new default output plays on its own first two channels");}
        // A microphone that returns while the app runs is still the chosen one.
        ok=true;
        {TestDevices28 d({"Speakers","Interface"},0);d.microphones={"Mic"};start(d);ok=pick(d,"Second","Interface","Mic");}
        {TestDevices28 d({"Speakers","Interface"},0);start(d);for(auto* t:d.getAvailableDeviceTypes())if(auto* x=dynamic_cast<TestType28*>(t);x&&x->getTypeName()=="Second")x->microphones={"Mic"};
        auto s=d.getAudioDeviceSetup();s.bufferSize=256;d.setAudioDeviceSetup(s,true);d.memory.save(d,file);}
        {TestDevices28 d({"Speakers","Interface"},0);d.microphones={"Mic"};ok=ok&&start(d)=="Second/Interface/256/48000"&&d.getAudioDeviceSetup().inputDeviceName=="Mic";}
        // An interface that is gone for good: the substitute keeps its own buffer, and another pick replaces the choice.
        {TestDevices28 d({"Speakers"},0);ok=ok&&start(d)=="Second/Speakers/512/48000/other";auto s=d.getAudioDeviceSetup();s.bufferSize=1024;d.setAudioDeviceSetup(s,true);d.memory.save(d,file);}
        {TestDevices28 d({"Speakers"},0);ok=ok&&start(d)=="Second/Speakers/1024/48000/other"&&pick(d,"First","Built-in","");}
        {TestDevices28 d({"Speakers","Interface"},0);ok=ok&&start(d)=="First/Built-in/1024/48000";}
        check(ok,"A returning microphone stays chosen, and a substitute device keeps its own settings");
        file.deleteFile();
    }
    // The window must keep one size with its content, or Windows draws it stretched.
    TestDevices28 d({"Speakers","Interface"},0);d.memory.start(d,file);
    struct Window final:ViewWindow{
        Window():ViewWindow("Audio settings check",Colours::black,DocumentWindow::closeButton){setUsingNativeTitleBar(true);}
        void closeButtonPressed()override{}
    } window;
    int saves=0;
    window.setContentOwned(new AudioSettings28(d,[&]{++saves;}),true);window.setResizable(true,false);window.setResizeLimits(570,450,1500,1200);window.setVisible(true);
    const auto fits=[&]{
        MessageManager::getInstance()->runDispatchLoopUntil(120);
        auto* view=window.getContentComponent();auto* list=view->getChildComponent(0);
        bool ok=window.getHeight()>=450&&view->getHeight()>=400&&list->getHeight()<=view->getHeight()&&list->getWidth()==view->getWidth();
        // The size of the system's own window, which Windows can hold above the size JUCE asked for.
        const auto native=window.getPeer()->getBounds();
        ok=ok&&std::abs(native.getHeight()-window.getHeight())<=2&&std::abs(native.getWidth()-window.getWidth())<=2;
        return ok;
    };
    bool ok=fits();
    d.setCurrentAudioDeviceType("Second",true);ok=fits()&&ok&&saves==1;
    for(const auto [w,h]:{std::pair{900,700},{640,520},{820,520},{820,640}}){
        // As if the user dragged the lower right corner.
        window.getConstrainer()->setBoundsForComponent(&window,window.getBounds().withSize(w,h),false,false,true,true);
        ok=fits()&&ok&&window.getWidth()==w&&window.getHeight()==h;
    }
    d.setCurrentAudioDeviceType("First",true);ok=fits()&&ok;
    check(ok&&saves==2,"The audio settings window and its content keep the same size");
}
