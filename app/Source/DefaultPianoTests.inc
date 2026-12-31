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
    if(bundled){
        // Both sounds on tracks and on a layer, each with a release of its own, saved and opened twice.
        const auto knob=[](const String& state,double* read,double value){
            MemoryBlock outer,inner;String out;
            if(!outer.fromBase64Encoding(state))return out;
            auto host=AudioProcessor::getXmlFromBinary(outer.getData(),(int)outer.getSize());
            auto* part=host?host->getChildByName("IComponent"):nullptr;
            if(!part||!inner.fromBase64Encoding(part->getAllSubText()))return out;
            auto own=AudioProcessor::getXmlFromBinary(inner.getData(),(int)inner.getSize());
            if(!own)return out;
            auto* k=own->getChildByAttribute("id","release");
            if(read){*read=k?k->getDoubleAttribute("value"):-1;return out;}
            if(!k){k=own->createNewChildElement("PARAM");k->setAttribute("id","release");}
            k->setAttribute("value",value);
            AudioProcessor::copyXmlToBinary(*own,inner);
            part->deleteAllTextElements();part->addTextElement(inner.toBase64Encoding());
            AudioProcessor::copyXmlToBinary(*host,outer);
            return outer.toBase64Encoding();
        };
        const auto jazz=withMonginstSound({},1),hikari=withMonginstSound(jazz,0);
        auto p=testPiano();p.protectOutput=false;
        p.tracks[0].name="Hikari";p.tracks[0].pluginState=knob(hikari,nullptr,40);
        auto other=p.tracks[0];other.id=Uuid().toString();other.name="Nozomi";other.pluginState=knob(jazz,nullptr,400);
        p.tracks.push_back(other);
        auto& layer=p.tracks[0].layers.emplace_back();layer.instrument="monginst";layer.state=knob(jazz,nullptr,900);
        const auto play=[&](Project q,int only){
            for(int i=0;i<(int)q.tracks.size();++i)q.tracks[(size_t)i].mute=i!=only;
            AudioBuffer<float> all(2,512*150),block(2,512);all.clear();
            if(engine->setProject(q,true).isNotEmpty())return all;
            engine->seek(0);engine->setPlaying(true);
            for(int i=0;i<150;++i){engine->process(block,0,512);for(int c=0;c<2;++c)all.copyFrom(c,i*512,block,c,0,512);}
            engine->setPlaying(false);return all;
        };
        const auto apart=[](const AudioBuffer<float>& a,const AudioBuffer<float>& b){
            float most=0;for(int c=0;c<2;++c)for(int i=0;i<a.getNumSamples();++i)most=jmax(most,std::abs(a.getSample(c,i)-b.getSample(c,i)));return most;
        };
        const auto kept=[&](const Project& q){
            double a=0,b=0,c=0;
            if(q.tracks.size()!=2||q.tracks[0].layers.size()!=1)return false;
            knob(q.tracks[0].pluginState,&a,0);knob(q.tracks[1].pluginState,&b,0);knob(q.tracks[0].layers[0].state,&c,0);
            const bool ok=std::abs(a-40)<.6&&std::abs(b-400)<.6&&std::abs(c-900)<.6&&soundLabel(q.tracks[0])=="Hikari Grand"&&soundLabel(q.tracks[1])=="Nozomi Jazz"&&
                monginstSound(q.tracks[0].layers[0].state)==1&&q.tracks[0].name=="Hikari"&&q.tracks[1].name=="Nozomi"&&
                q.tracks[0].clips==p.tracks[0].clips&&q.tracks[1].clips==p.tracks[1].clips;
            if(!ok)Logger::writeToLog("Two pianos: "+String(a)+" "+String(b)+" "+String(c)+" "+soundLabel(q.tracks[0])+" "+soundLabel(q.tracks[1]));
            return ok;
        };
        Project one,two;
        const auto file=dir.getChildFile("Two pianos.hwaddoru");
        bool ok=engine->setProject(p,true).isEmpty();
        auto now=p;engine->captureStates(now);
        ok=kept(now)&&ok;
        ok=writeProject(file,now).wasOk()&&readProject(file,one).wasOk()&&kept(one)&&engine->setProject(one,true).isEmpty()&&ok;
        engine->captureStates(one);
        ok=writeProject(file,one).wasOk()&&readProject(file,two).wasOk()&&kept(two)&&ok;
        check(ok,"Two Monginst sounds, a layer and their releases survive two reopenings");
        const auto a=play(p,0),b=play(p,1),a2=play(two,0),b2=play(two,1);
        Logger::writeToLog("Two pianos: "+String(apart(a,play(p,0)),7)+" "+String(apart(a,a2),7)+" "+String(apart(b,b2),7)+" "+String(apart(a,b),4));
        check(a.getMagnitude(0,a.getNumSamples())>.001f&&apart(a,b)>.001f&&apart(a,a2)<=1.e-5f&&apart(b,b2)<=1.e-5f,
              "Both Monginst sounds play the same after two reopenings and differ from each other");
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
