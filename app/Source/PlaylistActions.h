// Arrangement menu and keyboard actions. Included once from Playlist.cpp
// within namespace hw so these use the same command guards as part edits.
void Arrangement::showSelectionStatus(){
    if(timeSelection.isEmpty())return;
    auto format=[](double value){return String(value,3).trimCharactersAtEnd("0").trimCharactersAtEnd(".");};
    studio.showStatus(ko("모든 트랙  ")+format(timeSelection.getStart())+ko(" – ")+format(timeSelection.getEnd())+" beats");
}

void Arrangement::rangeMenu(double at){
    const bool active=!timeSelection.isEmpty();
    const bool writable=active&&!recording(studio);
    PopupMenu menu;
    auto item=[&](Section code,const char* label,bool enabled){menu.addItem((int)code,ko(label),enabled);};
    item(Section::arranger,"Arranger 열기      Shift+R",!recording(studio));
    menu.addSeparator();
    if(active){
        menu.addSectionHeader(ko("모든 트랙 · ")+String(timeSelection.getLength(),3).trimCharactersAtEnd("0").trimCharactersAtEnd(".")+" beats");
        item(Section::copy,"구간 복사",true);
        item(Section::cut,"구간 잘라내고 당기기",writable);
        item(Section::duplicate,"뒤에 구간 복제",writable);
        item(Section::insert,"앞에 같은 길이의 빈 구간 삽입",writable);
    }else menu.addSectionHeader(ko("눈금을 드래그해 구간 선택"));
    item(Section::paste,"여기에 구간 삽입",songClipboard!=nullptr&&!recording(studio));
    if(active){
        item(Section::loop,"선택 구간 루프",writable&&timeSelection.getLength()>=1.);
        menu.addSeparator();
        item(Section::erase,"구간 비우기      Delete",writable);
        item(Section::remove,"구간 삭제 후 당기기      Shift+Delete",writable);
        item(Section::deselect,"구간 선택 해제      Esc",true);
    }
    menu.addSeparator();item(Section::marker,"마커 메뉴…",true);
    menu.showMenuAsync(PopupMenu::Options(),[safe=Component::SafePointer<Arrangement>(this),at,rev=studio.revision(),range=timeSelection](int r){
        if(!safe||!r||safe->studio.busy()||safe->studio.revision()!=rev||safe->timeSelection!=range)return;
        safe->editTime((Section)r,at);
    });
}

void Arrangement::editTime(Section command,double at){
    if(studio.busy())return;
    using E=sections::Error;
    auto report=[&](E reason){
        switch(reason){
            case E::ok:return true;
            case E::range:studio.showStatus(ko("곡의 시간 범위를 벗어납니다."));break;
            case E::capacity:studio.showStatus(ko("파트 또는 이벤트 수가 한도를 넘습니다."));break;
            case E::missing:studio.showStatus(ko("복사한 구간의 원래 트랙이 없습니다."));break;
            case E::shortPart:studio.showStatus(ko("잘린 조각이 너무 짧습니다. 경계를 조금 옮겨 보세요."));break;
        }
        return false;
    };
    if(command==Section::arranger){openArranger();return;}
    if(command==Section::marker){studio.markerMenu(at);return;}
    if(command==Section::deselect){timeSelection={};repaint();return;}
    auto& p=studio.project;
    auto range=timeSelection;
    const auto length=range.getLength();
    if(range.isEmpty()&&command!=Section::paste)return;
    if(command!=Section::copy&&!editable(studio))return;
    if(command==Section::loop){
        if(length<1.){studio.showStatus(ko("루프 길이는 최소 1 beat입니다."));return;}
        studio.setPatternMode(false);studio.checkpoint();
        p.loopStart=range.getStart();p.loopEnd=range.getEnd();p.loop=true;
        studio.audio.seek(p.loopStart);studio.changed(true);return;
    }
    const bool cut=command==Section::cut;
    const bool duplicate=command==Section::duplicate;
    const bool paste=command==Section::paste;
    const bool insert=command==Section::insert;
    auto payload=paste?songClipboard:std::shared_ptr<SongClipboard>{};
    if(cut||duplicate||command==Section::copy){
        payload=std::make_shared<SongClipboard>();
        if(!report(sections::copy(p,timeSelection,*payload)))return;
        if(command==Section::copy){
            songClipboard=payload;clipboard.reset();
            studio.showStatus(ko("모든 트랙의 구간 복사됨"));return;
        }
    }
    if(paste&&!payload)return;
    double added=0;
    if(duplicate||paste||insert){
        const double start=duplicate?range.getEnd():paste?jlimit(0.,65532.,at):range.getStart();
        range={start,start};added=insert?length:payload->length;
    }
    studio.pollEdits25(true);
    Project candidate;
    if(!report(sections::splice(p,candidate,range,added,cut?nullptr:payload.get(),command==Section::erase)))return;
    if(cut){songClipboard=payload;clipboard.reset();}
    studio.checkpoint();
    studio.editorWindow.reset();
    studio.setPatternMode(false);
    clearSelection();
    p=std::move(candidate);
    studio.selectedAudio=studio.selectedClip=-1;
    studio.piano.clearSelection();
    const double start=range.getStart();
    if(added>0)timeSelection={start,start+added};
    else if(command==Section::erase)timeSelection=range;
    const char* status=cut?"구간 잘라냄":paste?"구간 삽입됨":duplicate?"구간 복제됨":
        insert?"빈 구간 삽입됨":command==Section::erase?"구간 비움":"구간 삭제됨";
    studio.showStatus(ko(status));studio.changed(true);
    studio.audio.seek(start);showBeat(start);
}

bool Arrangement::foldedFolder(int ti)const{
    const auto& p=studio.project;
    return isPositiveAndBelow(ti,(int)p.tracks.size())&&folders21::collapsed(p,p.tracks[ti].folder).isNotEmpty();
}

