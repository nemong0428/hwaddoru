{
    // Drag and hit-test acceleration must retain note order, overlaps, and
    // selection outside the current view. No sound is generated here.
    std::vector<Note> events(16385);
    for(int i=0;i<(int)events.size();++i){
        auto& n=events[(size_t)i];n.start=i*.125;n.pitch=i%128;n.length=.125;
    }
    edit::PianoIndex27 index;
    index.build(events);
    auto q=index.query((int)events.size(),512.,513.,0,127);
    check(q.last-q.first<=128&&q.first<=4095&&q.last>4104,
          "A narrow playhead repaint visits at most two source blocks in a sorted part");
    bool valid=true;
    auto compare=[&](double lo,double hi,int a,int b) {
        const edit::Selection base{-1,1,63,65,195,4096,16384,17000};
        for(auto op:{edit::Marquee::replace,edit::Marquee::add,edit::Marquee::subtract,edit::Marquee::toggle})
            for(auto how:{edit::Inclusion::touch,edit::Inclusion::start,edit::Inclusion::enclosed}){
                const auto plain=edit::selectBox(events,base,op,how,lo,hi,a,b);
                valid&=plain==edit::selectBox(events,base,op,how,lo,hi,a,b,&index);
            }
    };
    compare(8,9,70,60);compare(512,513,0,127);compare(2049,2048,0,0);compare(11000,11002,10,7);
    check(valid,"Indexed marquee matches all box criteria and modifiers including edge pitches");
    events.front().length=550.;
    std::swap(events[63],events[4097]);
    std::swap(events[128],events[12345]);
    index.build(events);valid=true;
    compare(513,512,127,0);compare(8,7.9,62,63);compare(1800,1801,62,126);
    check(valid&&!index.ordered&&edit::selectBox(events,{},edit::Marquee::replace,edit::Inclusion::touch,512,513,0,127,&index).contains(0),
          "Unsorted edits and long notes crossing block boundaries keep original event IDs");
    events.resize(10);index.build(events);
    check(index.blocks.empty()&&index.query(10,1,2).last==10,"A short part drops the previous view index");
}
{
    // Boundary-only event fixtures. One tick at 960 PPQ must survive edits.
    constexpr double tick=1./960.;
    auto near27=[](double a,double b){return std::abs(a-b)<1.e-9;};
    Clip c;c.length=4;
    c.notes={{0,tick,60},{2.-tick,2*tick,60},{4.-tick,tick,60}};
    const auto source=c.notes;
    auto copied=edit::copy(c,{0,1,2});
    Clip target;target.length=c.length;
    check(edit::paste(target,copied,0).size()==3&&target.notes==source,
          "One-tick notes survive clipboard paste through the last tick of a part");
    edit::resize(c,source,{0,1,2},0);
    const bool right=c.notes==source;
    edit::resize(c,source,{0,1,2},0,true);
    check(right&&c.notes==source,"Zero-distance resize preserves short notes on either edge");
    c.notes=source;
    edit::scaleSelection(c,{0,1,2},1,false);
    check(c.notes==source,"A 100 percent duration edit preserves short notes");
    Track t;c.notes=source;
    c.controls={{0,7,20},{4,7,100},{1,64,127},{0,64,0},{2,11,70},{0,11,30}};
    c.linearLanes={7};
    t.clips.push_back(c);
    bool divided=edit::split(t,0,2.)&&t.clips.size()==2;
    check(divided&&t.clips[0].notes.size()==2&&t.clips[1].notes.size()==2&&
          near27(t.clips[0].notes.back().length,tick)&&near27(t.clips[1].notes.front().length,tick)&&
          near27(t.clips[1].notes.back().start,2.-tick),
          "Part split preserves one-tick notes and both halves of a two-tick event");
    auto control=[](const Clip& clip,double at,int key,int expected){
        int count=0;
        for(auto& e:clip.controls)if(e.beat==at&&e.controller==key){if(e.value!=expected)return false;++count;}
        return count==1;
    };
    check(divided&&control(t.clips[0],2,7,60)&&control(t.clips[1],0,7,60)&&
          control(t.clips[1],0,64,127)&&control(t.clips[1],0,11,70),
          "Part split interpolates linear CC and carries only the latest held controls, respecting exact cut points");
    Track invalid;invalid.clips.push_back(c);
    check(!edit::split(invalid,0,std::numeric_limits<double>::quiet_NaN())&&
          invalid.clips.size()==1&&invalid.clips.front()==c,
          "Invalid split positions cannot corrupt a MIDI part");
    Clip expressive;expressive.length=4;expressive.notes={{0,4,60}};
    expressive.notes[0].mpe=2;expressive.notes[0].expression={{16384,74,61},{49152,74,72}};
    expressive.linearLanes={7};expressive.controls={{0,7,20},{4,7,100}};
    check(edit::trimPart(expressive,2,true)&&control(expressive,2,7,60)&&
          expressive.notes.front().expression==std::vector<Expression22>{{32768,74,61}},
          "Trimming a part preserves elapsed MPE time and the active linear ramp at the cut");
    Project p;p.rebuildTimeline();
    c.notes=source;
    edit::Timing settings{edit::TimingTool::legato,100,0,0};settings.option=true;
    edit::shapeTiming(c,{2},settings,{},p);
    check(near27(c.notes.back().length,tick)&&c.notes.back().start+c.notes.back().length<=c.length,
          "Legato at the last tick cannot extend a note outside the part");
}
