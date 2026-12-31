// Message-thread document tracking. Reading controls must never request a state
// chunk from a worker as a side effect of editing notes.
void Studio::watch25(const std::shared_ptr<AudioProcessor>& owner){
    if(!owner)return;
    audio.keepDefaults(owner.get());
    auto& w=watches25[owner.get()];
    if(!isolate22::remote23(owner.get()))w.input=std::make_shared<PluginInput25>(owner);
    const int row=audio.ownerIndex25(owner.get());
    if(row>=-1&&row<(int)project.tracks.size()){
        const auto& t=row<0?project.master:project.tracks[(size_t)row];
        w.trackId=t.id;
        for(int i=0;i<(int)t.inserts.size();++i)
            if(audio.effect(row,i)==owner.get()){w.slotId=t.inserts[(size_t)i].uid;break;}
        if(row>=0)for(int c=0;c<(int)t.channels.size();++c)for(int i=0;i<(int)t.channels[(size_t)c].inserts.size();++i)
            if(audio.effect(drumOut::engineIndex(project,row,c),i)==owner.get())w.slotId=t.channels[(size_t)c].inserts[(size_t)i].uid;
    }
    w.fingerprint=w.input?w.input->serial.load():isolate22::editSerial25(owner.get());
}
void Studio::settleWatches(){
    const auto now=Time::getMillisecondCounterHiRes();
    for(auto& [proc,w]:watches25){
        w.fingerprint=w.input?w.input->serial.load():isolate22::editSerial25(proc);
        w.pending=false;w.ticket=w.change27=0;w.lastEdit=0;w.quietUntil=now+400.;
    }
}
void Studio::pollEdits25(bool refreshCache){
    if(watches25.empty()||exporting)return;
    const auto now=Time::getMillisecondCounterHiRes();
    bool pushed=false;
    std::set<AudioProcessor*> visible;
    for(const auto& [id,w]:instrumentViews)visible.insert(w.processor.get());
    for(const auto& [fx,w]:fxViews23)visible.insert(fx);
    std::map<int,std::vector<Watch25*>> pending;
    for(auto it=watches25.begin();it!=watches25.end();){
        auto* proc=it->first;
        auto& watch=it->second;
        const bool open=visible.count(proc)!=0;
        if(open){
            const auto hash=watch.input?watch.input->serial.load(std::memory_order_relaxed)
                                       :isolate22::editSerial25(proc);
            if(hash!=watch.fingerprint){
                watch.fingerprint=hash;
                // The echo of a state that undo has just loaded is not an edit.
                if(now<watch.quietUntil){++it;continue;}
                if(!pushed&&(watch.lastEdit==0||now-watch.lastEdit>550.||!dirty)){
                    recordUndo();pushed=true;
                }else ++editGeneration;
                watch.lastEdit=now;
                if(!watch.pending)watch.change27=++nextTicket23;
                dirty=true;watch.pending=true;watch.ticket=0;
            }
        }
        if(!open)watch.input.reset();
        if(refreshCache&&watch.pending&&!manualSave25&&!deferred27&&!recoveryDraft){
            const int row=audio.ownerIndex25(proc);
            if(row==-2)watch.pending=false;
            else {
                if(!open)watch.lastEdit=0;
                pending[row].push_back(&watch);
            }
        }
        if(!open&&!watch.pending)it=watches25.erase(it);else ++it;
    }
    // Read all changes first. An edit in one FX invalidates any older reply
    // for the entire rack, including another editor on the same channel.
    for(auto& [row,group]:pending){
        uint64 ticket=group.front()->ticket;
        bool recent=false;
        for(auto* w:group){
            if(w->lastEdit>0&&now-w->lastEdit<150.)recent=true;
            if(w->ticket!=ticket)ticket=0;
        }
        if(recent)continue;
        if(!ticket)ticket=++nextTicket23;
        for(auto* w:group)w->ticket=ticket;
        if(audio.captureStates(project,row,ticket))
            settle27(row,row<0?project.master:project.tracks[(size_t)row]);
    }
}
void Studio::saveTo(const File& file,std::function<void()> after){
    if(busy()){showStatus(String::fromUTF8("파일 처리 중 · 완료 후 다시 시도해 주세요"));return;}
    pollEdits25();
    recoveryDraft.reset();
    manualSave25=std::make_unique<ManualSave25>();
    auto& task=*manualSave25;
    task.file=file;task.after=std::move(after);
    save.setEnabled(false);
    showStatus(String::fromUTF8("저장 준비 중 · ")+file.getFileName());
    continueSave25();
}
void Studio::continueSave25(){
    if(!manualSave25)return;
    auto& task=*manualSave25;
    auto stop=[this]{save.setEnabled(true);manualSave25.reset();};
    try{
        if(task.writing.valid()){
            if(task.writing.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
            auto answer=task.writing.get();
            pollEdits25();
            auto f=task.file;auto after=std::move(task.after);
            const bool outdated=task.revision!=editGeneration, fault=task.fault;
            stop();
            if(answer.result.failed()){showError(answer.result.getErrorMessage());return;}
            if(outdated||fault){
                // Save As must still redirect the next Save. Do not replace any
                // live media paths or close a document that received newer edits.
                currentFile=f;rememberProject(f);dirty=true;
                showStatus(String::fromUTF8(fault?"플러그인 중지 · 마지막으로 확인한 상태로 저장됨"
                                                 :"저장 완료 · 이후 편집은 다시 저장하세요"));
                return;
            }
            finishSave25(f,answer.verified,std::move(after));
            return;
        }
        if(!advanceDraft27(task,true)){
            showStatus(String::fromUTF8("저장 준비 중 · 트랙 및 FX   ")+String(task.capture+1-(int)task.waiting.size())+" / "+String(project.tracks.size()+1));
            return;
        }
        pollEdits25();
        if(task.revision!=editGeneration)return;
        if(task.delayed){
            stop();dirty=true;
            showError(String::fromUTF8("플러그인 설정을 읽을 수 없어 기존 파일을 유지했습니다. 플러그인 창에서 작업을 마친 뒤 다시 저장하세요."));return;
        }
        if(task.fault){
            stop();dirty=true;
            showError(String::fromUTF8("플러그인 응답이 중단되어 저장을 취소했습니다. 기존 파일은 유지됩니다."));return;
        }
        // Once all tracks describe the same revision, update the live cache.
        // The history knows the same sounds under the text they had before. Update it too, or
        // the next undo would look like a change of sound and load every plug-in again.
        auto inHistory=[this](const Track& t,auto&& visit){
            const bool master=&t==&project.master;
            for(auto* list:{&history,&future})for(auto& e:*list){
                auto put=[&](String& text,const String& before,const String& now){
                    if(text!=before)return;
                    e.bytes=e.bytes-jmin(e.bytes,before.getNumBytesAsUTF8())+now.getNumBytesAsUTF8();text=now;
                };
                if(master)visit(e.data.master,put);
                else for(auto& old:e.data.tracks)if(old.id==t.id)visit(old,put);
            }
        };
        auto copy=[&](Track& t,const Track& from){
            if(t.pluginState!=from.pluginState)inHistory(t,[&](Track& old,auto& put){
                if(old.instrument==t.instrument&&old.pluginXml==t.pluginXml)put(old.pluginState,t.pluginState,from.pluginState);});
            t.pluginState=from.pluginState;
            for(size_t i=0;i<t.inserts.size()&&i<from.inserts.size();++i){
                auto& fx=t.inserts[i];const auto& now=from.inserts[i].state;
                if(fx.state!=now)inHistory(t,[&](Track& old,auto& put){
                    for(auto& a:old.inserts)if(a.uid==fx.uid&&a.xml==fx.xml)put(a.state,fx.state,now);});
                fx.state=now;
            }
            for(size_t c=0;c<t.channels.size()&&c<from.channels.size();++c)
                for(size_t i=0;i<t.channels[c].inserts.size()&&i<from.channels[c].inserts.size();++i){
                    auto& fx=t.channels[c].inserts[i];const auto& now=from.channels[c].inserts[i].state;
                    if(fx.state!=now)inHistory(t,[&](Track& old,auto& put){
                        for(auto& strip:old.channels)for(auto& a:strip.inserts)if(a.uid==fx.uid&&a.xml==fx.xml)put(a.state,fx.state,now);});
                    fx.state=now;
                }
        };
        copy(project.master,task.data.master);
        for(size_t i=0;i<project.tracks.size();++i)copy(project.tracks[i],task.data.tracks[i]);
        for(auto& [key,w]:watches25){
            if(w.pending){
                const int row=audio.ownerIndex25(key);
                if(row>=-1&&row<(int)project.tracks.size())
                    settle27(row,row<0?project.master:project.tracks[(size_t)row]);
            }
            w.lastEdit=0;
        }
        showStatus(String::fromUTF8("미디어 복사 · 저장 파일 확인 중"));
        task.writing=std::async(std::launch::async,[file=task.file,snapshot=std::move(task.data)]() mutable {
            WriteAnswer25 answer;
            answer.result=writeVerifiedProject27(file,std::move(snapshot),answer.verified);
            return answer;
        });
    }catch(...){stop();showError(String::fromUTF8("프로젝트 저장 실패 · 저장 공간과 파일 권한을 확인하세요"));}
}