void Arrangement::toggleFolder(String name){
    if(name.isEmpty())return;
    auto collapsed=studio.project.collapsedFolders;
    if(!collapsed.erase(name))collapsed.insert(name);
    setFolded(std::move(collapsed));
}

void Arrangement::setFolded(std::set<String> collapsed){
    auto& p=studio.project;
    if(p.collapsedFolders==collapsed||!editable(studio))return;
    studio.checkpoint();
    const int top=isPositiveAndBelow(firstTrack,(int)rows.size())?rows[firstTrack]:0;
    p.collapsedFolders=std::move(collapsed);
    clearSelection();
    resized();
    // Keep the same top track where possible. A folded Bus can also hide a
    // folder representative when the folder itself is opened.
    if(!rows.empty()){
        firstTrack=jmin((int)rows.size()-1,(int)(std::lower_bound(rows.begin(),rows.end(),top)-rows.begin()));
        trackScroll.reset();
    }
    if(auto* t=studio.track();t&&!rows.empty()&&rowIndex(studio.selectedTrack)>=(int)rows.size()){
        auto branch=folders21::collapsed(p,t->folder);
        auto representative=std::find_if(rows.begin(),rows.end(),[&](int ti){
            return folders21::contains(p.tracks[ti].folder,branch);
        });
        if(representative==rows.end())representative=std::find_if(rows.begin(),rows.end(),[&](int ti){
            return t->bus>0&&p.tracks[ti].bus==t->bus&&!foldedFolder(ti);
        });
        const auto ti=representative!=rows.end()?*representative:rows[firstTrack];
        studio.select(ti,p.tracks[ti].clips.empty()?-1:0);
    }
    studio.changed(true);repaint();
}

namespace {
constexpr int compactRows=200,tallRows=203,collapseFolders=204,expandFolders=205;
constexpr int rowPresets[]={36,54,70,100};
}

PopupMenu Arrangement::trackViewItems()const{
    PopupMenu menu;
    menu.addSectionHeader(ko("트랙 높이  ·  ")+String(rowHeight)+" px");
    const char* names[]={"좁게","기본","넓게","최대"};
    for(int i=0;i<4;++i)menu.addItem(compactRows+i,ko(names[i])+"    "+String(rowPresets[i])+" px",true,rowHeight==rowPresets[i]);
    const auto& p=studio.project;
    auto allFolders=folders21::all(p);
    const bool canFold=std::any_of(allFolders.begin(),allFolders.end(),[&](const auto& name){
        return !p.collapsedFolders.contains(name);
    });
    if(canFold||!p.collapsedFolders.empty()){
        menu.addSeparator();
        menu.addItem(collapseFolders,ko("폴더 모두 접기"),canFold&&!recording(studio));
        menu.addItem(expandFolders,ko("폴더 모두 펼치기"),!p.collapsedFolders.empty()&&!recording(studio));
    }
    return menu;
}

void Arrangement::trackViewMenu(){
    trackViewItems().showMenuAsync(PopupMenu::Options().withTargetScreenArea(localAreaToGlobal(Rectangle<int>(4,4,70,22))),
        [safe=Component::SafePointer<Arrangement>(this),rev=studio.revision()](int id){
            if(safe&&id&&safe->studio.revision()==rev)safe->applyTrackView(id);
        });
}

void Arrangement::applyTrackView(int id){
    if(studio.busy()||gesture!=Drag::none)return;
    if(id>=compactRows&&id<=tallRows){
        auto top=firstTrack;
        const int h=rowPresets[id-compactRows],selected=rowIndex(studio.selectedTrack);
        if(selected>=top&&selected<jmin((int)rows.size(),top+visibleRows()))
            top=jmax(top,selected-jmax(1,(getHeight()-rulerHeight-46)/h)+1);
        setRowHeight(h,top);
    }else if(id==collapseFolders||id==expandFolders){
        std::set<String> collapsed;
        if(id==collapseFolders)collapsed=folders21::all(studio.project);
        setFolded(std::move(collapsed));
    }
}

void Arrangement::selectHeaders(int ti,bool extend,bool toggle){
    const auto& tracks=studio.project.tracks;
    const auto& id=tracks[ti].id;
    if(extend||toggle){
        auto anchor=headerAnchor;
        if(anchor.isEmpty()&&studio.track())anchor=studio.track()->id;
        if(selectedHeaders.empty()&&anchor.isNotEmpty())selectedHeaders.insert(anchor);
        const auto first=std::find_if(rows.begin(),rows.end(),[&](int index){return tracks[index].id==anchor;});
        if(extend&&first!=rows.end()){
            if(!toggle)selectedHeaders.clear();
            const auto last=std::find(rows.begin(),rows.end(),ti);
            if(last!=rows.end())for(auto i=std::min(first,last);i<=std::max(first,last);++i)
                selectedHeaders.insert(tracks[*i].id);
            headerAnchor=anchor;
        }else if(!selectedHeaders.erase(id))selectedHeaders.insert(id);
        if(selectedHeaders.empty())selectedHeaders.insert(id);
    }else{
        selectedHeaders={id};headerAnchor=id;
    }
    parts.clear();timeSelection={};
}

