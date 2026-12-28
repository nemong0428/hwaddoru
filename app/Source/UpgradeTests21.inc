// Included by Tests.cpp in hw. File-backed checks only touch temporary files.
namespace {
using CapacityCheck21=std::function<void(bool,const String&)>;

void verifyRouteCapacity21(const File& dir,const CapacityCheck21& check){
    const TemporaryFile project(dir.getChildFile(Uuid().toString()+".hwaddoru"));
    const TemporaryFile smf(dir.getChildFile(Uuid().toString()+".mid"));
    Project p;
    // Simultaneous single-tick probes identify note-bearing MIDI chunks.
    // Every chunk has the same channel, so channel-only matching cannot pass.
    for(int i=0;i<limits21::tracks;++i){
        auto& t=p.tracks.emplace_back();
        t.name="Probe "+String(i+1);t.instrument="gm";t.midiChannel=2;
        t.clips.emplace_back().notes.push_back({0,1./960.,60,1.f/127});
        auto& lane=p.controlTracks.emplace_back();
        lane.name="Lane "+String(i+1);lane.channel=11;lane.targetId=t.id;
        lane.controls={{0,74,i%128}};
    }
    auto routed=[&](const Project& copy){
        if(copy.tracks.size()!=p.tracks.size()||copy.controlTracks.size()!=p.controlTracks.size())return false;
        for(size_t i=0;i<copy.tracks.size();++i){
            const auto& lane=copy.controlTracks[i];
            if(copy.tracks[i].name!=p.tracks[i].name||lane.name!=p.controlTracks[i].name||
               lane.targetId!=copy.tracks[i].id||lane.channel!=11||lane.controls!=p.controlTracks[i].controls)return false;
        }
        return true;
    };
    Project imported;
    MidiImportInfo info;
    check(writeMidi(smf.getFile(),p).wasOk()&&importMidi(smf.getFile(),imported,&info).wasOk()&&
          info.noteCount==512&&routed(imported),"MIDI route markers bind lanes 1 to 512 to their exact tracks on a shared channel");
    Project appended;
    check(appendMidi(appended,p,0).wasOk()&&routed(appended)&&appended.tracks.back().id!=p.tracks.back().id,
          "MIDI append assigns 512 new IDs and resolves every lane");
    Project copy;
    check(writeProjectSnapshot(project.getFile(),p).wasOk()&&readProject(project.getFile(),copy).wasOk()&&
          routed(copy)&&copy.controlTracks==p.controlTracks,"v19 snapshot preserves 512 tracks and 512 independent control lanes");
    const auto encoded=encode(p);
    check((int)encoded["version"]==19&&encoded["busOutput"].size()==16,"Extended track counts alone select the wide project format");
    Project excess;
    excess.tracks.emplace_back();
    bool rejected=appendMidi(appended,excess,0).failed();
    excess.tracks.clear();excess.controlTracks.emplace_back();
    rejected&=appendMidi(appended,excess,0).failed();
    p.tracks.emplace_back();
    rejected&=writeProjectSnapshot(project.getFile(),p).failed()&&decode(encode(p),copy).failed();
    p.tracks.pop_back();p.controlTracks.emplace_back();
    rejected&=writeProjectSnapshot(project.getFile(),p).failed()&&decode(encode(p),copy).failed();
    p.controlTracks.pop_back();
    check(rejected&&routed(appended)&&readProject(project.getFile(),copy).wasOk()&&routed(copy),
          "A 513th track or lane cannot replace the last valid project or partially append");
}

void verifyEventCapacity21(const File& dir,const CapacityCheck21& check){
    const TemporaryFile smf(dir.getChildFile(Uuid().toString()+".mid"));
    Project incoming;
    auto& events=incoming.controlTracks.emplace_back().controls;
    events.resize(limits21::legacyEvents+1);
    for(size_t i=0;i<events.size();++i)events[i]={i/960.,74,(int)(i%128)};
    Project copy;
    check(writeMidi(smf.getFile(),incoming).wasOk()&&importMidi(smf.getFile(),copy).wasOk()&&
          copy.controlTracks.size()==1&&copy.controlTracks[0].controls==events,
          "MIDI round trip preserves 200001 ordered control events beyond the old limit");
    {
        const auto data=encode(incoming);
        check((int)data["version"]==17&&decode(data,copy).wasOk()&&copy.controlTracks==incoming.controlTracks,
              "Dense MIDI controls alone select v17 and survive project decoding");
    }
    auto dest=emptyProject();
    dest.tracks.front().clips.front().controls.resize(limits21::events-events.size(),{0,74,0});
    check(appendMidi(dest,incoming,1).wasOk()&&dest.controlTracks.size()==1&&dest.controlTracks[0].controls.size()==events.size()&&
          dest.controlTracks[0].controls.back().beat==events.back().beat+1,
          "Clip and independent controls share a 1000000-event budget, inclusive");
    events.resize(1);
    check(appendMidi(dest,incoming,0).failed()&&dest.controlTracks.size()==1,
          "Control event 1000001 is refused before appending a partial lane");
}

void verifyNoteCapacity21(const File& dir,const CapacityCheck21& check){
    const TemporaryFile smf(dir.getChildFile(Uuid().toString()+".mid"));
    // A single repeated on/off pair at the same tick measures event count
    // only. Never play this stress fixture or load it into an instrument.
    auto incoming=emptyProject();
    auto& probes=incoming.tracks[0].clips[0].notes;
    probes.resize(limits21::legacyEvents+1,{0,.01,60,1.f/127});
    Project copy;MidiImportInfo info;
    check(writeMidi(smf.getFile(),incoming).wasOk()&&importMidi(smf.getFile(),copy,&info).wasOk()&&
          info.noteCount==(int)probes.size()&&copy.tracks.size()==1&&copy.tracks[0].clips.size()==1&&
          copy.tracks[0].clips[0].notes.size()==probes.size(),
          "MIDI import preserves all 200001 key probes beyond the old note limit");
    auto dest=emptyProject();
    dest.tracks.front().clips.front().notes.resize(limits21::events-probes.size(),{0,.01,60,1.f/127});
    const auto size=dest.tracks.size();
    check(appendMidi(dest,incoming,0).wasOk()&&dest.tracks.size()==size+1,
          "MIDI append permits exactly 1000000 notes across multiple tracks");
    probes.resize(1);
    check(appendMidi(dest,incoming,0).failed()&&dest.tracks.size()==size+1,
          "Note 1000001 cannot partially append a track");
}

void verifyFxCapacity21(const CapacityCheck21& check){
    auto p=emptyProject();
    auto bind=[](Track& track){
        track.inserts.emplace_back().xml="fx";
        const auto& slot=track.inserts.front().uid;
        for(int i=0;i<2;++i){
            track.fxBindings.push_back({slot,"p"+String(i),"Param",i,.5f});
            track.automationClips.push_back({automation::count+i,0,1,false,{{0,.25f},{1,.75f}}});
        }
    };
    auto& track=p.tracks.front();bind(track);bind(p.master);
    auto matches=[&](const var& data,int version,int offset){
        const auto& lanes=data["tracks"][0]["automation"];
        const auto& master=data["masterAutomation"]["automation"];
        Project copy;
        return (int)data["version"]==version&&lanes.size()==2&&master.size()==2&&
               (int)lanes[0]["target"]==offset&&(int)lanes[1]["target"]==offset+1&&
               (int)master[0]["target"]==offset&&(int)master[1]["target"]==offset+1&&
               decode(JSON::parse(JSON::toString(data,true)),copy).wasOk()&&copy.tracks.size()==1&&
               copy.tracks.front().fxBindings==track.fxBindings&&copy.master.fxBindings==p.master.fxBindings&&
               copy.master.automationClips==p.master.automationClips&&copy.tracks.front().automationClips==track.automationClips;
    };
    auto legacy=encode(p);
    check(matches(legacy,14,20),"v14 track and Master insert destinations retain original indices 20 and 21");
    legacy.getDynamicObject()->setProperty("version",13);
    for(auto lanes:{legacy["tracks"][0]["automation"],legacy["masterAutomation"]["automation"]})
        for(int i=0;i<2;++i)lanes[i].getDynamicObject()->setProperty("target",13+i);
    check(matches(legacy,13,13),"v13 track and Master insert indices 13 and 14 migrate to their exact destination");
    p.markers.push_back({0,"Marker",2});
    check(matches(encode(p),15,20),"v15 insert mapping survives a coloured marker");
    p.controlTracks.emplace_back().targetId=track.id;
    check(matches(encode(p),16,20),"v16 insert mapping survives an independent control lane");
    track.folder="Live/Keys";
    check(matches(encode(p),17,24),"v17 track and Master inserts begin at 24 after Bus H");
    p.busCount=limits21::buses;
    check(matches(encode(p),18,32),"v18 track and Master inserts begin at 32 after Bus P");
    p.busCount=limits21::v17Buses;
    p.controlTracks.clear();
    track.automationClips.insert(track.automationClips.begin(),{automation::busH,0,1,false,{{0,0},{1,1}}});
    track.folder.clear();
    Project copy;
    const auto data=encode(p);
    check((int)data["version"]==17&&decode(data,copy).wasOk()&&copy.tracks.size()==1&&
          copy.tracks.front().automationClips==track.automationClips&&copy.master.automationClips==p.master.automationClips,
          "Bus H automation alone selects v17 and stays separate from track and Master FX");
}

void verifyAudioCapacity21(const File& dir,const CapacityCheck21& check){
    // Model a large, silent decoded file. The stream needs only its first
    // page, no multi-gigabyte allocation or recording device.
    struct SilentReader final : AudioFormatReader {
        explicit SilentReader(int64 frames):AudioFormatReader(nullptr,"PCM test"){
            numChannels=2;bitsPerSample=32;sampleRate=48000;lengthInSamples=frames;
        }
        bool readSamples(int* const* dst,int channels,int start,int64,int samples) override{
            for(int ch=0;ch<channels;++ch)if(dst[ch])std::fill_n(dst[ch]+start,samples,0);
            return true;
        }
    };
    constexpr int64 frames=4LL*1024*1024*1024/8;
    const auto file=dir.getChildFile(Uuid().toString()+".wav");
    AudioAsset stream,over;
    check(stream.load(file,std::make_unique<SilentReader>(frames),true).wasOk()&&stream.stream&&
          stream.frames()==frames&&stream.bytes()==4LL*1024*1024*1024&&stream.duration()==frames/48000.&&
          !stream.samples.getNumSamples(),"4 GiB stereo PCM opens as a page-backed stream with exact frame count and duration");
    check(over.load(file,std::make_unique<SilentReader>(frames+1),true).failed()&&!over.stream&&!over.samples.getNumSamples(),
          "One stereo frame over 4 GiB is rejected before allocating audio");
    Project p,copy;p.bpm=120;
    auto& t=p.tracks.emplace_back();t.instrument="audio";
    auto& part=t.audioClips.emplace_back();part.file=file.getFullPathName();
    part.start=4;part.sourceOffset=1200;part.duration=9600;
    check(decode(encode(p),copy).wasOk()&&copy.tracks.size()==1&&copy.tracks[0].audioClips.size()==1&&
          copy.tracks[0].audioClips[0].sourceOffset==1200&&copy.audioLength(copy.tracks[0].audioClips[0])==19200&&
          copy.endBeat()==19204,"Long audio edits preserve a 20-minute crop offset and 160-minute timeline duration");
}

void verifyUpgrade21(const File& dir,const CapacityCheck21& check){
    verifyRouteCapacity21(dir,check);
    verifyEventCapacity21(dir,check);
    verifyNoteCapacity21(dir,check);
    verifyFxCapacity21(check);
    verifyAudioCapacity21(dir,check);
}
}
