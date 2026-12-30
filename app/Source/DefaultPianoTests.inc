// Included after the four-track project is made in runSelfTests.
{
    const auto piano=setup::monginst();
    const bool bundled=File(piano.fileOrIdentifier).exists();
    const auto gm=[](const Track& t){
        return t.instrument=="gm"&&t.gmProgram==0&&t.pluginXml.isEmpty()&&t.pluginState.isEmpty();
    };
    const auto defaultPiano=[&](const Track& t){
        if(!bundled)return gm(t);
        PluginDescription actual;
        auto xml=parseXML(t.pluginXml);
        return t.instrument=="vst3"&&t.pluginState.isEmpty()&&xml&&actual.loadFromXml(*xml)&&
               setup::bundledMonginst(actual)&&actual.fileOrIdentifier==piano.fileOrIdentifier&&
               soundLabel(t)=="Hikari Grand";
    };
    const bool gmStrings=samplePatches("vsco2").isEmpty();
    check(p.tracks.size()==4&&defaultPiano(p.tracks[0])&&p.tracks[1].instrument=="sana"&&
          (gmStrings ? p.tracks[2].instrument=="gm"&&p.tracks[2].gmProgram==48 : p.tracks[2].instrument=="vsco2")&&
          p.tracks[3].instrument=="gm"&&p.tracks[3].midiChannel==10,
          "Starter tracks use Hikari Grand when bundled, available strings and a GM kit on channel 10");
    Track added;
    const bool plain=added.instrument=="salamander"&&added.pluginXml.isEmpty();
    chooseDefaultPiano(added);
    check(plain&&defaultPiano(added)&&defaultPiano(emptyProject().tracks.front())&&
          defaultPiano(guide::exercise(false).tracks.front())&&defaultPiano(guide::exercise(true).tracks.front()),
          "New tracks and guide exercises share the default piano without changing raw track decoding");

    auto engine=std::make_unique<AudioEngine>();
    engine->safePlugins=true;engine->offline=true;engine->prepare(48000,512);
    const auto testPiano=[]{
        auto fresh=emptyProject();
        auto& track=fresh.tracks.front();
        track.clips.front().notes.push_back({0,1,60,.8f});
        track.space=0;fresh.loop=false;
        return fresh;
    };
    auto fresh=testPiano();
    const auto sounds=[&]{
        AudioBuffer<float> audio(2,512);float peak=0;
        engine->seek(0);engine->setPlaying(true);
        for(int block=0;block<24;++block){
            engine->process(audio,0,512);
            peak=jmax(peak,audio.getMagnitude(0,512));
        }
        engine->setPlaying(false);
        return std::isfinite(peak)&&peak>.0001f;
    };
    const auto error=engine->loadNewPiano(fresh,0,true);
    check(error.isEmpty()&&defaultPiano(fresh.tracks.front())&&engine->processor(0)&&
          isolate22::remote23(engine->processor(0))==bundled&&sounds(),
          bundled?"Isolated Monginst Hikari Grand sounds in safe mode":"Missing bundled piano starts and sounds with GM");
    check(verifyMonginstState(),"Changing the Monginst sound in a saved state keeps its knobs");
    if(bundled){
        // The same note with each sound, each from the state a fresh choice writes.
        const auto render=[&](int sound,String& kept){
            auto p=testPiano();
            p.tracks[0].pluginState=withMonginstSound({},sound);
            AudioBuffer<float> all(2,512*40),block(2,512);all.clear();
            if(engine->setProject(p,true).isNotEmpty())return all;
            engine->seek(0);engine->setPlaying(true);
            for(int i=0;i<40;++i){
                engine->process(block,0,512);
                for(int c=0;c<2;++c)all.copyFrom(c,i*512,block,c,0,512);
            }
            engine->setPlaying(false);engine->captureStates(p);
            kept=soundLabel(p.tracks[0]);
            return all;
        };
        String first,second;
        const auto hikari=render(0,first);auto jazz=render(1,second);
        const float loud=jazz.getMagnitude(0,jazz.getNumSamples());
        for(int c=0;c<2;++c)jazz.addFrom(c,0,hikari,c,0,jazz.getNumSamples(),-1.f);
        check(first=="Hikari Grand"&&second=="Nozomi Jazz"&&hikari.getMagnitude(0,512*40)>.001f&&loud>.001f&&
              jazz.getMagnitude(0,jazz.getNumSamples())>.001f,"Each Monginst sound plays from its own state and is named after it");
    }
    // Test state and disconnection against a distinct track, even if the
    // first startup fell back to GM. An initial failure still fails above.
    auto original=testPiano();
    auto saved=original;
    if(bundled){
        const auto stateError=engine->setProject(original,true);
        check(stateError.isEmpty()&&isolate22::remote23(engine->processor(0))&&engine->captureStates(saved),
              "A separate Hikari Grand track captures its state before interruption");
        // Interrupt only this test's own worker. A normal project edit must
        // preserve its XML/state, while a failed first attachment may use GM.
        auto* worker=engine->processor(0);
        const bool disconnected=isolate22::testDisconnect(worker);
        if(disconnected)try{MemoryBlock probe;worker->getStateInformation(probe);}catch(...){}
        const bool failed=disconnected&&isolate22::failed(worker);
        engine->setProject(saved,false);
        check(failed&&saved.tracks[0].pluginState.isNotEmpty()&&!fallbackNewPiano(saved.tracks[0])&&
              saved.tracks[0].pluginXml==original.tracks[0].pluginXml,"A disconnected Monginst with saved state keeps its original instrument");
        check(failed&&engine->loadNewPiano(original,0,false).isEmpty()&&gm(original.tracks[0])&&sounds(),
              "A failed isolated worker on a new piano falls back to the built-in GM piano and sounds");
    }else{
        auto& old=saved.tracks.front();
        old.instrument="vst3";old.pluginXml=piano.createXml()->toString();
        old.pluginState=MemoryBlock("saved",5).toBase64Encoding();
        check(engine->setProject(saved,true).isNotEmpty()&&!engine->processor(0)&&
              engine->captureStates(saved)&&old.pluginState==MemoryBlock("saved",5).toBase64Encoding(),
              "Opening an existing Monginst project without its bundle retains the unavailable instrument");
    }
    Project back;
    const auto file=dir.getChildFile("Hikari Grand.hwaddoru");
    check(writeProjectSnapshot(file,saved).wasOk()&&readProject(file,back).wasOk()&&
          back.tracks.size()==1&&back.tracks[0].instrument=="vst3"&&
          back.tracks[0].pluginXml==saved.tracks[0].pluginXml&&back.tracks[0].pluginState==saved.tracks[0].pluginState&&
          (!bundled||(engine->setProject(back,true).isEmpty()&&sounds())),
          "Hikari Grand XML, patch state and performance survive saving and reopening");
}
