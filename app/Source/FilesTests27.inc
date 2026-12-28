{
    // Only use files under the isolated, unique QA directory.
    const auto folder27=dir.getChildFile("commit-"+Uuid().toString());
    const auto file27=folder27.getChildFile(String::fromUTF8("./~한글 작업.hwaddoru"));
    const auto media27=folder27.getChildFile(String::fromUTF8("./~한글 작업.media"));
    const auto raw27=folder27.getChildFile(String::fromUTF8("원본 fixture.wav"));
    Project example27,loaded27;
    auto& track27=example27.tracks.emplace_back();
    track27.instrument="audio";track27.name=String::fromUTF8("녹음 트랙");
    auto& clip27=track27.audioClips.emplace_back();clip27.duration=1.;clip27.file=raw27.getFullPathName();
    example27.title=String::fromUTF8("파일 보존");
    const bool initial27=folder27.createDirectory().wasOk()&&raw27.replaceWithText("opaque QA fixture")&&
        writeVerifiedProject27(file27,example27,loaded27).wasOk()&&loaded27.tracks.size()==1&&
        loaded27.tracks[0].audioClips.size()==1&&File(loaded27.tracks[0].audioClips[0].file).getParentDirectory()==media27&&
        File(loaded27.tracks[0].audioClips[0].file).hasIdenticalContentTo(raw27)&&readProject(file27,loaded27).wasOk();
    check(initial27,"Read-back before publish resolves Korean and tilde-prefixed media beside the final project");
    const auto before27=file27.loadFileAsString();
    auto rejected27=[&](const Project& bad){
        Project untouched;untouched.title="unchanged";
        return writeVerifiedProject27(file27,bad,untouched).failed()&&untouched.title=="unchanged"&&
            file27.loadFileAsString()==before27&&writeProjectSnapshot(file27,bad).failed()&&file27.loadFileAsString()==before27;
    };
    auto bad27=example27;
    bad27.tracks[0].inserts={{"a",{}},{"b",{}}};
    bad27.tracks[0].inserts[1].uid=bad27.tracks[0].inserts[0].uid;
    check(initial27&&rejected27(bad27),"Duplicate Insert IDs cannot overwrite manual or automatic saves");
    bad27=example27;
    bad27.tracks[0].instrument="unknown-voice";
    check(rejected27(bad27),"Reader rejection of an unsupported voice leaves the last verified project untouched");
    bad27=example27;
    bad27.tracks.push_back(track27);
    check(rejected27(bad27),"A duplicate track ID cannot silently replace a valid document with remapped routes");
    bad27=example27;
    bad27.tracks[0].sidechainId="missing-track";
    check(rejected27(bad27),"A stale Sidechain preventing a lossless round trip is caught before replacement");
    bad27=example27;
    bad27.tracks[0].clips.emplace_back().controls.push_back({0.,259,127});
    check(rejected27(bad27),"Invalid controller numbers cannot replace a valid recovery snapshot");
    bad27=example27;
    bad27.tracks[0].gain=std::numeric_limits<float>::quiet_NaN();
    check(rejected27(bad27)&&folder27.getNumberOfChildFiles(File::findFiles,"*.tmp")==0,
        "Non-finite mixer gain is rejected and manual drafts are retired");
    auto xml27=example27;
    auto& synth27=xml27.tracks.emplace_back();synth27.instrument="vst3";
    synth27.pluginXml="<PLUGIN name=\"test\" path=\""+String::repeatedString("x",4410)+"\"/>";
    check(writeVerifiedProject27(file27,xml27,loaded27).wasOk()&&loaded27.tracks.size()==2&&
        loaded27.tracks.back().pluginXml==synth27.pluginXml&&readProject(file27,loaded27).wasOk()&&
        loaded27.tracks.back().pluginXml==synth27.pluginXml,
        "VST3 descriptors longer than a display label survive Save As and subsequent load");
    auto corrupt27=encode(example27);
    corrupt27["tracks"][0].getDynamicObject()->setProperty("audioClips","broken");
    loaded27.title="unchanged";
    check(decode(corrupt27,loaded27).failed()&&loaded27.title=="unchanged",
        "A malformed audio clip list cannot load as an empty track");
    check(legalTitle("COM1.title")=="_COM1.title"&&legalTitle("CONOUT$")=="_CONOUT$"&&
        legalTitle("~test")=="_~test"&&legalTitle(String::fromUTF8("LPT²")).startsWithChar('_'),
        "New default project filenames avoid Windows device aliases and home expansion");
   #if JUCE_MAC
    const auto link27=folder27.getChildFile("linked.hwaddoru");
    const auto shadow27=folder27.getChildFile("linked.media");
    const auto outside27=folder27.getChildFile("unrelated");
    const auto original27=file27.loadFileAsString();
    check(file27.createSymbolicLink(link27,false)&&writeProjectSnapshot(link27,example27).failed()&&
        link27.isSymbolicLink()&&file27.loadFileAsString()==original27,
        "A project symlink cannot redirect a save into a different document");
    check(outside27.createDirectory().wasOk()&&outside27.createSymbolicLink(shadow27,false)&&
        writeProject(folder27.getChildFile("linked.hwt"),example27).failed()&&
        outside27.getNumberOfChildFiles(File::findFiles)==0,
        "A linked media directory cannot receive a project asset");
   #endif
    folder27.deleteRecursively(false);
}
{
    // Non-musical protocol fixtures in a dedicated folder.
    const File scratch=dir.getChildFile("retention-"+Uuid().toString());
    const File midi=scratch.getChildFile("one-tick.mid"),doc=scratch.getChildFile("retention.hwaddoru");
    const auto one=1.0/960.0;
    Project source,copy;
    auto& row=source.tracks.emplace_back();row.instrument="gm";row.midiChannel=1;
    auto& part=row.clips.emplace_back();part.length=4.;part.notes.push_back({4.-one,one,60,.5f});
    auto intact=[&]{
        if(copy.tracks.size()!=1||copy.tracks[0].clips.size()!=1||copy.tracks[0].clips[0].notes.size()!=1)return false;
        const auto& n=copy.tracks[0].clips[0].notes[0];
        return std::abs(n.start-(4.-one))<1.e-9&&std::abs(n.length-one)<1.e-9;
    };
    check(scratch.createDirectory().wasOk()&&writeProject(doc,source).wasOk()&&readProject(doc,copy).wasOk()&&intact(),
          "A one-tick event at the right edge retains both edges through Save and Open");
    check(writeMidi(midi,source).wasOk()&&importMidi(midi,copy).wasOk()&&intact()&&
          writeMidi(midi,copy).wasOk()&&importMidi(midi,copy).wasOk()&&intact(),
          "Two successive 960 PPQ MIDI round trips preserve the one-tick gate");
    auto edge=source;
    edge.tracks[0].clips.front().length=65536.;
    edge.tracks[0].clips.front().controls={{65536.-one*.25,7,98}};
    check(writeMidi(midi,edge).wasOk()&&importMidi(midi,copy).wasOk()&&copy.tracks.size()==1&&
          !copy.tracks[0].clips.front().controls.empty()&&copy.tracks[0].clips.front().controls.back().value==98,
          "Rounding the final embedded controller cannot produce an unreadable MIDI");
    auto invalid=encode(edge);
    invalid["tracks"][0]["clips"][0]["controls"][0].getDynamicObject()->setProperty("cc","corrupt");
    copy.title="keep";
    check(decode(invalid,copy).failed()&&copy.title=="keep","Malformed embedded CC does not silently become Bank Select");
    auto broken=encode(source);
    broken.getDynamicObject()->setProperty("tempos","corrupt");
    copy.title="keep";
    check(decode(broken,copy).failed()&&copy.title=="keep","Malformed BPM lane cannot replace a loaded session");
   #if JUCE_MAC
    const auto alias=scratch.getChildFile("alias.mid");
    check(midi.createSymbolicLink(alias,false)&&writeMidi(alias,source).failed()&&alias.isSymbolicLink(),
          "MIDI export does not replace a linked target");
   #endif
    scratch.deleteRecursively(false);
}
