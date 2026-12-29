{
    Project example;example.tracks.resize(2);
    auto& channel=example.tracks.front();
    channel.instrument="audio";channel.inserts={{"a",""},{"b",""},{"c",""}};
    channel.inserts[0].parallelNext=true;channel.inserts[1].wet=.37f;
    example.master.inserts={{"a",""},{"b",""}};
    example.master.inserts[0].parallelNext=true;example.master.inserts[1].wet=0;
    auto v=encode(example);Project read;
    check(int(v["version"])==19&&decode(JSON::parse(JSON::toString(v)),read).wasOk()&&
          read.tracks.front().inserts[0].parallelNext&&read.tracks.front().inserts[1].wet==.37f&&
          read.master.inserts[0].parallelNext&&read.master.inserts[1].wet==0,
          "Format 19 preserves independent track and Master parallel pairs and Wet amounts");
    auto broken=encode(example);
    broken["tracks"][0]["inserts"][1].getDynamicObject()->setProperty("parallelNext",true);
    check(decode(broken,read).failed(),"Reject overlapping parallel insert pairs");
    broken=encode(example);
    broken["masterInserts"][1].getDynamicObject()->setProperty("wet",1.01);
    check(decode(broken,read).failed(),"Reject unsafe dry/wet ratios instead of changing gain");
    auto safe=TemporaryFile(dir.getChildFile("rack-boundary.hwaddoru"));
    const auto& file=safe.getFile();
    bool ok=writeProjectSnapshot(file,example).wasOk();const auto original=file.loadFileAsString();
    example.master.inserts.pop_back();
    check(ok&&writeProjectSnapshot(file,example).failed()&&file.loadFileAsString()==original,"Invalid dangling pair cannot overwrite a valid snapshot");
    Project previous;previous.tracks.resize(256);
    check(int(encode(previous)["version"])==17,"A 256-track legacy session needs no new format");
    previous.tracks.push_back(Track{});
    check(int(encode(previous)["version"])==19,"Track 257 first requires a reader with expanded capacity");
}
{
    // Compare repeated processing of a single gate through synths, sidechain
    // dynamics and colour effects. No device or external plug-in is needed.
    auto graph=std::make_unique<AudioEngine>();
    Project p;p.loop=false;p.protectOutput=false;p.bpm=120;p.tracks.resize(12);
    for(size_t i=0;i<p.tracks.size();++i){
        auto& t=p.tracks[i];t.instrument="sana";t.space=.05f;t.gain=.025f;
        t.highPassHz=40;t.colourFx.drive=4;t.colourFx.filter=1;t.colourFx.cutoff=5400;
        t.compressorThreshold=-25;t.sidechainId=p.tracks[(i+1)%p.tracks.size()].id;
        t.clips.emplace_back().notes.push_back({0,1,60,.25f});
        // Layers are jobs of their own next to the main sound of the track.
        for(size_t k=0;k<i%4;++k){auto& l=t.layers.emplace_back();l.instrument="sana";l.transpose=(int)k*5;l.delayMs=(int)k*7;l.mix.pan=.3f*(float)k;}
    }
    p.rebuildTimeline();
    auto run=[&](bool enabled,AudioBuffer<float>& dest){
        graph=std::make_unique<AudioEngine>();graph->offline=true;graph->parallelSamples22=enabled;
        graph->prepare(48000,512);if(graph->setProject(p,true).isNotEmpty())return false;
        graph->seek(0);graph->setPlaying(true);
        for(int i=0;i<dest.getNumSamples();i+=512)graph->process(dest,i,512);
        const int expect=enabled&&SystemStats::getNumCpus()>1?12:0;
        return graph->parallelChannels22==(expect?12+18:0)&&graph->parallelEffects23==expect&&!graph->dropouts&&graph->runtimeError().isEmpty();
    };
    AudioBuffer<float> a(2,16384),b(2,16384);
    bool ok=run(false,a)&&run(true,b);double maxDiff=0;
    if(ok)for(int c=0;c<2;++c)for(int j=0;j<16384;++j){
        const auto u=a.getSample(c,j),v=b.getSample(c,j);
        ok&=std::isfinite(u)&&std::isfinite(v);
        maxDiff=jmax(maxDiff,std::abs((double)u-v));
    }
    std::cout<<"12 SANA + FX, serial vs parallel max error "<<maxDiff<<std::endl;
    check(ok&&a.getMagnitude(0,16384)>.00001f&&maxDiff==0,"12 SANA synth tracks with layers, reciprocal key taps and native FX match serial output");
}
