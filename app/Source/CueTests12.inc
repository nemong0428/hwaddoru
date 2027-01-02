// Headphone mixes, the outputs of this computer, stem lists and the edits of buses.
bool verifyOutputs12(){
    using namespace out12;
    const auto failed=[](const char* what){std::cout<<"outputs: "<<what<<std::endl;return false;};
    const auto bits=[](std::initializer_list<int> on){BigInteger b;for(int i:on)b.setBit(i);return b;};
    const String box="CoreAudio|Box",spare="CoreAudio|Speakers",singer=String::fromUTF8("가수"),player=String::fromUTF8("연주자");
    Map map;
    auto r=map.resolve(box,bits({0,1}),{singer});
    if(!(r[0]==Route{State::ok,0,1})||r[1].state!=State::none)return failed("a new mix has no jack");
    map.setMain(box,map.main(box,bits({0,1})));map.assign(box,singer,{2,3});
    r=map.resolve(box,bits({0,1,2,3}),{singer});
    if(!(r[0]==Route{State::ok,0,1})||!(r[1]==Route{State::ok,2,3}))return failed("connected");
    // The callback only gets the channels that are on.
    map.setMain(box,{4,5});
    r=map.resolve(box,bits({2,3,4,5}),{singer});
    if(!(r[0]==Route{State::ok,2,3})||!(r[1]==Route{State::ok,0,1}))return failed("gaps");
    map.setMain(box,{0,1});
    r=map.resolve(box,bits({0,1,2,3}),{singer});
    if(r[1].state!=State::ok)return failed("connected again");
    // Channels off, then on again: silent until the user agrees.
    r=map.resolve(box,bits({0,1}),{singer});
    if(r[1].state!=State::lost||r[1].left>=0)return failed("lost channels");
    r=map.resolve(box,bits({0,1,2,3}),{singer});
    if(r[1].state!=State::held||r[1].left>=0)return failed("restored channels must stay silent");
    map.release(singer);
    if(map.resolve(box,bits({0,1,2,3}),{singer})[1].state!=State::ok)return failed("released");
    // Another device takes over and gives the way back.
    if(map.resolve(spare,bits({0,1}),{singer})[1].state!=State::none)return failed("the jack of another device");
    if(map.resolve(box,bits({0,1,2,3}),{singer})[1].state!=State::held)return failed("restored device");
    map.release(singer);map.resolve(box,bits({0,1,2,3}),{singer});
    map.deviceLost();
    if(map.resolve(box,bits({0,1,2,3}),{singer})[1].state!=State::held)return failed("no device meanwhile");
    // A restart of the same device, or another song in between, changes nothing.
    map.release(singer);map.resolve(box,bits({0,1,2,3}),{singer});
    map.resolve(box,bits({0,1,2,3}),{});
    if(map.resolve(box,bits({0,1,2,3}),{singer})[1].state!=State::ok)return failed("another song");
    // Never mixed into Main, nor two mixes into one jack.
    map.assign(box,player,{3,-1});
    r=map.resolve(box,bits({0,1,2,3}),{singer,player});
    if(r[1].state!=State::ok||r[2].state!=State::shared)return failed("one jack for two mixes");
    map.assign(box,player,{1,-1});
    if(map.resolve(box,bits({0,1,2,3}),{singer,player})[2].state!=State::shared)return failed("the jack of Main");
    // Main loses its channels. It does not move into the headphones.
    map.assign(box,player,{});
    r=map.resolve(box,bits({2,3,6,7}),{singer});
    if(!(r[0]==Route{State::ok,2,3}))return failed("Main beside the headphones");
    map.rename(singer,"Singer");
    Map copy;copy.load(map.save());
    if(!(copy.cue(box,"Singer")==Jack{2,3})||!(copy.main(box,bits({0,1,2,3}))==Jack{0,1})||copy.save()!=map.save())return failed("the file");
    // Windows takes six channels for a stereo output and folds them into Main.
    const StringArray shown{"Speakers","Box","Box"};const std::vector<int> real{2,6,8};
    if(separate("Windows Audio","Speakers",shown,real)!=2||separate("Windows Audio","Box (2)",shown,real)!=8||
       separate("Windows Audio (Low Latency Mode)","Gone",shown,real)!=2||separate("Windows Audio (Exclusive Mode)","Speakers",shown,real)!=0||
       separate("ASIO","Speakers",shown,real)!=0||separate("CoreAudio","Box",{},{})!=0)return failed("shared outputs");
    if(limited(bits({0,1,2,3}),2)!=bits({0,1})||limited(bits({0,1,2,3}),0)!=bits({0,1,2,3})||limited(bits({2,3}),2)!=bits({2,3}))return failed("the limit");
    Map folded;folded.assign("Windows Audio|Speakers",singer,{2,3});
    r=folded.resolve("Windows Audio|Speakers",limited(bits({0,1,2,3,4,5}),2),{singer});
    if(!(r[0]==Route{State::ok,0,1})||r[1].state!=State::lost||r[1].left>=0)return failed("a folded output must stay silent");
    copy.load("{broken");copy.load("[{\"device\":3},{\"device\":\"x\",\"cues\":[[1,2],[\"a\",[9999,-7]]]}]");
    return copy.cue(box,"Singer").set()||failed("a damaged file");
}
bool verifyCues12(){
    using namespace bus12;
    Media media;
    if(!media.ready)return failed("media");
    auto p=song();
    p.tracks={audio(media.level.getFile(),"Level"),audio(media.pulse.getFile(),"Pulse")};
    p.tracks[0].gain=.5f;p.tracks[0].bus=1;p.master.gain=.5f;
    CueMix cue;cue.name="Singer";cue.mute=false;cue.click=true;cue.level=cue.clickLevel=1;
    cue.tracks[p.tracks[0].id]={.4f,-1.f};cue.tracks[p.tracks[1].id]={1,0};
    p.cues={cue};
    struct Run {AudioBuffer<float> out;std::vector<int> states;};
    const auto play=[&](Project song,int late,std::function<void(AudioEngine&,int)> during={}){
        AudioEngine e;e.prepare(rate,512);
        Run run;run.out.setSize(4,frames);
        // Whatever the driver left there must not be heard.
        for(int ch=0;ch<4;++ch)for(int i=0;i<frames;++i)run.out.setSample(ch,i,.7f);
        if(e.setProject(song,true).isNotEmpty()){run.out.setSize(0,0);return run;}
        if(late){
            e.runtimes[1]->rack.push_back({{}, {},std::make_shared<Late>(late)});
            e.runtimes[1]->timing.inserts.observe(e.runtimes[1]->rack);
            e.project.tracks[1].inserts.emplace_back();
            e.prepare(rate,512);
        }
        const auto channels=[&](int count){
            const ScopedLock lock(e.guard);
            e.cues12->device="Test";e.cues12->active.clear();e.cues12->active.setRange(0,count,true);
            e.cues12->resolve();
        };
        {const ScopedLock lock(e.guard);e.cues12->map.setMain("Test",{0,1});e.cues12->map.assign("Test","Singer",{2,3});}
        channels(4);
        for(auto& m:e.cues12->mix)m.ramp=m.level; // The fade is checked on its own below.
        e.seek(0);e.setPlaying(true);e.waitingForStream=e.waitingForSamples=false;
        for(int i=0;i<frames;){
            if(during)during(e,i);
            const int n=jmin(i%3?97:512,frames-i);
            float* outs[4];for(int ch=0;ch<4;++ch)outs[ch]=run.out.getWritePointer(ch,i);
            e.processDeviceBlock(nullptr,0,outs,4,n);
            run.states.push_back(e.cueView12(0).state);
            i+=n;
        }
        return run;
    };
    const auto at=[](const Run& r,int ch,int i){return r.out.getSample(ch,i);};
    auto quiet=p;quiet.cues[0].click=false;
    const auto plain=play(quiet,0);
    if(!plain.out.getNumSamples())return failed("cue project");
    // Before the fader, the bus and the Master, with its own level and pan.
    if(std::abs(at(plain,2,12000)-.1f)>1.e-5f||std::abs(at(plain,3,12000))>1.e-6f)return failed("cue level and pan");
    if(std::abs(at(plain,0,12000)-.25f*.5f*.5f)>1.e-5f)return failed("Main beside a cue");
    // The click only goes to the headphones, and Main is what it is without any cue.
    const auto clicked=play(p,0);
    auto none=p;none.cues.clear();
    const auto alone=play(none,0);
    float click=0,main=0,silent=0;
    for(int i=0;i<frames;++i){
        click=jmax(click,std::abs(at(clicked,3,i)-at(plain,3,i)));
        for(int ch=0;ch<2;++ch)main=jmax(main,std::abs(at(clicked,ch,i)-at(alone,ch,i)));
        silent=jmax(silent,std::abs(at(alone,2,i)),std::abs(at(alone,3,i)));
    }
    if(click<.05f||main>0||silent>0)return failed("the click stays in the headphones");
    // Both arrive together when a plug-in is late.
    const auto late=play(quiet,525);
    for(int ch:{0,3})for(int i=5000;i<8000;++i){
        const float step=std::abs(at(late,ch,i)-at(late,ch,i-1));
        if((step>.05f)!=(i==6525||i==6526))return failed("cue latency");
    }
    // Muted from the start, and a fade when it opens.
    CueMix fresh;
    if(!fresh.mute)return failed("a new mix starts muted");
    auto muted=quiet;muted.cues[0].mute=true;
    const auto opened=play(muted,0,[&](AudioEngine& e,int i){if(i>8000&&i<8600)e.updateMixer(quiet);});
    if(at(opened,2,7000)!=0||at(opened,2,10000)>.05f||at(opened,2,10000)<=0)return failed("cue fade");
    // The jacks go away and return. Nothing plays there until the user says so.
    int step=0;
    const auto lost=play(p,0,[&](AudioEngine& e,int i){
        const auto channels=[&](int count){const ScopedLock lock(e.guard);e.cues12->active.clear();e.cues12->active.setRange(0,count,true);e.cues12->resolve();};
        if(step==0&&i>6000){channels(2);step=1;}
        if(step==1&&i>12000){channels(4);step=2;}
        if(step==2&&i>18000){e.releaseCue12("Singer");step=3;}
    });
    float gap=0;
    for(int i=6600;i<18000;++i)gap=jmax(gap,std::abs(at(lost,2,i)),std::abs(at(lost,3,i)));
    if(gap>0||at(lost,2,23900)<=0)return failed("lost and restored jacks");
    for(int i=0;i<frames;++i)for(int ch=0;ch<2;++ch)if(at(lost,ch,i)!=at(alone,ch,i))return failed("Main while the headphones are away");
    // An export knows nothing of the headphones.
    AudioEngine a,b;a.offline=b.offline=true;a.prepare(rate,512);b.prepare(rate,512);
    if(a.setProject(p,true).isNotEmpty()||b.setProject(none,true).isNotEmpty())return failed("export project");
    TemporaryFile one(".wav"),two(".wav");
    if(a.exportWav(one.getFile(),1).failed()||b.exportWav(two.getFile(),1).failed())return failed("export");
    return one.getFile().hasIdenticalContentTo(two.getFile())||failed("a cue in the export");
}
bool verifyStemList12(){
    using namespace bus12;
    Media media;
    if(!media.ready)return failed("media");
    auto p=song();
    p.tracks={audio(media.noise.getFile(),"One"),audio(media.tone.getFile(),"Two"),audio(media.level.getFile(),"Three")};
    p.tracks[0].bus=1;p.tracks[1].send=.3f;p.tracks[1].busSends[2]=.4f;
    p.busOutput[0]=2;p.busFx[2]=1;                        // A over B, C is a return.
    busOut::strip(p,3).name=String::fromUTF8("모음");     // Only a bus sends to D.
    p.master.channels[1].busSends[3]=.5f;
    // A laptop at 125 %: the export window grows into the stem list without leaving the screen.
    {
        using display22::Rect;
        const display22::Layout laptop{{Rect(0,0,1536,816),1920,1080,1.25,true}},low{{Rect(0,0,1280,600),1280,640,1,true}};
        const auto grown=display22::keepInside(Rect(408,300,720,664),laptop),shorter=display22::keepInside(Rect(300,90,720,664),low);
        if(grown!=Rect(408,148,720,664)||display22::keepInside(Rect(400,100,612,414),laptop)!=Rect(400,100,612,414)||
           display22::keepInside(Rect(300,72,720,664),{{Rect(0,0,1228,652),1920,1080,1.25,true}})!=Rect(300,36,720,612)|| // The app itself at 125 % as well.
           shorter.getHeight()!=560||shorter.getBottom()>600||shorter.getY()<32)return failed("the export window leaves the screen");
    }
    const auto finals=stem12::finals(p);
    if(finals!=std::vector<int>{0,2,3,4,BusRouting::reverbStem})return failed("final stems");
    const auto items=stem12::items(p);
    if(items.size()!=6||items.back().kind!=stem12::Item::tap||items.back().output!=BusRouting::tapStem||
       items[3].name!=String::fromUTF8("모음")||!items[2].fx.contains("Reverb"))return failed("the list of stems");
    // The chosen final files alone have nothing in common and add up to the mix.
    std::vector<stem12::Item> only(items.begin(),items.end()-1);
    for(size_t i=0;i<only.size();++i)if(!stem12::overlaps(only,i).isEmpty())return failed("overlap of final stems");
    const auto twice=stem12::overlaps(items,items.size()-1);
    if(!twice.contains("Bus B")||!twice.contains(String::fromUTF8("모음"))||twice.contains("Direct")||
       !stem12::overlaps(items,1).contains("Bus A"))return failed("overlap with a bus in the middle");
    const auto render=[&](int stem){
        AudioEngine e;e.offline=true;e.prepare(rate,512);
        AudioBuffer<float> out(2,frames);out.clear();
        if(e.setProject(p,true).isNotEmpty())return out;
        e.setStemOutput(stem);e.seek(0);e.setPlaying(true);
        for(int i=0;i<frames;i+=512)e.process(out,i,jmin(512,frames-i));
        return out;
    };
    const auto whole=render(-1);
    AudioBuffer<float> sum(2,frames);sum.clear();
    for(const auto& i:only){const auto part=render(i.output);for(int ch=0;ch<2;++ch)sum.addFrom(ch,0,part,ch,0,frames);}
    if(whole.getMagnitude(0,frames)<.1f||distance(whole,sum)>1.e-5f)return failed("the chosen final stems add up");
    // A muted send writes no file.
    p.tracks[1].sendMute[2]=p.tracks[1].reverbMute=true;
    if(stem12::finals(p)!=std::vector<int>{0,2,4})return failed("muted sends");
    // Pads share their sound with the way their kit takes.
    Track kit;kit.instrument="drumsampler";kit.name="Kit";kit.bus=1;
    Track pad;pad.name="Snare";pad.busSends[2]=.5f;
    kit.channels={pad};kit.drumPads[38].file="/snare.wav";kit.drumPads[38].output=kit.channels[0].id;
    p.tracks.push_back(kit);
    const auto more=stem12::items(p);
    const auto snare=std::find_if(more.begin(),more.end(),[](const auto& i){return i.kind==stem12::Item::pad;});
    if(snare==more.end())return failed("pads in the list");
    const auto shared=stem12::overlaps(more,(size_t)(snare-more.begin()));
    return (shared.contains("Bus A")&&shared.contains("Bus B")&&shared.contains("Bus C")&&!shared.contains("Direct"))||failed("overlap of a pad");
}
bool verifyBusEdits12(){
    using namespace bus12;
    auto p=song();
    p.tracks.resize(2);p.tracks[0].name="One";p.tracks[1].name="Two";
    p.tracks[0].bus=2;p.tracks[1].bus=3;p.tracks[1].busSends[1]=.5f;p.tracks[1].busSends[2]=0;p.tracks[1].busSends[3]=.25f;
    p.tracks[0].sidechainId="@bus2";
    p.tracks[1].automationClips={{automation::busB,0,4,false,{{0,.2f},{4,.4f}}},{automation::busD,0,4,false,{{0,.3f},{4,.6f}}}};
    automation::sort(p.tracks[1]);
    busOut::strip(p,3).name=String::fromUTF8("공간");p.master.channels[3].fxReturn=true;p.busOutput[1]=3;p.busLevels[3]=.5f;
    busEdit::store(p,0);
    const auto before=busEdit::impact(p,1);
    if(before.outputs.size()!=1||before.sends.size()!=1||before.curves.size()!=1||before.keys.size()!=1||before.route!="Bus C")return failed("what a bus is used by");
    if(!busEdit::remove(p,1)||p.busCount!=3)return failed("remove a bus");
    // C and D moved up. What fed B goes where B went.
    if(p.tracks[0].bus!=2||p.tracks[1].bus!=2||p.tracks[1].busSends[2]!=.25f||p.tracks[1].busSends[1]!=0||
       p.tracks[0].sidechainId.isNotEmpty()||p.busLevels[2]!=.5f||p.master.channels[2].name!=String::fromUTF8("공간")||
       p.master.channels[2].id!="@bus3"||p.tracks[1].automationClips.size()!=1||p.tracks[1].automationClips[0].target!=automation::busC)
        return failed("links after a removed bus");
    const auto file=encode(p);Project copy;
    if(decode(file,copy).failed())return failed("a file after a removed bus");
    // A return comes with a silent send for every source, and with a name.
    auto r=song();r.busCount=2;r.tracks.resize(1);r.tracks[0].bus=1;
    const int bus=busEdit::makeReturn(r,{&r.tracks[0]},1,"Room");
    if(bus!=1||busOut::name(r,bus)!="Room"||r.busFx[1]!=1||r.tracks[0].busSends[1]!=0||!(busEdit::inUse(r)>>bus&1))return failed("a new return");
    // Curves follow the effects that stay.
    Track t;
    for(int k=0;k<3;++k){EffectSlot s;s.xml="<PLUGIN/>";t.inserts.push_back(s);t.fxBindings.push_back({s.uid,String(k),"P"+String(k),k,0});}
    for(int k=0;k<3;++k)t.automationClips.push_back({automation::count+k,0,4,false,{{0,.1f*k},{4,1}}});
    t.automationClips.push_back({automation::level,0,4,false,{{0,.5f},{4,1}}});
    automation::sort(t);
    insert23::dropCurves(t,t.inserts[1].uid);
    if(t.fxBindings.size()!=2||t.automationClips.size()!=3||t.fxBindings[1].slot!=t.inserts[2].uid||
       std::none_of(t.automationClips.begin(),t.automationClips.end(),[](const auto& c){return c.target==automation::count+1&&c.points[0].value==.2f;}))
        return failed("curves of the effects that stay");
    // The path view names both ends of a send.
    auto q=song();q.tracks.resize(1);q.tracks[0].name="Voice";q.tracks[0].busSends[0]=.5f;busOut::strip(q,0).name="Plate";
    const auto has=[&](const String& id,path12::Kind kind,const String& name){
        const auto all=path12::links(q,id);
        return std::any_of(all.begin(),all.end(),[&](const auto& l){return l.kind==kind&&l.name==name;});
    };
    if(!has(q.tracks[0].id,path12::Kind::send,"Plate")||!has("@bus1",path12::Kind::input,"Voice")||!has("@bus1",path12::Kind::output,"Master"))
        return failed("the signal path");
    // A copied section takes the curves of a bus along.
    q.loop=false;q.tracks[0].automationClips={{automation::level,0,8,false,{{0,.5f},{8,1}}}};
    q.master.channels[0].automationClips={{automation::level,4,4,false,{{0,.25f},{4,.75f}}}};
    SongClipboard part;Project pasted;
    if(sections::copy(q,{4,8},part)!=sections::Error::ok||!part.rows.contains("@bus1")||
       sections::splice(q,pasted,{8,8},4,&part)!=sections::Error::ok||pasted.master.channels[0].automationClips.size()!=2)return failed("a section with a bus");
    // Mixer snapshots hold the strips and never close a loop.
    auto s=song();busOut::strip(s,1);s.master.channels[0].busSends[1]=.5f;s.master.channels[0].highPassHz=120;
    const auto kept=mix18::Snapshot::read(s);
    auto later=s;later.master.channels[0].busSends[1]=0;later.master.channels[0].highPassHz=0;
    if(!kept.compare(later).edits)return failed("a changed snapshot");
    kept.put(later);
    if(later.master.channels[0].busSends[1]!=.5f||later.master.channels[0].highPassHz!=120||kept.compare(later).edits)return failed("a snapshot of the buses");
    return true;
}
