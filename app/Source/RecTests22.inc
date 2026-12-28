{
    check(verifyRecordingFaults28(dir),"Recording survives missed blocks, lost input, failed starts, plug-in delay in the count-in and reused file names");
    check(verifyMultiCapture22(dir),"One FIFO records 16 separate 24-bit WAVs, preserves count-in alignment and per-input takes, stops on lost input and enforces file and timeline limits");
    AudioAsset source;source.sampleRate=24000;source.samples.setSize(2,12000);
    // Dry impulse train with broad-band energy, not a song or user audio.
    Random noise(22315);
    for(int i=0;i<source.frames();++i){
        const float energy=(i%325<6?.32f:.025f)*(noise.nextFloat()-.5f);
        source.samples.setSample(0,i,energy);source.samples.setSample(1,i,-energy);
    }
    AudioClip c;c.duration=.5;c.transpose=3.25f;
    auto plain=stretchAsset(source,c,.75);
    c.formant=-6.4f;c.preserveFormant=true;
    std::atomic<bool> cancelled{false};
    auto edited=stretchAsset(source,c,.75,&cancelled);
    bool ok=plain&&edited&&plain->frames()==18000&&edited->frames()==18000&&edited->channels()==2;
    double difference=0;
    if(ok)for(int i=0;i<edited->frames();++i)
        difference+=std::abs(edited->samples.getSample(0,i)-plain->samples.getSample(0,i));
    check(ok&&std::isfinite(difference)&&difference>.001,"Formant shift and pitch compensation affect spectral content at the requested output duration");
    bool modes=true;
    for(int mode=0;mode<3;++mode){
        c.stretchMode=mode;c.transpose=0;
        auto audio=stretchAsset(source,c,c.duration,&cancelled);
        modes&=audio&&audio->frames()==source.frames()&&std::isfinite(audio->samples.getMagnitude(0,audio->frames()))&&
               audio->samples.getMagnitude(0,audio->frames())>.00001f;
    }
    check(modes&&c.needsStretch(),"Balanced, Percussion and Sustained modes handle a formant-only edit without changing clip length");
    cancelled=true;
    check(!stretchAsset(source,c,.75,&cancelled),"Cancelled Time and Pitch preparation cannot publish a rendered asset");
    Project project;
    auto& track=project.tracks.emplace_back();track.instrument="audio";
    c.file=dir.getChildFile("recording-asset.wav").getFullPathName();
    track.audioClips.push_back(c);
    const auto fingerprint=freezeSignature(project,track);
    const auto encoded=encode(project);Project restored;
    bool roundTrip=(int)encoded["version"]==18&&decode(encoded,restored).wasOk()&&restored.tracks.size()==1&&
        restored.tracks.front().audioClips.size()==1;
    if(roundTrip){
        auto& out=restored.tracks.front().audioClips.front();
        roundTrip=out.preserveFormant&&out.formant==c.formant&&out.stretchMode==c.stretchMode;
    }
    track.audioClips.front().formant=0;
    check(roundTrip&&fingerprint!=freezeSignature(project,track)&&stretchKey22(c,.5)!=stretchKey22(track.audioClips.front(),.5),
          "Format 18 restores formants, analysis mode and compensation and invalidates stale Freeze or stretch data");
}
