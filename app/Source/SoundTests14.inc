// In-memory fixtures. Run with the same engine and export path as the editor.
{
    Project graph, reopened;
    graph.bpm=120;graph.loop=false;graph.protectOutput=false;graph.panLaw=0;
    auto& channel=graph.tracks.emplace_back();channel.instrument="audio";channel.gain=1;channel.space=0;
    auto& clip=channel.audioClips.emplace_back();
    clip.file=dir.getChildFile("stereo-input.wav").getFullPathName();
    clip.duration=.4;clip.fadeIn=clip.fadeOut=0;
    auto src=std::make_shared<AudioAsset>();src->sampleRate=48000;
    src->samples.setSize(2,19200);
    FloatVectorOperations::fill(src->samples.getWritePointer(0),.25f,19200);
    FloatVectorOperations::fill(src->samples.getWritePointer(1),-.125f,19200);
    auto proc=std::make_unique<AudioEngine>();proc->offline=true;proc->prepare(48000,512);
    proc->assets[clip.file]=src;
    const auto stamp=freezeSignature(graph,channel);
    bool open=proc->setProject(graph,true).isEmpty();
    AudioBuffer<float> out(2,8192);
    auto test=[&](float l,float r){
        proc->updateMixer(graph);proc->seek(0);proc->setPlaying(true);
        proc->process(out,0,8192);
        return std::abs(out.getSample(0,8012)-l)<1.e-5f&&std::abs(out.getSample(1,8012)-r)<1.e-5f;
    };
    check(open&&test(.25f,-.125f),"Default Sound FX passes stereo input unchanged");
    channel.stereo.width=0;
    check(test(.0625f,.0625f),"Width zero folds a stereo channel to Mid at unity");
    channel.stereo={};channel.stereo.invertLeft=channel.stereo.swap=true;
    check(test(-.125f,-.25f),"Track polarity and swap precede the fader");
    channel.stereo={};channel.stereo.monoBelowHz=125;
    check(test(.0625f,.0625f),"Low-frequency side removal preserves the mid channel");
    channel.stereo={};
    auto fixed=[](int param,float x){return AutomationClip{param,0.,1.,false,{{0.,x},{1.,x}}};};
    channel.automationClips={fixed(automation::stereoWidth,0),fixed(automation::outputTrim,-6.0206f)};
    check(test(.03125f,.03125f),"Native width and trim envelopes drive the actual mixer");
    channel.automationClips.clear();channel.colourFx.bits=2;
    channel.automationClips={fixed(automation::crushMix,1)};
    check(test(.5f,0),"Crusher wet envelope quantizes each channel independently");
    channel.colourFx={};channel.automationClips.clear();
    channel.colourFx.filter=1;channel.colourFx.cutoff=2540;channel.colourFx.resonance=1.25f;
    channel.colourFx.drive=6;channel.colourFx.crushMix=.12f;channel.colourFx.hold=4;channel.colourFx.bits=9;
    channel.colourFx.chorusMix=.3f;channel.colourFx.chorusRate=.6f;channel.colourFx.chorusDepth=6;
    channel.space=.22f;channel.reverb={.6f,.43f,.81f,36,108};
    channel.stereo={1.2f,175,-3,false,true,true};
    check(freezeSignature(graph,channel)==stamp,"Post-freeze Sound FX changes leave source audio valid");
    const auto serialized=JSON::toString(encode(graph));
    check(decode(JSON::parse(serialized),reopened).wasOk()&&reopened.tracks[0].colourFx==channel.colourFx
          &&reopened.tracks[0].reverb==channel.reverb&&reopened.tracks[0].stereo==channel.stereo,
          "All tone, reverb and stereo controls survive project save and reopen");
    auto bad=JSON::parse(serialized);
    bad["tracks"][0]["soundFx"].getDynamicObject()->setProperty("hold",.5);
    check(decode(bad,reopened).failed()&&reopened.tracks.front().colourFx==channel.colourFx,
          "Invalid sound settings are rejected before modifying the destination");
    channel.fxBypass=true;
    check(test(.25f,-.125f),"Global FX Bypass skips tone, reverb and stereo stages together");
    channel.fxBypass=false;proc->preFader=true;
    check(test(.25f,-.125f),"Freeze tap skips all Sound FX");
    proc->preFader=false;
    proc->setProject(graph,true);proc->seek(0);proc->setPlaying(true);proc->process(out,0,8192);
    auto file=dir.getChildFile("sound-fx-test.wav");
    bool ok=proc->exportWav(file,.25,nullptr,{0.,.25}).wasOk();
    WavAudioFormat wav;
    std::unique_ptr<AudioFormatReader> reader(wav.createReaderFor(file.createInputStream().release(),true));
    AudioBuffer<float> result(2,6000);
    ok=ok&&reader&&reader->bitsPerSample==24&&reader->lengthInSamples==6000&&reader->read(&result,0,6000,0,true,true);
    float maxDelta=0;
    if(ok)for(int ch=0;ch<2;ch++)for(int k=0;k<6000;k++)
        maxDelta=jmax(maxDelta,std::abs(result.getSample(ch,k)-out.getSample(ch,k)));
    check(ok&&result.getMagnitude(0,6000)>.02f&&maxDelta<.000003f,
          "24-bit stereo export reproduces the combined live FX path including its wet return");
    for(auto* lane:{&channel,&graph.master}){
        lane->fxBindings.push_back({"i0","p0","Filter",0,.5f});
        lane->fxBindings.push_back({"i1","p1","Level",1,.4f});
        lane->automationClips={fixed(automation::count,.7f),fixed(automation::count+1,.2f)};
    }
    auto legacy=encode(graph);
    legacy.getDynamicObject()->setProperty("version",13);
    auto oldIds=[](const var& rows){int k=13;for(auto& c:*rows.getArray())c.getDynamicObject()->setProperty("target",k++);};
    oldIds(legacy["tracks"][0]["automation"]);oldIds(legacy["masterAutomation"]["automation"]);
    check(decode(JSON::parse(JSON::toString(legacy)),reopened).wasOk()&&
           reopened.tracks[0].automationClips==channel.automationClips&&reopened.master.automationClips==graph.master.automationClips&&
           reopened.tracks[0].colourFx==ColourSettings{}&&reopened.tracks[0].stereo==StereoSettings{}&&reopened.tracks[0].reverb==SpaceSettings{},
           "v13 Insert lane IDs migrate without becoming new native FX lanes on track or Master");
}
