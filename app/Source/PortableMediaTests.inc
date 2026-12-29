// Exercise only model-level file transfer. Opaque SF2 and Freeze fixtures
// deliberately test path/byte retention independently of a sample loader.
{
    extern bool verifyEmbeddedProject(const File&,Project);
    check(verifyEmbeddedProject(dir,audioProject),
          "Single-file project moves without media, deduplicates clips, survives edits and rejects corrupt embedded data");
}
{
    const auto sandbox=dir.getChildFile("transfer-"+Uuid().toString().substring(0,8));
    const auto first=sandbox.getChildFile("A");
    const auto second=sandbox.getChildFile(String::fromUTF8("다른 폴더"));
    const String title=String::fromUTF8("교환 작업");
    const auto projectFileName=title+".hwaddoru";
    const auto bank=sandbox.getChildFile(String::fromUTF8("외부.sf2"));
    const auto rendered=sandbox.getChildFile(String::fromUTF8("고정.wav"));
    const auto duplicate=sandbox.getChildFile("old.media/1111111111111111-2222222222222222-take.wav");
    const auto other=sandbox.getChildFile("other.media/1111111111111111-take.wav");
    String originalName=String::fromUTF8("한글 ");
   #if JUCE_MAC
    originalName+="?*:|<>\\";
   #endif
    originalName+=String::repeatedString("abc",21)+".wav";
    const auto original=sandbox.getChildFile(originalName);
    auto source=audioProject;
    auto& track=source.tracks.front();
    track.instrument="gm";
    track.pluginXml=bank.getFullPathName();
    track.frozenFile=rendered.getFullPathName();
    track.audioClips.clear();
    for(auto file:{original,original,duplicate,other}){
        auto part=ac;part.file=file.getFullPathName();track.audioClips.push_back(part);
    }
    track.freezeStamp=freezeSignature(source,track);
    auto prepare=[&]{
        return first.createDirectory().wasOk() && duplicate.getParentDirectory().createDirectory().wasOk()
            && other.getParentDirectory().createDirectory().wasOk() && fixture.copyFileTo(original)
            && bank.replaceWithText("bank") && rendered.replaceWithText("cache")
            && duplicate.replaceWithText("one") && other.replaceWithText("two")
            && writeProject(first.getChildFile(projectFileName),source).wasOk();
    };
    auto relativePaths=[](const Project& value){
        StringArray result;
        if(value.tracks.size()!=1||value.tracks.front().audioClips.size()!=4)return result;
        const auto& t=value.tracks.front();
        for(auto& part:t.audioClips)result.add(part.file);
        result.add(t.frozenFile);result.add(t.pluginXml);
        return result;
    };
    auto verifyFiles=[&](const Project& value,const File& parent){
        auto paths=relativePaths(value);
        if(paths.size()!=6)return false;
        for(auto& path:paths)if(!File(path).existsAsFile()||!File(path).isAChildOf(parent.getChildFile(title+".media")))return false;
        return paths[0]==paths[1] && File(paths[0]).hasIdenticalContentTo(original)
            && paths[2]!=paths[3] && File(paths[2]).loadFileAsString()=="one" && File(paths[3]).loadFileAsString()=="two"
            && File(paths[4]).loadFileAsString()=="cache" && File(paths[5]).loadFileAsString()=="bank"
            && value.tracks.front().freezeStamp==freezeSignature(value,value.tracks.front());
    };
    Project serialized,transferred;
    const auto newFile=second.getChildFile(projectFileName);
    auto bounded=[&]{
        if(!prepare()||decode(JSON::parse(first.getChildFile(projectFileName)),serialized).failed())return false;
        auto paths=relativePaths(serialized);
        if(paths.size()!=6 || !paths[0].endsWith(".wav") || !paths[5].endsWith(".sf2"))return false;
        for(auto& path:paths){
            if(!path.startsWith(title+".media/")||path.containsAnyOf("<>:\"\\|?*")||
               path.fromFirstOccurrenceOf("/",false,false).length()>77)return false;
        }
        return !paths[2].contains("2222222222222222-") &&
               first.getChildFile(title+".media").getNumberOfChildFiles(File::findFiles)==5;
    };
    const bool sized=bounded();
    check(sized,"Portable media uses bounded relative names and one file per shared source, preserving extensions");
    const bool moved=sized&&first.moveFileTo(second)&&readProject(newFile,transferred).wasOk()&&verifyFiles(transferred,second);
    check(moved,"Moving a Korean project resolves audio, Freeze and external SF2, including colliding legacy IDs");
    auto windowsStyle=[&]{
        auto t=serialized;
        auto& value=t.tracks.front();
        for(auto& part:value.audioClips)part.file=part.file.replaceCharacter('/','\\');
        value.pluginXml=value.pluginXml.replaceCharacter('/','\\');
        value.frozenFile=value.frozenFile.replaceCharacter('/','\\');
        return writeProjectSnapshot(newFile,t).wasOk()&&readProject(newFile,transferred).wasOk()
            &&verifyFiles(transferred,second);
    };
    const bool legacy=moved&&windowsStyle();
    check(legacy,"Windows-style relative media separators resolve on this host");
    auto repeat=[&]{
        for(int n=0;n<10;++n){
            const auto next=sandbox.getChildFile("B"+String(n));
            const auto target=next.getChildFile(projectFileName);
            Project encoded;
            if(next.createDirectory().failed() || writeProject(target,transferred).failed()
               || readProject(target,transferred).failed() || !verifyFiles(transferred,next)
               || writeProject(target,transferred).failed() || decode(JSON::parse(target),encoded).failed()
               || relativePaths(encoded)!=relativePaths(serialized)
               || next.getChildFile(title+".media").getNumberOfChildFiles(File::findFiles)!=5)return false;
        }
        return true;
    };
    check(legacy&&repeat(),"Ten Save As transfers and in-place saves retain relative media names, bytes and Freeze signatures");
    const auto before=newFile.loadFileAsString();
    source.tracks.front().pluginXml=sandbox.getChildFile("unavailable.sf2").getFullPathName();
    // Losing one file must not keep the rest of the work from being saved.
    source.title="Edited after the loss";
    Project partly;
    check(moved&&writeProject(newFile,source).wasOk()&&newFile.loadFileAsString()!=before&&readProject(newFile,partly).wasOk()&&
          partly.title==source.title&&partly.tracks.front().pluginXml==source.tracks.front().pluginXml,
          "A project with an unavailable SF2 saves and keeps its reference");
    const auto lostMedia=File(partly.tracks.front().audioClips.empty()?String():partly.tracks.front().audioClips[0].file);
    const auto away=sandbox.getChildFile("elsewhere.hwaddoru");
    Project later;
    check(lostMedia.existsAsFile()&&lostMedia.deleteFile()&&writeProject(newFile,partly).wasOk()&&
          !newFile.loadFileAsString().contains(lostMedia.getParentDirectory().getFullPathName())&&
          readProject(newFile,later).wasOk()&&later.tracks.front().audioClips[0].file==lostMedia.getFullPathName()&&
          writeProject(away,later).wasOk()&&readProject(away,later).wasOk()&&
          later.tracks.front().audioClips[0].file==lostMedia.getFullPathName(),
          "Lost media stays relative beside its project and absolute after Save As");
   #if JUCE_WINDOWS
    const String foreign="/Volumes/USB/kick.wav";
   #else
    const String foreign="D:/Samples/kick.wav";
   #endif
    later.tracks.front().audioClips[0].file=foreign;
    check(writeProject(away,later).wasOk()&&readProject(away,later).wasOk()&&writeProject(away,later).wasOk()&&
          readProject(away,later).wasOk()&&later.tracks.front().audioClips[0].file==foreign&&
          File(foreign).getFileName()=="kick.wav",
          "A path from the other OS survives saving here");
    sandbox.deleteRecursively();
}
