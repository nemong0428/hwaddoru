// Velocity layers, round robin, envelopes, swing and repeated hits. Included by DrumSampler.cpp.
bool verifyDrumLayers11(){
    auto fail=[](const char* what){Logger::writeToLog(String("Drum layers: ")+what);return false;};
    // Constant samples. The level names the sample that sounds.
    const auto folder=File::createTempFile("layers");folder.createDirectory();
    const ScopeGuard cleanup{[&]{folder.deleteRecursively();}};
    auto wave=[&](const char* name,float level){
        const auto f=folder.getChildFile(String(name)+".wav");
        WavAudioFormat wav;std::unique_ptr<OutputStream> stream=f.createOutputStream();
        auto writer=wav.createWriterFor(stream,AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(1).withBitsPerSample(24));
        AudioBuffer<float> b(1,24000);for(int i=0;i<24000;++i)b.setSample(0,i,level);
        writer->writeFromAudioSampleBuffer(b,0,24000);
        return f.getFullPathName();
    };
    Project p;p.loop=false;p.protectOutput=false;p.panLaw=0;p.bpm=120;p.loopStart=0;p.loopEnd=1;
    p.tracks.reserve(2);
    auto& t=p.tracks.emplace_back();t.instrument="drumsampler";t.space=0;t.gain=1;
    DrumPad pad;pad.file=wave("a",.1f);pad.name="Snare";
    pad.more.resize(2);pad.more[0].file=wave("b",.2f);pad.more[1].file=wave("c",.4f);
    t.drumPads[38]=pad;
    if(validateDrumKit(t.drumPads).failed())return fail("valid kit");
    AudioBuffer<float> out(2,512);
    auto strike=[&](const Track& track,int velocity,int turn=-1,AudioProcessor* use=nullptr){
        String error;std::unique_ptr<AudioProcessor> own;
        if(!use){own=makeDrumSampler(track,error);own->prepareToPlay(48000,512);use=own.get();}
        MidiBuffer midi;Note n;n.pitch=38;n.turn=turn;
        midi.addEvent(MidiMessage::allSoundOff(1),0);
        if(turn>=0)notePan::turn(midi,n,1);
        midi.addEvent(MidiMessage::noteOn(1,38,(uint8)velocity),1);
        use->processBlock(out,midi);
        return out.getSample(0,300)*127.f/velocity;
    };
    auto near=[](float a,float b){return std::abs(a-b)<.0002f;};
    if(!near(strike(t,100),.7f))return fail("layers together");
    auto& live=t.drumPads[38];
    live.high=40;live.more[0].low=41;live.more[0].high=90;live.more[1].low=80;
    if(!near(strike(t,40),.1f)||!near(strike(t,41),.2f)||!near(strike(t,85),.6f)||!near(strike(t,91),.4f)||live.matching(85)!=6)return fail("ranges");
    live.more[0].low=60;
    if(strike(t,50)!=0)return fail("gap");
    // Turns come from the song. Keys and previews have their own.
    for(int i=0;i<3;++i){live.sample(i).low=1;live.sample(i).high=127;}
    live.robin=true;
    if(!near(strike(t,100,0),.1f)||!near(strike(t,100,4),.2f)||!near(strike(t,100,5),.4f))return fail("turn");
    {
        String error;auto one=makeDrumSampler(t,error);one->prepareToPlay(48000,512);
        MidiBuffer midi;auto hear=[&](int turn){
            midi.clear();Note n;n.pitch=38;n.turn=turn;
            if(turn>=0)notePan::turn(midi,n,0);
            midi.addEvent(MidiMessage::noteOn(1,38,1.f),0);
            const float before=out.getSample(0,400);
            one->processBlock(out,midi);return out.getSample(0,400)-before;
        };
        out.clear();const float a=hear(-1),b=hear(2),c=hear(-1);
        if(!near(a,.1f)||!near(b,.4f)||!near(c,.2f))return fail("preview turn");
    }
    // Hold and envelope. The default pad is untouched by Note Off.
    auto held=t;auto& h=held.drumPads[38];h.more.clear();h.robin=false;h.hold=true;h.attack=4;h.decay=2;h.sustain=.5f;h.release=2;
    {
        String error;auto sound=makeDrumSampler(held,error);sound->prepareToPlay(48000,512);
        MidiBuffer midi;midi.addEvent(MidiMessage::noteOn(1,38,1.f),0);midi.addEvent(MidiMessage::noteOff(1,38),400);
        sound->processBlock(out,midi);
        if(!near(out.getSample(0,96),.05f)||!near(out.getSample(0,240),.075f)||!near(out.getSample(0,390),.05f)||
           !near(out.getSample(0,448),.025f)||out.getSample(0,497)!=0)return fail("envelope");
        // Two overlapping strikes, and two Note Offs.
        midi.clear();midi.addEvent(MidiMessage::allSoundOff(1),0);
        midi.addEvent(MidiMessage::noteOn(1,38,1.f),1);midi.addEvent(MidiMessage::noteOn(1,38,1.f),2);midi.addEvent(MidiMessage::noteOff(1,38),3);
        sound->processBlock(out,midi);
        if(!near(out.getSample(0,500),.05f))return fail("one release");
        midi.clear();midi.addEvent(MidiMessage::allNotesOff(1),0);sound->processBlock(out,midi);
        if(out.getSample(0,200)!=0)return fail("all notes off");
        h.hold=false;h.attack=h.decay=h.release=0;h.sustain=1;
        auto shot=makeDrumSampler(held,error);shot->prepareToPlay(48000,512);
        midi.clear();midi.addEvent(MidiMessage::noteOn(1,38,1.f),0);midi.addEvent(MidiMessage::noteOff(1,38),10);
        shot->processBlock(out,midi);
        if(!near(out.getSample(0,500),.1f))return fail("one-shot");
    }
    {
        // Storage. A plain kit is written as before.
        Project a,b;live.hold=true;live.attack=3;live.more[1].low=64;live.output.clear();
        t.groove={60,false,{{42,50}}};
        t.clips.emplace_back().notes={{0,.25,38,.5f}};t.clips[0].notes[0].repeat=4;t.clips[0].notes[0].repeatEnd=1;
        if((int)encode(p)["version"]!=22||decode(parseJSON(JSON::toString(encode(p))),a).failed()||
           decode(parseJSON(JSON::toString(encode(a))),b).failed()||b.tracks[0].drumPads!=t.drumPads||
           b.tracks[0].groove!=t.groove||b.tracks[0].clips!=t.clips)return fail("two reopenings");
        auto broken=t.drumPads;broken[38].more[0].low=90;broken[38].more[0].high=20;
        DrumPads read;if(decodeDrumPads(encodeDrumPads(broken),read))return fail("broken range");
        auto plain=p;auto& q=plain.tracks[0];q.groove={};q.clips.clear();q.drumPads[38]={};q.drumPads[38].file=pad.file;
        if((int)encode(plain)["version"]>=22)return fail("plain format");
        std::set<String> media;for(auto* f:t.drumPads[38].files())media.insert(*f);
        if(media.size()!=3)return fail("files");
        live.hold=false;live.attack=0;live.more[1].low=1;
    }
    auto close=[](double a,double b){return std::abs(a-b)<1.e-6;};
    auto starts=[&](const Track& x){std::vector<double> v;for(auto& n:x.clips[0].notes)v.push_back(n.start);return v;};
    // Swing: only the odd steps, never triplets, and a nudged note keeps its nudge.
    t.groove={100,false,{{42,50}}};t.clips[0].length=4;
    t.clips[0].notes={{0,.2,38},{.25,.2,38},{1/3.,.1,38},{2/3.,.1,38},{.75-.03,.2,38},{1.25,.2,42},{3.75,.2,38}};
    auto got=starts(groove::expand(p,t));
    const std::vector<double> want{0,1/3.,1/3.,2/3.,.75-.03+1/12.,1.25+1/24.,3.75+1/12.};
    if(got.size()!=want.size()||!std::equal(got.begin(),got.end(),want.begin(),close))return fail("swing");
    t.groove.swing=0;
    if(starts(groove::expand(p,t))!=starts(t))return fail("no swing");
    // Bars of an odd number of steps begin again at the bar line.
    {auto odd=p;odd.beatsPerBar=7;odd.denominator=16;odd.rebuildTimeline();auto& x=odd.tracks[0];x.groove.swing=100;
     x.clips[0].notes={{1.5,.2,38},{1.75,.2,38},{2,.2,38}};
     const auto s=starts(groove::expand(odd,x));if(!close(s[0],1.5)||!close(s[1],1.75)||!close(s[2],2+1/12.))return fail("odd bar");}
    // Repeats: even, inside the cell, decided once, and with their own velocities.
    t.groove.swing=100;
    t.clips[0].notes={{.25,.25,38,.2f}};auto& r=t.clips[0].notes[0];r.repeat=4;r.repeatEnd=.8f;r.probability=50;
    auto x=groove::expand(p,t);const auto& hits=x.clips[0].notes;
    if(hits.size()!=4||!close(hits[0].start,1/3.)||!close(hits[1].start-hits[0].start,1/24.)||!close(hits[3].start+hits[3].length,.5)||
       std::abs(hits[1].velocity-.4f)>.0001f||std::abs(hits[3].velocity-.8f)>.0001f)return fail("repeat");
    int played=0;
    for(uint32_t pass=0;pass<200;++pass){
        const bool first=playsNote(x,x.clips[0],hits[0],pass);played+=first;
        if(first!=playsNote(t,t.clips[0],r,pass))return fail("probability");
        for(auto& n:hits)if(playsNote(x,x.clips[0],n,pass)!=first)return fail("one decision");
    }
    if(played<60||played>140)return fail("chance");
    t.groove.swing=0;r.start=.25+.05;x=groove::expand(p,t);
    if(!close(x.clips[0].notes[0].start,.3)||!close(x.clips[0].notes[3].start+x.clips[0].notes[3].length,.5))return fail("nudged repeat");
    // The turns do not depend on where the song starts, and soft hits have their own.
    r={0,.25,38,.8f};t.clips[0].notes={{0,.25,38,.8f},{.5,.25,38,.8f},{1,.25,38,.8f},{1.5,.25,38,.8f}};
    x=groove::expand(p,t);
    for(int i=0;i<4;++i)if(x.clips[0].notes[(size_t)i].turn!=i||x.clips[0].notes[0].turnsInLoop!=2)return fail("turns");
    live.high=60;live.more[0].high=60;t.clips[0].notes[1].velocity=t.clips[0].notes[3].velocity=.3f;
    x=groove::expand(p,t);
    if(x.clips[0].notes[1].turn!=0||x.clips[0].notes[2].turn!=1||x.clips[0].notes[3].turn!=1)return fail("turns by velocity");
    live.high=live.more[0].high=127;for(auto& n:t.clips[0].notes)n.velocity=1;
    // The engine from the start and from the middle, and the exported MIDI file.
    auto engine=[&](double from,int preview){
        auto e=std::make_unique<AudioEngine>();e->offline=true;e->prepare(48000,512);
        e->setProject(p,true);e->seek(from);e->setPlaying(true);
        if(preview)e->preview(0,38,1);
        std::vector<float> all;
        for(int i=0;i<100;++i){out.clear();e->process(out,0,512);for(int k=0;k<512;++k)all.push_back(out.getSample(0,k));}
        return all;
    };
    for(auto& s:{0,1,2})live.sample(s).end=.05f; // 1200 frames
    const auto whole=engine(0,0),later=engine(.5,0);
    if(!near(whole[600],.1f)||!near(whole[12600],.2f)||!near(whole[24600],.4f)||!near(whole[36600],.1f)||
       !near(later[600],.2f)||!near(later[12600],.4f)||!near(engine(0,1)[12600],.2f))return fail("engine turns");
    t.groove={100,false,{}};t.clips[0].notes={{.25,.25,38,1}};t.clips[0].notes[0].repeat=2;
    const auto swung=engine(0,0);
    if(swung[7999]!=0||!near(swung[8300],.1f)||!near(swung[10300],.2f)||swung[9900]!=0)return fail("engine swing");
    const auto smf=folder.getChildFile("groove.mid");Project back;
    if(writeMidi(smf,p).failed()||importMidi(smf,back).failed()||back.tracks.size()!=1||back.tracks[0].clips[0].notes.size()!=2)return fail("MIDI export");
    const auto& bc=back.tracks[0].clips[0];
    if(std::abs(bc.start+bc.notes[0].start-1/3.)>.0011||std::abs(bc.start+bc.notes[1].start-5/12.)>.0011)return fail("MIDI times");
    // Notes in place of properties play the same.
    t.clips[0].notes.push_back({2.75,.2,38,.5f});t.clips[0].patternId="link";
    auto copy=t.clips[0];copy.start=4;t.clips.push_back(copy);copy.start=8.25;t.clips.push_back(copy);
    const auto before=engine(0,0);
    groove::flatten(p,t);
    if(t.groove!=Groove{}||groove::repeats(t)||t.clips[0].notes.size()!=3||t.clips[0].patternId.isNotEmpty()||engine(0,0)!=before)return fail("flatten");
    // Two samples on each side of 63 | 64. A velocity stays on its side.
    {
        auto k=t;auto& s=k.drumPads[38];s=pad;s.more.resize(3);s.more[2].file=wave("d",.8f);s.robin=true;
        s.low=s.more[0].low=1;s.high=s.more[0].high=63;s.more[1].low=s.more[2].low=64;s.more[1].high=s.more[2].high=127;
        for(int i=0;i<4;++i)if(!near(strike(k,63,i),i%2?.2f:.1f)||!near(strike(k,64,i),i%2?.8f:.4f))return fail("63 and 64");
        k.groove={};k.clips.assign(1,{});k.clips[0].length=4;
        for(int i=0;i<8;++i)k.clips[0].notes.push_back({i*.5,.2,38,(i%2?64:63)/127.f});
        const auto x8=groove::expand(p,k);
        for(int i=0;i<8;++i)if(x8.clips[0].notes[(size_t)i].turn!=i/2)return fail("turns at 63 and 64");
    }
    // The last step of a bar: swing, a nudge and four hits. They stay in the bar in the file too.
    {
        Project q;q.tracks.emplace_back().instrument="gm";auto& g=q.tracks[0];g.groove.swing=70;
        g.clips.emplace_back().length=4;g.clips[0].notes={{3.75+20/960.,.25,42,.8f},{0,.2,42,.8f}};g.clips[0].notes[0].repeat=4;
        auto next=g.clips[0];next.start=4;next.notes={{0,.2,42,.8f}};g.clips.push_back(next);
        const auto played=groove::expand(q,g);
        Project again;const auto file=folder.getChildFile("bar.mid");
        if(writeMidi(file,q).failed()||importMidi(file,again).failed()||again.tracks.size()!=1)return fail("bar end file");
        std::vector<double> a,b;
        for(auto& c:played.clips)for(auto& n:c.notes)a.push_back(c.start+n.start);
        for(auto& c:again.tracks[0].clips)for(auto& n:c.notes)b.push_back(c.start+n.start);
        std::sort(a.begin(),a.end());std::sort(b.begin(),b.end());
        if(a.size()!=6||b.size()!=6||a[4]>=4||!close(a[5],4))return fail("bar end");
        for(size_t i=0;i<6;++i)if(std::abs(a[i]-b[i])>1/960.+1.e-9)return fail("bar end ticks");
        // Around a loop no hit is lost or heard twice.
        MidiBuffer midi;int ons=0;
        for(int i=0;i<375;++i){midi.clear();schedule(played,i*4/375.,256,4/375./256,false,midi);for(auto e:midi)ons+=e.getMessage().isNoteOn();}
        if(ons!=5)return fail("bar end blocks");
    }
    // An old single-sample kit, given more samples, saved, moved and opened.
    {
        Project q;auto& k=q.tracks.emplace_back();k.instrument="drumsampler";k.drumPads[38].file=pad.file;k.drumPads[38].choke=3;
        k.channels.push_back(drumOut::make("Kick",Colours::red));k.drumPads[38].output=k.channels[0].id;
        auto& s=k.drumPads[38];s.high=63;s.more.resize(2);s.more[0].file=pad.more[0].file;s.more[0].low=64;s.more[1].file=pad.more[1].file;
        const auto a=folder.getChildFile("One"),b=folder.getChildFile("Two");a.createDirectory();
        Project r1,r2;
        if(writeProject(a.getChildFile("kit.hwaddoru"),q).failed()||!a.moveFileTo(b)||readProject(b.getChildFile("kit.hwaddoru"),r1).failed())return fail("moved kit");
        const auto& m=r1.tracks[0].drumPads.at(38);
        if(m.count()!=3||m.choke!=3||drumOut::find(r1.tracks[0],m.output)!=0||m.high!=63||m.more[0].low!=64)return fail("moved pad");
        for(const auto* path:m.files())if(!File(*path).isAChildOf(b)||!File(*path).existsAsFile())return fail("moved samples");
        if(File(m.more[1].file).loadFileAsString()!=File(pad.more[1].file).loadFileAsString()&&File(m.more[1].file).getSize()!=File(pad.more[1].file).getSize())return fail("moved content");
        if(!File(m.more[1].file).deleteFile()||readProject(b.getChildFile("kit.hwaddoru"),r2).failed()||r2.tracks[0].drumPads.at(38)!=m)return fail("missing sample");
        r2.tracks[0].drumPads[38].output.clear();
        String error;auto partial=makeDrumSampler(r2.tracks[0],error);
        if(error.isEmpty()||!near(strike(r2.tracks[0],100,-1,(partial->prepareToPlay(48000,512),partial.get())),.2f))return fail("other samples of the pad");
    }
    return true;
}