void Arrangement::setFolder(const std::set<String>& ids,String name){
    if(!editable(studio)||ids.empty())return;
    auto& p=studio.project;
    if(!folders21::valid(name)&&!folders21::all(p).contains(name)){
        studio.showStatus(ko("경로는 최대 256자, 각 폴더 이름은 1~64자입니다."));return;
    }
    if(std::none_of(p.tracks.begin(),p.tracks.end(),[&](auto& t){return ids.count(t.id)&&t.folder!=name;}))return;
    studio.checkpoint();
    for(auto& t:p.tracks)if(ids.count(t.id))t.folder=name;
    folders21::reveal(p,name);
    folders21::prune(p);
    clearSelection();studio.changed(true);repaint();
    studio.showStatus(name.isEmpty()?ko("폴더에서 꺼냄"):ko("폴더에 추가됨 · ")+name);
}
void Arrangement::liftTracks(const std::set<String>& ids){
    if(!editable(studio)||ids.empty())return;
    auto& p=studio.project;
    bool changed=false;
    for(auto& t:p.tracks)if(ids.contains(t.id)&&t.folder.isNotEmpty()){
        if(!changed){studio.checkpoint();changed=true;}
        t.folder=folders21::parent(t.folder);
        folders21::reveal(p,t.folder);
    }
    if(!changed)return;
    folders21::prune(p);
    clearSelection();studio.changed(true);repaint();
    studio.showStatus(ko("선택한 트랙을 한 단계 위로 이동함"));
}
void Arrangement::moveFolder(String from,String to,bool dissolve){
    if(!editable(studio)||(!dissolve&&from==to))return;
    auto& p=studio.project;
    folders21::Plan plan;
    using F=folders21::Status;
    switch(folders21::remap(p,from,to,dissolve,plan)){
        case F::invalid:studio.showStatus(ko("경로는 최대 256자, 각 폴더 이름은 1~64자입니다."));return;
        case F::conflict:studio.showStatus(ko("같은 이름의 폴더가 있습니다. 이름이나 위치를 바꿔 주세요."));return;
        case F::recursive:studio.showStatus(ko("폴더를 자기 하위 폴더에 넣을 수 없습니다."));return;
        case F::missing:return;
        case F::ok:break;
    }
    studio.checkpoint();
    plan.commit(p);
    clearSelection();studio.changed(true);repaint();
    studio.showStatus(dissolve?ko("폴더 해제됨 · ")+from:ko("폴더 경로 변경됨 · ")+to);
}
void Arrangement::changeFolderFlag(String branch,bool solo){
    if(branch.isEmpty()||!editable(studio))return;
    auto& p=studio.project;
    const auto group=folders21::summary(p,branch);
    if(!group.count)return;
    const auto flag=solo?&Track::solo:&Track::mute;
    const bool on=(solo?group.soloed:group.muted)<group.count;
    studio.checkpoint();
    for(auto& row:p.tracks)if(folders21::contains(row.folder,branch))row.*flag=on;
    studio.mixerChanged();repaint();
    studio.showStatus(branch+"   ·   "+String(group.count)+ko("개 트랙 ")+(solo?"Solo":"Mute")+ko(on?" 켜짐":" 해제됨"));
}
void Arrangement::promptFolder(const std::set<String>& ids,String initial,String under){
    if(!editable(studio)||ids.empty())return;
    auto title=ko(initial.isNotEmpty()?"폴더 이름·경로 변경":under.isEmpty()?"새 폴더":"새 하위 폴더");
    auto label=under.isEmpty()?ko("경로  ·  /로 하위 폴더 구분"):under+"/";
    studio.inputValue(title,label,initial,
        [safe=Component::SafePointer<Arrangement>(this),ids,rev=studio.revision(),initial,under](String name){
            if(!safe||safe->studio.revision()!=rev||name.isEmpty()||name==initial)return;
            if(under.isNotEmpty())name=under+"/"+name;
            if(initial.isNotEmpty()){safe->moveFolder(initial,name,false);return;}
            if(!folders21::valid(name)){
                safe->studio.showStatus(ko("경로는 최대 256자, 각 폴더 이름은 1~64자입니다."));return;
            }
            if(folders21::all(safe->studio.project).contains(name)){
                safe->studio.showStatus(ko("이미 있는 폴더입니다. 폴더 목록에서 선택하세요."));return;
            }
            safe->setFolder(ids,name);
        });
}

