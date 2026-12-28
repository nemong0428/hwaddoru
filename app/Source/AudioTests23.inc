{
    using namespace spectral23;
    constexpr double rate=48000.;
    auto test=std::make_unique<AudioAsset>();test->sampleRate=rate;
    test->samples.setSize(2,32768);
    Random r(183201);
    for(int i=0;i<32768;++i){
        // Decorrelated, non-musical technical test signal.
        test->samples.setSample(0,i,(r.nextFloat()-.5f)*.15f);
        test->samples.setSample(1,i,(r.nextFloat()-.5f)*.14f);
    }
    AudioClip region;region.sourceOffset=.1;region.duration=.4;
    Crop crop;std::atomic<bool> stop{false};AudioBuffer<float> raw;
    bool loaded=crop.init(*test,region)&&crop.read(*test,raw,stop)&&crop.length==19200&&crop.offset+crop.prefix==4800;
    check(loaded,"Spectrum isolates a bounded region and keeps source interpolation margins");
    if(loaded){
        Edit e;e.action=band;e.region={0,crop.length};e.db=-6.0206f;
        AudioBuffer<float> work;work.makeCopyOf(raw);
        bool ok=process(work,crop,false,rate,e,stop);
        for(int k=0;k<2;++k)for(int i=0;i<raw.getNumSamples();++i){
            int j=i-crop.prefix;
            if(j>=0&&j<96||j>=crop.length-96&&j<crop.length)continue;
            const auto factor=j>=0&&j<crop.length?.5f:1.f;
            ok&=std::abs(work.getSample(k,i)-raw.getSample(k,i)*factor)<.00001f;
        }
        check(ok,"Overlap-add reconstructs both channels at exact full-band gain and preserves the source guards");
        e.region={500,15000};e.channel=0;e.db=-96;e.low=3000;e.high=4400;
        work.makeCopyOf(raw);
        auto energy=[&](const AudioBuffer<float>& input,int lo,int hi){
            auto fft=std::make_unique<Transform>();float sum=0;
            fft->analyse(input.getReadPointer(0),input.getNumSamples(),6000);
            for(int k=lo;k<hi;k++)sum+=fft->level(k);
            return sum;
        };
        ok=process(work,crop,false,rate,e,stop);
        check(ok&&energy(work,140,175)<energy(raw,140,175)*.001&&
              std::abs(energy(work,240,280)/energy(raw,240,280)-1.)<.01&&
              std::equal(raw.getReadPointer(1),raw.getReadPointer(1)+raw.getNumSamples(),work.getReadPointer(1)),
              "Band selection attenuates the requested noise bins only and leaves the other channel intact");
        e.action=denoise;e.noise={10,4800};e.region={5000,15000};e.db=-15;e.low=0;e.high=24000;
        work.makeCopyOf(raw);
        check(process(work,crop,false,rate,e,stop)&&work.getRMSLevel(0,6000,6000)<raw.getRMSLevel(0,6000,6000)*.68f&&
              std::equal(raw.getReadPointer(0),raw.getReadPointer(0)+5000,work.getReadPointer(0)),
              "Denoising a second stationary noise region uses a separate reference and preserves the reference samples");
        e.noise={3,18};
        check(!process(work,crop,false,rate,e,stop),"Noise learning rejects insufficient reference material");
        work.makeCopyOf(raw);e.action=trim;e.region={18,19};e.db=-96;
        int j=crop.prefix+crop.length-19;
        check(process(work,crop,true,rate,e,stop)&&work.getSample(0,j)==0&&
              work.getSample(0,j-1)==raw.getSample(0,j-1)&&work.getSample(0,j+1)==raw.getSample(0,j+1)&&
              work.getSample(1,j)==raw.getSample(1,j),"One-sample trim on reversed audio affects only the selected channel and frame");
        work.setSample(0,j,.93f);e.action=repair;
        check(process(work,crop,true,rate,e,stop)&&std::abs(work.getSample(0,j)-.5f*(raw.getSample(0,j-1)+raw.getSample(0,j+1)))<1.e-6f,
            "Click repair interpolates an isolated spike between untouched neighbours");
        e.region={0,120};
        check(!process(work,crop,false,rate,e,stop),"Repair refuses a selection missing an outside neighbour");
        e.region={64,160};TemporaryFile wav(".wav");
        stop=true;
        check(!process(work,crop,false,rate,e,stop)&&!spectral23::save(wav.getFile(),work,rate,stop)&&!wav.getFile().exists(),
            "Cancelling an edit leaves no incomplete destination");
        stop=false;
        bool stored=spectral23::save(wav.getFile(),work,rate,stop);
        WavAudioFormat fmt;
        std::unique_ptr<AudioFormatReader> rdr(stored?fmt.createReaderFor(wav.getFile().createInputStream().release(),true):nullptr);
        AudioBuffer<float> back(2,work.getNumSamples());
        check(rdr&&rdr->usesFloatingPointData&&rdr->bitsPerSample==32&&rdr->read(&back,0,back.getNumSamples(),0,true,true)&&
               std::equal(work.getReadPointer(0),work.getReadPointer(0)+back.getNumSamples(),back.getReadPointer(0))&&
               !spectral23::save(wav.getFile(),raw,rate,stop),"Edited audio roundtrips 32-bit float samples and refuses an existing file");
    }
    auto peakLimit=loudness23::target(.5f,-24.f,.75f,-14.f,-1.f);
    auto ceiling=loudness23::target(1.4f,-24.f,.01f,-14.f,-1.f);
    auto reduce=loudness23::target(1.f,-12.f,.1f,-18.f,-1.f);
    check(peakLimit.valid&&peakLimit.byPeak&&std::abs(Decibels::gainToDecibels(.75f*peakLimit.gain/.5f)+1.f)<1.e-4f&&
          ceiling.byFader&&std::abs(ceiling.gain-1.5f)<1.e-5f&&reduce.valid&&std::abs(reduce.change+6.f)<.001f&&
          !loudness23::target(1,-INFINITY,0,-14,-1).valid,"Master gain suggestion respects target, estimated dBTP headroom, fader range and silence");
    LoudnessMeter meter;meter.prepare(rate,512);
    for(int i=0;i<480;++i)meter.add(test->samples,(i%64)*512,512);
    check(std::isfinite(meter.momentary.load())&&std::isfinite(meter.shortTerm.load())&&
          std::isfinite(meter.integrated.load())&&std::isfinite(meter.rangeLu.load())&&meter.measuredFrames>4*rate,
          "Master reads 400 ms, 3 s, integrated loudness and loudness range from the same signal");
    meter.prepare(rate,512);
    check(!std::isfinite(meter.momentary.load())&&!std::isfinite(meter.shortTerm.load())&&
          !std::isfinite(meter.rangeLu.load())&&meter.measuredFrames==0,"Meter reset clears recent and accumulated loudness readings");
}
