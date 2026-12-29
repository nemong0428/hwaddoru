{
    // Silent reverbs rest, and what they give back stays the same.
    bool heard=true,rested=false,same=true;
    for(double rate:{44100.,96000.}){
        RoomReverb plain,saving;ReverbRest rest;
        juce::Reverb::Parameters shape;shape.dryLevel=0;shape.wetLevel=.36f;
        for(auto* r:{&plain,&saving}){r->setParameters(shape);r->setSampleRate(rate);}
        AudioBuffer<float> a(2,256),b(2,256);
        const int blocks=(int)(rate*24/256);
        for(int k=0;k<blocks;++k){
            a.clear();
            // Two short sounds, the second long after the first tail is over.
            if(k==0||k==blocks*3/4){a.setSample(0,7,.8f);a.setSample(1,90,-.6f);}
            b.makeCopyOf(a);
            const bool quiet=a.getMagnitude(0,256)==0;
            const auto before=rest.quiet;
            plain.processStereo(a.getWritePointer(0),a.getWritePointer(1),256);
            rest.process(saving,b,256,rate);
            rested|=quiet&&before>=rate&&b.getMagnitude(0,256)==0;
            heard&=k!=blocks*3/4+16||b.getMagnitude(0,256)>1.e-4f;
            for(int ch=0;ch<2;++ch)for(int n=0;n<256;++n)same&=std::abs(a.getSample(ch,n)-b.getSample(ch,n))<=2.e-7f+reverbFloor;
        }
    }
    check(heard&&rested&&same,"A silent reverb rests after its tail and wakes with the same sound");
    // The reverb of a track rests too, and an old sound never comes back through its pre-delay.
    TrackSpace space;SpaceSettings room;
    space.prepare(48000,256,room,.4f);
    AudioBuffer<float> c(2,256);
    bool asleep=false;
    for(int k=0;k<48000*16/256;++k){c.clear();if(!k)c.setSample(0,0,.8f);space.process(c,.4f);asleep=k>188&&c.getMagnitude(0,256)==0;}
    room.preDelayMs=200;space.configure(room,.4f,false);
    float stale=0;
    for(int k=0;k<200;++k){c.clear();space.process(c,.4f);stale=jmax(stale,c.getMagnitude(0,256));}
    float wet=0,gain=0;
    for(int k=0;k<200;++k){c.clear();if(!k){c.setSample(0,0,.5f);}space.process(c,.4f);if(!k)gain=c.getSample(0,0);else wet=jmax(wet,c.getMagnitude(0,256));}
    check(asleep&&stale==0&&wet>1.e-4f&&std::abs(gain-.5f*(1.f-.4f*.14f))<1.e-5f,"A resting track reverb wakes at the right level without replaying old sound");
}
{
    // Something that cannot be opened is reported once, not opened again on every edit.
    PluginDescription lost;lost.name="Hwaddoru Missing Probe";lost.pluginFormatName="VST3";
    lost.fileOrIdentifier=dir.getChildFile("missing-probe.vst3").getFullPathName();lost.uniqueId=0x2811;
    const auto xml=lost.createXml()->toString();
    Project p;p.tracks.resize(2);
    p.tracks[0].instrument="vst3";p.tracks[0].pluginXml=xml;
    p.tracks[1].instrument="sana";
    EffectSlot slot;slot.xml=xml;slot.uid="missing-28";p.tracks[1].inserts.push_back(slot);
    AudioEngine engine;engine.prepare(48000,256);
    const auto first=engine.setProject(p,true);
    p.tracks[1].gain=.5f;
    const auto edit=engine.setProject(p);
    const auto again=[&]{const ScopedValueSetter<bool> attempt(engine.retryFaults22,true);return engine.setProject(p);}();
    PluginDescription other;other.name="Other";other.pluginFormatName="VST3";other.fileOrIdentifier="/other-probe.vst3";
    engine.plugins.addType(other);
    const auto listed=engine.setProject(p),after=engine.setProject(p);
    check(first.contains(lost.name)&&edit.isEmpty()&&again.contains(lost.name)&&listed.contains(lost.name)&&after.isEmpty()&&
          engine.faultCount22()==2&&engine.runtimeError().isNotEmpty(),
          "A missing plug-in is tried again after a new scan or on request, not on every edit");
    // Capture after a failed load must leave the exact serialized states,
    // automation references and routing ready for a future successful scan.
    const auto instrumentState=MemoryBlock("instrument",10).toBase64Encoding();
    const auto effectState=MemoryBlock("effect",6).toBase64Encoding();
    p.tracks[0].pluginState=instrumentState;
    auto& routed=p.tracks[1];
    routed.sidechainId=p.tracks[0].id;routed.bus=1;routed.busSends[1]=.5f;
    auto& fx=routed.inserts[0];fx.state=effectState;fx.sidechain=true;fx.wet=.25f;fx.bypass=true;
    routed.fxBindings.push_back({fx.uid,"cutoff","Cutoff",2,.5f});
    routed.automationClips.push_back({automation::count,0,1,false,{{0,.25f},{1,.75f}}});
    const auto file=dir.getChildFile("missing-plugins.hwaddoru");
    Project saved;
    bool keptMissing=engine.setProject(p,true).isNotEmpty()&&engine.captureStates(p)&&
        writeProject(file,p).wasOk()&&readProject(file,saved).wasOk()&&saved.tracks.size()==2;
    if(keptMissing){
        const auto& restored=saved.tracks[1];
        keptMissing=saved.tracks[0].pluginXml==xml&&saved.tracks[0].pluginState==instrumentState&&
            restored.inserts.size()==1&&restored.inserts[0].xml==xml&&restored.inserts[0].state==effectState&&
            restored.inserts[0].uid=="missing-28"&&restored.inserts[0].sidechain&&restored.inserts[0].bypass&&
            restored.inserts[0].wet==.25f&&restored.sidechainId==saved.tracks[0].id&&restored.bus==1&&restored.busSends[1]==.5f&&
            restored.fxBindings==routed.fxBindings&&restored.automationClips==routed.automationClips;
    }
    check(keptMissing,"Missing instrument and FX retain states, UID, automation, sidechain and sends through save and reopen");
    Project q;q.tracks.resize(1);q.tracks[0].instrument="sana";
    InstrumentLayer good,bad;good.instrument="sana";bad.instrument="vcsl";bad.samplePatch="no-such-patch-28";
    q.tracks[0].layers={good,bad};
    const auto opened=engine.setProject(q,true);
    q.tracks[0].gain=.4f;
    const auto kept=engine.setProject(q);
    check(opened.isNotEmpty()&&kept.isEmpty()&&engine.runtimeError().isNotEmpty(),
          "A layer that cannot load leaves the working layers of its track alone");
}
{
    // The quick path of the resampler gives exactly what the clamped one gives.
    std::vector<float> wave(400);
    for(size_t i=0;i<wave.size();++i)wave[i]=(float)std::sin(i*.37)*.7f;
    std::vector<float> padded(64,wave.front());
    padded.insert(padded.end(),wave.begin(),wave.end());padded.insert(padded.end(),64,wave.back());
    const ResampleKernel kernel(44100,48000);
    bool equal=true;
    for(double at=0;at<399;at+=.21875)equal&=std::abs(kernel.read(wave.data(),400,at)-kernel.read(padded.data(),(int)padded.size(),at+64))<1.e-6f;
    check(equal,"Resampling near the ends of a file matches a file with held edges");
}
{
    // A copy of a part is refused before the project can no longer be saved.
    Project p;auto& t=p.tracks.emplace_back();t.instrument="sana";
    auto& c=t.clips.emplace_back();c.length=4;auto& note=c.notes.emplace_back();note.length=1;note.mpe=2;
    note.expression.resize((size_t)limits21::events/2+1);
    PlaylistBatch batch(p,{{0,0}});batch.prepare(p,{},true);
    check(patterns::mpePoints(c)>limits21::events/2&&!patterns::canRepeat(p,{{0,0}},4,false)&&!batch.place(p,4,0,false)&&
          batch.problem==PlaylistBatch::Problem::capacity,"MPE points count towards the limit when a part is copied");
}
{
    const auto folder=dir.getChildFile("preset-media-"+Uuid().toString());
    Project p;p.tracks.emplace_back().instrument="audio";
    auto& c=p.tracks[0].audioClips.emplace_back();c.duration=1;c.file=folder.getChildFile("voice.m4a").getFullPathName();
    const auto file=folder.getChildFile("a.hwaddoru");
    bool ok=folder.createDirectory().wasOk()&&File(c.file).replaceWithText("fixture")&&writeProject(file,p).wasOk()&&readProject(file,p).wasOk();
    const auto report=transfer::inspect(p,{file,false});
    ok&=std::any_of(report.items.begin(),report.items.end(),[](const auto& i){return i.attention&&i.detail.contains("Windows");});
    check(ok,"The transfer check points out M4A audio, which Windows cannot open");
    folder.deleteRecursively();
}
{
    // Effects that rest on silence wake up with the sound they would have had anyway.
    bool same=true,quiet=true;
    ParametricEq eq[2];Dynamics dynamics[2];ColourFx colour[2];
    EqSettings bands;bands.bands[1].gain=6;bands.bands[4].gain=-4;
    Track t;t.highPassHz=120;t.compressorThreshold=-20;t.compressorRatio=4;
    ColourSettings look;look.filter=1;look.cutoff=5000;look.chorusMix=.4f;
    for(int k=0;k<2;++k){dynamics[k].prepare(48000);colour[k].prepare(48000);}
    AudioBuffer<float> a(2,256),b(2,256);
    for(int k=0;k<1500;++k){
        const bool sound=k<4||k==1200;
        for(int ch=0;ch<2;++ch)for(int n=0;n<256;++n){
            a.setSample(ch,n,sound?.5f*std::sin(.05f*(float)(n+ch*9)):0.f);
            // Far below a 24-bit file, but not zero, so the second chain never rests.
            b.setSample(ch,n,sound?a.getSample(ch,n):1.e-12f);
        }
        int i=0;
        for(auto* block:{&a,&b}){
            eq[i].process(*block,bands,48000);dynamics[i].process(*block,t);colour[i].process(*block,look);++i;
        }
        quiet&=k<1000||k>=1200||a.getMagnitude(0,256)==0;
        for(int ch=0;ch<2;++ch)for(int n=0;n<256;++n)same&=std::abs(a.getSample(ch,n)-b.getSample(ch,n))<1.e-6f;
    }
    check(same&&quiet,"Resting EQ, compressor and chorus wake with the same sound and modulation");
}
{
    // A chip that has gone quiet rests, and the next note sounds like the first one.
    PluginProcessor chip;chip.setRateAndBufferSizeDetails(48000,256);chip.prepareToPlay(48000,256);
    *chip.filterParameters.LowcutEnable=true;
    *chip.chipOscParameters.OscWaveType=11; // The NES waves carry a charge from one note to the next.
    AudioBuffer<float> first(2,2048),later(2,2048),block(2,256);MidiBuffer midi;
    const auto play=[&](AudioBuffer<float>& to){
        for(int k=0;k<8;++k){
            midi.clear();if(!k)midi.addEvent(MidiMessage::noteOn(1,60,.8f),17);
            if(k==5)midi.addEvent(MidiMessage::noteOff(1,60),3);
            chip.processBlock(block,midi);for(int ch=0;ch<2;++ch)to.copyFrom(ch,k*256,block,ch,0,256);
        }
    };
    const ScopedNoDenormals normal;
    play(first);float left=1;
    for(int k=0;k<800;++k){midi.clear();chip.processBlock(block,midi);left=block.getMagnitude(0,256);}
    play(later);bool same=left==0&&first.getMagnitude(0,2048)>.01f;
    for(int ch=0;ch<2;++ch)for(int n=0;n<2048;++n)same&=first.getSample(ch,n)==later.getSample(ch,n);
    check(same,"A resting SANA synth answers the next note with the same sound");
    // A falling pitch may lead below the start of the drawn wave.
    *chip.chipOscParameters.OscWaveType=16;*chip.voicingParameters.VoicingSwitch=2;*chip.voicingParameters.StepTime=.5f;
    midi.clear();midi.addEvent(MidiMessage::pitchWheel(1,0),0);midi.addEvent(MidiMessage::noteOn(1,24,.8f),1);midi.addEvent(MidiMessage::noteOn(1,96,.8f),40);
    bool finite=true;for(int k=0;k<200;++k){chip.processBlock(block,midi);midi.clear();for(int n=0;n<256;++n)finite&=std::isfinite(block.getSample(0,n))&&std::abs(block.getSample(0,n))<=1.f;}
    check(finite,"A glide in Waveform Memory stays inside the drawn wave");
}
{
    // The chorus never reads sound from before it was switched off.
    ColourFx fx;fx.prepare(48000);AudioBuffer<float> b(2,512);
    ColourSettings chorus;chorus.chorusMix=1;ColourSettings crush;crush.crushMix=1;crush.bits=8;crush.hold=2;
    const auto run=[&](const ColourSettings& s,int blocks,float level){
        float peak=0;
        for(int k=0;k<blocks;++k){
            for(int ch=0;ch<2;++ch)FloatVectorOperations::fill(b.getWritePointer(ch),level,512);
            fx.process(b,s);peak=jmax(peak,b.getMagnitude(0,512));
        }
        return peak;
    };
    run(chorus,8,.9f);run(crush,8,0);run(chorus,2,0);
    check(run(chorus,3,1.e-6f)<1.e-4f,"A chorus switched on in silence does not play sound from before");
}
{
    // Echo switched off between two repeats forgets the rest of them.
    PluginProcessor chip;chip.setRateAndBufferSizeDetails(48000,256);chip.prepareToPlay(48000,256);
    *chip.chipOscParameters.Release=.001f;
    *chip.midiEchoParameters.IsEchoEnable=true;*chip.midiEchoParameters.EchoDuration=.3f;*chip.midiEchoParameters.EchoRepeat=5;
    AudioBuffer<float> block(2,256);MidiBuffer midi;const ScopedNoDenormals normal;
    const auto run=[&](int blocks){
        float peak=0;for(int k=0;k<blocks;++k){chip.processBlock(block,midi);midi.clear();peak=jmax(peak,block.getMagnitude(0,256));}
        return peak;
    };
    midi.addEvent(MidiMessage::noteOn(1,60,.8f),0);midi.addEvent(MidiMessage::noteOff(1,60),200);
    const float dry=run(12);const float gap=run(20);
    *chip.midiEchoParameters.IsEchoEnable=false;const float off=run(4);
    *chip.midiEchoParameters.IsEchoEnable=true;
    check(dry>.01f&&gap==0&&off==0&&run(400)==0,"MIDI Echo switched off in a gap does not return with old repeats");
}
{
    // A layer whose worker process ended is reported once, by the block that notices.
    struct Broken final:AudioProcessorGraph{bool broken=false;void processBlock(AudioBuffer<float>&,MidiBuffer&)override{if(broken)throw std::runtime_error("worker ended");}};
    LayerEngine stack;auto part=std::make_unique<Broken>();auto* p=part.get();
    p->setPlayConfigDetails(0,2,48000,256);
    stack.voices.emplace_back().processor=std::move(part);stack.prepare(48000,256,false);
    MidiBuffer midi;stack.render(midi,{},false,256,0);
    const bool before=stack.ready&&stack.faults()==0;
    p->broken=true;int reports=0;
    for(int k=0;k<4;++k){const int known=stack.faults();stack.render(midi,{},false,256,0);reports+=stack.faults()>known;}
    check(before&&reports==1,"A layer that stops is reported exactly once");
}
{
    ToolPanels panels;
    for(auto* name:{"Layer","Setup","Mixer"})panels.add(std::make_unique<DocumentWindow>(name,Colours::black,0,false));
    auto* kept=panels.find("Setup");panels.clearExcept("Setup");
    const bool one=kept&&panels.get()==kept&&std::distance(panels.begin(),panels.end())==1;
    panels.clear();
    check(one&&!panels,"Opening a project closes its tools and leaves the setup window");
}