void Arrangement::headerMenu(int ti,bool coloursOnly){
    const auto& p=studio.project;
    const auto& t=p.tracks[ti];
    const bool writable=!recording(studio);
    auto ids=selectedHeaders;
    if(ids.empty()||!ids.count(t.id))ids={t.id};
    PopupMenu menu,colours,folders;
    const char* names[]{"하늘","크림","파랑","분홍","연두","살구","민트","보라"};
    for(int i=0;i<8;++i){
        const auto c=studio_ui::trackColour(i);
        Image icon(Image::ARGB,16,16,true);
        Graphics g(icon);g.setColour(c);g.fillRoundedRectangle(1.f,1.f,14.f,14.f,3.f);
        colours.addItem(20+i,ko(names[i]),writable,ids.size()==1&&studio_ui::displayTrackColour(t.colour)==c,icon);
    }
    // Distinct IDs for paths, row-height presets and branch commands.
    // The project can have more than 100 destinations, including ancestors.
    enum class Action { put,child,fold,rename,dissolve,mute,solo };
    std::vector<std::pair<Action,String>> commands;
    auto command=[&](Action action,const String& branch){
        commands.emplace_back(action,branch);
        return 1000+(int)commands.size()-1;
    };
    if(coloursOnly)menu=colours;
    else{
        if(ids.size()>1)menu.addSectionHeader(String((int)ids.size())+ko("개 트랙 선택"));
        folders.addItem(6,ko("새 폴더…"),writable);
        auto active=folders21::collapsed(p,t.folder);
        if(active.isEmpty())active=t.folder;
        const auto known=folders21::all(p);
        if(active.isNotEmpty()&&folders21::valid(active))
            folders.addItem(command(Action::child,active),ko("새 하위 폴더…"),writable);
        if(!known.empty())folders.addSeparator();
        for(auto& option:known)
            folders.addItem(command(Action::put,option),option,writable,ids.size()==1&&option==t.folder);
        menu.addSubMenu(ko("트랙 색상"),colours,writable);
        menu.addSubMenu(ko("트랙 보기"),trackViewItems());
        menu.addSubMenu(ko("폴더에 넣기"),folders,writable);
        if(active.isNotEmpty()){
            auto branches=folders21::ancestors(active);
            PopupMenu manage;
            for(int i=branches.size();--i>=0;){
                const auto& branch=branches[i];
                const auto group=folders21::summary(p,branch);
                PopupMenu actions;
                actions.addItem(command(Action::fold,branch),ko(p.collapsedFolders.contains(branch)?"폴더 펼치기":"폴더 접기"));
                actions.addSeparator();
                actions.addItem(command(Action::mute,branch),ko(group.muted==group.count?"Mute 해제":"Mute 켜기"));
                actions.addItem(command(Action::solo,branch),ko(group.soloed==group.count?"Solo 해제":"Solo 켜기"));
                actions.addSeparator();
                actions.addItem(command(Action::rename,branch),ko("이름·경로 변경…"));
                actions.addItem(command(Action::dissolve,branch),ko("폴더 해제"));
                manage.addSubMenu(branch+"   ·   "+String(group.count)+ko("개"),actions);
            }
            menu.addSubMenu(ko("폴더 관리"),manage,writable);
        }
        if(std::any_of(p.tracks.begin(),p.tracks.end(),[&](const auto& row){return ids.contains(row.id)&&row.folder.isNotEmpty();}))
            menu.addItem(9,ko("폴더에서 꺼내기    Cmd/Ctrl+Shift+G"),writable);
        menu.addSeparator();
        menu.addItem(5,"Automation",writable);
        menu.addItem(4,"Mixer");
        menu.addItem(2,ko("트랙 복제"),p.tracks.size()<limits21::tracks&&writable);
        menu.addItem(3,ko("이름 변경"));
        menu.addSeparator();menu.addItem(1,ko("트랙 삭제"),writable);
    }
    menu.showMenuAsync(PopupMenu::Options(),
        [safe=Component::SafePointer<Arrangement>(this),ids,commands=std::move(commands),id=t.id,rev=studio.revision()](int r){
            if(!r||!safe||safe->studio.revision()!=rev)return;
            auto& s=safe->studio;
            if(s.busy()||!s.track()||s.track()->id!=id)return;
            if(r==3){s.showTrackInspector(true);s.trackName.grabKeyboardFocus();s.trackName.selectAll();return;}
            if(r==4){s.openMixer();return;}
            if(r>=compactRows&&r<=expandFolders){safe->applyTrackView(r);return;}
            if(!editable(s))return;
            if(r==1)s.deleteTrack();
            if(r==2)s.duplicateTrack();
            if(r==5)s.editAutomationTrack(s.selectedTrack);
            if(r==6)safe->promptFolder(ids);
            if(r==9)safe->liftTracks(ids);
            if(isPositiveAndBelow(r-1000,(int)commands.size())){
                const auto& [action,branch]=commands[(size_t)(r-1000)];
                switch(action){
                    case Action::put:safe->setFolder(ids,branch);break;
                    case Action::child:safe->promptFolder(ids,{},branch);break;
                    case Action::fold:safe->toggleFolder(branch);break;
                    case Action::rename:safe->promptFolder(ids,branch);break;
                    case Action::dissolve:safe->moveFolder(branch,{},true);break;
                    case Action::mute:case Action::solo:safe->changeFolderFlag(branch,action==Action::solo);break;
                }
                return;
            }
            if(r>=20&&r<28){
                s.checkpoint();
                for(auto& row:s.project.tracks)if(ids.count(row.id))row.colour=studio_ui::trackColour(r-20);
                s.changed(true);
            }
        });
}

// Arranger uses the same boundaries as the export dialog. A marker after
// the final part is still a useful endpoint; it has no material of its own.
namespace {
String beatLabel(double value){
    return String(value,8).trimCharactersAtEnd("0").trimCharactersAtEnd(".");
}
Colour markerTint(const Marker& m){
    return isPositiveAndBelow(m.colour,8)?studio_ui::trackColour(m.colour):accent;
}
struct ArrangerRow {
    int source;
    double end;
    Marker mark;
    Range<double> span()const{return {mark.beat,jmax(mark.beat,end)};}
    bool active()const{return sections::before(mark.beat,end);}
};
std::vector<ArrangerRow> arrangeRows(const Project& p){
    std::vector<ArrangerRow> result;
    result.reserve(p.markers.size());
    for(int i=0;i<(int)p.markers.size();++i)result.push_back({i,0,p.markers[i]});
    std::stable_sort(result.begin(),result.end(),[](auto& a,auto& b){return a.mark.beat<b.mark.beat;});
    const auto last=jmin(65536.,p.endBeat(false));
    for(size_t i=0;i<result.size();++i)
        result[i].end=i+1<result.size()?result[i+1].mark.beat:last;
    return result;
}

using RenameMap=std::map<patterns::Part,String>;
RenameMap numberedNames(const Project& p,const patterns::Parts& parts,const String& title){
    RenameMap names;
    if(title.trim().isEmpty()||parts.empty())return names;
    std::vector<patterns::Part> order(parts.begin(),parts.end());
    if(std::any_of(order.begin(),order.end(),[&](auto k){return !patterns::valid(p,k);}))return {};
    std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){
        return patterns::start(p,a)<patterns::start(p,b);
    });
    std::map<std::pair<int,String>,String> shared;
    int next=1;
    for(auto [ti,ci]:order){
        auto label=title.trim()+" "+String(next).paddedLeft('0',2);
        if(ci>=0){
            auto& link=p.tracks[ti].clips[ci].patternId;
            if(link.isNotEmpty()){
                if(!shared.emplace(std::make_pair(ti,link),label).second)continue;
                ++next;continue;
            }
        }
        names[{ti,ci}]=label;
        ++next;
    }
    if(!shared.empty())for(int ti=0;ti<(int)p.tracks.size();++ti){
        const auto& clips=p.tracks[ti].clips;
        for(int ci=0;ci<(int)clips.size();++ci){
            if(clips[ci].patternId.isEmpty())continue;
            const auto it=shared.find({ti,clips[ci].patternId});
            if(it!=shared.end())names[{ti,ci}]=it->second;
        }
    }
    std::erase_if(names,[&](const auto& pair){
        auto [ti,ci]=pair.first;
        const auto& t=p.tracks[ti];
        return (ci>=0?t.clips[ci].name:t.audioClips[-2-ci].name)==pair.second;
    });
    return names;
}
}

