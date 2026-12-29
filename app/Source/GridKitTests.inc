// A kit is one instrument even with many visible lanes. Check both on-disk
// media layouts against a moved project, without accessing the user's library.
static bool verifyGridKitProject(const File& parent) {
    const auto root=parent.getChildFile("grid-kit-"+Uuid().toString());
    if(root.createDirectory().failed())return false;
    const ScopeGuard cleanup{[&]{root.deleteRecursively();}};
    const auto sample=root.getChildFile("tap.wav");
    if(!sample.replaceWithText("test sample for file transport"))return false;
    Project p;
    p.gridDivision=5;p.gridBars=8;
    auto& t=p.tracks.emplace_back();
    t.instrument="drumsampler";
    t.grid.expanded=1;t.grid.mode=2;t.grid.pitch=42;t.grid.source="drumsampler";
    t.grid.custom={42,36,37};t.grid.names[42]=String::fromUTF8("닫힌 햇");
    auto& c=t.clips.emplace_back();
    c.length=4;c.notes={{.137,1.125,36,.6f,-.4f,true,55},{.137,.02,42,.7f}};
    auto& pad=t.drumPads[36];
    pad.file=sample.getFullPathName();pad.name="Tap";pad.tune=-4.75f;
    pad.pan=-.37f;pad.choke=7;pad.gainDb=-2.7f;pad.start=.112345f;pad.end=.99f;
    t.drumPads[42]=pad;t.drumPads[42].pan=.8f;
    const auto signature=freezeSignature(p,t);
    t.grid.expanded=0;
    if(signature!=freezeSignature(p,t))return false;
    t.drumPads[42].tune=3;
    if(signature==freezeSignature(p,t))return false;
    const auto encoded=encode(p);
    Project loaded;
    if((int)encoded["version"]!=21||decode(parseJSON(JSON::toString(encoded,true)),loaded).failed()||
       loaded.gridBars!=8||loaded.gridDivision!=5||loaded.tracks.size()!=1||
       loaded.tracks.front().grid!=t.grid||loaded.tracks.front().drumPads!=t.drumPads||
       loaded.tracks.front().clips.front().notes!=c.notes)return false;
    auto bad=encodeDrumPads(t.drumPads);
    bad.getArray()->getReference(1).getDynamicObject()->setProperty("pitch",36);
    DrumPads prior=t.drumPads;
    if(decodeDrumPads(bad,prior)||prior!=t.drumPads)return false;
    bad=encodeDrumPads(t.drumPads);
    bad.getArray()->getReference(0).getDynamicObject()->setProperty("end",0.0);
    if(decodeDrumPads(bad,prior)||prior!=t.drumPads)return false;
    const auto dir=root.getChildFile("Original"),moved=root.getChildFile("Moved");
    if(dir.createDirectory().failed()||writeProject(dir.getChildFile("kit.hwaddoru"),p).failed()||
        !sample.deleteFile()||!dir.moveFileTo(moved)||
        readProject(moved.getChildFile("kit.hwaddoru"),loaded).failed())return false;
    const auto& restored=loaded.tracks.front().drumPads;
    if(restored.size()!=2||restored.at(36).file!=restored.at(42).file||
       !File(restored.at(36).file).isAChildOf(moved)||
       File(restored.at(36).file).loadFileAsString()!="test sample for file transport")return false;
    const auto midi=root.getChildFile("kit.mid");
    Project events;
    if(writeMidi(midi,p).failed()||importMidi(midi,events).failed()||events.tracks.size()!=1||
       events.tracks.front().midiChannel!=10||events.tracks.front().clips.empty()||
       events.tracks.front().clips.front().notes.size()!=1||
       events.tracks.front().clips.front().notes.front().pitch!=42)return false;
    t.midiChannel=3;
    if(writeMidi(midi,p).failed()||importMidi(midi,events).failed()||events.tracks.empty()||
       events.tracks.front().midiChannel!=3)return false;
    Project legacy;
    legacy.tracks.emplace_back().instrument="gm";
    return decode(encode(legacy),loaded).wasOk()&&loaded.gridDivision==3&&loaded.gridBars==1&&
        loaded.tracks.front().grid==StepGridState{}&&loaded.tracks.front().drumPads.empty();
}
