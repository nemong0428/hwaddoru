// Separate outputs of a Drum Sampler. Steady, distinct levels per pad make every
// route visible in the sum. No device, pack or external plug-in is needed.
bool verifyKitOutputs11(){
    struct Late final : AudioPluginInstance {
        pdc::Delay<pdc::Stereo> fifo;
        explicit Late(int frames):AudioPluginInstance(BusesProperties().withInput("In",AudioChannelSet::stereo(),true)
            .withOutput("Out",AudioChannelSet::stereo(),true)){setLatencySamples(frames);}
        void prepareToPlay(double,int)override{fifo.clear();}
        void reset()override{fifo.clear();}
        void releaseResources()override{}
        void processBlock(AudioBuffer<float>& b,MidiBuffer&)override{pdc::alignStereo(fifo,b,getLatencySamples());}
        void fillInPluginDescription(PluginDescription&)const override{}
        const String getName()const override{return "Late";}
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
    constexpr int rate=48000,frames=rate;
    TemporaryFile files[]{TemporaryFile(".wav"),TemporaryFile(".wav"),TemporaryFile(".wav")};
    for(int k=0;k<3;++k){
        WavAudioFormat wav;
        std::unique_ptr<OutputStream> stream=files[k].getFile().createOutputStream();
        auto writer=wav.createWriterFor(stream,AudioFormatWriterOptions{}.withSampleRate(rate).withNumChannels(2).withBitsPerSample(24));
        const int n=k==2?rate:rate/8;
        AudioBuffer<float> s(2,n);
        Random random(k+1);
        for(int i=0;i<n;++i)for(int ch=0;ch<2;++ch)
            s.setSample(ch,i,.3f*(random.nextFloat()*2.f-1.f)*(k==2?1.f:1.f-(float)i/n));
        if(!writer||!writer->writeFromAudioSampleBuffer(s,0,n))return false;
    }
    Project base;base.loop=false;base.bpm=120;base.panLaw=0;base.protectOutput=false;
    {
        auto& t=base.tracks.emplace_back();
        t.instrument="drumsampler";t.name="Kit";t.gain=.8f;t.pan=.25f;t.space=0;
        for(int key:{36,38,42,46}){
            auto& pad=t.drumPads[key];
            pad.file=files[key==36?0:1].getFile().getFullPathName();
            pad.pan=key==38?-.3f:key==46?.6f:0;pad.gainDb=key==42?-3.f:0;pad.choke=key>=42?3:0;
        }
        auto& c=t.clips.emplace_back();c.length=4;
        c.notes={{0,.1,36,1},{.25,.1,38,.8f},{.5,.1,46,.7f},{.55,.1,42,.9f},{1,.1,36,.6f},{1.01,.1,38,1}};
    }
    auto separated=base;
    auto& kit=separated.tracks[0];
    kit.channels={drumOut::make("Kick",Colours::red),drumOut::make("Hat",Colours::blue)};
    kit.drumPads[36].output=kit.channels[0].id;kit.drumPads[46].output=kit.channels[1].id;
    const auto kick=kit.channels[0].id;
    auto render=[&](const Project& p,int late=0,int block=512,std::function<void(AudioEngine&)> during={})->AudioBuffer<float>{
        AudioEngine e;e.offline=true;e.prepare(rate,512);
        AudioBuffer<float> out(2,frames);out.clear();
        if(e.setProject(p,true).isNotEmpty())return {};
        if(late){
            const auto row=(size_t)drumOut::engineIndex(p,0,0);
            e.runtimes[row]->rack.push_back({{}, {},std::make_shared<Late>(late)});
            e.runtimes[row]->timing.inserts.observe(e.runtimes[row]->rack);
            e.project.tracks[row].inserts.emplace_back();
            e.prepare(rate,512);
        }
        e.seek(0);e.setPlaying(true);
        for(int i=0;i<frames;i+=block){
            if(during&&i>=frames/2){during(e);during={};}
            e.process(out,i,jmin(block,frames-i));
        }
        return out;
    };
    auto distance=[&](const AudioBuffer<float>& a,const AudioBuffer<float>& b,int shift=0,int from=0){
        if(a.getNumSamples()!=frames||b.getNumSamples()!=frames)return 99.f;
        float most=0;
        for(int ch=0;ch<2;++ch)for(int i=from;i+shift<frames;++i)most=jmax(most,std::abs(a.getSample(ch,i)-b.getSample(ch,i+shift)));
        return most;
    };
    auto fail=[](const char* what){Logger::writeToLog(String("Kit outputs: ")+what);return false;};
    const auto whole=render(base);
    if(whole.getMagnitude(0,frames)<.05f)return fail("reference is silent");
    // The choke pair is on different outputs in this comparison.
    if(distance(whole,render(separated))>1.e-5f)return fail("sum");
    if(distance(whole,render(separated,0,119))>1.e-5f)return fail("sum in short blocks");
    if(distance(whole,render(separated,333),333)>1.e-5f)return fail("latency of one channel");
    // Mute and Solo reach one channel only.
    auto without=[&](std::function<bool(int)> keep){
        auto p=base;std::erase_if(p.tracks[0].clips[0].notes,[&](auto& n){return !keep(n.pitch);});return p;
    };
    auto muted=separated;muted.tracks[0].channels[0].mute=true;
    const auto noKick=render(without([](int n){return n!=36;}));
    if(distance(noKick,render(muted))>1.e-5f)return fail("mute");
    auto soloed=separated;soloed.tracks[0].channels[0].solo=true;
    const auto onlyKick=render(without([](int n){return n==36;}));
    if(distance(onlyKick,render(soloed))>1.e-5f)return fail("solo");
    if(distance(onlyKick,render(soloed,333),333)>1.e-5f)return fail("solo with latency");
    // Export: the files of a kit add up to the kit without its own FX, pan and fader.
    {
        auto p=separated;auto& t=p.tracks[0];
        t.eqLow=6;t.channels[0].gain=.7f;t.channels[1].pan=.4f;t.channels[0].busSends[1]=.5f;t.channels[1].solo=true;
        auto flat=p;flat.tracks[0].eqLow=0;flat.tracks[0].gain=1;flat.tracks[0].pan=0;
        flat.tracks[0].channels[0].busSends[1]=0;flat.tracks[0].channels[1].solo=false;
        const auto list=drumOut::stems(p);
        if(list.size()!=3||list[2].channel!=-1)return fail("list of stems");
        AudioBuffer<float> sum(2,frames);sum.clear();
        for(const auto& part:list){
            const auto one=render(drumOut::stemMix(p,part)),live=render(p,0,512,[&](AudioEngine& e){e.updateMixer(drumOut::stemMix(p,part));});
            if(one.getNumSamples()!=frames||one.getMagnitude(0,frames)<.01f)return fail("silent stem");
            if(distance(one,live,0,frames/2+512)>1.e-5f)return fail("stem through the mixer");
            for(int ch=0;ch<2;++ch)sum.addFrom(ch,0,one,ch,0,frames);
        }
        const auto plain=render(flat);
        if(distance(sum,plain)>1.e-5f)return fail("sum of stems");
    }
    // Chance and alternating samples: the mix, a second render and the files of the
    // channels hold the same hits in every pass of a loop.
    {
        auto p=separated;auto& t=p.tracks[0];
        p.loop=true;p.loopStart=0;p.loopEnd=1;
        for(int key:{36,38}){
            auto& pad=t.drumPads[key];pad.robin=true;pad.more.resize(1);
            pad.more[0].file=files[key==36?1:0].getFile().getFullPathName();
        }
        t.clips[0].length=1;t.clips[0].notes.clear();
        for(int i=0;i<16;++i)t.clips[0].notes.push_back({i/16.,.03,i%3?36:38,.5f+i*.03f});
        for(auto& n:t.clips[0].notes)n.probability=55;
        t.clips[0].notes[5].repeat=3;t.groove.swing=50;
        const auto mix=render(p);
        if(mix.getMagnitude(0,frames)<.05f||distance(mix,render(p,0,119))>1.e-5f)return fail("the same hits twice");
        auto first=p;first.loop=false;
        if(distance(mix,render(first))<.01f)return fail("the second pass is empty");
        auto always=p;for(auto& n:always.tracks[0].clips[0].notes)n.probability=100;
        if(distance(mix,render(always))<.01f)return fail("chance is not applied");
        auto flat=p;flat.tracks[0].gain=1;flat.tracks[0].pan=0;
        AudioBuffer<float> sum(2,frames);sum.clear();
        for(const auto& part:drumOut::stems(p)){
            const auto one=render(drumOut::stemMix(p,part));
            if(one.getNumSamples()!=frames)return fail("stem with chance");
            for(int ch=0;ch<2;++ch)sum.addFrom(ch,0,one,ch,0,frames);
        }
        if(distance(sum,render(flat))>1.e-5f)return fail("hits of the stems");
        // The joined kit is what Freeze renders.
        auto joined=p;for(auto& [key,pad]:joined.tracks[0].drumPads)pad.output.clear();joined.tracks[0].channels.clear();
        if(distance(mix,render(joined))>1.e-5f)return fail("hits of the joined kit");
    }
    // The mixer path and a change of routing while playing.
    if(distance(whole,render(separated,0,512,[&](AudioEngine& e){e.updateMixer(separated);}))>1.e-5f)return fail("mixer update");
    const auto live=render(separated,0,512,[&](AudioEngine& e){e.updateMixer(muted);});
    if(distance(noKick,live,0,frames/2+512)>1.e-5f)return fail("live mute");
    const auto split=render(base,0,512,[&](AudioEngine& e){e.setProject(separated);});
    const auto joined=render(separated,0,512,[&](AudioEngine& e){e.setProject(base);});
    if(distance(whole,split)>1.e-5f||distance(whole,joined)>1.e-5f)return fail("live routing");
    // A send belongs to the channel, and does not repeat the direct sound.
    auto send=separated;send.tracks[0].channels[0].busSends[2]=1;send.busOutput[2]=0;
    const auto returned=render(send);
    float excess=0;
    for(int i=0;i<frames;++i){
        const float plain=onlyKick.getSample(0,i)/(.8f*.75f);
        excess=jmax(excess,std::abs(returned.getSample(0,i)-whole.getSample(0,i)-plain*send.busLevels[2]));
    }
    if(excess>1.e-5f)return fail("channel send");
    // Only the kick drives the compressor of another track.
    auto ducked=separated;ducked.tracks[0].gain=0;
    {
        auto& bass=ducked.tracks.emplace_back();bass.instrument="audio";bass.space=0;bass.gain=1;
        AudioClip clip;clip.file=files[2].getFile().getFullPathName();clip.duration=1;clip.fadeIn=clip.fadeOut=0;
        bass.audioClips={clip};
        bass.sidechainComp=true;bass.sidechainId=kick;bass.compressorThreshold=-40;bass.compressorRatio=10;
        bass.compressorAttack=1;bass.compressorRelease=50;
    }
    if(ducked.validateSidechains()!=0||ducked.tracks[1].sidechainId!=kick)return fail("sidechain validation");
    auto quiet=ducked;std::erase_if(quiet.tracks[0].clips[0].notes,[](auto& n){return n.pitch==36;});
    auto silent=ducked;silent.tracks[0].clips[0].notes.clear();
    const auto still=render(silent);
    if(distance(still,render(quiet))>1.e-6f)return fail("other pads reach the detector");
    if(distance(still,render(ducked))<.05f)return fail("the kick does not reach the detector");
    auto off=ducked;off.tracks[0].channels[0].mute=true;
    if(distance(still,render(off))>1.e-6f)return fail("a muted kick still reaches the detector");
    auto alone=ducked;alone.tracks[1].solo=true;
    if(distance(render(ducked),render(alone))>1.e-6f)return fail("detector of a soloed track");
    // Storage. Older files keep their format.
    if((int)encode(base)["version"]!=21)return fail("format of a plain kit");
    Project first,second;
    const auto saved=JSON::toString(encode(ducked));
    if((int)encode(ducked)["version"]!=22||decode(parseJSON(saved),first).failed()||
       decode(parseJSON(JSON::toString(encode(first))),second).failed()||JSON::toString(encode(second))!=saved||
       second.tracks[0].channels.size()!=2||second.tracks[0].drumPads!=ducked.tracks[0].drumPads||
       second.tracks[1].sidechainId!=kick)return fail("two reopenings");
    if(distance(render(ducked),render(second))>1.e-6f)return fail("sound after reopening");
    // A copy has channels of its own, and a pad with a lost channel stays audible.
    auto copy=ducked.tracks[0];drumOut::renew(copy);
    if(copy.channels[0].id==kick||copy.drumPads[36].output!=copy.channels[0].id||
       copy.drumPads[46].output!=copy.channels[1].id||copy.drumPads[38].output.isNotEmpty())return fail("copy");
    auto lost=separated;lost.tracks[0].drumPads[36].output="gone";
    if(lost.validateSidechains()!=1||lost.tracks[0].drumPads[36].output.isNotEmpty()||
       distance(whole,render(lost))>1.e-5f)return fail("lost channel");
    if(drumOut::listeners(ducked,kick).size()!=1)return fail("listeners");
    drumOut::remove(ducked,ducked.tracks[0],0);
    return ducked.tracks[0].drumPads[36].output.isEmpty()&&ducked.tracks[1].sidechainId.isEmpty()&&
        ducked.tracks[0].channels.size()==1?true:fail("removal");
}

// What the player hears while a loop is recorded, and how the recording starts and ends.
bool verifyTakeKeys11(){
    auto fail=[](const char* what){Logger::writeToLog(String("Take keys: ")+what);return false;};
    Project song;song.bpm=120;song.loop=true;song.loopStart=4;song.loopEnd=6;song.metronome=false;
    auto& t=song.tracks.emplace_back();t.instrument="drumsampler";
    auto& c=t.clips.emplace_back();c.start=4;c.length=4;c.controls={{0,64,0}};
    AudioEngine e;e.prepare(48000,256);e.selectMidiTrack(0);
    if(e.setProject(song).isNotEmpty())return fail("engine");
    AudioBuffer<float> block(2,256);std::vector<AudioEngine::TakeEvent> events;
    // What the instrument receives in one block, with an event of the keyboard in it.
    auto play=[&](const MidiMessage* m=nullptr){
        if(m){auto now=*m;now.setTimeStamp(Time::getMillisecondCounterHiRes()*.001);e.handleIncomingMidiMessage(nullptr,now);}
        block.clear();e.process(block,0,256);
    };
    auto has=[&](auto test){for(const auto x:e.runtimes[0]->midi)if(test(x.getMessage()))return true;return false;};
    const auto silence=[](const MidiMessage& m){return m.isAllNotesOff()||m.isAllSoundOff();};
    const auto down=[](const MidiMessage& m){return m.isControllerOfType(64)&&m.getControllerValue()==127;};
    // From a song that plays: the count and the first pass begin exactly on the range.
    e.setPlaying(true);for(int i=0;i<9;++i)play();
    e.startLoopTake({4,6},1,100,100);
    if(e.cursor!=4||e.isPlaying())return fail("start");
    const auto pedal=MidiMessage::controllerEvent(1,64,127),key=MidiMessage::noteOn(1,40,(uint8)90);
    play();play(&pedal);
    while(e.takeWait>1024)play();
    play(&key);
    while(e.takeWait>256)play();
    bool cut=false,held=false;
    while(e.cursor<4.1){play();cut|=has(silence);held|=has(down);}
    auto s=e.readLoopTake(events);
    if(cut||!held)return fail("early note");
    if(events.size()!=2||events[0].pass!=-1||events[1].pass!=0||events[1].beat!=4||s.stopped)return fail("early events");
    // The pedal is still down after the edge, although the part lifts it there.
    while(e.takePass<1)play();
    if(!has(down))return fail("pedal at the edge");
    e.audioDeviceStopped();s=e.readLoopTake(events);
    if(!s.stopped)return fail("device");
    e.readLoopTake(events,true);
    e.startLoopTake({4,6},4,100,100);play();e.audioDeviceStopped();s=e.readLoopTake(events);
    if(!s.stopped||s.countIn)return fail("device in the count-in");
    e.readLoopTake(events,true);
    return !e.midiRecording()?true:fail("end");
}