void Arrangement::renameParts(){
    if(!editable(studio)||gesture!=Drag::none||!timeSelection.isEmpty())return;
    refreshSelection();
    if(parts.empty()){studio.showStatus(ko("이름을 바꿀 파트를 선택하세요."));return;}
    if(parts.size()==1){focusPart(*parts.begin());studio.renamePart();return;}
    studio.inputValue(ko("선택 파트 이름 변경"),ko("공통 이름 · 시간순 번호 추가, 연결 파트는 같은 이름"),{},
        [safe=Component::SafePointer<Arrangement>(this),rev=studio.revision(),picked=parts](String title){
            if(!safe||safe->studio.revision()!=rev||picked!=safe->parts||!editable(safe->studio))return;
            auto& s=safe->studio;
            if(title.length()>120){s.showStatus(ko("공통 이름은 최대 120자입니다."));return;}
            auto changes=numberedNames(s.project,picked,title);
            if(changes.empty())return;
            s.checkpoint();
            for(auto& [part,name]:changes){
                auto& row=s.project.tracks[part.first];
                if(part.second>=0)row.clips[part.second].name=name;
                else row.audioClips[-2-part.second].name=name;
            }
            s.changed(true);s.showStatus(ko("파트 ")+String((int)changes.size())+ko("개 이름 변경됨"));
        });
}

void Arrangement::paintSections(Graphics& g){
    const auto& p=studio.project;
    if(p.markers.empty())return;
    if(markerRevision!=studio.revision()){
        sortedMarkers=p.markers;
        std::stable_sort(sortedMarkers.begin(),sortedMarkers.end(),[](auto& a,auto& b){return a.beat<b.beat;});
        markerRevision=studio.revision();
    }
    const auto dirty=g.getClipBounds();
    if(dirty.getY()>=rulerHeight)return;
    auto it=std::upper_bound(sortedMarkers.begin(),sortedMarkers.end(),beatAt(dirty.getX()),
        [](double beat,const Marker& mark){return beat<mark.beat;});
    if(it!=sortedMarkers.begin())--it;
    int last=-1;
    for(;it!=sortedMarkers.end();++it){
        const int x=labelWidth+roundToInt((it->beat-offset)*beatWidth);
        if(x>dirty.getRight())break;
        // The final marker's label has a bounded width so the lane doesn't
        // imply that the last section extends into empty timeline space.
        int end=std::next(it)==sortedMarkers.end()?x+117:
                labelWidth+roundToInt((std::next(it)->beat-offset)*beatWidth);
        if(end<labelWidth||end<dirty.getX()||x==last)continue;
        last=x;
        auto tint=markerTint(*it);
        const int width=jmin(end,getWidth()-14)-x;
        if(width<1)continue;
        g.setColour(tint.withAlpha(.16f));g.fillRect(x,15,width,14);
        g.setColour(tint);g.drawVerticalLine(x,4,30);
        if(width>=25)text(g,it->name,{x+4,15,jmin(width-7,150),14},13,tint);
    }
}

