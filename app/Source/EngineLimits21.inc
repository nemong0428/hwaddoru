// Included in namespace hw by Tests.cpp. Use the suite's constant-value
// audio fixture so the test can run without a driver, sample pack or plug-in.
namespace {
void verifyEngineLimits21(const File& fixture,const CapacityCheck21& check){
    constexpr int lastTrack=limits21::tracks-1,lastBus=limits21::buses-1;
    constexpr int rate=48000,capacity=512;
    auto engine=std::make_unique<AudioEngine>();
    engine->prepare(rate,capacity);
    Project session;
    session.busCount=limits21::buses;session.loop=session.protectOutput=session.metronome=false;
    session.bpm=120;session.panLaw=0;
    session.tracks.resize(limits21::tracks);
    for(auto& track:session.tracks){
        track.instrument="audio";track.space=0;track.gain=1;
    }
    auto& tail=session.tracks.back();
    auto& clip=tail.audioClips.emplace_back();
    clip.file=fixture.getFullPathName();clip.duration=2;clip.fadeIn=clip.fadeOut=0;
    tail.gain=.5f;tail.bus=lastBus+1;
    session.busLevels.back()=.5f;
    auto now=[](){return Time::getMillisecondCounterHiRes();};
    auto start=now();
    auto error=engine->setProject(session,true);
    const double loadTime=now()-start;
    check(error.isEmpty(),"Engine opens 512 audio tracks with the only source on track 512");
    if(error.isNotEmpty())return;

    auto close=[](float a,float b){return std::abs(a-b)<.00005f;};
    AudioBuffer<float> buffer(2,capacity+16);
    engine->seek(.5);engine->setPlaying(true);
    engine->process(buffer,0,capacity);
    check(close(engine->trackLevel(lastTrack),.1f)&&close(engine->busLevel(lastBus),.05f)&&
          close(buffer.getSample(0,320),.05f)&&close(buffer.getSample(1,320),.05f),
          "Track 512 and Bus P meters and stereo output follow their independent faders");
    bool quiet=engine->trackLevel(-1)==0&&engine->busLevel(-1)==0&&engine->trackLevel(lastTrack+1)==0&&
               engine->busLevel(lastBus+1)==0&&engine->gainReduction(lastTrack+1)==0;
    for(int i=0;i<lastTrack;++i)quiet&=engine->trackLevel(i)==0;
    for(int i=0;i<lastBus;++i)quiet&=engine->busLevel(i)==0;
    check(quiet,"All 255 empty tracks, fifteen unused buses and out-of-range meter reads stay silent");

    constexpr int blocks[]{31,127,256,511,512};
    bool stable=true;
    auto initial=engine->position();
    int frames=0;
    start=now();
    for(int i=0;i<120;++i){
        const int size=blocks[i%std::size(blocks)];
        buffer.setSample(0,7,-.42f);buffer.setSample(1,8+size,.47f);
        engine->process(buffer,8,size);
        stable&=buffer.getSample(0,7)==-.42f&&buffer.getSample(1,8+size)==.47f;
        for(int ch=0;ch<2;++ch)for(int j=0;j<size;++j)stable&=close(buffer.getSample(ch,8+j),.05f);
        frames+=size;
    }
    const double time=now()-start;
    const auto expected=initial+frames*session.bpm/(60.*rate);
    check(stable&&std::abs(engine->position()-expected)<.00001&&engine->dropouts.load()==0&&
          engine->runtimeError().isEmpty(),"512-track callback stress preserves buffer boundaries, signal and timeline for 120 variable-size blocks");
    // A report, not a hardware speed gate. Cross-build runners and real-time
    // devices have different schedules and this test runs without a driver.
    std::cout<<"512-track audio probe: load "<<loadTime<<" ms, "
             <<frames<<" frames in "<<time<<" ms ("<<time*rate/(10.*frames)<<"% of audio duration)"<<std::endl;

    auto read=[&](int output){
        engine->updateMixer(session);engine->setStemOutput(output);
        engine->seek(.5);engine->resetMeters();engine->process(buffer,0,capacity);
        return buffer.getSample(0,capacity-1);
    };
    check(close(read(lastBus+1),.05f)&&close(read(0),0.f)&&close(read(lastBus+2),0.f),
          "Bus P stem is independent from Direct and Reverb at maximum track count");
    session.busMute.back()=true;
    check(close(read(-1),0.f)&&engine->busLevel(lastBus)==0&&close(engine->trackLevel(lastTrack),.1f),
          "Muting Bus P clears its output while retaining the source meter on track 512");
    session.busMute.back()=false;session.busSolo.back()=true;
    tail.sendsOnly=true;tail.bus=0;tail.busSends.back()=.25f;tail.sendPre.back()=true;
    check(close(read(-1),.025f)&&close(engine->busLevel(lastBus),.025f),
          "Track 512 supports isolated Pre sends through soloed Bus P");
    session.busOutput.back()=1;
    check(close(read(lastBus+1),0.f)&&close(read(1),.025f),
          "The final Bus A stem receives a soloed Bus P exactly once");
    engine->setPlaying(false);
    engine->resetMeters();
    check(engine->busLevel(0)==0&&engine->busLevel(lastBus)==0&&engine->trackLevel(lastTrack)==0,
          "Reset clears the last bus and track meters");
}
}
