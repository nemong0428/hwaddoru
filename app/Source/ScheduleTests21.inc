// Compare generated event data only. No device, instrument, or audio output.
{
    Track data;
    auto& c=data.clips.emplace_back();c.start=2.;c.length=256.;
    for(int i=0;i<4096;++i){
        const double start=i/16.;
        auto& n=c.notes.emplace_back();
        n.start=start;n.pitch=60;n.length=i%17==0?.297:.051;
        n.muted=i%23==0;n.probability=i%19==0?60:100;
    }
    std::swap(c.notes[3],c.notes[1104]);
    c.notes[245].length=20.;
    NoteIndex21 fast;fast.build(data);
    bool equal=true;
    for(int i=0;i<=512;++i){
        MidiBuffer plain,indexed;
        const auto beat=c.start+i*.5;
        for(auto* dest:{&plain,&indexed})
            schedule(data,beat,512,1./1024,i%9==0,*dest,{},245.,false,false,3,dest==&plain?nullptr:&fast);
        equal&=plain.data==indexed.data;
    }
    check(equal,"Indexed MIDI blocks match the reference including unsorted edits, long notes, clipped releases, probability and seeking");
    c.notes.resize(200001);
    for(size_t i=0;i<c.notes.size();++i){c.notes[i].start=i*.001;c.notes[i].length=.002;}
    fast.build(data);
    auto [first,last]=fast.range(0,c.notes.size(),127.,127.01);
    check(first<=124999&&last>=125009&&last-first<=128,"Dense MIDI lookup visits at most two 64-note blocks for a narrow time slice");
}
{
    // Undo during playback: the instrument stays, gets its old state back and keeps sounding.
    Project song;song.loop=false;song.protectOutput=true;song.tracks.resize(2);
    for(auto& t:song.tracks){t.instrument="sana";t.clips.emplace_back().notes.push_back({0,3.5,60,.7f});}
    auto run=[&](bool undo,AudioBuffer<float>& out){
        auto e=std::make_unique<AudioEngine>();e->offline=true;e->prepare(48000,512);
        e->setProject(song,true);e->captureStates(song);
        e->seek(0);e->setPlaying(true);
        const auto* first=e->processor(0);
        for(int i=0;i<out.getNumSamples();i+=512){
            if(undo&&i==16384){e->restoreInPlace=true;e->setProject(song,true);}
            e->process(out,i,512);
        }
        return first&&first==e->processor(0)&&e->isPlaying();
    };
    AudioBuffer<float> plain(2,32768),undone(2,32768);
    bool same=run(false,plain)&&run(true,undone)&&plain.getMagnitude(16384,16384)>.0001f;
    for(int c=0;c<2;++c)for(int i=0;i<plain.getNumSamples();++i)same&=plain.getSample(c,i)==undone.getSample(c,i);
    check(same,"Undo during playback leaves the sound of untouched tracks unchanged");
    auto e=std::make_unique<AudioEngine>();e->prepare(48000,512);
    e->setProject(song,true);e->captureStates(song);
    auto* chip=dynamic_cast<PluginProcessor*>(e->processor(0));
    auto* value=chip?chip->chipOscParameters.Attack:nullptr;
    const float before=value?value->get():0.f;
    if(value)*value=.4f;
    auto edited=song;e->captureStates(edited);
    e->restoreInPlace=true;e->setProject(song,true);
    const bool back=value&&chip==e->processor(0)&&value->get()==before&&edited.tracks[0].pluginState!=song.tracks[0].pluginState;
    e->setProject(edited,true);
    check(back&&chip==e->processor(0)&&std::abs(value->get()-.4f)<1.e-4f,"Undo and redo of a synth setting keep the running instrument");
    // A project that never stored the state returns to the settings it opened with.
    auto fresh=song;for(auto& t:fresh.tracks){t.id=Uuid().toString();t.pluginState={};}
    e->setProject(fresh,true);chip=dynamic_cast<PluginProcessor*>(e->processor(0));
    e->keepDefaults(chip);value=chip?chip->chipOscParameters.Attack:nullptr;
    const float opened=value?value->get():0.f;if(value)*value=.4f;
    edited=fresh;e->captureStates(edited);e->setProject(fresh,true);
    check(value&&chip==e->processor(0)&&value->get()==opened,"Undo of the first change to a new instrument keeps its window open");
}
{
    auto guarded=std::make_unique<AudioEngine>();
    guarded->safePlugins=true;
    guarded->prepare(48000,512);
    Project raw;auto& t=raw.tracks.emplace_back();
    PluginDescription d;d.name="disabled";d.pluginFormatName="VST3";d.isInstrument=true;
    t.instrument="vst3";t.pluginXml=d.createXml()->toString();t.pluginState="saved-instrument";
    auto& fx=raw.master.inserts.emplace_back();fx.xml=t.pluginXml;fx.state="saved-effect";
    const auto err=guarded->setProject(raw,true);
    guarded->captureStates(raw);
    check(!guarded->processor(0)&&err.isNotEmpty()&&t.pluginState=="saved-instrument"&&fx.state=="saved-effect",
          "Safe start blocks processors without clearing instrument or master effect state");
    if(File(setup::monginst().fileOrIdentifier).exists()){
        Project own;auto& piano=own.tracks.emplace_back();
        piano.instrument="vst3";piano.pluginXml=setup::monginst().createXml()->toString();
        piano.clips.emplace_back().notes.push_back({0,2,60,.8f});
        const auto problem=guarded->setProject(own,true);
        const auto* first=guarded->processor(0);
        guarded->setProject(own,false);
        check(problem.isEmpty()&&first&&first==guarded->processor(0)&&guarded->blockedPlugin(raw.tracks[0].pluginXml),
              "Safe start keeps the bundled Monginst and blocks external instruments");
    }
}
