// Included by Audio.cpp after AudioEngine::Runtime is defined. Test only the
// real mixer and hosted parameters, without scanning or loading a user plug-in.
namespace hw {
bool verifyFx09() {
    using namespace juce;
    struct GainProbe final : AudioPluginInstance {
        GainProbe():AudioPluginInstance(BusesProperties()
            .withInput("Input",AudioChannelSet::stereo(),true)
            .withOutput("Output",AudioChannelSet::stereo(),true)) {
            // Simulate a newer plug-in whose parameter order changed.
            addHostedParameter(std::make_unique<AudioParameterFloat>(ParameterID{"other",1},
                "Other",NormalisableRange<float>(0.f,1.f),.375f));
            addHostedParameter(std::make_unique<AudioParameterFloat>(ParameterID{"level",1},
                "Trim",NormalisableRange<float>(0.f,1.f),.5f));
        }
        void prepareToPlay(double,int) override {}
        void releaseResources() override {}
        void processBlock(AudioBuffer<float>& signal,MidiBuffer&) override {
            signal.applyGain(getParameters()[1]->getValue());
        }
        void fillInPluginDescription(PluginDescription&)const override {}
        const String getName()const override {return "FX automation test";}
        bool acceptsMidi()const override {return false;}
        bool producesMidi()const override {return false;}
        double getTailLengthSeconds()const override {return 0.;}
        bool hasEditor()const override {return false;}
        AudioProcessorEditor* createEditor()override {return nullptr;}
        int getNumPrograms()override {return 1;}
        int getCurrentProgram()override {return 0;}
        void setCurrentProgram(int)override {}
        const String getProgramName(int)override {return {};}
        void changeProgramName(int,const String&)override {}
        void getStateInformation(MemoryBlock&)override {}
        void setStateInformation(const void*,int)override {}
    };
    auto engine=std::make_unique<AudioEngine>();
    engine->prepare(48000,512);
    Project graph;
    graph.loop=false;graph.protectOutput=false;graph.panLaw=0;graph.bpm=120;
    auto& t=graph.tracks.emplace_back();
    t.instrument="audio";t.gain=1;t.space=0;
    auto signal=std::make_shared<AudioAsset>();
    signal->samples.setSize(1,48000);
    std::fill_n(signal->samples.getWritePointer(0),48000,.25f);
    AudioClip clip;
    clip.file=File::getSpecialLocation(File::tempDirectory).getChildFile(Uuid().toString()+".wav").getFullPathName();
    clip.duration=1.;clip.fadeIn=clip.fadeOut=0;
    t.audioClips.push_back(clip);
    engine->assets[clip.file]=signal;
    if(engine->setProject(graph,true).isNotEmpty())return false;

    // Seed a matching rack entry. setProject then exercises the usual reuse,
    // binding resolution and lane installation code outside the render thread.
    auto probe=std::make_shared<GainProbe>();
    probe->setRateAndBufferSizeDetails(48000,512);
    auto& slot=t.inserts.emplace_back();
    slot.xml="in-memory-fx-probe";
    engine->runtimes.front()->rack.push_back({slot.xml,{},probe});
    t.fxBindings.push_back({slot.uid,"level","Trim",0,.5f});
    constexpr int target=automation::count;
    t.automationClips.push_back({target,.125,.125,false,{{0,.25f},{.125,.75f}}});
    if(engine->setProject(graph).isNotEmpty())return false;
    AudioBuffer<float> output(2,4096);
    auto read=[&](double beat,int count){
        engine->seek(beat);
        engine->setPlaying(true);
        engine->process(output,7,count);
    };
    auto matches=[&](int index,float trim){
        for(int ch=0;ch<2;++ch)
            if(std::abs(output.getSample(ch,7+index)-trim*.25f)>1.e-5f)return false;
        return probe->getParameters()[0]->getValue()==.375f;
    };
    read(0,191);
    if(!matches(0,.5f)||!matches(190,.5f))return false;
    read(.125,3199);
    if(!matches(0,.25f)||!matches(128,.25f+.5f*128/3000) ||
       !matches(1536,.25f+.5f*1536/3000)||!matches(3072,.5f))return false;

    // Muting an active lane, or passing its end, restores the manual value.
    read(.15625,97);
    if(!matches(0,.375f))return false;
    t.automationClips.front().muted=true;
    engine->updateMixer(graph);
    engine->process(output,7,97);
    if(!matches(0,.5f)||!matches(96,.5f))return false;
    t.automationClips.front().muted=false;
    t.automationClips.front().points={{0,.625f},{.125,.625f}};
    engine->updateMixer(graph);
    read(.15625,97);
    if(!matches(0,.625f))return false;

    // During a touch, monitor the live value. Release returns to the envelope.
    engine->touchAutomation(t.id,target,.875f);
    engine->process(output,7,97);
    if(!matches(0,.875f))return false;
    engine->releaseAutomation();
    engine->process(output,7,97);
    if(!matches(0,.625f))return false;

    t.inserts[0].bypass=true;
    engine->updateMixer(graph);
    engine->process(output,7,97);
    if(!matches(0,1.f)||probe->getParameters()[1]->getValue()!=.5f)return false;
    t.inserts[0].bypass=false;
    engine->updateMixer(graph);read(.15625,97);
    if(!matches(0,.625f))return false;
    // Removing the last binding must release a retained plug-in as well.
    t.automationClips.clear();
    t.fxBindings.clear();
    if(engine->setProject(graph).isNotEmpty())return false;
    engine->process(output,7,97);
    if(!matches(0,.5f)||!matches(96,.5f))return false;
    t.pan=.37f;t.gain=.63f;engine->updateMixer(graph);
    read(.125,96);
    const float previous=output.getSample(0,7);
    t.automationClips={{automation::level,0,2,false,{{0,.63f},{2,.63f}}}};
    engine->updateMixer(graph);read(.125,96);
    if(std::abs(previous-output.getSample(0,7))>1.e-6f||std::abs(previous-.125f*.63f*.63f)>1.e-6f)return false;
    t.pan=0;t.gain=1;t.automationClips.clear();
    auto master=std::make_shared<GainProbe>();
    master->setRateAndBufferSizeDetails(48000,512);
    auto& bus=graph.master;
    auto& fx=bus.inserts.emplace_back();fx.xml="memory-master";
    engine->masterRack.push_back({fx.xml,{},master});
    bus.fxBindings.push_back({fx.uid,"level","Trim",0,.5f});
    bus.automationClips={{automation::level,0,1,false,{{0,1},{1,0}}},
                         {target,0,1,false,{{0,.25f},{1,.25f}}}};
    Project copy;
    if(decode(JSON::parse(JSON::toString(encode(graph))),copy).failed()||
       copy.master.fxBindings!=bus.fxBindings||copy.master.automationClips!=bus.automationClips||
       copy.master.inserts.front().uid!=fx.uid||engine->setProject(graph).isNotEmpty())return false;
    read(.5,97);
    if(!matches(0,.0625f)||!matches(96,.125f*(.5f-96.f/24000)))return false;
    engine->touchAutomation(bus.id,target,.75f);
    engine->process(output,7,64);
    if(!matches(0,.375f*(.5f-97.f/24000)))return false;
    engine->releaseAutomation();
    bus.inserts[0].bypass=true;engine->updateMixer(graph);read(.25,100);
    if(!matches(0,.375f)||master->getParameters()[1]->getValue()!=.5f)return false;
    engine->touchAutomation(bus.id,automation::level,.125f);engine->process(output,7,97);
    if(!matches(0,.0625f))return false;
    engine->releaseAutomation();
    bus.automationClips[0].target=automation::pan;
    if(decode(encode(graph),copy).wasOk())return false;
    auto legacy=encode(graph);legacy.getDynamicObject()->setProperty("version",10);
    if(decode(legacy,copy).failed()||!copy.master.automationClips.empty())return false;
    FxGestures watcher(*engine,fx.uid,master);
    auto* knob=master->getParameters()[1];knob->setValueNotifyingHost(.33f);
    knob->beginChangeGesture();knob->setValueNotifyingHost(.6f);
    engine->process(output,7,64);
    knob->setValueNotifyingHost(.8f);knob->endChangeGesture();
    std::vector<FxGestures::Event> events;
    watcher.consume([&](auto e){events.push_back(e);});
    return events.size()==4&&events.front().phase==FxGestures::begin&&events.front().amount==.33f&&
        events.back().phase==FxGestures::end&&events.back().amount==.8f&&events.back().beat>events.front().beat;
}
}
