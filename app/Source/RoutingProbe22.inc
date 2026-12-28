// No plug-in files or device access. Distinct DC levels on each raw pair
// identify remapping, channel contamination, duplicate calls and gain errors.
bool verifyRouting22(){
    struct Probe final:AudioPluginInstance{
        static BusesProperties layout(bool input){
            BusesProperties b;
            if(input){
                b.addBus(true,"Main",AudioChannelSet::stereo());
                b.addBus(true,"Key",AudioChannelSet::stereo());
            }
            b.addBus(false,"Main",AudioChannelSet::stereo());
            if(!input)for(int i=1;i<3;++i)b.addBus(false,"Aux "+String(i),AudioChannelSet::stereo());
            return b;
        }
        explicit Probe(bool input):AudioPluginInstance(layout(input)),detector(input){}
        bool detector,invalid=false;
        int calls=0;
        void prepareToPlay(double,int)override{}
        void releaseResources()override{}
        void processBlock(AudioBuffer<float>& b,MidiBuffer&)override{
            ++calls;
            if(detector){
                if(b.getNumChannels()!=4)return;
                for(int c=0;c<2;++c)b.copyFrom(c,0,b,c+2,0,b.getNumSamples());
            }else{
                for(int c=0;c<b.getNumChannels();++c)
                    FloatVectorOperations::fill(b.getWritePointer(c),(c+1)/16.f,b.getNumSamples());
                if(invalid)b.setSample(4,2,std::numeric_limits<float>::quiet_NaN());
            }
        }
        void fillInPluginDescription(PluginDescription&)const override{}
        const String getName()const override{return "Routing probe";}
        bool acceptsMidi()const override{return false;}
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
    auto e=std::make_unique<AudioEngine>();
    e->prepare(48000,512);e->offline=true;
    Project p;p.loop=p.protectOutput=p.metronome=false;p.panLaw=0;
    p.tracks.resize(4);
    for(auto& t:p.tracks){t.instrument="audio";t.gain=1;t.space=0;}
    if(e->setProject(p,true).isNotEmpty())return false;
    auto& src=*e->runtimes[1];auto& key=*e->runtimes[3];
    auto inst=std::make_unique<Probe>(false);auto* check=inst.get();
    src.proc=std::move(inst);src.kind="vst3";src.timing.instrument.observe(src.proc.get());
    auto tap=std::make_shared<Probe>(true);
    key.rack.push_back({{},{},tap,2,true});
    key.timing.inserts.observe(key.rack);
    for(auto* graph:{&p,&e->project}){
        graph->tracks[1].instrument="vst3";
        auto& dest=graph->tracks[3];dest.inserts.push_back({{},{},false,true});
    }
    e->prepare(48000,512);
    if(e->outputPairs22(1)!=3||e->outputPairs22(0)!=0)return false;
    auto& a=p.tracks[0];auto& b=p.tracks[2];auto& dest=p.tracks[3];
    a.outputSourceId=b.outputSourceId=p.tracks[1].id;
    a.outputPair=1;b.outputPair=2;a.gain=.5f;b.gain=.25f;
    p.tracks[1].gain=.125f;
    a.solo=true;
    AudioBuffer<float> out(2,128);e->setPlaying(true);
    auto match=[&](float l,float r){
        int before=check->calls;
        e->updateMixer(p);e->seek(0);out.clear();e->process(out,7,117);
        if(check->calls!=before+1)return false;
        for(int n=0;n<128;++n){
            const bool valid=n>=7&&n<124;
            if(std::abs(out.getSample(0,n)-(valid?l:0))>1.e-5f||
               std::abs(out.getSample(1,n)-(valid?r:0))>1.e-5f)return false;
        }
        return true;
    };
    if(!match(.5f*3/16.f,.5f*4/16.f))return false;
    a.solo=false;
    if(!match((.125f+.5f*3+.25f*5)/16.f,(.25f+.5f*4+.25f*6)/16.f))return false;
    dest.solo=true;dest.sidechainId=a.id;dest.sidechainExtra={b.id};
    if(!match(8/16.f,10/16.f))return false;
    dest.sidechainPost=true;
    if(!match((.5f*3+.25f*5)/16.f,(.5f*4+.25f*6)/16.f))return false;
    a.mute=true;
    if(!match(.25f*5/16.f,.25f*6/16.f))return false;
    // A failed extra output is quarantined before it reaches any other track.
    check->invalid=true;
    return match(0,0)&&src.failed&&e->pluginFault&&e->runtimeError().isNotEmpty();
}