class Arrangement::ArrangerView final : public Component, private ListBoxModel, private Timer {
    Arrangement& owner;
    Studio& studio;
    std::vector<ArrangerRow> entries;
    ListBox list{"Arranger"};
    TextEditor title,position;
    TextButton add{ko("+ 새 구간")},current{ko("현재 위치")},range{ko("눈금 범위")},apply{ko("적용")},
               remove{ko("마커 삭제")},select{ko("구간 선택")},loop{ko("루프")},duplicate{ko("뒤에 복제")},
               earlier{ko("앞으로")},later{ko("뒤로")};
    std::array<TextButton,8> colours;
    int tint=-1;
    Range<double> creation;
    uint64_t revision=0;
    bool updating=false,inserting=true;
    String info;
    double extent=1;
    Rectangle<int> strip;
    bool warning=false;
    const ArrangerRow* selected()const{
        const int k=list.getSelectedRow();
        return !inserting&&isPositiveAndBelow(k,(int)entries.size())?&entries[k]:nullptr;
    }
    void status(const String& s,bool error=false){info=s;warning=error;repaint();}
    bool ready(){
        if(revision!=studio.revision()){
            reload(studio.audio.position());
            status(ko("프로젝트가 변경됐습니다. 구간을 다시 확인하세요."),true);
            return false;
        }
        if(owner.gesture!=Drag::none||studio.busy()||recording(studio)){
            status(ko("녹음이나 편집을 마친 뒤 다시 시도하세요."),true);
            return false;
        }
        return true;
    }
    void setTint(int index){
        tint=index;
        for(int i=0;i<8;++i){
            colours[i].setButtonText(i==index?String::fromUTF8("●"):String());
            colours[i].setToggleState(i==index,dontSendNotification);
        }
    }
    void showEntry(){
        const auto* e=selected();
        inserting=e==nullptr;
        const auto i=list.getSelectedRow();
        title.setText(e?e->mark.name:String(),false);
        const double at=e?e->mark.beat:jlimit(0.,65536.,std::round(studio.audio.position()/studio.snap)*studio.snap);
        position.setText(beatLabel(at),false);
        creation={};
        setTint(e?e->mark.colour:(int)(entries.size()%8));
        remove.setEnabled(e!=nullptr);select.setEnabled(e!=nullptr);
        loop.setEnabled(e&&e->span().getLength()>=1.&&e->mark.beat<=65532.);
        duplicate.setEnabled(e&&e->active());
        earlier.setEnabled(e&&e->active()&&i>0&&entries[i-1].active());
        later.setEnabled(e&&e->active()&&i+1<(int)entries.size()&&entries[i+1].active());
        apply.setButtonText(ko(e?"적용":"추가"));
        select.setButtonText(ko(e&&!e->active()?"이동":"구간 선택"));
        updateLoop();
        if(e&&e->active()){
            const auto seconds=studio.project.secondsAt(e->end)-studio.project.secondsAt(e->mark.beat);
            status(beatLabel(e->span().getLength())+ko(" beats   ·   ")+String(seconds,2)+ko("초"));
        }else status(ko(e?"다음 구간과 겹치거나 곡 끝에 있는 마커입니다.":"구간 이름과 시작 위치를 입력하세요."));
    }
    void updateLoop(){
        auto* e=selected();
        const auto& p=studio.project;
        loop.setToggleState(e&&p.loop&&!studio.inPatternMode()&&std::abs(p.loopStart-e->mark.beat)<sections::eps&&
                            std::abs(p.loopEnd-e->end)<sections::eps,dontSendNotification);
    }
    void reload(double at){
        const ScopedValueSetter<bool> guard(updating,true);
        revision=studio.revision();entries=arrangeRows(studio.project);
        extent=jmax(1.,studio.project.endBeat(false),entries.empty()?0.:entries.back().mark.beat);
        list.deselectAllRows();list.updateContent();
        list.setVisible(!entries.empty());
        inserting=entries.empty();
        if(!entries.empty()){
            auto row=std::upper_bound(entries.begin(),entries.end(),at+sections::eps,
                                      [](double beat,const auto& entry){return beat<entry.mark.beat;});
            const int i=jmax(0,(int)(row-entries.begin())-1);
            list.selectRow(i);list.scrollToEnsureRowIsOnscreen(i);
        }
        showEntry();list.repaint();
    }
    void newEntry(bool fromRange){
        if(!ready())return;
        const auto span=owner.timeSelection;
        if(fromRange&&span.isEmpty()){status(ko("Playlist에서 마디 눈금을 드래그하세요."),true);return;}
        inserting=true;list.deselectAllRows();showEntry();
        if(fromRange){
            creation=span;position.setText(beatLabel(span.getStart()),false);
            status(ko("선택 끝에 마커가 없으면 경계를 추가합니다."));
        }
        if(isShowing())title.grabKeyboardFocus();
    }
    void edit(bool deleting){
        if(!ready())return;
        const auto* e=selected();
        if(deleting&&!e)return;
        auto& p=studio.project;
        const auto raw=position.getText().trim();
        const String name=title.getText().trim();
        double at=deleting?e->mark.beat:raw.getDoubleValue();
        if(!deleting){
            if(name.isEmpty()){status(ko("구간 이름을 입력하세요."),true);return;}
            if(raw.isEmpty()||!raw.containsOnly("0123456789.")||raw=="."||
               raw.indexOfChar('.')!=raw.lastIndexOfChar('.')||at>65536){
                status(ko("시작 위치는 0~65536 beat입니다."),true);return;
            }
            if(e&&raw==beatLabel(e->mark.beat))at=e->mark.beat;
            if(e&&at==e->mark.beat&&name==e->mark.name&&tint==e->mark.colour)return;
        }
        auto findAt=[&](double beat){
            for(int i=0;i<(int)p.markers.size();++i)
                if((!e||e->source!=i)&&std::abs(p.markers[i].beat-beat)<sections::eps)return i;
            return -1;
        };
        if(!deleting&&findAt(at)>=0&&(!e||at!=e->mark.beat)){
            status(ko("같은 위치의 마커를 목록에서 선택해 수정하세요."),true);return;
        }
        const bool bounded=!deleting&&!creation.isEmpty()&&std::abs(at-creation.getStart())<sections::eps;
        if(bounded){
            at=creation.getStart();
            for(auto& m:p.markers)if(sections::before(at,m.beat)&&sections::before(m.beat,creation.getEnd())){
                status(ko("범위 안에 다른 마커가 있습니다."),true);return;
            }
        }
        const bool endMarker=bounded&&findAt(creation.getEnd())<0&&
                       std::abs(creation.getEnd()-p.endBeat(false))>sections::eps;
        if(!deleting&&!e&&p.markers.size()+(endMarker?2:1)>65536){
            status(ko("마커 한도에 도달했습니다."),true);return;
        }
        studio.checkpoint();
        if(deleting)p.markers.erase(p.markers.begin()+e->source);
        else if(e)p.markers[e->source]={at,name,tint};
        else{
            p.markers.push_back({at,name,tint});
            if(endMarker)p.markers.push_back({creation.getEnd(),ko("경계"),-1});
        }
        std::stable_sort(p.markers.begin(),p.markers.end(),[](auto& x,auto& y){return x.beat<y.beat;});
        studio.changed(true);
        reload(at);owner.showBeat(at);
        status(ko(deleting?"마커 삭제됨 · 파트 유지":"구간 저장됨"));
        if(isShowing())grabKeyboardFocus();
    }
    void navigate(bool looping){
        if(!ready()||!selected())return;
        auto entry=*selected();
        const bool disable=looping&&loop.getToggleState();
        if(looping&&!loop.isEnabled())return;
        owner.clearSelection();
        studio.setPatternMode(false);
        owner.timeSelection=entry.span();
        if(disable){
            studio.checkpoint();studio.project.loop=false;studio.changed(true);
        }else if(looping)owner.editTime(Section::loop,entry.mark.beat);
        studio.seekFromTimeline(entry.mark.beat);
        if(looping)reload(entry.mark.beat);
        status(ko(looping?disable?"루프 꺼짐":"선택 구간 루프 켜짐":entry.active()?"Playlist 구간 선택됨":"마커로 이동함"));
    }
    void arrange(int direction){
        if(!ready()||!selected()||!selected()->active())return;
        const auto source=*selected();
        const int i=list.getSelectedRow(),j=i+direction;
        if(!isPositiveAndBelow(j,(int)entries.size())||!entries[j].active())return;
        auto& p=studio.project;
        if(std::any_of(p.tracks.begin(),p.tracks.end(),[](auto& t){return t.frozenFile.isNotEmpty();})){
            status(ko("모든 트랙의 Freeze를 먼저 해제하세요."),true);return;
        }
        const double start=entries[jmin(i,j)].mark.beat;
        const double end=entries[jmax(i,j)].end;
        for(int k=jmin(i,j);k<=jmax(i,j);++k){
            if(k>0&&!sections::before(entries[k-1].mark.beat,entries[k].mark.beat)){
                status(ko("같은 위치에 마커가 여러 개 있습니다."),true);return;
            }
        }
        studio.pollEdits25(true);
        using E=sections::Error;
        Project candidate;
        E result;
        double at=start;
        if(direction==0){
            SongClipboard data;
            result=sections::copy(p,source.span(),data);
            if(result==E::ok)result=sections::splice(p,candidate,{end,end},data.length,&data);
            at=end;
        }else{
            result=sections::exchange(p,candidate,start,entries[jmax(i,j)].mark.beat,end);
            if(direction>0)at+=entries[j].span().getLength();
        }
        if(result!=E::ok){
            status(ko(result==E::shortPart?"경계에서 매우 짧은 조각이 생겨 편집할 수 없습니다.":
                      result==E::capacity?"파트 또는 이벤트 수가 한도를 넘습니다.":
                      "곡 길이와 구간 경계를 확인하세요."),true);return;
        }
        studio.checkpoint();
        studio.editorWindow.reset();
        studio.setPatternMode(false);
        owner.clearSelection();
        p=std::move(candidate);
        studio.selectedAudio=studio.selectedClip=-1;
        studio.piano.clearSelection();
        owner.timeSelection={at,at+source.span().getLength()};
        studio.changed(true);studio.seekFromTimeline(at);
        reload(at);
        status(ko(direction?"구간 순서 변경됨 · 모든 트랙":"구간 복제됨 · 모든 트랙"));
    }
    int getNumRows()override{return (int)entries.size();}
    void paintListBoxItem(int i,Graphics& g,int w,int h,bool active)override{
        if(!isPositiveAndBelow(i,(int)entries.size()))return;
        const auto& e=entries[i];
        const auto colour=markerTint(e.mark);
        g.fillAll(active?studio_ui::selection:i%2?panel:bg);
        g.setColour(colour);g.fillRoundedRectangle(0,2,4.f,h-4.f,1.f);
        text(g,String(studio.project.barNumber(e.mark.beat)),{14,0,64,h},14,colour);
        text(g,beatLabel(e.mark.beat),{80,0,82,h},13,ink);
        text(g,e.mark.name,{171,0,w-277,h},15,ink);
        text(g,e.active()?beatLabel(e.span().getLength()):String("-"),{w-102,0,90,h},14,colour,Justification::centredRight);
    }
    void selectedRowsChanged(int i)override{
        if(!updating&&i>=0){inserting=false;showEntry();}
    }
    void listBoxItemDoubleClicked(int,const MouseEvent&)override{navigate(false);}
    void returnKeyPressed(int)override{navigate(false);}
    void timerCallback()override{
        if(studio.revision()!=revision)reload(selected()?selected()->mark.beat:studio.audio.position());
        range.setEnabled(!owner.timeSelection.isEmpty());
        updateLoop();
    }
public:
    explicit ArrangerView(Arrangement& a):owner(a),studio(a.studio){
        setComponentID("arranger");setWantsKeyboardFocus(true);
        auto child=[this](Component& c,const String& id){
            addAndMakeVisible(c);c.setComponentID("arr"+id);
            if(auto* b=dynamic_cast<TextButton*>(&c))b->setWantsKeyboardFocus(false);
        };
        child(list,"List");child(title,"Name");child(position,"Beat");child(add,"New");child(current,"Current");
        child(range,"Range");child(apply,"Apply");child(remove,"Remove");child(select,"Select");child(loop,"Loop");
        child(duplicate,"Duplicate");child(earlier,"Earlier");child(later,"Later");
        list.setModel(this);list.setRowHeight(38);
        list.setColour(ListBox::backgroundColourId,bg);list.setOutlineThickness(1);
        list.setColour(ListBox::outlineColourId,line);
        title.setTextToShowWhenEmpty(ko("Intro, A, 후렴 등"),studio_ui::keyWhite);
        position.setInputRestrictions(16,"0123456789.");title.setInputRestrictions(120);
        for(auto* field:{&title,&position}){
            field->setFont(FontOptions(15));field->setJustification(Justification::centredLeft);field->setSelectAllWhenFocused(true);
            field->onReturnKey=[this]{edit(false);};
            field->onEscapeKey=[this]{reload(studio.audio.position());if(isShowing())grabKeyboardFocus();};
        }
        const char* names[]{"하늘","크림","파랑","분홍","연두","살구","민트","보라"};
        for(int i=0;i<8;++i){
            auto& b=colours[i];child(b,"Colour"+String(i));
            b.setColour(TextButton::buttonColourId,studio_ui::trackColour(i));
            b.setColour(TextButton::buttonOnColourId,studio_ui::trackColour(i));
            b.setColour(TextButton::textColourOnId,studio_ui::keyBlack);
            b.setTooltip(ko(names[i]));b.setTitle(ko(names[i]));b.onClick=[this,i]{setTint(i);};
        }
        add.onClick=[this]{newEntry(false);};
        range.onClick=[this]{newEntry(true);};
        current.onClick=[this]{position.setText(beatLabel(studio.audio.position()),false);creation={};};
        select.onClick=[this]{navigate(false);};loop.onClick=[this]{navigate(true);};
        remove.onClick=[this]{edit(true);};apply.onClick=[this]{edit(false);};
        earlier.onClick=[this]{arrange(-1);};later.onClick=[this]{arrange(1);};duplicate.onClick=[this]{arrange(0);};
        range.setTooltip(ko("Playlist에서 선택한 눈금 범위에 새 구간 만들기"));
        earlier.setTooltip(ko("앞 구간과 순서 바꾸기\n모든 트랙과 Automation, BPM, 박자가 함께 이동합니다."));
        later.setTooltip(ko("뒤 구간과 순서 바꾸기\n경계에 걸친 파트는 나뉩니다."));
        duplicate.setTooltip(ko("선택한 구간을 바로 뒤에 독립 복제\n모든 트랙과 이후 마커가 밀려납니다."));
        remove.setTooltip(ko("마커만 지웁니다. 트랙 내용은 유지됩니다."));
        loop.setTooltip(ko("선택한 구간을 Song 루프로 지정하거나 해제"));
        apply.setColour(TextButton::buttonColourId,accent);apply.setColour(TextButton::textColourOffId,bg);
        setSize(890,476);
        range.setEnabled(!owner.timeSelection.isEmpty());
        reload(studio.audio.position());startTimerHz(5);
    }
    ~ArrangerView()override{stopTimer();list.setModel(nullptr);}
    void resized()override{
        const int x=getWidth()-269,w=254,b=getHeight()-48;
        strip={14,13,x-44,40};
        list.setBounds(14,88,x-44,b-99);
        select.setBounds(14,b,106,31);loop.setBounds(126,b,78,31);
        earlier.setBounds(x-288,b,73,31);later.setBounds(x-209,b,73,31);duplicate.setBounds(x-130,b,100,31);
        add.setBounds(x,14,126,30);range.setBounds(x+134,14,120,30);
        title.setBounds(x,78,w,30);position.setBounds(x,142,w-103,30);current.setBounds(x+w-97,142,97,30);
        for(int i=0;i<8;++i)colours[i].setBounds(x+i*32,207,30,27);
        remove.setBounds(x,b,106,31);apply.setBounds(x+114,b,w-114,31);
    }
    void paint(Graphics& g)override{
        const int x=getWidth()-269,b=getHeight()-48;
        g.fillAll(bg);g.setColour(panel);g.fillRect(x-15,0,284,getHeight());
        g.setColour(studio_ui::keyBlack);g.fillRoundedRectangle(strip.toFloat(),3);
        int last=-1;
        for(const auto& e:entries){
            const int l=strip.getX()+roundToInt(e.mark.beat*strip.getWidth()/extent);
            const int r=strip.getX()+roundToInt(e.end*strip.getWidth()/extent);
            if(l==last)continue;
            last=l;
            const auto colour=markerTint(e.mark);
            g.setColour(colour.withAlpha(&e==selected()?.46f:.2f));g.fillRect(l,strip.getY(),jmax(1,r-l-1),strip.getHeight());
            g.setColour(colour);g.fillRect(l,strip.getY(),jmax(1,r-l-1),3);
            if(r-l>=28)text(g,e.mark.name,{l+6,strip.getY()+1,r-l-13,strip.getHeight()},14,ink);
        }
        text(g,ko("마디"),{28,56,62,29},13,accent);text(g,"Beat",{94,56,70,29},13,accent);
        text(g,ko("구간"),{185,56,120,29},13,accent);
        text(g,ko("길이 (beat)"),{x-149,56,100,29},13,accent,Justification::centredRight);
        if(entries.empty()){
            text(g,ko("첫 구간의 이름과 시작 위치를 입력하세요."),list.getBounds(),15,studio_ui::keyWhite,Justification::centred);
            text(g,ko("Arranger"),strip.reduced(12,0),15,ink);
        }
        text(g,ko("구간 이름"),{x,49,230,26},14,ink);text(g,ko("시작 위치 (beat)"),{x,113,230,26},14,ink);
        text(g,ko("구간 색상"),{x,177,230,26},14,ink);
        g.setColour(warning?studio_ui::warning:accent);g.setFont(FontOptions(14));
        g.drawFittedText(info,{x,248,251,55},Justification::topLeft,3);
        text(g,ko("순서 변경 · 복제는 모든 트랙에 적용"),{x,b-40,253,29},13,studio_ui::keyWhite);
    }
    void mouseDown(const MouseEvent& e)override{
        if(!strip.contains(e.getPosition())||entries.empty()||!ready())return;
        const double at=(e.x-strip.getX())*extent/strip.getWidth();
        auto it=std::upper_bound(entries.begin(),entries.end(),at+.5*extent/strip.getWidth(),
                                 [](double time,const auto& item){return time<item.mark.beat;});
        if(it==entries.begin())return;
        const int index=(int)(it-entries.begin())-1;
        list.selectRow(index);list.scrollToEnsureRowIsOnscreen(index);
        navigate(false);
    }
    bool keyPressed(const KeyPress& key)override{
        if(dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent()))return false;
        const auto code=key.getKeyCode();
        if(key==KeyPress::escapeKey||(code=='R'&&key.getModifiers().getRawFlags()==ModifierKeys::shiftModifier)){
            if(auto* w=findParentComponentOfClass<DocumentWindow>())w->closeButtonPressed();
            return true;
        }
        if(key==KeyPress::returnKey){navigate(false);return true;}
        if(key==KeyPress::spaceKey){if(ready())studio.togglePlayback();return true;}
        if(key.getModifiers().isCommandDown()&&!key.getModifiers().isAltDown()){
            if(code=='D'&&!key.getModifiers().isShiftDown()){arrange(0);return true;}
            if(code=='Z'||code=='Y'){
                if(ready()){
                    const double at=selected()?selected()->mark.beat:studio.audio.position();
                    if(key.getModifiers().isShiftDown()||code=='Y')studio.redo();else studio.undo();
                    reload(at);
                }
                return true;
            }
        }
        return false;
    }
};

Component* Arrangement::makeArranger(){return new ArrangerView(*this);}
void Arrangement::openArranger(){
    if(gesture!=Drag::none||!editable(studio))return;
    if(studio.settingsWindow&&dynamic_cast<ArrangerView*>(studio.settingsWindow->getContentComponent())){
        studio.settingsWindow->toFront(true);return;
    }
    studio.openUtility(ko("Arranger · 곡 구간"),makeArranger());
    studio.settingsWindow->setResizeLimits(768,422,2200,1440);
}
