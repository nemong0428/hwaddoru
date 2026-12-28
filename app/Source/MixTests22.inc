{
    Project session;session.tracks.resize(4);
    for(auto& t:session.tracks)t.instrument="audio";
    auto& destination=session.tracks[0];auto& parent=session.tracks[3];
    parent.instrument="vst3";
    PluginDescription desc22;desc22.name="Routing Probe";desc22.pluginFormatName="VST3";desc22.isInstrument=true;
    parent.pluginXml=desc22.createXml()->toString();
    destination.outputSourceId=parent.id;destination.outputPair=2;
    destination.sidechainId=session.tracks[1].id;destination.sidechainExtra={session.tracks[2].id};
    bool all=minimumBusCount22(session)==1;
    while(session.busCount<limits21::buses){if(!changeBusCount22(session,1)){all=false;break;}}
    all&=!changeBusCount22(session,1);
    session.busOutput[0]=16;all&=!changeBusCount22(session,-1);session.busOutput[0]=0;
    destination.busSends.back()=.25f;all&=!changeBusCount22(session,-1);
    destination.busSends.back()=0;destination.sendPre.back()=true;all&=!changeBusCount22(session,-1);
    destination.sendPre.back()=false;
    destination.automationClips={{automation::busP,0,1,true,{{0,0},{1,1}}}};
    all&=!changeBusCount22(session,-1);
    check(all,"Bus bank grows to P and refuses removal of destinations used by links, sends, tap flags or muted automation");
    const auto serialized=encode(session);
    Project loaded;
    check((int)serialized["version"]==18&&serialized["busOutput"].size()==16&&
          decode(JSON::parse(JSON::toString(serialized,true)),loaded).wasOk()&&loaded.busCount==16&&
          loaded.tracks.size()==4&&loaded.tracks.front().sidechainExtra==destination.sidechainExtra&&
          loaded.tracks.front().outputPair==2&&loaded.tracks.front().outputSourceId==parent.id&&
          loaded.tracks.front().automationClips==destination.automationClips,
          "v18 roundtrip preserves upper send lanes, sidechain links and output pair IDs");
    destination.automationClips.clear();
    session.busFx.back()=2;session.busSolo.back()=true;session.busPan.back()=.4f;
    check(changeBusCount22(session,-1)&&!session.busFx.back()&&!session.busSolo.back()&&session.busPan.back()==0&&
          changeBusCount22(session,1)&&session.busLevels.back()==1,"Re-adding a removed bus starts with neutral settings");
    session.tracks.erase(session.tracks.begin()+1);
    session.validateSidechains();
    const bool promoted=session.tracks.front().sidechainId==session.tracks[1].id&&session.tracks.front().sidechainExtra.empty();
    session.tracks.pop_back();session.validateSidechains();
    check(promoted&&!session.tracks[0].outputPair&&session.tracks[0].outputSourceId.isEmpty(),
          "Removing a key promotes the next input and losing an instrument detaches its returns");
    check(verifyRouting22(),"Six-channel source renders once per block and feeds two independent returns, solo and summed Pre/Post sidechains");
}
