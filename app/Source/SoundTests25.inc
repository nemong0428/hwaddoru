{
    bool good=true;
    for(float power:{.25f,.65f,1.f,2.f,4.f}){
        int prev=0;
        for(int v=1;v<=127;++v){
            int mapped=sound25::velocity(v,power);
            good&=mapped>=prev&&mapped>0&&mapped<=127&&(power!=1.f||mapped==v);
            prev=mapped;
        }
        good&=prev==127;
    }
    check(good&&sound25::velocity(0,.25f)==0&&sound25::velocity(64,2)==32,
        "Velocity transfer is monotonic and preserves the MIDI off, minimum and maximum limits");
    MidiBuffer events;
    events.addEvent(MidiMessage::noteOn(16,60,(uint8)64),9);
    events.addEvent(MidiMessage::noteOn(1,21,(uint8)64),10);
    events.addEvent(MidiMessage::noteOn(1,60,(uint8)0),11);
    events.addEvent(MidiMessage::noteOff(1,60,(uint8)74),12);
    events.addEvent(MidiMessage::controllerEvent(1,7,85),13);
    const uint8 tag[]{0xf0,0x7d,'L','V',60,64,0xf7};
    events.addEvent(tag,7,14);
    std::bitset<128> keys;keys.set(21);
    sound25::shape(events,2.f,keys);
    constexpr int values[]{32,64,0,74,85,32};
    int i=0;good=true;
    for(auto event:events){
        good&=event.samplePosition==9+i&&i<6&&event.data[i==5?5:2]==values[i];++i;
    }
    check(good&&i==6,"Velocity processing preserves MPE headers, switches, note-off velocity, CC and Layer tags");
    Project state;state.tracks.resize(1);state.rebuildTimeline();
    const auto signature=freezeSignature(state,state.tracks.front());
    Project decoded;
    good=decode(encode(state),decoded).wasOk()&&decoded.tracks.size()==1&&decoded.tracks[0].velocityCurve25==1.f;
    state.tracks[0].velocityCurve25=.73f;
    const auto stored=encode(state);
    check(good&&(int)stored["version"]==20&&signature!=freezeSignature(state,state.tracks.front())&&
        decode(JSON::parse(JSON::toString(stored)),decoded).wasOk()&&
        std::abs(decoded.tracks.front().velocityCurve25-.73f)<.00001f,
        "Legacy linear default, non-linear velocity project roundtrip and freeze invalidation");
    good=true;
    for(int sr:{44100,48000,96000}){
        delay::StereoDelay echo;Track track;track.delayMix=1;track.delayFeedback=0;
        echo.configure(track,sr,false);echo.begin(.0625,120.);
        auto sample=[&](float v){auto r=v;echo.process(v,r,track.delayMix);return v;};
        for(int n=0;n<sr/20;++n)sample(.125f);
        track.delayMix=0;echo.configure(track,sr,false);
        good&=echo.fadingOut25()&&sample(.125f)>.245f;
        for(int n=0;n<sr/100;++n)sample(.125f);
        good&=!echo.fadingOut25()&&sample(.125f)==.125f;
        track.delayMix=1;echo.configure(track,sr,false);echo.begin(.0625,120.);
        for(int n=0;n<sr/20;++n)good&=sample(0)==0;
    }
    check(good,"Live Delay Mix deactivation fades without a stale repeat at all device rates");
    check(sampleGain25("salamander","SalamanderGrandPianoV3.sfz")<.7f&&sampleGain25("vsco2","ViolinEnsSusVib.sfz")>.7f&&
          sampleGain25("unknown","custom")==.7f,"Measured factory levels and unchanged fallback for custom patches");
}
