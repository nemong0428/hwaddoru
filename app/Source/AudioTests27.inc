{
    // Generated, non-tonal PCM probes. Use a reference reader to compare the
    // actual WAV and the monitor feed across different callback partitions.
    constexpr int frames=8192;
    const File destination=dir.getChildFile("engine27-render.wav");
    const String path=dir.getChildFile("engine27-impulses.wav").getFullPathName();
    auto sample=std::make_shared<AudioAsset>();
    sample->sampleRate=44100.;
    sample->samples.setSize(2,10000);
    Random generator(270026);
    for(int i=0;i<10000;++i)for(int ch=0;ch<2;++ch)
        sample->samples.setSample(ch,i,(generator.nextFloat()-.5f)*.32f);
    Project p;p.bpm=120;p.loop=false;p.protectOutput=false;p.master.gain=.8f;
    p.tempos={{.045,91},{.19,128},{.3,93}};p.rebuildTimeline();
    p.tracks.resize(4);
    for(size_t j=0;j<p.tracks.size();++j){
        auto& t=p.tracks[j];t.instrument="audio";t.gain=.29f;t.space=0;
        t.pan=(j==0?-.39f:.14f);t.eqMid=j==1?4.f:0.f;
        t.bus=j<2?2:0;
        if(j==2)t.busSends[0]=.13f;
        auto& c=t.audioClips.emplace_back();c.file=path;c.duration=.12;
        c.start=j*.031;c.reversed=j==2;c.sourceOffset=j*.015;c.fadeIn=.001;c.fadeOut=.007;
        c.fadeShape=(int)j%3;
    }
    auto& tr=p.tracks[0];auto base=tr.audioClips.front();
    // Deliberately interleave late, muted and very short parts. Do not reorder
    // the track since overlapping clips must sum in their original order.
    for(int k=0;k<64;++k){
        auto c=base;c.start=1.+k*.1;c.duration=.008;
        if(k==40||k==43){c.start=.071;c.duration=.033;c.muted=k==43;}
        tr.audioClips.push_back(c);
    }
    p.busOutput[1]=1;p.busLevels[0]=.84f;
    auto engine=std::make_unique<AudioEngine>();engine->prepare(48000,512);engine->assets[path]=sample;
    bool good=engine->setProject(p,true).isEmpty();
    AudioBuffer<float> live(2,frames),render(2,frames);
    engine->seek(0);engine->setPlaying(true);
    for(int i=0;i<frames;){const auto count=jmin(frames-i,i%2?113:257);engine->process(live,i,count);i+=count;}
    engine->setPlaying(false);engine->offline=true;engine->prepare(48000,512);
    auto end=p.beatAtSeconds(frames/48000.);
    good=good&&engine->exportWav(destination,end,nullptr,{0.,end}).wasOk();
    WavAudioFormat format;
    std::unique_ptr<AudioFormatReader> reader(format.createReaderFor(destination.createInputStream().release(),true));
    good=good&&reader&&reader->lengthInSamples==frames&&reader->read(&render,0,frames,0,true,true);
    float maxDiff=0;
    if(good)for(int ch=0;ch<2;++ch)for(int n=0;n<frames;++n){
        const float error=std::abs(render.getSample(ch,n)-live.getSample(ch,n));
        if(!std::isfinite(error))good=false;
        maxDiff=jmax(maxDiff,error);
    }
    std::cout<<"Audio27 live vs WAV max difference "<<maxDiff<<std::endl;
    check(good&&live.getMagnitude(0,frames)>.001f&&maxDiff<.000001f,
          "Live PCM and 24-bit export agree through tempo, reverse, overlap, resampling, EQ and nested sends with different buffers");
    reader.reset();
    const auto backupDigest=SHA256(destination).toHexString();
    engine->cancelRender.store(true);
    const bool cancelled=engine->exportMix(destination,end,16,false,nullptr,{0.,end}).failed();
    engine->cancelRender.store(false);
    check(cancelled&&SHA256(destination).toHexString()==backupDigest,"Cancelled render cannot overwrite the last known good audio");
    #if JUCE_MAC
    auto alias=destination.getNonexistentSibling();
    check(destination.createSymbolicLink(alias,false)&&engine->exportMix(alias,end,24,false,nullptr,{0.,end}).failed()&&
          alias.isSymbolicLink()&&SHA256(destination).toHexString()==backupDigest&&
          project25::sameFile27(destination.getFullPathName(),alias),"Render cannot replace linked source audio");
    #endif
    // Separately exercise 96 kHz preparation and the same-rate path. Both
    // must sound the resampled asset on the correct side of a trim.
    engine->offline=false;
    bool changedRate=true;
    for(double rate:{96000.,44100.,48000.}){
        engine->prepare(rate,512);
        engine->seek(0);engine->setPlaying(true);engine->process(live,0,2048);
        changedRate&=std::isfinite(live.getMagnitude(0,2048))&&live.getMagnitude(0,2048)>.002f;
    }
    check(changedRate,"Switching output 48 to 96 to 44.1 to 48 kHz refreshes shared conversion filters and retains audio");
    // A seek between contiguous calls cannot depend on the previous filter tail.
    p.tracks.resize(1);auto& t=p.tracks.front();t.audioClips.resize(1);t.eqLow=14;t.eqMid=10;t.eqHigh=5;
    t.audioClips.front().start=0;t.audioClips.front().duration=.09;
    engine->offline=false;
    good=engine->setProject(p,true).isEmpty();
    engine->seek(0);engine->setPlaying(true);engine->process(live,0,512);
    const float peak=live.getMagnitude(0,512);
    engine->seek(4.);engine->process(live,512,128);
    check(good&&peak>.001f&&live.getMagnitude(512,128)<1.e-9f,
          "Seeking directly to an empty section clears track EQ without waiting for a silent device callback");
    // A direct MIDI-only edit should not invalidate media timing. A tempo
    // change must invalidate it, including a seek into a resampled late clip.
    p.tracks[0].audioClips.front().start=4;p.tempos={{2,60}};p.rebuildTimeline();
    good=engine->setProject(p,true).isEmpty();
    engine->seek(3.99);engine->process(live,0,1024);
    check(good&&live.getMagnitude(0,480)==0.f&&live.getMagnitude(481,543)>.001f,
          "Moving an audio clip across a tempo change updates its exact sample onset");
    auto missing=base;
    missing.file=dir.getChildFile("engine27-no-such-take.wav").getFullPathName();
    missing.muted=true;t.audioClips.assign(20,missing);
    good=engine->setProject(p,true).isEmpty();
    t.audioClips[1].muted=t.audioClips.back().muted=false;
    auto message=engine->setProject(p,true);
    check(good&&message.isNotEmpty()&&!message.contains("\n")&&engine->runtimeError().isNotEmpty(),
          "Repeated missing takes report once per path even if the first occurrence was muted");
}
{
    // Compare callback sizes with and without offsets for attacks, held
    // segment and release. A held reference locates the first changed sample.
    constexpr int size=4096;
    auto gate=[=](int block,int start,int off){
        auto instrument=std::make_unique<PluginProcessor>();
        *instrument->chipOscParameters.Attack=.003f;
        *instrument->chipOscParameters.Release=.04f;
        instrument->setRateAndBufferSizeDetails(48000,block);instrument->prepareToPlay(48000,block);
        AudioBuffer<float> out(2,size);out.clear();
        for(int i=0;i<size;i+=block){
            AudioBuffer<float> part(out.getArrayOfWritePointers(),2,i,block);
            MidiBuffer midi;
            if(start>=i&&start<i+block)midi.addEvent(MidiMessage::noteOn(1,60,.75f),start-i);
            if(off>=i&&off<i+block)midi.addEvent(MidiMessage::noteOff(1,60),off-i);
            instrument->processBlock(part,midi);
        }
        return out;
    };
    bool precise=true;
    for(int on:{0,53,331}){
        const int off=677;
        auto reference=gate(512,on,off);
        auto small=gate(64,on,off);
        auto held=gate(512,on,size);
        int onset=-1,release=-1;float diff=0;
        for(int i=0;i<size;++i){
            const auto v=reference.getSample(0,i);
            if(onset<0&&std::abs(v)>1.e-7f)onset=i;
            if(release<0&&std::abs(v-held.getSample(0,i))>1.e-7f)release=i;
            diff=jmax(diff,std::abs(v-small.getSample(0,i)));
        }
        precise&=onset>=on&&onset<=on+16&&release>=off&&release<=off+16&&diff<1.e-5f;
    }
    check(precise,"SANA 8BIT keeps attack and release sample positions across 64 and 512 frame buffers");
}
{
    // SANA delay and pitch. Isolated test tones, independent of installed banks.
    auto chip=[](int rate,int block,bool echo,bool mono=false){
        auto p=std::make_unique<PluginProcessor>();
        *p->chipOscParameters.OscWaveType=p->chipOscParameters.OscWaveType->choices.indexOf("Pure_Sine");
        *p->chipOscParameters.Attack=.003f;*p->chipOscParameters.Release=.02f;
        *p->voicingParameters.VoicingSwitch=p->voicingParameters.VoicingSwitch->choices.indexOf(mono?"MONO":"POLY");
        *p->midiEchoParameters.IsEchoEnable=echo;
        *p->midiEchoParameters.EchoDuration=.25f;
        *p->midiEchoParameters.EchoRepeat=2;*p->midiEchoParameters.VolumeOffset=50.f;
        p->setRateAndBufferSizeDetails(rate,block);p->prepareToPlay(rate,block);
        return p;
    };
    auto play=[](PluginProcessor& p,const MidiBuffer& events){
        const int size=(int)p.getSampleRate(),block=p.getBlockSize();
        std::vector<float> out((size_t)size);
        AudioBuffer<float> part(2,block);
        for(int i=0;i<size;i+=block){
            MidiBuffer midi;midi.addEvents(events,i,block,-i);
            part.clear();p.processBlock(part,midi);
            // Remove the output clipper before checking the delayed signal.
            for(int n=0;n<block&&i+n<size;++n)out[(size_t)(i+n)]=std::atanh(part.getSample(0,n));
        }
        return out;
    };
    bool timing=true,clean=true,tuned=true;
    for(int rate:{44100,48000,96000}){
        MidiBuffer test;
        test.addEvent(MidiMessage::noteOn(1,69,.75f),17);
        test.addEvent(MidiMessage::noteOff(1,69),rate/20);
        for(bool mono:{false,true}){
            const auto dry=play(*chip(rate,480,false,mono),test);
            auto p=chip(rate,512,true,mono);
            const auto wet=play(*p,test);
            const size_t delay=(size_t)rate/4;
            timing&=std::abs(p->getTailLengthSeconds()-.52)<.0001;
            float peak=0;
            for(size_t i=0;i<dry.size();++i){
                float expected=dry[i];
                if(i>=delay)expected+=dry[i-delay]*.5f;
                if(i>=2*delay)expected+=dry[i-2*delay]*.25f;
                if(i>=delay)peak=jmax(peak,std::abs(wet[i]));
                timing&=std::abs(wet[i]-expected)<1.e-5f;
            }
            timing&=peak>.01f;
            MidiBuffer stop=test;
            stop.addEvent(MidiMessage::allSoundOff(1),rate/30+13);
            const auto stopped=play(*p,stop);
            for(size_t n=delay;n<stopped.size();++n)clean&=std::abs(stopped[n])<1.e-6f;
            AudioBuffer<float> part(2,512);MidiBuffer held;
            held.addEvent(MidiMessage::noteOn(1,69,.75f),0);
            p->processBlock(part,held);p->reset();
            for(float v:play(*p,{}))clean&=std::abs(v)<1.e-6f;
        }
        for(int range:{2,12})for(int wheel:{0,8192,16383}){
            auto p=chip(rate,512,false);
            *p->optionsParameters.PitchBendRange=range;
            MidiBuffer midi;midi.addEvent(MidiMessage::pitchWheel(1,wheel),0);
            midi.addEvent(MidiMessage::noteOn(1,69,.75f),0);
            const auto tone=play(*p,midi);
            double first=0,last=0;int cycles=-1;
            for(size_t i=(size_t)rate/10;i<tone.size();++i)if(tone[i-1]<0&&tone[i]>=0){
                last=(double)i-tone[i]/(tone[i]-tone[i-1]);
                if(++cycles==0)first=last;
            }
            tuned&=cycles>100&&std::abs(12*std::log2(cycles*rate/(last-first)/440.)-range*(wheel-8192)/8192.)<.005;
        }
    }
    check(timing,"SANA MIDI Echo plays two delayed copies after release at 44.1, 48 and 96 kHz");
    check(clean,"SANA clears pending echoes on All Sound Off and reset");
    check(tuned,"SANA pitch bend reaches the selected semitone range");
}
{
    // SANA export must preserve the silent gap before each echo. Test the
    // two places where the chip can run, as a main instrument and as a layer.
    bool kept=true;
    for(bool layer:{false,true}){
        Project project;project.bpm=120;project.loop=false;project.protectOutput=false;
        project.tracks.clear();
        auto& track=project.tracks.emplace_back();track.instrument="sana";track.space=0;
        auto chip=std::make_unique<PluginProcessor>();
        *chip->midiEchoParameters.IsEchoEnable=true;
        *chip->midiEchoParameters.EchoDuration=1.f;
        *chip->midiEchoParameters.EchoRepeat=2;
        *chip->midiEchoParameters.VolumeOffset=50.f;
        MemoryBlock state;chip->getStateInformation(state);
        if(layer){
            auto& extra=track.layers.emplace_back();
            extra.instrument="sana";extra.state=state.toBase64Encoding();
        }else track.pluginState=state.toBase64Encoding();
        auto& clip=track.clips.emplace_back();clip.length=.5;clip.notes.push_back({0,.2,60,.8f});
        const File file=dir.getChildFile(layer?"sana-layer.wav":"sana-track.wav");
        auto engine=std::make_unique<AudioEngine>();engine->offline=true;engine->prepare(48000,512);
        kept&=engine->setProject(project,true).isEmpty()&&engine->exportWav(file,.5).wasOk();
        std::unique_ptr<AudioFormatReader> reader(WavAudioFormat().createReaderFor(file.createInputStream().release(),true));
        AudioBuffer<float> out(2,100800);out.clear();
        kept&=reader&&reader->lengthInSamples>=out.getNumSamples()&&reader->read(&out,0,out.getNumSamples(),0,true,true);
        kept&=out.getMagnitude(24000,23000)<1.e-5f&&out.getMagnitude(48000,4000)>.001f
               &&out.getMagnitude(96000,4000)>.0005f;
    }
    check(kept,"SANA track and layer WAV exports retain echoes across a silent interval");
}
