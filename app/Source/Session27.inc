// Included inside hw. All control-plane work here runs on the JUCE message thread.
// A processor state request uses the worker mailbox, never the realtime callback.
void Studio::cancel27(){
    if(!deferred27)return;
    auto label=deferred27->label;deferred27.reset();
    showStatus(label+String::fromUTF8(" 취소됨"));
}
void Studio::withStates27(int only,String label,std::function<void()> complete){
    if(busy()||audio.isRecording()||audio.midiRecording())return;
    pollEdits25();
    auto job=std::make_unique<Deferred27>();
    job->revision=revision();job->ticket=++nextTicket23;
    job->track=selectedTrack;job->clip=selectedClip;job->audio=selectedAudio;
    if(track())job->id=track()->id;
    job->label=label;job->completion=std::move(complete);
    job->faults=audio.faultCount22();
    auto add=[&](int row){
        if(row < -1 || row>=(int)project.tracks.size())return;
        const auto& t=row<0?project.master:project.tracks[(size_t)row];
        if(t.inserts.empty()&&std::all_of(t.channels.begin(),t.channels.end(),[](auto& c){return c.inserts.empty();})&&t.instrument!="sana"&&t.instrument!="vst3"&&t.instrument!="fami")return;
        job->rows.push_back(row);
    };
    if(only==-2){
        for(int row=-1;row<(int)project.tracks.size();++row)add(row);
    }else if(only==-3){
        std::set<int> changed;
        for(const auto& [p,w]:watches25)if(w.pending)changed.insert(audio.ownerIndex25(p));
        for(auto row:changed)add(row);
    }else add(only);
    if(job->rows.empty()){job->completion();return;}
    recoveryDraft.reset();
    deferred27=std::move(job);
    pump27();
}

void Studio::pump27(){
    if(!deferred27)return;
    auto& job=*deferred27;
    pollEdits25();
    auto stale=[&]{return job.revision!=revision()||job.track!=selectedTrack||job.clip!=selectedClip||
        job.audio!=selectedAudio||(track()?track()->id:String())!=job.id||audio.isRecording()||audio.midiRecording();};
    if(stale()){cancel27();return;}
    const auto deadline=Time::getMillisecondCounterHiRes()+3.;
    for(auto it=job.rows.begin();it!=job.rows.end();){
        int row=*it;
        bool delayed=false;
        const bool captured=audio.captureStates(project,row,job.ticket,&delayed);
        if(delayed){
            cancel27();
            showStatus(String::fromUTF8("플러그인 창에서 작업을 마친 뒤 다시 시도하세요."));
            return;
        }
        if(captured){
            settle27(row,row<0?project.master:project.tracks[(size_t)row]);
            it=job.rows.erase(it);
        }else ++it;
        if(Time::getMillisecondCounterHiRes()>=deadline)break;
    }
    if(audio.faultCount22()>job.faults||stale()){cancel27();return;}
    if(!job.rows.empty()){
        showStatus(job.label+String::fromUTF8(" 준비 중 · 악기와 FX 확인 중   Esc 취소"));return;
    }
    auto done=std::move(job.completion);auto label=job.label;
    deferred27.reset();
    showStatus(label);
    done();
}

// A note can be edited while an instrument snapshot is in flight. Fill the
// particular pending history boundary, never an earlier undo step or other slot.
void Studio::settle27(int row,const Track& source){
    if(watches25.empty())return;
    bool patched=false;
    for(auto& [proc,w]:watches25){
        if(!w.pending||audio.ownerIndex25(proc)!=row)continue;
        if(w.change27)for(auto& e:history){
            auto pos=std::find(e.unresolved27.begin(),e.unresolved27.end(),w.change27);
            if(pos==e.unresolved27.end())continue;
            e.unresolved27.erase(pos);
            Track* target=nullptr;
            if(row<0)target=&e.data.master;
            else for(auto& t:e.data.tracks)if(t.id==source.id){target=&t;break;}
            if(!target)continue;
            auto put=[&](String& previous,const String& value){
                const size_t before=previous.getNumBytesAsUTF8();
                previous=value;
                e.bytes=e.bytes-jmin(e.bytes,before)+value.getNumBytesAsUTF8();
                patched=true;
            };
            if(w.slotId.isEmpty()){
                if(target->instrument==source.instrument&&target->pluginXml==source.pluginXml)
                    put(target->pluginState,source.pluginState);
            }else{
                for(auto& a:target->inserts)if(a.uid==w.slotId)
                    for(const auto& b:source.inserts)if(b.uid==a.uid&&a.xml==b.xml)put(a.state,b.state);
                for(auto& strip:target->channels)for(auto& a:strip.inserts)if(a.uid==w.slotId)
                    for(const auto& from:source.channels)for(const auto& b:from.inserts)
                        if(b.uid==a.uid&&a.xml==b.xml)put(a.state,b.state);
            }
        }
        w.pending=false;w.ticket=0;w.change27=0;
    }
    if(patched)trimHistory(history);
}

