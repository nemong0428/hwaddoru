// Loop recording of a MIDI keyboard. Included by StudioTools.cpp.
struct Studio::LoopSession11 {
    loopTake::Recorder recorder;
    std::vector<AudioEngine::TakeEvent> events;
    String track;
    Clip part;          // The range, and the takes until the recording stops.
    int index=-1,shown=-1;
    bool running=false,scratch=false,pattern=false;
    StringArray inputs;
    MidiDeviceListConnection devices;
};
static StringArray enabledInputs11(AudioEngine& audio){
    StringArray ids;
    for(const auto& d:MidiInput::getAvailableDevices())if(audio.devices.isMidiInputDeviceEnabled(d.identifier))ids.add(d.identifier);
    return ids;
}
Range<double> Studio::loopTakeRange11()const{
    if(patternMode)if(const auto* c=clip())return {c->start,c->start+c->length};
    return {project.loopStart,project.loopEnd};
}
// The selected part when it spans the range, else the last one that does.
int Studio::loopTakePart11(Range<double> range)const{
    if(!isPositiveAndBelow(selectedTrack,(int)project.tracks.size()))return -1;
    const auto& clips=project.tracks[(size_t)selectedTrack].clips;
    auto spans=[&](int i){
        if(!isPositiveAndBelow(i,(int)clips.size()))return false;
        const auto& c=clips[(size_t)i];
        return !c.muted&&c.start<=range.getStart()+1.e-7&&c.start+c.length>=range.getEnd()-1.e-7;
    };
    if(spans(selectedClip))return selectedClip;
    for(int i=(int)clips.size();--i>=0;)if(spans(i))return i;
    return -1;
}
String Studio::loopTakeInfo11()const{
    const auto range=loopTakeRange11();
    if(!isPositiveAndBelow(selectedTrack,(int)project.tracks.size())||range.isEmpty())return {};
    const auto& t=project.tracks[(size_t)selectedTrack];
    const int part=loopTakePart11(range);
    const int a=project.barNumber(range.getStart()),b=project.barNumber(jmax(range.getStart(),range.getEnd()-1.e-5));
    return String(a)+(b>a?" - "+String(b):String())+ko(" 마디  ·  ")+t.name.substring(0,24)+" / "+
        (part<0?ko("새 파트"):t.clips[(size_t)part].name.substring(0,24))+ko("  ·  카운트인 ")+
        (recordingOptions.countBars?String(recordingOptions.countBars)+ko("마디"):ko("없음"));
}
void Studio::startLoopTake11(int choice,bool linksChecked){
    const auto mode=(loopTake::Mode)choice;
    if(busy()||audio.isRecording()||audio.midiRecording()||!track()||track()->instrument=="audio"||track()->reference)return;
    finishAutomation();
    const auto range=loopTakeRange11();
    if(range.getLength()<1||project.secondsAt(range.getEnd())-project.secondsAt(range.getStart())<.5){
        showStatus(ko("루프 구간을 한 박 이상으로 지정하세요."));return;
    }
    int notes=limits21::events,controls=limits21::events;
    for(const auto& t:project.tracks)for(const auto& c:t.clips){
        notes-=(int)c.notes.size();controls-=(int)c.controls.size();
        for(const auto& take:c.takes){notes-=(int)take.notes.size();controls-=(int)take.controls.size();}
    }
    for(const auto& lane:project.controlTracks)controls-=(int)lane.controls.size();
    const auto inputs=enabledInputs11(audio);
    if(inputs.isEmpty()){
        showStatus(ko("오디오 설정에서 MIDI 입력 장치를 켜세요"));audioSettings();return;
    }
    const int part=mode==loopTake::Mode::takes?-1:loopTakePart11(range);
    if(track()->frozenFile.isNotEmpty()||(part<0&&track()->clips.size()>=2048)||notes<=0||controls<=0){
        showStatus(ko("Freeze와 파트, 이벤트 수를 확인하세요."));return;
    }
    if(part>=0&&!linksChecked){
        const auto link=track()->clips[(size_t)part].patternId;
        const auto copies=link.isEmpty()?0:std::count_if(track()->clips.begin(),track()->clips.end(),[&](const Clip& c){return c.patternId==link;});
        if(copies>1){
            AlertWindow::showAsync(MessageBoxOptions().withIconType(MessageBoxIconType::QuestionIcon)
                .withTitle(ko("연결된 파트에 녹음")).withMessage(ko("연결된 파트 ")+String((int)copies)+ko("개에 함께 반영됩니다."))
                .withButton(ko("모두 반영")).withButton(ko("이 파트만")).withButton(ko("취소")).withAssociatedComponent(this),
                [safe=Component::SafePointer<Studio>(this),choice,part,id=track()->id,rev=revision()](int answer){
                    if(!safe||(answer!=1&&answer!=2)||safe->revision()!=rev||!safe->track()||safe->track()->id!=id)return;
                    if(answer==2){
                        safe->checkpoint();
                        safe->track()->clips[(size_t)part].patternId.clear();
                        safe->select(safe->selectedTrack,part);
                        safe->changed(true);
                    }
                    safe->startLoopTake11(choice,true);
                });
            return;
        }
    }
    piano.clearSelection();
    loopSession11=std::make_shared<LoopSession11>();
    auto& s=*loopSession11;
    s.track=track()->id;s.index=part;s.pattern=patternMode;s.scratch=mode==loopTake::Mode::takes;s.running=true;s.inputs=inputs;
    if(part>=0)s.part=track()->clips[(size_t)part];
    else {s.part.name=s.scratch?ko("테이크"):ko("루프 녹음");s.part.start=range.getStart();s.part.length=range.getLength();}
    s.recorder.mode=mode;s.recorder.from=range.getStart();s.recorder.to=range.getEnd();
    s.recorder.target=[this,&s](bool edit)->Clip*{
        if(s.scratch)return &s.part;
        const auto it=std::find_if(project.tracks.begin(),project.tracks.end(),[&](const Track& t){return t.id==s.track;});
        if(it==project.tracks.end())return nullptr;
        auto same=[&](int i){
            return isPositiveAndBelow(i,(int)it->clips.size())&&it->clips[(size_t)i].start==s.part.start&&it->clips[(size_t)i].length==s.part.length;
        };
        if(!same(s.index)){
            s.index=-1;
            for(int i=(int)it->clips.size();--i>=0&&s.index<0;)if(same(i))s.index=i;
        }
        if(!edit)return s.index<0?nullptr:&it->clips[(size_t)s.index];
        if(s.index<0&&it->clips.size()>=2048)return nullptr;
        checkpoint();
        if(s.index<0){
            auto made=s.part;made.notes.clear();made.controls.clear();
            it->clips.push_back(std::move(made));s.index=(int)it->clips.size()-1;
        }
        return &it->clips[(size_t)s.index];
    };
    s.recorder.written=[this,&s](double beat,int pitch){
        for(const auto& t:project.tracks)if(t.id==s.track)return groove::written(project,t.groove,pitch,beat);
        return beat;
    };
    s.devices=MidiDeviceListConnection::make([safe=Component::SafePointer<Studio>(this)]{
        if(!safe||!safe->loopSession11||!safe->loopSession11->running)return;
        const auto now=enabledInputs11(safe->audio);
        for(const auto& id:safe->loopSession11->inputs)if(!now.contains(id)){
            // Finishing drops this connection, and with it the function that runs now.
            MessageManager::callAsync([safe]{
                if(!safe||!safe->loopSession11||!safe->loopSession11->running)return;
                safe->finishLoopTake11();
                safe->showStatus(ko("MIDI 입력 장치 연결 끊김 · 녹음 종료"));
            });
            return;
        }
    });
    takeTrack=track()->id;
    audio.selectMidiTrack(selectedTrack);
    if(!project.loop&&!s.pattern){checkpoint();project.loop=true;changed(true);}
    const auto meter=project.meterAt(range.getStart());
    audio.startLoopTake(range,recordingOptions.countBars*meter.numerator,notes,controls);
    showStatus(loopTakeInfo11());
}
void Studio::showLoopEdit11(){
    auto& s=*loopSession11;
    if(!std::exchange(s.recorder.edited,false)||s.scratch)return;
    for(int i=0;i<(int)project.tracks.size();++i)if(project.tracks[(size_t)i].id==s.track)patterns::synchronise(project,i,s.index);
    changed();
}
void Studio::pollLoopTake11(){
    if(!loopSession11||!loopSession11->running)return;
    const auto keep=loopSession11;auto& s=*keep;
    const auto now=audio.readLoopTake(s.events);
    for(const auto& e:s.events)s.recorder.event(e.beat,e.pass,e.message);
    s.recorder.advance(now.pass);
    if(!now.countIn&&now.secondsLeft<.12)s.recorder.beforeEdge();
    showLoopEdit11();
    if(now.stopped){
        finishLoopTake11();showStatus(ko("오디오 장치 중지 · 녹음 종료"));return;
    }
    if(now.complete||s.recorder.full){
        finishLoopTake11();showStatus(ko("MIDI 이벤트 또는 회차 한도에 도달해 녹음을 마쳤습니다."));return;
    }
    const int beats=now.countIn?(int)std::ceil(now.countIn/project.framesPerBeat11(s.recorder.from,audio.rate())-1.e-6):0;
    const int stamp=beats?-beats:now.pass+1;
    if(stamp==s.shown)return;
    s.shown=stamp;
    if(beats)showStatus(ko("카운트인 ")+String(beats));
    else showStatus((s.recorder.mode==loopTake::Mode::overdub?ko("루프 덧녹음 · "):s.recorder.mode==loopTake::Mode::replace?ko("루프 교체 · "):ko("회차별 테이크 · "))+
                    String(now.pass+1)+ko("회차"));
}
void Studio::finishLoopTake11(){
    if(!loopSession11||!loopSession11->running)return;
    const auto keep=loopSession11;auto& s=*keep;
    s.running=false;s.devices.reset();
    const auto now=audio.readLoopTake(s.events,true);
    for(const auto& e:s.events)s.recorder.event(e.beat,e.pass,e.message);
    s.recorder.advance(now.pass);
    s.recorder.stop(now.beat);
    if(s.scratch){
        const auto it=std::find_if(project.tracks.begin(),project.tracks.end(),[&](const Track& t){return t.id==s.track;});
        const int takes=(int)s.part.takes.size();
        if(takes&&it!=project.tracks.end()&&it->clips.size()<2048){
            checkpoint();
            auto made=s.part;
            if(takes==1)loopTake::flatten(made);
            it->clips.push_back(std::move(made));s.index=(int)it->clips.size()-1;s.scratch=false;
            select((int)(it-project.tracks.begin()),s.index);
            changed(true);
        }
        showStatus(takes?ko("테이크 ")+String(takes)+ko("개"):ko("MIDI 녹음 종료"));
    }else{
        showLoopEdit11();
        if(s.index>=0&&track()&&track()->id==s.track)select(selectedTrack,s.index);
        showStatus(ko("MIDI 녹음 종료"));
    }
    if(s.pattern&&clip())setPatternMode(true);
    refreshInspector();
}
// While recording the change waits for the edge of the loop. Afterwards it is an
// ordinary edit, as long as the part is still the one that was recorded.
bool Studio::canStepLoopTake11(bool forward){
    if(!loopSession11)return false;
    auto& s=*loopSession11;
    if(s.running)return forward?s.recorder.canRestore():s.recorder.canCancel();
    if(s.scratch||busy()||audio.isRecording()||audio.midiRecording())return false;
    const auto* c=s.recorder.target(false);
    return c&&s.recorder.fits(*c,forward);
}
void Studio::stepLoopTake11(bool forward){
    if(!canStepLoopTake11(forward))return;
    auto& s=*loopSession11;
    if(s.running){
        if(forward)s.recorder.restore();else s.recorder.cancel();
        showStatus(forward?ko("취소한 회차 복구 · 다음 회차부터"):ko("마지막 회차 취소 · 다음 회차부터"));
    }else{
        s.recorder.step(forward);showLoopEdit11();refreshInspector();
        showStatus(forward?ko("취소한 회차 복구"):ko("마지막 회차 취소"));
    }
}
void Studio::recordMenu11(){
    PopupMenu choices;
    const bool idle=!busy()&&!audio.isRecording()&&!audio.midiRecording();
    if(loopSession11&&loopSession11->running){
        choices.addItem(8,ko("마지막 회차 취소    Cmd/Ctrl+Z"),canStepLoopTake11(false));
        choices.addItem(9,ko("취소한 회차 복구    Cmd/Ctrl+Shift+Z"),canStepLoopTake11(true));
        choices.addSeparator();
        choices.addItem(2,ko("녹음 끝"));
    }else{
        const bool midi=idle&&track()&&track()->instrument!="audio";
        const bool loop=midi&&loopTakeRange11().getLength()>=1;
        choices.addItem(1,ko("오디오 녹음"),idle);
        choices.addItem(3,ko("오디오 녹음 설정…"),idle);
        choices.addSectionHeader(ko("MIDI 키보드"));
        choices.addItem(2,ko("한 번"),midi);
        choices.addItem(4,ko("루프 덧녹음 (Overdub)"),loop);
        choices.addItem(5,ko("루프 교체"),loop);
        choices.addItem(6,ko("회차별 테이크"),loop);
        PopupMenu count;
        for(int bars=0;bars<=2;++bars)count.addItem(20+bars,bars?String(bars)+ko("마디"):ko("없음"),idle,recordingOptions.countBars==bars);
        choices.addSubMenu(ko("카운트인"),count,idle);
        if(loop)choices.addItem(90,loopTakeInfo11(),false);
        if(canStepLoopTake11(false)||canStepLoopTake11(true)){
            choices.addSeparator();
            choices.addItem(8,ko("마지막 회차 취소"),canStepLoopTake11(false));
            choices.addItem(9,ko("취소한 회차 복구"),canStepLoopTake11(true));
        }
    }
    choices.showMenuAsync(PopupMenu::Options().withTargetComponent(&recordOptions),[safe=Component::SafePointer<Studio>(this)](int id){
        if(!safe||!id)return;
        if(id==1)safe->toggleRecord();
        if(id==2)safe->toggleMidiTake();
        if(id==3)safe->openRecording();
        if(id>=4&&id<=6)safe->startLoopTake11(id-3);
        if(id==8||id==9)safe->stepLoopTake11(id==9);
        if(id>=20&&id<=22)safe->recordingOptions.countBars=id-20;
    });
}
