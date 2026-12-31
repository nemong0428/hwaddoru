// Loop recording without a keyboard or a device. Included by Recording.cpp.
bool verifyLoopTake11(){
    using namespace loopTake;
    auto fail=[](const char* what){Logger::writeToLog(String("Loop take: ")+what);return false;};
    auto on=[](int k,int v=100){return MidiMessage::noteOn(1,k,(uint8)v);};
    auto off=[](int k){return MidiMessage::noteOff(1,k);};
    auto near=[](double a,double b){return std::abs(a-b)<1.e-6;};
    auto count=[](const Clip& c,int pitch){return std::count_if(c.notes.begin(),c.notes.end(),[&](auto& n){return n.pitch==pitch;});};
    // Overdub. The part starts before the loop, and the loop covers beats 4 to 8.
    Clip part;part.start=2;part.length=12;part.notes={{2,1,40,.5f},{6,1,41,.5f}};
    int checkpoints=0;
    auto recorder=[&](Clip& c,Mode mode){
        Recorder r;r.mode=mode;r.from=4;r.to=8;
        r.target=[&](bool edit){checkpoints+=edit;return &c;};
        return r;
    };
    {
        auto c=part;auto r=recorder(c,Mode::overdub);
        r.event(4,0,on(60));r.event(5,0,off(60));
        if(count(c,60)!=1||checkpoints!=1||!near(c.notes.back().start,2)||!near(c.notes.back().length,1))return fail("overdub");
        // A key held over the edge ends there. Its release belongs to nothing.
        r.event(7.5,0,on(62));r.advance(1);r.event(4.2,1,off(62));
        if(count(c,62)!=1||!near(c.notes.back().start,5.5)||!near(c.notes.back().length,.5)||checkpoints!=1)return fail("held note at the edge");
        r.advance(3); // An empty pass changes nothing.
        r.event(4,3,on(64));r.event(4.5,3,off(64));
        if(checkpoints!=2||c.notes.size()!=5)return fail("next pass");
        // Taken back at the edge, not before, and again without the pass before it.
        r.cancel();
        if(count(c,64)!=1)return fail("early cancel");
        r.advance(4);
        if(count(c,64)||count(c,60)!=1)return fail("cancel");
        r.restore();r.advance(5);
        if(count(c,64)!=1)return fail("restore");
        r.cancel();r.cancel();r.beforeEdge();r.event(7.99,5,on(70));r.advance(6);
        if(c!=part)return fail("two passes");
        // Stopping keeps the unfinished pass, which can be cancelled and restored.
        r.event(5,6,on(65));r.stop(5.5);
        if(count(c,65)!=1||!near(c.notes.back().length,.5)||!r.fits(c,false)||r.fits(c,true))return fail("stop");
        const auto kept=c;
        r.step(false);if(c!=part||!r.fits(c,true))return fail("cancel after stop");
        r.step(true);if(c!=kept)return fail("restore after stop");
        c.notes.pop_back();if(r.fits(c,false))return fail("edited part");
    }
    {
        // Pedal and bend. Both rest at the edge and start again while they are held.
        auto c=part;auto r=recorder(c,Mode::overdub);
        r.event(5,0,MidiMessage::controllerEvent(1,64,127));r.event(5,0,MidiMessage::pitchWheel(1,9000));
        r.advance(1);r.event(4.5,1,on(60));r.event(4.6,1,off(60));r.advance(2);
        auto value=[&](int cc,double beat){int v=-1;for(auto& e:c.controls)if(e.controller==cc&&e.beat<=beat+1.e-9)v=e.value;return v;};
        if(value(64,5)!=127||value(64,6)!=0||value(128,6)!=8192||value(64,2)!=127||value(128,2)!=9000)return fail("pedal over the edge");
        if(!std::is_sorted(c.controls.begin(),c.controls.end(),[](auto& a,auto& b){return a.beat<b.beat;}))return fail("order of controllers");
        const auto before=c;r.event(4.1,2,MidiMessage::controllerEvent(1,64,0));r.advance(3);
        if(c!=before)return fail("release alone is no pass");
    }
    {
        // Replace. Only the range, and never with an empty pass.
        auto c=part;c.notes.push_back({0,3,45,.5f});c.notes.push_back({8,1,46,.5f});
        c.controls={{0,64,127},{3,64,64},{3,7,90}};
        const auto original=c;auto r=recorder(c,Mode::replace);
        r.advance(2);if(c!=original)return fail("empty replace");
        r.event(5,2,on(60));r.event(5.5,2,off(60));r.advance(4);
        if(count(c,40)||count(c,41)!=1||count(c,46)!=1||count(c,60)!=1||count(c,45)!=1||
           !near(c.notes[(size_t)(std::find_if(c.notes.begin(),c.notes.end(),[](auto& n){return n.pitch==45;})-c.notes.begin())].length,2)||
           c.controls.size()!=3||c.controls[1].controller!=7||!near(c.controls[2].beat,6)||c.controls[2].value!=64)return fail("replace");
        r.event(6,4,on(61));r.stop(7);
        if(count(c,60)||count(c,61)!=1)return fail("second replace");
    }
    {
        // A pedal or a knob alone neither replaces a part nor makes a take. With a note it stays.
        auto pedal=[](int v){return MidiMessage::controllerEvent(1,64,v);};
        auto c=part;auto r=recorder(c,Mode::replace);
        r.event(5,0,pedal(127));r.event(5.5,0,pedal(0));r.event(6,0,MidiMessage::controllerEvent(1,1,20));r.advance(1);
        if(c!=part||r.canCancel())return fail("replace without a note");
        r.event(4.5,1,pedal(127));r.event(4.75,1,pedal(0));r.event(5,1,on(60));r.event(5.5,1,off(60));r.stop(6);
        if(count(c,41)!=1||count(c,40)||c.controls!=std::vector<MidiControl>{{2.5,64,127},{2.75,64,0}})return fail("pedal before the note");
        Clip t;t.start=4;t.length=4;auto many=recorder(t,Mode::takes);
        many.event(5,0,pedal(127));many.advance(1);many.event(5,1,pedal(0));many.stop(6);
        if(!t.takes.empty()||!t.controls.empty())return fail("take without a note");
        // A pedal that is down since the count-in belongs to the first note.
        c=part;auto held=recorder(c,Mode::overdub);
        held.event(4,-1,pedal(127));held.event(4,-1,MidiMessage::pitchWheel(1,9000));held.event(4,-1,MidiMessage::pitchWheel(1,8192));
        if(c!=part)return fail("count-in");
        held.event(5,0,on(60));held.event(6,0,pedal(0));held.event(6,0,off(60));held.stop(7);
        if(c.controls!=std::vector<MidiControl>{{2,64,127},{4,64,0}})return fail("pedal from the count-in");
    }
    {
        // A swung track plays a new note when it was played.
        Project p;auto& t=p.tracks.emplace_back();t.groove.rows[42]=50;
        for(int swing:{0,30,66,100})for(bool eighths:{false,true}){
            t.groove.swing=swing;t.groove.eighths=eighths;
            const double step=eighths?.5:.25;
            for(int pitch:{36,42})for(double beat:{4.,4+step*(1+swing/300.*(pitch==42?.5:1)),4+step*2.02,7.,4+step*1.5}){
                Clip c;c.length=16;
                Note n;n.start=groove::written(p,t.groove,pitch,beat);n.length=beat+.4-n.start;n.pitch=pitch;
                double heard=-1,end=0;
                groove::hits(p,t,c,n,[&](const Note& hit){heard=hit.start;end=hit.start+hit.length;});
                if(!near(heard,beat)||!near(end,beat+.4))return fail("swung recording");
            }
        }
    }
    {
        // Four bars, three passes, and the last one taken back and restored.
        Clip c;c.length=16;auto r=recorder(c,Mode::overdub);r.from=0;r.to=16;
        for(int pass=0;pass<3;++pass){
            r.event(pass,pass,on(36+pass));r.event(pass+.5,pass,off(36+pass));
            r.event(0,pass+1,on(50+pass)); // Exactly on the edge: the new pass alone.
            r.event(.25,pass+1,off(50+pass));
        }
        r.stop(1);const auto all=c;
        for(int k:{36,37,38,50,51,52})if(count(c,k)!=1)return fail("three passes");
        r.step(false);
        for(int k:{36,37,50})if(count(c,k)!=1)return fail("earlier passes");
        r.step(true);if(c!=all)return fail("restored pass");
    }
    Clip takes;takes.start=4;takes.length=4;
    {
        auto r=recorder(takes,Mode::takes);
        for(int pass:{0,2,3}){r.event(5,pass,on(60+pass));r.event(6,pass,off(60+pass));}
        r.stop(7);
        if(takes.takes.size()!=3||takes.takes[1].pass!=3||takes.take!=2||takes.notes.size()!=1||takes.notes[0].pitch!=63||
           size(takes,0)!=1||!choose(takes,0)||takes.notes[0].pitch!=60||size(takes,2)!=1||choose(takes,3))return fail("takes");
        Recorder many;many.mode=Mode::takes;many.from=4;many.to=8;Clip c=takes;c.takes.clear();c.notes.clear();
        many.target=[&](bool){return &c;};
        for(int pass=0;pass<mostTakes+5;++pass)many.event(5,pass,on(60));
        many.stop(6);if((int)c.takes.size()!=mostTakes||!many.full)return fail("limit of takes");
    }
    {
        Project p;p.tracks.emplace_back().instrument="gm";
        if((int)encode(p)["version"]>=22)return fail("format without takes");
        p.tracks[0].clips={takes};
        const auto text=JSON::toString(encode(p));
        Project a,b;
        if((int)encode(p)["version"]!=22||decode(parseJSON(text),a).failed()||decode(parseJSON(JSON::toString(encode(a))),b).failed()||
           a.tracks[0].clips!=p.tracks[0].clips||b.tracks[0].clips!=p.tracks[0].clips)return fail("two reopenings");
        auto broken=parseJSON(text);broken["tracks"][0]["clips"][0].getDynamicObject()->setProperty("take",9);
        if(decode(broken,a).wasOk())return fail("broken take");
        // Every take follows a cut.
        auto cut=p.tracks[0];
        if(!edit::split(cut,0,5.5)||cut.clips.size()!=2||cut.clips[0].takes.size()!=3||!near(cut.clips[0].takes[2].notes.at(0).length,.5)||
           !near(cut.clips[1].takes[2].notes.at(0).start,0)||cut.clips[1].takes[2].notes[0].pitch!=63)return fail("split");
        auto trimmed=takes;
        if(edit::trimPart(trimmed,1.5,false)||!edit::trimPart(trimmed,1.5,true)||!near(trimmed.takes[2].notes.at(0).length,.5))return fail("trim");
    }
    // The transport: a count-in, exact passes, and keys that arrive late by the latency.
    Project song;song.bpm=120;song.loop=true;song.loopStart=4;song.loopEnd=6;song.metronome=false;
    song.tracks.emplace_back().instrument="audio";
    AudioEngine e;e.prepare(48000,256);
    if(e.setProject(song).isNotEmpty())return fail("engine");
    AudioBuffer<float> block(2,256);
    std::vector<AudioEngine::TakeEvent> events;
    e.startLoopTake({4,6},2,100,100);
    auto key=[&](int sample,int pitch){
        e.liveEvents.clear();e.liveOffset=0;e.liveEvents.addEvent(on(pitch),sample);e.renderSegment(block,0,256);
    };
    key(3,50);
    int frames=0;float click=0;
    while(!e.isPlaying()&&frames<96000){block.clear();e.process(block,0,256);click=jmax(click,block.getMagnitude(0,256));frames+=256;}
    auto s=e.readLoopTake(events);
    if(!events.empty()||frames!=48128||click<.05f||s.countIn||s.pass||!near(s.beat,4+128./24000))return fail("count-in");
    while(frames<48000+48000*5/2){e.process(block,0,256);frames+=256;}
    s=e.readLoopTake(events);
    const auto played=frames-48000;
    if(s.pass!=played/48000||!near(s.beat,4+(played%48000)/24000.))return fail("passes");
    while(e.takePass<3){e.process(block,0,256);frames+=256;}
    const auto cursor=e.cursor;
    key(0,60);e.reportedLatency=480;key(0,61);e.reportedLatency=0;
    s=e.readLoopTake(events);
    if(events.size()!=2||events[0].pass!=3||!near(events[0].beat,cursor)||events[1].pass!=2||
       !near(events[1].beat,cursor+2-480/24000.))return fail("latency at the edge");
    e.seek(0);if(e.cursor!=cursor)return fail("seek during a take");
    e.readLoopTake(events,true);
    return !e.isPlaying()&&!e.midiRecording()?true:fail("end");
}
