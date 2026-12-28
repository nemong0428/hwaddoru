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
}
