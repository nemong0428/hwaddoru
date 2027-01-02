// Strips of the buses. Generated files and test processors only: no device, pack or
// external plug-in is needed.
namespace bus12 {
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
constexpr int rate=48000,frames=24000;
inline bool failed(const char* what){std::cout<<"bus strips: "<<what<<std::endl;return false;}
struct Media {
    TemporaryFile noise{".wav"},tone{".wav"},pulse{".wav"},level{".wav"};
    bool ready=false;
    Media(){
        AudioBuffer<float> data[4];
        Random random(12);
        for(auto& b:data){b.setSize(2,frames);b.clear();}
        for(int i=0;i<frames;++i)for(int ch=0;ch<2;++ch){
            data[0].setSample(ch,i,.35f*(random.nextFloat()*2.f-1.f));
            data[1].setSample(ch,i,.4f*(float)std::sin(i*MathConstants<double>::twoPi*(ch?331.:220.)/rate));
            data[3].setSample(ch,i,.25f);
        }
        for(int ch=0;ch<2;++ch)data[2].setSample(ch,6000,.5f);
        TemporaryFile* files[]{&noise,&tone,&pulse,&level};
        ready=true;
        for(int k=0;k<4;++k){
            WavAudioFormat wav;
            std::unique_ptr<OutputStream> stream=files[k]->getFile().createOutputStream();
            auto writer=stream?wav.createWriterFor(stream,AudioFormatWriterOptions{}.withSampleRate(rate).withNumChannels(2).withBitsPerSample(24)):nullptr;
            ready&=writer&&writer->writeFromAudioSampleBuffer(data[k],0,frames);
        }
    }
};
inline Track audio(const File& file,const char* name){
    Track t;t.instrument="audio";t.name=name;t.gain=1;t.space=0;
    AudioClip c;c.file=file.getFullPathName();c.duration=(double)frames/rate;c.fadeIn=c.fadeOut=0;
    t.audioClips.push_back(c);
    return t;
}
inline Project song(){
    Project p;p.loop=false;p.bpm=120;p.panLaw=0;p.protectOutput=false;p.busCount=4;
    return p;
}
inline float distance(const AudioBuffer<float>& a,const AudioBuffer<float>& b,int from=0){
    if(a.getNumSamples()!=b.getNumSamples()||!a.getNumSamples())return 9.f;
    float most=0;
    for(int ch=0;ch<2;++ch)for(int i=from;i<a.getNumSamples();++i)most=jmax(most,std::abs(a.getSample(ch,i)-b.getSample(ch,i)));
    return most;
}
}
bool verifyBusStrips12(){
    using namespace bus12;
    Media media;
    if(!media.ready)return failed("media");
    auto render=[&](const Project& p,int block=512,std::function<void(AudioEngine&)> during={},int stem=-1){
        AudioEngine e;e.offline=true;e.prepare(rate,512);
        AudioBuffer<float> out(2,frames);out.clear();
        if(e.setProject(p,true).isNotEmpty())return AudioBuffer<float>();
        e.setStemOutput(stem);e.seek(0);e.setPlaying(true);
        for(int i=0;i<frames;i+=block){
            if(during&&i>=frames/2){during(e);during={};}
            e.process(out,i,jmin(block,frames-i));
        }
        return out;
    };
    // Old songs: all four bus modes, bus to bus, sends, pan, Mute and Solo.
    auto old=song();old.bpm=240; // The delayed return falls inside the render.
    old.tracks={audio(media.noise.getFile(),"Noise"),audio(media.tone.getFile(),"Tone"),audio(media.pulse.getFile(),"Pulse")};
    old.tracks[0].bus=1;old.tracks[0].busSends[2]=.4f;old.tracks[0].send=.3f;
    old.tracks[1].bus=2;old.tracks[1].pan=-.4f;old.tracks[1].busSends[0]=.5f;old.tracks[1].sendPre[0]=true;
    old.tracks[2].busSends[3]=.8f;old.tracks[2].gain=.6f;
    old.busOutput={2,0,2,0};
    old.busLevels[0]=.7f;old.busLevels[1]=1.3f;old.busLevels[2]=.4f;old.busPan[0]=.35f;old.busPan[1]=-.2f;
    for(int mode=0;mode<4;++mode)for(int solo:{-1,0,2})for(int block:{512,119}){
        auto before=old;
        before.busFx={mode,(mode+1)%4,(mode+2)%4,(mode+3)%4};
        if(solo>=0)before.busSolo[(size_t)solo]=true;
        before.busMute[3]=mode==2;
        auto after=before;busOut::strip(after,1);
        if(busOut::used(after))return failed("a fresh strip counts as used");
        after.master.channels[0].fxReturn=true; // Forces the path of the strips.
        const auto a=render(before,block),b=render(after,block);
        if(a.getMagnitude(0,frames)<.01f||distance(a,b)>1.e-5f){std::cout<<mode<<" solo "<<solo<<" block "<<block<<" peak "<<a.getMagnitude(0,frames)<<" distance "<<distance(a,b)<<std::endl;return failed("old bus modes");}
    }
    // Levels of every way out of a bus.
    auto flat=song();
    flat.tracks={audio(media.level.getFile(),"Level")};
    flat.tracks[0].bus=1;flat.busLevels[0]=.5f;flat.busLevels[1]=.8f;
    auto& a=busOut::strip(flat,1);juce::ignoreUnused(a);
    auto level=[&](const Project& p,int stem=-1){return render(p,512,{},stem).getSample(0,12000);};
    auto near=[](float x,float y){return std::abs(x-y)<1.e-5f;};
    auto sends=flat;sends.master.channels[0].busSends[1]=.5f;
    if(!near(level(flat),.125f)||!near(level(sends),.125f+.125f*.5f*.8f))return failed("post send");
    sends.master.channels[0].sendPre[1]=true;
    if(!near(level(sends),.125f+.25f*.5f*.8f))return failed("pre send");
    auto muted=sends;muted.master.channels[0].sendMute[1]=true;
    if(!near(level(muted),.125f))return failed("muted send");
    muted=sends;muted.busMute[0]=true;
    if(!near(level(muted),0))return failed("muted bus");
    auto doubled=sends;doubled.busOutput[0]=2; // The main output wins over a send to the same bus.
    if(!near(level(doubled),.125f*.8f))return failed("send beside the same main output");
    auto trackMute=flat;trackMute.tracks[0].busSends[1]=.5f;
    if(!near(level(trackMute),.125f+.25f*.5f*.8f))return failed("track send");
    trackMute.tracks[0].sendMute[1]=true;
    if(!near(level(trackMute),.125f))return failed("muted track send");
    // Solo keeps the return of the bus and silences what else arrives there.
    auto solo=sends;solo.tracks.push_back(audio(media.level.getFile(),"Other"));
    solo.tracks[1].busSends[1]=1;solo.busSolo[0]=true;
    if(!near(level(solo),.125f+.25f*.5f*.8f))return failed("solo keeps its return");
    solo.busSolo[0]=false;solo.busSolo[1]=true;
    if(!near(level(solo),.25f*.5f*.8f+.25f*.8f))return failed("solo of the return");
    // The final stems add up to the sound before the Master. A tap repeats part of it.
    auto parts=solo;parts.busSolo[1]=false;parts.tracks[1].send=.4f;parts.tracks[0].pan=.2f;
    parts.master.channels[1].send=.3f;parts.busOutput[1]=3;parts.busFx[2]=3;
    parts.tracks[0].audioClips[0].file=media.noise.getFile().getFullPathName();
    const auto whole=render(parts);
    AudioBuffer<float> sum(2,frames);sum.clear();
    for(int stem=0;stem<=BusRouting::reverbStem;++stem){
        const auto one=render(parts,512,{},stem);
        for(int ch=0;ch<2;++ch)sum.addFrom(ch,0,one,ch,0,frames);
    }
    if(distance(whole,sum)>1.e-5f)return failed("stems add up");
    if(render(parts,512,{},2).getMagnitude(0,frames)>0||
       render(parts,512,{},BusRouting::tapStem+1).getMagnitude(0,frames)<.05f)return failed("tap of a bus in the middle");
    // Curves of level, pan and a send, also while a mixer update replaces the project.
    auto curves=flat;
    auto& strip=curves.master.channels[0];
    strip.automationClips={{automation::level,0,1,false,{{0,0},{1,1}}},{automation::busB,0,1,false,{{0,1},{1,0}}}};
    automation::sort(strip);
    if(!automation::valid(strip))return failed("curves");
    const auto ride=render(curves,512,[&](AudioEngine& e){e.updateMixer(curves);});
    for(int i:{2400,9600,18000}){
        const float x=(float)i/frames;
        if(std::abs(ride.getSample(0,i)-.25f*(x+x*(1-x)*.8f))>1.e-4f)return failed("bus automation");
    }
    // A detector is heard by the compressor and by nobody else.
    auto keyed=flat;keyed.tracks.push_back(audio(media.level.getFile(),"Key"));
    keyed.tracks[1].gain=1;keyed.tracks[1].sendsOnly=true;
    auto& comp=keyed.master.channels[0];
    comp.compressorThreshold=-30;comp.compressorRatio=20;comp.compressorAttack=.1f;comp.sidechainId=keyed.tracks[1].id;
    keyed.tracks[0].audioClips[0].gain=.01f;
    const float ducked=level(keyed);
    comp.sidechainId.clear();
    if(!(ducked<.6f*level(keyed))||!(ducked>0))return failed("a track as the detector of a bus");
    comp.sidechainId="@bus2";keyed.tracks[1].busSends[1]=1;keyed.busMute[1]=false;keyed.busLevels[1]=0;
    if(std::abs(level(keyed)-ducked)>1.e-4f)return failed("a bus as the detector of a bus");
    if(keyed.validateSidechains()!=0||comp.sidechainId!="@bus2")return failed("validation of keys");
    // Loops are refused with their path. Two buses may still listen to each other.
    auto loop=song();loop.busOutput[0]=2;
    busOut::strip(loop,2).busSends[0]=0;
    loop.master.channels[1].busSends[2]=.5f;
    if(!BusRouting(loop).valid||BusRouting::loopText(loop).isNotEmpty())return failed("open graph");
    loop.master.channels[2].busSends[0]=.1f;
    loop.master.channels[0].name=String::fromUTF8("보컬");
    const auto path=BusRouting::loopText(loop);
    if(BusRouting(loop).valid||!path.contains(String::fromUTF8("보컬"))||!path.contains("Bus B")||!path.contains("Bus C"))return failed("loop");
    Project copy;
    if(decode(encode(loop),copy).wasOk())return failed("a loop in a file");
    auto mutual=song();busOut::strip(mutual,1);
    mutual.master.channels[0].sidechainId="@bus2";mutual.master.channels[1].sidechainId="@bus1";
    if(!BusRouting(mutual).valid)return failed("mutual detectors");
    mutual.busOutput[0]=2;
    if(BusRouting(mutual).valid)return failed("a detector behind its own output");
    // File: only a song with strips needs the new format, and they come back whole.
    if((int)encode(old)["version"]>=23||(int)encode(flat)["version"]>=23)return failed("old format");
    auto saved=curves;
    saved.master.channels[1].name=String::fromUTF8("공간계");saved.master.channels[1].fxReturn=true;
    saved.master.channels[0].sidechainId=saved.tracks[0].id;saved.master.channels[0].sendMute[1]=true;
    saved.cues.push_back({});saved.cues[0].name=String::fromUTF8("가수");saved.cues[0].tracks[saved.tracks[0].id]={.5f,-.25f};
    for(int k=0;k<9;++k)saved.master.channels[0].inserts.push_back({"<PLUGIN/>","state"+String(k)});
    saved.master.channels[0].fxBindings.push_back({saved.master.channels[0].inserts[8].uid,"7","Depth",1,.5f});
    saved.master.channels[0].automationClips.push_back({automation::count,0,4,false,{{0,.2f},{4,.9f}}});
    const auto file=encode(saved);
    if((int)file["version"]!=23||decode(JSON::parse(JSON::toString(file,true)),copy).failed())return failed("new format");
    const auto& s=copy.master.channels;
    if(s.size()!=2||s[1].name!=saved.master.channels[1].name||!s[1].fxReturn||s[0].inserts.size()!=9||
       s[0].inserts[8].state!="state8"||s[0].fxBindings!=saved.master.channels[0].fxBindings||
       s[0].automationClips!=saved.master.channels[0].automationClips||!s[0].sendMute[1]||
       s[0].sidechainId!=saved.tracks[0].id||copy.cues!=saved.cues||s[0].gain!=.5f)return failed("reopening");
    return JSON::toString(encode(copy))==JSON::toString(file)||failed("a second save");
}
bool verifyBusTiming12(){
    using namespace bus12;
    Media media;
    if(!media.ready)return failed("media");
    // One pulse goes straight to the Master, through two buses with latency, through a bus
    // behind one of them, and is heard by a detector.
    auto p=song();
    p.tracks={audio(media.pulse.getFile(),"Pulse")};
    p.tracks[0].busSends={1,1,1};
    busOut::strip(p,3).fxReturn=true;
    p.busOutput[0]=4;
    p.master.channels[1].busSends[3]=1;
    bool toFile=false;
    auto run=[&](std::array<int,4> late,int master,bool detector,std::function<void(AudioEngine&)> during={},int* reported=nullptr){
        AudioEngine e;e.offline=true;e.prepare(rate,512);
        AudioBuffer<float> out(2,frames);out.clear();
        auto graph=p;
        if(toFile)graph.tracks[0].gain=.25f; // The file would clip.
        if(detector){
            graph.master.channels[2].compressorThreshold=-1;graph.master.channels[2].sidechainId="@bus1";
        }
        if(e.setProject(graph,true).isNotEmpty())return AudioBuffer<float>();
        for(int k=0;k<4;++k)if(late[(size_t)k]){
            const auto row=(size_t)busOut::engineRow(graph,k);
            e.runtimes[row]->rack.push_back({{}, {},std::make_shared<Late>(late[(size_t)k])});
            e.runtimes[row]->timing.inserts.observe(e.runtimes[row]->rack);
            e.project.tracks[row].inserts.emplace_back();
        }
        if(master){
            e.masterRack.push_back({{}, {},std::make_shared<Late>(master)});e.alignment->master.observe(e.masterRack);
            e.project.master.inserts.emplace_back();
        }
        e.prepare(rate,512);
        if(reported)*reported=e.latencySamples();
        if(toFile){
            // A render has no glide, and refreshes the delays for every block.
            TemporaryFile target(".wav");
            const Range<double> all(0,graph.beatAtSeconds(frames/(double)rate));
            if(e.exportWav(target.getFile(),all.getEnd(),nullptr,all).failed())return AudioBuffer<float>();
            WavAudioFormat wav;
            std::unique_ptr<AudioFormatReader> reader(wav.createReaderFor(target.getFile().createInputStream().release(),true));
            if(!reader||!reader->read(&out,0,frames,0,true,true))return AudioBuffer<float>();
            return out;
        }
        e.seek(0);e.setPlaying(true);
        for(int i=0;i<frames;){
            if(during&&i>=3000){during(e);during={};}
            const int n=jmin(i%3?97:512,frames-i);
            e.process(out,i,n);i+=n;
        }
        return out;
    };
    auto check=[&](std::array<int,4> late,int master,int expected,bool detector){
        int latency=0;
        const auto out=run(late,master,detector,{},&latency);
        if(!out.getNumSamples()||latency!=expected)return false;
        // Direct, A over D, B and B over D, C.
        for(int i=0;i<frames;++i){
            const float want=i==6000+(toFile?0:expected)?.5f*5*(toFile?.25f:1.f):0.f;
            if(std::abs(out.getSample(0,i)-want)>1.e-4f*(1+want)||std::abs(out.getSample(1,i)-want)>1.e-4f*(1+want))return false;
        }
        return true;
    };
    if(!check({0,0,0,0},0,0,false))return failed("no latency");
    if(!check({525,314,0,0},0,525,false))return failed("parallel latency");
    if(!check({525,314,0,211},0,736,false))return failed("latency in a row");
    if(!check({525,314,77,211},197,933,false))return failed("latency with the Master");
    toFile=true;
    const bool saved=check({525,314,77,211},197,933,false);
    toFile=false;
    if(!saved)return failed("latency in an export");
    // The detector is on time and stays out of the mix. A pulse that short is not compressed.
    auto silent=p;
    p.tracks[0].busSends={1,0,0};p.busOutput[0]=0;p.master.channels[1].busSends[3]=0;p.busLevels[0]=0;
    {
        const auto out=run({525,0,314,0},0,true);
        int at=-1;
        for(int i=0;i<frames;++i)if(std::abs(out.getSample(0,i))>1.e-6f){if(at>=0)return failed("detector in the mix");at=i;}
        if(at!=6525||std::abs(out.getSample(0,at)-.5f)>1.e-5f)return failed("detector time");
    }
    p=silent;
    // The shared reverb starts at the same distance from the dry sound, whichever way it is fed.
    auto room=[&](bool bus,int late){
        p=song();p.tracks={audio(media.pulse.getFile(),"Pulse")};
        busOut::strip(p,0).fxReturn=true;
        p.tracks[0].bus=1;
        if(bus)p.master.channels[0].send=.5f;else p.tracks[0].send=.5f;
        auto out=run({late,0,0,0},0,false);
        AudioBuffer<float> moved(2,frames-1000);
        for(int ch=0;ch<2;++ch)moved.copyFrom(ch,0,out,ch,late,frames-1000);
        return moved;
    };
    const auto dry=room(false,0);
    if(distance(dry,room(true,0))>1.e-5f||distance(dry,room(true,525))>1.e-5f||distance(dry,room(false,525))>1.e-5f)
        return failed("reverb return");
    // A plug-in that reports another latency while playing must not leave a hole.
    p=song();p.tracks={audio(media.level.getFile(),"Level")};busOut::strip(p,0).fxReturn=true;
    p.tracks[0].busSends[0]=1;
    const auto out=run({100,0,0,0},0,false,[](AudioEngine& e){
        for(auto& r:e.runtimes)if(r->bus==0)r->rack[0].plugin->setLatencySamples(400);
    });
    for(int i=200;i<frames-600;++i)if(out.getSample(0,i)<.24f)return failed("a hole after a latency change");
    return std::abs(out.getSample(0,20000)-.5f)<1.e-5f||failed("level after a latency change");
}
