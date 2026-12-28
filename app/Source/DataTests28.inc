{
    // Links that the file format drops must also leave the live project, or every save is refused.
    const File scratch=dir.getChildFile("links-"+Uuid().toString());
    const File file=scratch.getChildFile("links.hwaddoru");
    scratch.createDirectory();
    Project base;base.tracks.resize(3);
    for(auto& t:base.tracks)t.instrument="gm";
    auto& lane=base.controlTracks.emplace_back();
    lane.targetId=base.tracks[1].id;lane.controls={{0,64,127},{1,64,0}};
    auto repaired=[&](auto edit,int lost){
        auto p=base;edit(p);
        const auto links=p.validateSidechains();
        return links==lost&&p.controlTracks[0].targetId.isEmpty()==(lost>0)&&
               p.controlTracks[0].controls==lane.controls&&writeProjectSnapshot(file,p).wasOk();
    };
    check(repaired([](Project&){},0)&&repaired([](Project& p){p.tracks[1].reference=true;},1),
          "Marking a track as Reference disconnects its MIDI control lane and the project still saves");
    check(repaired([](Project& p){p.tracks[1].instrument="audio";},1)&&
          repaired([](Project& p){p.tracks.erase(p.tracks.begin()+1);},1),
          "A MIDI control lane without a playable target is disconnected and keeps its events");
    auto returns=base;
    returns.tracks[0].instrument="vst3";returns.tracks[2].instrument="audio";
    returns.tracks[2].outputSourceId=returns.tracks[0].id;returns.tracks[2].outputPair=1;
    auto parent=returns,receiver=returns;
    parent.tracks[0].instrument="sana";receiver.tracks[2].instrument="vst3";
    check(returns.validateSidechains()==0&&parent.validateSidechains()==1&&receiver.validateSidechains()==1&&
          writeProjectSnapshot(file,returns).wasOk()&&writeProjectSnapshot(file,parent).wasOk()&&
          writeProjectSnapshot(file,receiver).wasOk(),
          "Changing the instrument on either end of a multi-output link leaves a project that saves");
    scratch.deleteRecursively(false);
}
{
    // A part that ends with the pedal down is released there in playback, so the file must do it too.
    const File midi=dir.getChildFile("pedal-"+Uuid().toString()+".mid");
    using Presses=std::vector<std::pair<int,int>>;
    auto exported=[&](const Project& p){
        Presses out;MidiFile raw;
        if(writeMidi(midi,p).failed())return out;
        auto in=midi.createInputStream();
        if(!in||!raw.readFrom(*in,false)||raw.getNumTracks()<2)return out;
        for(auto* e:*raw.getTrack(1))
            if(e->message.isController()&&e->message.getControllerNumber()==64)
                out.push_back({(int)e->message.getTimeStamp(),e->message.getControllerValue()});
        return out;
    };
    Project p;p.tracks.resize(1);
    auto& t=p.tracks[0];t.instrument="gm";t.midiChannel=1;t.clips.resize(2);
    auto& a=t.clips[0];auto& b=t.clips[1];
    a.length=4;a.notes={{0,1,60}};a.controls={{1,64,127}};
    b.start=8;b.length=4;b.notes={{0,.25,64}};
    check(exported(p)==Presses{{960,127},{3840,0}},"MIDI export lifts a pedal that a part still holds at its end");
    b.start=4;b.controls={{0,64,127},{2,64,0}};
    const Presses joined{{960,127},{3840,0},{3840,127},{5760,0}};
    const bool inOrder=exported(p)==joined;
    std::swap(a,b);
    check(inOrder&&exported(p)==joined,"The release comes before a press of the next part on the same tick, in any part order");
    std::swap(a,b);
    b.start=2;b.controls={{1,64,127}};
    check(exported(p)==Presses{{960,127},{2880,127},{5760,0}},"An overlapping part that took over the pedal keeps it down");
    b.controls.clear();
    auto& hold=p.controlTracks.emplace_back();hold.targetId=t.id;hold.controls={{3,64,127}};
    const bool routed=exported(p)==Presses{{960,127}};
    hold.muted=true;
    const bool own=exported(p)==Presses{{960,127},{3840,0}};
    t.gatePedal=true;
    const bool gated=exported(p)==Presses{{960,127}};
    t.gatePedal=false;a.controls.push_back({2,64,0});
    check(routed&&own&&gated&&exported(p)==Presses{{960,127},{1920,0}},
          "No extra release while a control lane holds the pedal, in gate pedal mode or after a written release");
    midi.deleteFile();
}
{
    check(verifyPluginSources28(), "Projects resolve plug-ins using local copies");
    const auto brackets = [](int n){return String::repeatedString("[",n)+String::repeatedString("]",n);};
    var v;
    check(parseJSON(brackets(64),v).wasOk() && parseJSON(brackets(65),v).failed()
          && parseJSON("[\""+String::repeatedString("[",100)+"\"]").size()==1,
          "Project nesting is bounded and quoted brackets are ignored");
}
