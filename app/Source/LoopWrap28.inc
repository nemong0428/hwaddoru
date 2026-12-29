// Vial answers All Sound Off by clearing seconds of delay and reverb memory on the
// audio thread. A loop wrap must release its notes without that message.
bool verifyLoopWrap28(){
    struct Probe final:AudioPluginInstance{
        Probe():AudioPluginInstance(BusesProperties().withOutput("Main",AudioChannelSet::stereo())){}
        std::vector<MidiMessage> seen;
        bool ringing=false; // A note from the keyboard in the plug-in's own window.
        void prepareToPlay(double,int)override{}
        void releaseResources()override{}
        void processBlock(AudioBuffer<float>& b,MidiBuffer& midi)override{
            b.clear();for(const auto e:midi)seen.push_back(e.getMessage());
            // The host fades out the old sound in a block with All Sound Off.
            bool stop=false,note=false;for(const auto e:midi){stop|=e.getMessage().isAllSoundOff();note|=e.getMessage().isNoteOn();}
            if(stop&&!note)for(int ch=0;ch<b.getNumChannels();++ch)b.setSample(ch,0,.2f);
            if(ringing)for(int ch=0;ch<b.getNumChannels();++ch)b.setSample(ch,7,.01f);
        }
        void fillInPluginDescription(PluginDescription&)const override{}
        const String getName()const override{return "Loop probe";}
        bool acceptsMidi()const override{return true;}
        bool producesMidi()const override{return false;}
        double getTailLengthSeconds()const override{return 0;}
        bool hasEditor()const override{return false;}
        AudioProcessorEditor* createEditor()override{return nullptr;}
        int getNumPrograms()override{return 1;}
        int getCurrentProgram()override{return 0;}
        void setCurrentProgram(int)override{}
        const String getProgramName(int)override{return {};}
        void changeProgramName(int,const String&)override{}
        void getStateInformation(MemoryBlock&)override{}
        void setStateInformation(const void*,int)override{}
    };
    auto e=std::make_unique<AudioEngine>();e->prepare(48000,512);
    Project p;p.bpm=120;p.loop=true;p.loopStart=0;p.loopEnd=2;p.protectOutput=p.metronome=false;
    // 0: Vial   1: Vial, muted   2: built-in   3: built-in with a Vial layer and a sampler layer
    // 4: another VST3 instrument
    p.tracks.resize(5);
    for(auto& t:p.tracks){
        t.instrument="audio";t.space=0;
        Clip c;c.length=4;
        c.notes.push_back({0,.25,60,.8f});
        c.notes.push_back({1.5,2,72,.8f}); // Still held when the loop ends.
        t.clips.push_back(c);
    }
    p.tracks[1].mute=true;
    if(e->setProject(p,true).isNotEmpty())return false;
    std::vector<Probe*> probes;
    for(size_t i:{0,1,2,4,3}){
        auto& r=*e->runtimes[i];
        auto source=std::make_unique<Probe>();probes.push_back(source.get());
        r.proc=std::move(source);r.kind=i<2||i==4?"vst3":"sana";r.vial=i<2;r.timing.instrument.observe(r.proc.get());
        e->project.tracks[i].instrument=r.kind;
    }
    auto stack=std::make_unique<LayerEngine>();
    for(auto* name:{"vial","salamander"}){
        auto& voice=stack->voices.emplace_back();voice.patch.instrument=name;
        auto source=std::make_unique<Probe>();probes.push_back(source.get());
        voice.processor=std::move(source);
    }
    stack->hasVial=true;stack->justAdded=false;
    stack->prepare(48000,512,false);
    e->runtimes[3]->stack=std::move(stack);
    e->prepare(48000,512);
    AudioBuffer<float> out(2,490);
    auto run=[&](int blocks){for(auto* x:probes)x->seen.clear();while(blocks-->0)e->process(out,0,490);};
    auto find=[&](int i,auto&& match){
        const auto& seen=probes[(size_t)i]->seen;
        for(int k=0;k<(int)seen.size();++k)if(match(seen[(size_t)k]))return k;
        return -1;
    };
    const auto cut=[](const auto& m){return m.isAllSoundOff();};
    const auto quiet=[](const auto& m){return m.isAllNotesOff();};
    const auto all=[](const auto& m){return m.isAllNotesOff()&&m.getChannel()==2;}; // Also covers Vial with MPE on.
    const auto first=[](const auto& m){return m.isNoteOn()&&m.getNoteNumber()==60;};
    // Probes: 0 Vial, 1 muted Vial, 2 built-in, 3 other VST3, 4 built-in with layers,
    // 5 its Vial layer, 6 its sampler layer.
    // The muted Vial never gets a note, so its memory stays clear after the first message.
    auto allCut=[&](bool muted=false){for(int i=0;i<7;++i)if((muted||i!=1)&&find(i,cut)<0)return false;return true;};
    e->seek(0);e->setPlaying(true);run(90);
    if(!allCut(true)||find(0,first)<0||find(0,quiet)>find(0,first))return false;
    // The loop is 48000 samples long, so this wrap falls inside a block.
    run(10);
    for(int i:{0,1,5})if(find(i,cut)>=0||find(i,quiet)<0||find(i,all)<0)return false;
    for(int i:{2,3,4,6})if(find(i,cut)<0||find(i,all)>=0)return false;
    for(int i:{0,2,3,4,5})if(find(i,first)<0||find(i,quiet)>find(i,first)||find(i,all)>find(i,first))return false;
    if(e->runtimes[0]->active[72]!=0)return false;
    // Seeking and stopping still silence every instrument that sounded at once.
    e->seek(1.5);run(1);if(!allCut()||find(1,cut)>=0||find(1,all)<0)return false;
    // A jump to a point past the loop is a seek, although it also returns to the start.
    e->seek(3);run(1);if(!allCut()||find(0,first)<0)return false;
    e->setPlaying(false);run(1);if(!allCut())return false;
    // Vial is silent now. Starting must not make it clear its memory once more, but it
    // still releases all notes. The other instruments get the usual message.
    e->setPlaying(true);run(1);
    for(int i:{0,1,5})if(find(i,cut)>=0||find(i,all)<0)return false;
    for(int i:{2,3,4,6})if(find(i,cut)<0)return false;
    // The note at the start sounds, so stopping cuts it.
    if(find(0,first)<0||find(5,first)<0)return false;
    e->setPlaying(false);run(1);if(!allCut())return false;
    // A note played while stopped counts too.
    e->preview(0,64,.8f);run(1);e->setPlaying(true);run(1);
    if(find(0,cut)<0||find(5,cut)>=0)return false;
    // So does a sound that Vial makes on its own.
    e->setPlaying(false);run(1);
    for(int i:{0,5}){
        probes[(size_t)i]->ringing=true;run(1);probes[(size_t)i]->ringing=false;
        e->seek(1);run(1);if(find(i,cut)<0||find(5-i,cut)>=0)return false;
    }
    e->seek(1);run(1);
    return find(0,cut)<0&&find(5,cut)<0;
}