// Never clone the entire event graph on a single Save keypress. Share the
// sliced copier between recovery and manual saves so the two cannot diverge.
void Studio::startDraft27(RecoveryDraft22& d){
    d=RecoveryDraft22{};
    d.revision=revision();d.ticket=++nextTicket23;d.faults=audio.faultCount22();
    auto& copy=d.data;
    copy.title=project.title;copy.bpm=project.bpm;copy.loopStart=project.loopStart;copy.loopEnd=project.loopEnd;
    copy.beatsPerBar=project.beatsPerBar;copy.denominator=project.denominator;
    copy.tempos=project.tempos;copy.meters=project.meters;copy.markers=project.markers;
    copy.protectOutput=project.protectOutput;copy.listenReference=project.listenReference;
    copy.protectionThresholdDb=project.protectionThresholdDb;copy.protectionCeilingDb=project.protectionCeilingDb;
    copy.protectionReleaseMs=project.protectionReleaseMs;
    copy.busCount=project.busCount;copy.busOutput=project.busOutput;copy.busLevels=project.busLevels;
    copy.busPan=project.busPan;copy.busMute=project.busMute;copy.busSolo=project.busSolo;
    copy.busFx=project.busFx;copy.folded=project.folded;copy.collapsedFolders=project.collapsedFolders;
    copy.panLaw=project.panLaw;copy.master=project.master;copy.cues=project.cues;copy.loop=project.loop;
    copy.metronome=project.metronome;copy.masterEq=project.masterEq;
    copy.embedMedia=project.embedMedia;
    copy.gridDivision=project.gridDivision;copy.gridBars=project.gridBars;
    copy.tracks.reserve(project.tracks.size());copy.controlTracks.reserve(project.controlTracks.size());
}
bool Studio::advanceDraft27(RecoveryDraft22& d,bool manual){
    if(!d.ticket||d.revision!=revision())startDraft27(d);
    const auto deadline=Time::getMillisecondCounterHiRes()+(manual?3.:2.5);
    int budget=manual?96:48;
    int chunks=manual?16:8;
    auto yield=[&]{return --budget<=0||Time::getMillisecondCounterHiRes()>=deadline;};
    auto append=[&](auto& out,const auto& in){
        if(out.empty())out.reserve(in.size());
        while(out.size()<in.size()){
            const auto first=in.begin()+(ptrdiff_t)out.size();
            const auto n=std::min<size_t>(2048,in.size()-out.size());
            out.insert(out.end(),first,first+n);
            if((n==2048&&--chunks<=0)||Time::getMillisecondCounterHiRes()>=deadline)return false;
        }
        return true;
    };
    // Temporarily detach child vectors while copying their container metadata.
    // Like currentEdit(), no live reference escapes, including on allocation failure.
    auto shell=[](auto& out,auto& in,auto& child){
        using List=std::remove_reference_t<decltype(child)>;
        List original;
        const ScopeGuard restore{[&]{child.swap(original);}};
        original.swap(child);out.push_back(in);
    };
    while(d.inControl||d.data.controlTracks.size()<project.controlTracks.size()){
        auto& src=project.controlTracks[d.data.controlTracks.size()-(d.inControl?1:0)];
        if(!d.inControl){shell(d.data.controlTracks,src,src.controls);d.inControl=true;}
        if(!append(d.data.controlTracks.back().controls,src.controls))return false;
        d.inControl=false;if(yield())return false;
    }
    while(d.capture<(int)project.tracks.size()){
        if(d.capture>=0){
            auto& src=project.tracks[(size_t)d.capture];
            if(!d.started){
                shell(d.data.tracks,src,src.clips);
                d.data.tracks.back().clips.reserve(src.clips.size());
                d.started=true;
            }
            auto& dst=d.data.tracks.back();
            while(d.nextClip<(int)src.clips.size()){
                const auto& in=src.clips[(size_t)d.nextClip];
                if(!d.inClip){
                    auto& out=dst.clips.emplace_back();
                    out.name=in.name;out.start=in.start;out.length=in.length;out.muted=in.muted;
                    out.patternId=in.patternId;out.linearLanes=in.linearLanes;out.curvesOnly=in.curvesOnly;
                    out.takes=in.takes;out.take=in.take;
                    d.inClip=true;
                }
                auto& out=dst.clips.back();
                if(!append(out.notes,in.notes)||!append(out.controls,in.controls))return false;
                d.inClip=false;++d.nextClip;
                if(yield())return false;
            }
            d.nextClip=0;d.started=false;
        }
        const int row=d.capture++;
        if(!audio.captureStates(d.data,row,d.ticket,&d.delayed))d.waiting.push_back(row);
        if(yield())return false;
    }
    for(auto it=d.waiting.begin();it!=d.waiting.end();){
        if(audio.captureStates(d.data,*it,d.ticket,&d.delayed))it=d.waiting.erase(it);else ++it;
        if(yield())return false;
    }
    d.fault|=audio.faultCount22()>d.faults;
    return d.waiting.empty()&&d.revision==revision()&&project.tracks.size()==d.data.tracks.size();
}
