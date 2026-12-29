{
    // Identical single-pitch gate probes on independent GM channels. Compare
    // every sample, including block boundaries and the final accumulated mix.
    Project large;large.loop=false;large.protectOutput=false;large.tracks.resize(96);
    for(auto& part:large.tracks){
        part.instrument="gm";part.space=0;part.gain=.002f;
        part.clips.emplace_back().notes.push_back({0,4,60,.2f});
    }
    const auto total=128;
    auto render=[&](bool parallel,AudioBuffer<float>& result){
        auto graph=std::make_unique<AudioEngine>();
        graph->offline=true;graph->parallelSamples22=parallel;
        graph->prepare(48000,512);
        if(graph->setProject(large,true).isNotEmpty())return false;
        graph->seek(0);graph->setPlaying(true);
        auto when=Time::getMillisecondCounterHiRes();double worst=0;
        for(int k=0;k<total;++k){
            const auto t=Time::getMillisecondCounterHiRes();
            graph->process(result,k*512,512);
            worst=jmax(worst,Time::getMillisecondCounterHiRes()-t);
        }
        const auto seconds=Time::getMillisecondCounterHiRes()-when;
        std::cout<<"96 GM tracks "<<(parallel?"parallel":"serial")<<", 128 blocks of 512 samples in "<<seconds<<" ms, peak "<<worst<<" ms"<<std::endl;
        return graph->dropouts==0&&graph->runtimeError().isEmpty()&&
            graph->parallelChannels22==(parallel&&SystemStats::getNumCpus()>1?96:0);
    };
    AudioBuffer<float> first(2,512*total),second(2,512*total);
    bool matched=render(false,first)&&render(true,second);
    for(int i=0;i<2&&matched;++i)for(int j=0;j<first.getNumSamples();++j){
        auto a=first.getSample(i,j),b=second.getSample(i,j);
        if(!std::isfinite(a)||a!=b){matched=false;break;}
    }
    check(matched&&first.getMagnitude(0,512*total)>0,"96 active GM tracks produce bit-identical serial vs parallel output and no callback lock misses");
}

{
    auto e=std::make_unique<AudioEngine>();e->offline=true;e->prepare(48000,512);
    AudioBuffer<float> buf(2,512);
    Project p;p.bpm=120;p.loop=true;p.loopStart=0.;p.loopEnd=1000.25/24000.;
    p.rebuildTimeline();e->setProject(p,true);e->seek(0);e->setPlaying(true);
    double drift=0;
    for(int k=1;k<=320;++k){
        e->process(buf,0,512);
        double delta=std::abs(e->position()*24000.-std::fmod(k*512.,1000.25));
        drift=jmax(drift,jmin(delta,std::abs(1000.25-delta)));
    }
    check(drift<.0001,"Fractional loop boundaries retain sample position across more than 160 wraps");
}

{
    // No ordering assumptions. A call to render must return ownership of every
    // submitted job before reusing this storage in the next channel phase.
    auto queue=std::make_unique<NativePool22>();
    queue->prepare();
    std::array<std::atomic<int>,NativePool22::capacity> seen{};
    const int sizes[]={1,2,3,4,7,15,96,512,NativePool22::capacity};
    bool exact=true;
    if(queue->threads()>0){
        for(int pass=0;pass<900&&exact;++pass){
            int count=sizes[pass%9];
            if(pass%150==0)queue->setTiming((pass/150)%2?1000.*512/44100:0.);
            for(auto& e:seen)e.store(0,std::memory_order_relaxed);
            auto mark=[&](size_t k){
                if(k%63==0)Thread::yield();
                seen[k].fetch_add(1,std::memory_order_relaxed);
            };
            for(int i=0;i<count;i++)exact&=queue->channel(mark,i);
            if(count==NativePool22::capacity)exact&=!queue->channel(mark,0);
            exact&=queue->render()==count;
            exact&=queue->render()==0;
            for(size_t i=0;i<seen.size();++i)exact&=seen[i].load()==int(i<(size_t)count);
        }
    }else{
        auto noWork=[](size_t){};
        exact=!queue->channel(noWork,0)&&queue->render()==0;
    }
    check(exact,"Shared render queue runs every offered strip once, rejects overflow and retires before phase reuse");
}
