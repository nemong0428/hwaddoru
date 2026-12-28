// Single-key diagnostics. No synthesizer or device is used.
{
    using namespace juce;
    Track t;t.instrument="vst3";t.clips.emplace_back();auto& c=t.clips.front();
    c.length=4;c.notes={{0,1,60,.7f},{0,.5,60,.4f},{1,.25,60,.4f}};
    c.notes[0].mpe=c.notes[1].mpe=c.notes[2].mpe=2;
    mpe22::insert(c.notes[0],{32768,128,6200});
    mpe22::insert(c.notes[0],{0,74,30});
    mpe22::insert(c.notes[0],{16384,129,90});
    mpe22::insert(c.notes[0],{16384,129,91});
    auto allocation=mpe22::allocate(t);
    check(allocation.members==2&&allocation.overflow==0&&c.notes[1].mpe==3&&c.notes[2].mpe==2&&
          c.notes[0].expression.size()==3&&c.notes[0].expression[1].value==91,
          "MPE resolves competing member channels, reuses them after release and replaces only matching points");
    MidiBuffer buf;
    schedule(t,0.,800,.001,false,buf);
    int member=0,bend=-1,pressure=-1,slide=-1,released=0;
    for(const auto ev:buf){
        auto m=ev.getMessage();auto ch=m.getChannel();
        if(m.isNoteOn())member|=1<<ch;
        if(ch==2&&m.isPitchWheel()&&m.getPitchWheelValue()==6200)bend=ev.samplePosition;
        if(ch==2&&m.isChannelPressure()&&m.getChannelPressureValue()==91)pressure=ev.samplePosition;
        if(ch==2&&m.isController()&&m.getControllerNumber()==74&&m.getControllerValue()==30)slide=ev.samplePosition;
        if(ch==3&&m.isNoteOff())released=ev.samplePosition;
    }
    check(member==12&&bend==500&&pressure==250&&slide==0&&released==500,
          "MPE schedules per-note pitch, slide, pressure and matching releases at the intended sample offsets");
    buf.clear();schedule(t,.625,50,.001,true,buf);
    int restored=0;bool triggered=false;
    for(const auto ev:buf){
        auto m=ev.getMessage();if(m.getChannel()!=2||ev.samplePosition)continue;
        restored+=m.isPitchWheel()&&m.getPitchWheelValue()==6200;
        restored+=m.isChannelPressure()&&m.getChannelPressureValue()==91;
        restored+=m.isController()&&m.getControllerNumber()==74&&m.getControllerValue()==30;
        if(m.isNoteOn())triggered=restored==3;
    }
    check(triggered,"MPE seek restores all dimensions before retriggering a held member");
    t.instrument="gm";buf.clear();schedule(t,0.,800,.001,false,buf);
    bool native=true;for(auto ev:buf)native&=ev.getMessage().getChannel()==1&&ev.getMessage().isNoteOnOrOff();
    check(native&&buf.getNumEvents()==3,"MPE editing leaves native non-MPE instruments on their original channel");
    Project p;p.tracks={t};
    Project recovered;
    const auto encoded=encode(p);
    check((int)encoded["version"]==18&&decode(encoded,recovered).wasOk()&&
          recovered.tracks.size()==1&&recovered.tracks[0].clips[0].notes==c.notes,
          "Version 18 round trip preserves independent MPE envelopes");
    const TemporaryFile smf(dir.getChildFile(Uuid().toString()+".mid"));
    bool ok=writeMidi(smf.getFile(),p).wasOk()&&importMidi(smf.getFile(),recovered).wasOk()&&
        recovered.tracks.size()==1&&recovered.tracks[0].clips.size()==1;
    if(ok){
        const auto& notes=recovered.tracks[0].clips.front().notes;
        ok=notes.size()==3&&std::any_of(notes.begin(),notes.end(),[&](const auto& n){
            return n.mpe==2&&n.expression==c.notes[0].expression;});
    }
    check(ok,"MIDI Type 1 preserves a lower-zone RPN declaration and per-note expression on reimport");
    auto split=c;edit::Selection picked{0};
    check(edit::splitNotes(split,picked,.375)&&split.notes[0].expression.size()==2&&
          split.notes.back().expression.size()==3&&split.notes.back().expression[0].position==0,
          "Splitting a note carries current MPE values over to the tail and rescales remaining points");
    auto full=t;full.clips[0].notes.assign(16,c.notes[0]);
    check(mpe22::allocate(full).overflow==1,"MPE detects 16 simultaneous notes on a 15-member zone");
    edit::Groove groove;groove.grid=.25;groove.used.set(0);groove.offset[0]=.2;groove.accent[0]=10;
    auto events=c;events.notes[0].start=.25;events.notes[0].velocity=.6f;
    auto count=groove22::apply(events,{0,1},groove,4,1,50,100,true);
    check(count==1&&std::abs(events.notes[0].start-.275)<1.e-6&&std::abs(events.notes[0].length-.975)<1.e-6&&
          events.notes[1]==c.notes[1]&&groove22::cycle(groove,4,1).used.count()==4,
          "Custom Groove applies a rotated cycle to marked cells, keeping the original end and other notes untouched");
}
