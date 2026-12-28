// Pressing play right after a project opens must not play notes whose samples are
// still on the disk. The song waits for them briefly, then starts without them.
bool verifySampleStart28(){
    for(const bool layered:{false,true}){
        auto e=std::make_unique<AudioEngine>();e->prepare(48000,480);
        Project p;p.bpm=120;p.loop=p.protectOutput=p.metronome=false;p.tracks.resize(1);
        auto& t=p.tracks[0];t.instrument="audio";t.space=0;
        Clip c;c.length=4;c.notes.push_back({0,3,60,.8f});t.clips.push_back(c);
        if(e->setProject(p,true).isNotEmpty())return false;
        std::function<void()> arrive;
        auto& r=*e->runtimes[0];
        auto fresh=[&]{
            auto sampler=makeUnreadSampler(arrive);sampler->prepareToPlay(48000,480);
            if(layered){
                auto stack=std::make_unique<LayerEngine>();
                auto& voice=stack->voices.emplace_back();voice.patch.instrument="vcsl";
                voice.processor=std::move(sampler);stack->justAdded=false;
                e->project.tracks[0].layers={voice.patch};
                stack->prepare(48000,480,false);stack->update(e->project.tracks[0],true);r.stack=std::move(stack);
            }else{r.timing.instrument.observe(nullptr);r.proc=std::move(sampler);r.kind=e->project.tracks[0].instrument="vcsl";r.timing.instrument.observe(r.proc.get());}
        };
        AudioBuffer<float> out(2,480);
        // Returns the first block with sound, or -1.
        auto run=[&](int blocks){int first=-1;for(int i=0;i<blocks;++i){e->process(out,0,480);if(first<0&&out.getMagnitude(0,480)>.0001f)first=i;}return first;};
        fresh();
        e->setPlaying(true);
        if(run(10)>=0||e->position()!=0||e->dropouts!=0)return false;       // 0.1 s: still waiting
        arrive();
        if(run(1)!=0||std::abs(e->position()-.02)>1.e-9||e->dropouts!=0)return false; // from the very first note
        e->setPlaying(false);run(5);e->seek(0);
        e->setPlaying(true);
        if(run(1)!=0)return false;                                          // nothing left to wait for
        e->setPlaying(false);run(5);e->seek(0);
        fresh();e->dropouts=0;e->setPlaying(true);
        if(run(40)>=0||e->position()<=.1||e->dropouts!=1)return false;      // a slow disk does not hold the song
        // A key pressed while the song waits sounds when it starts, not never.
        e->setPlaying(false);run(5);e->seek(3.5);                           // after the note of the song
        fresh();e->liveTarget=0;e->liveCollector.reset(48000);e->setPlaying(true);
        auto key=MidiMessage::noteOn(1,60,.8f);key.setTimeStamp(Time::getMillisecondCounterHiRes()*.001);
        e->liveCollector.addMessageToQueue(key);
        if(run(4)>=0)return false;
        arrive();
        if(run(2)<0)return false;
        e->setPlaying(false);
    }
    return true;
}
