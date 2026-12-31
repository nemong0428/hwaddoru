#pragma once
#include "Studio.h"
#include "Patterns.h"
#include "Mpe22.h"
#include <optional>
#include <limits>

namespace hw::notes18 {
using namespace juce;
inline String k(const char* s){return String::fromUTF8(s);}

struct Transform {
    int transpose=0,velocity=0,shift=0,length=100,stretch=100,probability=0;
    bool reverse=false;
    int fixedTicks=0,fixedVelocity=0,anchor=0;
    bool spacingOnly=false;
    bool apply(std::vector<Note>& notes,double boundary) const {
        if(notes.empty())return false;
        double first=boundary,last=0;
        for(const auto& n:notes){first=jmin(first,n.start);last=jmax(last,n.start+n.length);}
        for(auto& n:notes){
            // Preserve unedited sub-tick positions, velocities and per-note
            // expression exactly, including notes imported at higher PPQ.
            if(reverse||stretch!=100||shift){
                const double pos=reverse?last-(n.start+n.length):n.start-first;
                n.start=first+pos*(stretch*.01)+shift/960.;
            }
            const double minimum=jmin(.01,n.length);
            const auto newLength=fixedTicks?fixedTicks/960.:
                n.length*(length*.01)*(spacingOnly?1.:stretch*.01);
            n.start+=(n.length-newLength)*anchor*.5;
            n.length=newLength;
            n.pitch+=transpose;
            if(n.pitch<0||n.pitch>127||n.start< -1e-8||n.length<minimum-1.e-8||n.start+n.length>boundary+1.e-8)return false;
            n.start=jmax(0.,n.start);
            n.length=jmin(n.length,boundary-n.start);
            if(fixedVelocity)n.velocity=fixedVelocity/127.f;
            else if(velocity)n.velocity=jlimit(1,127,roundToInt(n.velocity*127)+velocity)/127.f;
            if(probability)n.probability=probability;
        }
        return true;
    }
};
struct Entry {File file;String title;};
struct Library {
    File root;
    std::vector<Entry> entries;
    static constexpr size_t limit=256, capacity=8192;
    static constexpr int maxBytes=2*1024*1024;
    bool safe()const{return root!=File()&&!root.isSymbolicLink()&&!root.getParentDirectory().isSymbolicLink();}
    static bool titleOK(const String& title){
        if(title.isEmpty()||title.length()>40||title.containsAnyOf("/\\\r\n\t")||title=="."||title=="..")return false;
        for(auto c:title)if(c<32||c==127||(c>=0x202a&&c<=0x202e)||(c>=0x2066&&c<=0x2069))return false;
        return true;
    }
    bool refresh(){
        entries.clear();
        if(!safe())return false;
        if(!root.exists())return true;
        if(!root.isDirectory())return false;
        int inspected=0;
        for(const auto& item:RangedDirectoryIterator(root,false,"*.hwmotif",File::findFiles)){
            if(++inspected>512||entries.size()>=limit)break;
            const auto f=item.getFile();
            if(f.isSymbolicLink()||f.getSize()>maxBytes||!f.getFileName().startsWith("phrase-"))continue;
            FileInputStream input(f);const auto head=input.readNextLine();
            if(!head.startsWith("HW-MOTIF-1 ")||!titleOK(head.substring(11)))continue;
            entries.push_back({f,head.substring(11)});
        }
        std::sort(entries.begin(),entries.end(),[](const auto& a,const auto& b){return a.title.compareNatural(b.title)<0;});
        return true;
    }
    bool owns(const Entry& entry)const{
        const auto& f=entry.file;
        return safe()&&f.getParentDirectory()==root&&f.getFileName().startsWith("phrase-")&&
            f.hasFileExtension("hwmotif")&&!f.isSymbolicLink()&&f.existsAsFile()&&f.getSize()<=maxBytes;
    }
    bool erase(const Entry& entry)const{
        if(!owns(entry))return false;
        // Allow a broken motif to be removed, but only if its header still matches the selection.
        if(FileInputStream(entry.file).readNextLine()!="HW-MOTIF-1 "+entry.title)return false;
        return entry.file.deleteFile();
    }
    std::optional<std::vector<Note>> load(const Entry& entry)const{
        const auto f=entry.file;
        if(!owns(entry))return {};
        FileInputStream input(f);
        if(input.readNextLine()!="HW-MOTIF-1 "+entry.title)return {};
        const auto data=parseJSON(input.readEntireStreamAsString());
        if(!data.isArray()||data.size()<1||data.size()>(int)capacity)return {};
        std::vector<Note> notes;
        double earliest=65537;
        for(const auto& v:*data.getArray()){
            if(!v.isArray()||(v.size()!=7&&v.size()!=9&&v.size()!=11)||!v[5].isBool()||!v[2].isInt()||!v[6].isInt())return {};
            for(int i:{0,1,3,4})
                if(!(v[i].isInt()||v[i].isDouble()||v[i].isInt64())||!std::isfinite((double)v[i]))return {};
            Note n{(double)v[0],(double)v[1],(int)v[2],(float)v[3],(float)v[4],(bool)v[5],(int)v[6]};
            if(n.start<0||n.length<1.e-7||n.start+n.length>65536.000001||!isPositiveAndBelow(n.pitch,128)||
               n.velocity<=0||n.velocity>1||std::abs(n.pan)>1||n.probability<1||n.probability>100)return {};
            if(v.size()==11){
                if(!v[9].isInt()||(int)v[9]<2||(int)v[9]>8||!(v[10].isDouble()||v[10].isInt())||!((double)v[10]>=0&&(double)v[10]<=1))return {};
                n.repeat=v[9];n.repeatEnd=(float)(double)v[10];
            }
            if(v.size()==9||(v.size()==11&&(!v[7].isInt()||(int)v[7]!=0))){
                if(!v[7].isInt()||!mpe22::member((int)v[7])||!v[8].isArray()||v[8].size()>256)return {};
                n.mpe=v[7];
                for(auto& e:*v[8].getArray()){
                    if(!e.isArray()||e.size()!=3||!e[0].isInt()||!e[1].isInt()||!e[2].isInt()||
                       !isPositiveAndBelow((int)e[0],65536)||mpe22::lane(e[1])<0||
                       !isPositiveAndBelow((int)e[2],mpe22::high((int)e[1])+1))return {};
                    mpe22::insert(n,{(uint16_t)(int)e[0],(uint8_t)(int)e[1],(uint16_t)(int)e[2]});
                }
            }
            earliest=jmin(earliest,n.start);notes.push_back(n);
        }
        if(earliest>1.e-8)return {};
        return notes;
    }
    Result save(String title,const std::vector<Note>& notes,Entry& dest){
        title=displayText(title.trim());
        if(!titleOK(title))return Result::fail(k("경로 기호 없이 이름을 1~40자로 입력하세요."));
        if(notes.empty()||notes.size()>capacity)return Result::fail(k("한 번에 음표 1~8,192개를 저장할 수 있습니다."));
        if(!refresh()||entries.size()>=limit)return Result::fail(k("보관함 폴더와 남은 자리를 확인하세요."));
        for(auto& e:entries)if(title.equalsIgnoreCase(e.title))return Result::fail(k("이미 있는 이름입니다."));
        if(root.createDirectory().failed()||!safe())return Result::fail(k("보관함을 만들 수 없습니다."));
        double first=notes.front().start;for(auto& n:notes)first=jmin(first,n.start);
        Array<var> rows;
        for(auto& n:notes){
            Array<var> row{n.start-first,n.length,n.pitch,n.velocity,n.pan,n.muted,n.probability};
            if(n.mpe){
                row.add(n.mpe);Array<var> points;
                for(auto& e:n.expression)points.add(var(Array<var>{int(e.position),int(e.controller),int(e.value)}));
                row.add(var(points));
            }
            // A phrase without repeats stays readable by 1.0.
            if(n.repeat>1){
                if(!n.mpe){row.add(0);row.add(var(Array<var>{}));}
                row.add(n.repeat);row.add(n.repeatEnd);
            }
            rows.add(var(row));
        }
        auto body="HW-MOTIF-1 "+title+"\n"+JSON::toString(var(rows),true,15);
        if(body.getNumBytesAsUTF8()>maxBytes)return Result::fail(k("저장할 음표 수를 줄이세요."));
        dest={root.getChildFile("phrase-"+Uuid().toString()+".hwmotif"),title};
        if(dest.file.exists()||dest.file.isSymbolicLink())return Result::fail(k("보관함에 저장하지 못했습니다."));
        if(!dest.file.replaceWithText(body,false,false,"\n")||!load(dest)){
            dest.file.deleteFile();
            return Result::fail(k("보관함에 저장하지 못했습니다."));
        }
        return Result::ok();
    }
};
inline bool verify(const File& temp){
    auto root=temp.getChildFile("motifs-"+Uuid().toString());
    const ScopeGuard cleanup{[&]{root.deleteRecursively();}};
    Library lib{root};Entry item;const auto name=k("테스트");
    std::vector<Note> notes{{4,.25,60,.55f,-.1f,true,45},{4,.5,62,.5f}};
    if(lib.save("../x",notes,item).wasOk()||lib.save(name,notes,item).failed()||lib.save(name,notes,item).wasOk()||
        !lib.refresh()||lib.entries.size()!=1)return false;
    auto restored=lib.load(item);
    for(auto& n:notes)n.start-=4;
    if(!restored||*restored!=notes)return false;
    Transform op;op.transpose=2;op.shift=120;op.velocity=11;op.probability=64;op.reverse=true;op.stretch=200;
    if(!op.apply(notes,4)||notes[0].length!=.5||notes[0].pitch!=62||notes[0].start!=.625||notes[0].probability!=64||
       !notes[0].muted||notes[1].start!=.125||op.apply(notes,.1))return false;
    std::vector<Note> fixed{{1.,.25,60,.4f},{1.5,.5,60,.3f}};
    fixed[1].mpe=2;fixed[1].expression={{111,74,64}};
    Transform unify;unify.fixedTicks=120;unify.fixedVelocity=85;unify.anchor=2;
    if(!unify.apply(fixed,3.)||fixed[0].start!=1.125||fixed[1].start!=1.875||
        fixed[1].length!=.125||fixed[0].velocity!=85/127.f||fixed[1].expression[0].position!=111)return false;
    std::vector<Note> shortNote{{0,1./480.,36,.5f}};
    Transform adjust;adjust.velocity=10;adjust.transpose=1;adjust.probability=77;
    if(!adjust.apply(shortNote,4.)||shortNote[0].length!=1./480.||shortNote[0].pitch!=37||
       shortNote[0].probability!=77||shortNote[0].velocity!=74/127.f)return false;
    Entry tiny;
    if(lib.save("tiny",shortNote,tiny).failed())return false;
    auto loaded=lib.load(tiny);
    if(!loaded||loaded->size()!=1||std::abs((*loaded)[0].length-1./480.)>1.e-12||!lib.erase(tiny))return false;
    shortNote[0].length=0;
    if(lib.save("broken",shortNote,tiny).wasOk()||tiny.file.exists())return false;
    item.file.replaceWithText("HW-MOTIF-1 "+name+"\n[[0,1,-1,1,0,false,101]]");
    return !lib.load(item)&&!lib.erase({item.file,"different"})&&lib.erase(item)&&!item.file.exists();
}
}

namespace hw {
class NoteToolsPanel final:public juce::Component {
    using TextButton=juce::TextButton;
    using String=juce::String;
    using ComboBox=juce::ComboBox;
    static String ko(const char* s){return String::fromUTF8(s);}
    PianoRoll& r;Studio& s;
    notes18::Library lib;
    TextButton transform{"MIDI Transform"},motifs{ko("모티프 보관함")},close{ko("닫기")},apply{ko("적용")},
        reset{ko("초기화")},save{ko("선택 저장")},remove{ko("삭제")},mute{"Mute"},reverse{ko("시간 반전")};
    juce::TextEditor title;
    ComboBox list,anchor;
    juce::Slider fixedTicks,fixedVelocity;
    TextButton spacingOnly{ko("간격만 배율 적용")};
    std::array<juce::Slider,6> fields;
    juce::Rectangle<int> box;
    bool shelf=false,confirm=false,invalid=false;
    uint64_t generation=0;
    int track=-1,clip=-1;
    bool multi=false;
    String summary;
    std::vector<Note> source,draft;
    std::vector<int> selected;
    double position=0;
    // The full piano roll can scroll behind the panel. Cache a compact
    // overview on change so even offscreen selections remain visible.
    juce::Image overview;
    void drawOverview(){
        using namespace juce;
        if(draft.empty())return;
        auto area=Rectangle<int>(0,0,288,34);
        overview=Image(Image::ARGB,area.getWidth(),area.getHeight(),true);
        Graphics g(overview);
        g.fillAll(studio_ui::keyBlack);
        int lo=127,hi=0;double a=draft.front().start,b=0;
        for(const auto& n:draft){
            lo=jmin(lo,n.pitch);hi=jmax(hi,n.pitch);a=jmin(a,n.start);b=jmax(b,n.start+n.length);
        }
        float h=jmin(5.f,28.f/(hi-lo+1));
        float centre=17.f-h*.5f*(hi-lo+1);
        double scale=278./jmax(.01,b-a);
        for(const auto& n:draft){
            g.setColour((n.muted?studio_ui::muted:studio_ui::accent).withAlpha(.38f+.62f*n.velocity));
            g.fillRect(5.f+float(scale*(n.start-a)),centre+(hi-n.pitch)*h,jmax(1.f,float(scale*n.length)-1.f),jmax(1.f,h-.8f));
        }
    }
    bool current()const{
        return r.canEditTiming()&&s.revision()==generation&&s.selectedTrack==track&&s.selectedClip==clip&&
               r.layerRevision==generation&&multi==r.isMulti();
    }
    void showStatus(String text,bool error=false){summary=text;invalid=error;repaint();}
    void cancelDelete(){confirm=false;remove.setButtonText(ko("삭제"));}
    void done(){
        setVisible(false);r.clearTimingPreview();r.timingDirty=true;
        if(r.isShowing())r.grabKeyboardFocus();
    }
    void refresh(const juce::File& wanted={}){
        list.clear(juce::dontSendNotification);
        int choice=1;
        if(lib.refresh())for(int i=0;i<(int)lib.entries.size();++i){
            list.addItem(lib.entries[i].title,i+1);if(lib.entries[i].file==wanted)choice=i+1;
        }
        list.setSelectedId(lib.entries.empty()?0:choice,juce::dontSendNotification);
        list.setTextWhenNothingSelected(ko("저장한 모티프 없음"));
        load();
    }
    const notes18::Entry* entry()const{
        const int i=list.getSelectedId()-1;
        return juce::isPositiveAndBelow(i,(int)lib.entries.size())?&lib.entries[i]:nullptr;
    }
    void load(){
        cancelDelete();source.clear();remove.setEnabled(entry()!=nullptr);
        if(auto* e=entry()){
            auto result=lib.load(*e);
            if(!result){overview={};r.clearTimingPreview();apply.setEnabled(false);showStatus(ko("모티프 파일을 확인하세요."),true);return;}
            source=std::move(*result);
        }
        update();
    }
    void store(){
        if(!current()){done();return;}
        std::vector<Note> notes;
        int owner=-1;
        for(auto i:selected){
            const auto row=r.layers.owners[(size_t)i];
            if(owner>=0&&owner!=row){showStatus(ko("한 트랙의 음표만 선택해 저장하세요."),true);return;}
            owner=row;notes.push_back(r.layers.flat.notes[i]);
        }
        notes18::Entry dest;
        auto result=lib.save(title.getText(),notes,dest);
        if(result.failed()){showStatus(result.getErrorMessage(),true);return;}
        title.setText({},false);refresh(dest.file);showStatus(ko("저장됨  ·  ")+dest.title);
    }
    void erase(){
        const auto* e=entry();if(!e)return;
        if(!confirm){confirm=true;remove.setButtonText(ko("삭제 확인"));showStatus(ko("목록에서 선택한 모티프를 삭제할까요?"));return;}
        if(!lib.erase(*e)){showStatus(ko("모티프를 삭제하지 못했습니다."),true);return;}
        refresh();
    }
    void defaults(){
        const int v[]{0,0,0,100,100,0};for(size_t i=0;i<fields.size();++i)fields[i].setValue(v[i],juce::dontSendNotification);
        reverse.setToggleState(false,juce::dontSendNotification);
        fixedTicks.setValue(0,juce::dontSendNotification);fixedVelocity.setValue(0,juce::dontSendNotification);
        spacingOnly.setToggleState(false,juce::dontSendNotification);
        anchor.setSelectedId(1,juce::dontSendNotification);
        fields[1].setEnabled(true);fields[3].setEnabled(true);
    }
    void changeMode(bool useShelf){
        if(!current()){done();return;}
        shelf=useShelf;cancelDelete();
        for(auto* c:std::initializer_list<juce::Component*>{&list,&title,&save,&remove})c->setVisible(shelf);
        mute.setVisible(!shelf);
        for(auto* c:std::initializer_list<juce::Component*>{&fixedTicks,&fixedVelocity,&anchor,&spacingOnly})c->setVisible(!shelf);
        save.setEnabled(!selected.empty());mute.setEnabled(!selected.empty());
        transform.setToggleState(!shelf,juce::dontSendNotification);motifs.setToggleState(shelf,juce::dontSendNotification);
        apply.setButtonText(shelf?ko("삽입"):ko("적용"));
        defaults();
        if(shelf)refresh();
        else{source.clear();for(int i:selected)source.push_back(r.layers.flat.notes[i]);update();}
        resized();repaint();
    }
    void update(){
        if(!isVisible())return;
        if(!current()){done();return;}
        cancelDelete();r.clearTimingPreview();apply.setEnabled(false);overview={};
        if(source.empty()){showStatus(ko(shelf?"선택한 음표에 이름을 붙여 저장하세요.":"Piano Roll에서 음표를 먼저 선택하세요."));return;}
        notes18::Transform op{(int)fields[0].getValue(),(int)fields[1].getValue(),(int)fields[2].getValue(),
            (int)fields[3].getValue(),(int)fields[4].getValue(),(int)fields[5].getValue(),reverse.getToggleState()};
        if(!shelf){
            op.fixedTicks=(int)fixedTicks.getValue();op.fixedVelocity=(int)fixedVelocity.getValue();
            op.anchor=juce::jmax(0,anchor.getSelectedId()-1);op.spacingOnly=spacingOnly.getToggleState();
            fields[1].setEnabled(!op.fixedVelocity);fields[3].setEnabled(!op.fixedTicks);
        }
        draft=source;
        if(shelf)for(auto& n:draft)n.start+=position;
        if(!op.apply(draft,r.layers.flat.length)){
            showStatus(ko("파트 길이와 음높이 범위를 확인하세요."),true);return;
        }
        apply.setEnabled(shelf||draft!=source);
        drawOverview();r.timingNotes=draft;r.repaint();
        auto text=String((int)draft.size())+ko("개  ·  ");
        if(shelf)text+=ko("삽입 위치  ")+String(position,3)+" beat";
        else text+=ko(draft==source?"변경 없음":"적용 전 미리 보기");
        showStatus(text);
    }
    void commit(){
        if(!isVisible()||!current()){done();return;}
        update();if(!apply.isEnabled())return;
        if(shelf){
            auto edited=r.layers.flat;
            auto owners=r.layers.owners;
            edit::Selection picked;
            for(auto n:draft){
                picked.insert((int)edited.notes.size());owners.push_back(0);edited.notes.push_back(n);
            }
            std::vector<edit::PianoLayers::Change> changes;
            if(!r.layers.prepare(s.project,edited.notes,owners,picked,changes)){
                showStatus(ko("프로젝트 음표 한도 100만 개를 초과합니다."),true);return;
            }
            done();r.commitEdit(std::move(edited),std::move(picked),std::move(owners));
        }else{
            auto edited=r.layers.flat;
            for(size_t i=0;i<selected.size();++i)edited.notes[(size_t)selected[i]]=draft[i];
            done();r.commitEdit(std::move(edited),r.selection);
        }
    }
public:
    explicit NoteToolsPanel(PianoRoll& piano):r(piano),s(piano.studio){
        using namespace juce;
        setComponentID("noteTools");setWantsKeyboardFocus(true);setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        auto child=[&](Component& item,const char* id){addAndMakeVisible(item);item.setComponentID(id);};
        child(transform,"transform");child(motifs,"motifs");child(close,"close");child(apply,"apply");
        child(reset,"reset");child(save,"save");child(remove,"remove");child(mute,"mute");child(reverse,"reverse");
        child(title,"name");child(list,"list");
        child(anchor,"anchor");child(fixedTicks,"fixedTicks");child(fixedVelocity,"fixedVelocity");
        child(spacingOnly,"spacingOnly");
        anchor.addItemList({ko("시작점 고정"),ko("중심 고정"),ko("끝점 고정")},1);
        anchor.setScrollWheelEnabled(false);
        anchor.setTooltip(ko("길이가 바뀔 때 유지할 기준점"));
        anchor.onChange=[this]{update();};
        spacingOnly.setClickingTogglesState(true);spacingOnly.setWantsKeyboardFocus(false);
        spacingOnly.setTooltip(ko("시간 배율을 바꿀 때 음표 사이의 간격만 조절합니다."));
        spacingOnly.onClick=[this]{update();};
        fixedTicks.setTooltip(ko("선택한 길이를 같은 tick 수로 설정합니다.\n0으로 되돌리면 길이 비율을 사용합니다."));
        fixedVelocity.setTooltip(ko("선택한 Velocity를 통일합니다.\n0으로 되돌리면 상대 조절을 사용합니다."));
        for(auto* f:{&fixedTicks,&fixedVelocity}){
            f->setSliderStyle(Slider::LinearHorizontal);f->setScrollWheelEnabled(false);
            f->setTextBoxStyle(Slider::TextBoxRight,false,60,25);
            const bool ticks=f==&fixedTicks;
            f->setRange(0,ticks?15360:127,1);f->setDoubleClickReturnValue(true,0);
            if(ticks)f->setSkewFactorFromMidPoint(480);
            f->textFromValueFunction=[](double v){return v<.5?ko("해제"):String((int)v);};
            f->valueFromTextFunction=[ticks](const String& text){
                int val=text.getIntValue();return double(ticks&&val>0?juce::jmax(10,val):val);
            };
            f->updateText();f->onValueChange=[this]{update();};
        }
        for(auto* b:{&transform,&motifs,&close,&apply,&reset,&save,&remove,&mute,&reverse})b->setWantsKeyboardFocus(false);
        title.setJustification(Justification::centredLeft);title.setIndents(4,0);title.setInputRestrictions(40);title.setTextToShowWhenEmpty(ko("모티프 이름"),studio_ui::keyWhite);
        title.onReturnKey=[this]{store();};title.onEscapeKey=[this]{done();};
        transform.onClick=[this]{changeMode(false);};motifs.onClick=[this]{changeMode(true);};
        list.onChange=[this]{if(isVisible()&&shelf)load();};
        list.setScrollWheelEnabled(false);
        close.onClick=[this]{done();};save.onClick=[this]{store();};remove.onClick=[this]{erase();};
        apply.onClick=[this]{commit();};
        mute.onClick=[this]{if(current()){done();r.muteSelection();}else done();};
        reverse.setClickingTogglesState(true);reverse.onClick=[this]{update();};
        reset.onClick=[this]{defaults();update();};
        apply.setColour(TextButton::buttonColourId,studio_ui::accent);
        apply.setColour(TextButton::textColourOffId,studio_ui::keyBlack);
        int lows[]{-48,-126,-960,1,25,0},highs[]{48,126,960,400,400,100};
        const char* keys[]{"transpose","velocity","shift","length","scale","probability"};
        const char* labels[]{"반음","Velocity","이동 · tick","길이","시간 배율","확률"};
        for(size_t i=0;i<fields.size();++i){
            auto& f=fields[i];child(f,keys[i]);f.setTitle(ko(labels[i]));f.setWantsKeyboardFocus(false);
            f.setSliderStyle(Slider::LinearHorizontal);f.setTextBoxStyle(Slider::TextBoxRight,false,53,25);
            f.setRange(lows[i],highs[i],1);f.setScrollWheelEnabled(false);
            if(i==3||i==4)f.setTextValueSuffix("%");
            if(i==5){
                f.textFromValueFunction=[](double v){return v<1?ko("유지"):String((int)v)+"%";};
                f.valueFromTextFunction=[](const String& v){return (double)v.getIntValue();};
                f.updateText();
            }
            f.setDoubleClickReturnValue(true,i==3||i==4?100:0);
            f.onValueChange=[this]{update();};
        }
        defaults();
    }
    void start(bool useShelf){
        if(!r.canEditTiming())return;
        r.syncRange();track=s.selectedTrack;clip=s.selectedClip;multi=r.isMulti();generation=s.revision();
        lib.root=s.motifFolder==juce::File()?juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("Hwaddoru/Motifs"):s.motifFolder;
        selected.clear();
        for(int i:r.selection)if(juce::isPositiveAndBelow(i,(int)r.layers.flat.notes.size()))selected.push_back(i);
        position=s.audio.position()-s.clip()->start;
        if(position<0||position>=s.clip()->length)position=0;
        if(r.snapEnabled&&s.snap>0)position=std::floor((position+1.e-8)/s.snap)*s.snap;
        setVisible(true);toFront(false);changeMode(useShelf);
        if(isShowing())grabKeyboardFocus();
    }
    void sync(){if(isVisible()&&!current())done();}
    bool keyPressed(const juce::KeyPress& key)override{
        if(key==juce::KeyPress::escapeKey){if(confirm){cancelDelete();update();}else done();}
        else if(key==juce::KeyPress::returnKey)commit();
        return true;
    }
    void mouseDown(const juce::MouseEvent& e)override{if(!box.contains(e.getPosition()))done();}
    void resized()override{
        const int width=juce::jmin(894,getWidth()-20);
        box={(getWidth()-width)/2,83,width,shelf?208:242};
        const int x=box.getX()+14,y=box.getY()+12,end=box.getRight()-14;
        transform.setBounds(x,y,145,27);motifs.setBounds(x+151,y,140,27);
        list.setBounds(x+305,y,end-x-471,27);remove.setBounds(end-161,y,83,27);close.setBounds(end-72,y,72,27);
        mute.setBounds(end-161,y,83,27);
        const int col=(width-26)/3;
        for(int i=0;i<6;++i)fields[i].setBounds(x+(i%3)*col+83,y+38+(i/3)*34,col-94,27);
        fixedTicks.setBounds(x+102,y+106,col-113,27);
        fixedVelocity.setBounds(x+col+112,y+106,col-123,27);
        anchor.setBounds(x+col*2+83,y+106,col-94,27);
        const int actionY=y+(shelf?110:144);
        title.setBounds(x,actionY,179,27);save.setBounds(x+186,actionY,105,27);
        reverse.setBounds(shelf?x+305:x,actionY,105,27);
        spacingOnly.setBounds(x+115,actionY,161,27);
        reset.setBounds(end-179,actionY,86,27);apply.setBounds(end-87,actionY,87,27);
    }
    void paint(juce::Graphics& g)override{
        using namespace juce;using namespace studio_ui;
        g.fillAll(keyBlack.withAlpha(.4f));g.setColour(panel);g.fillRoundedRectangle(box.toFloat(),5);
        g.setColour(line);g.drawRoundedRectangle(box.toFloat(),5,1);
        for(auto& f:fields){
            g.setColour(ink);g.setFont(FontOptions(13));g.drawText(f.getTitle(),f.getX()-83,f.getY(),80,27,Justification::centredLeft,true);
        }
        if(!shelf){
            g.setColour(ink);g.setFont(FontOptions(13));
            g.drawText(ko("고정 길이 · tick"),fixedTicks.getX()-102,fixedTicks.getY(),100,27,Justification::centredLeft);
            g.drawText(ko("고정 Velocity"),fixedVelocity.getX()-112,fixedVelocity.getY(),109,27,Justification::centredLeft);
            g.drawText(ko("길이 기준"),anchor.getX()-83,anchor.getY(),80,27,Justification::centredLeft);
        }
        g.setColour(line);g.drawHorizontalLine(box.getBottom()-50,box.getX()+14,box.getRight()-14);
        g.setColour(invalid?warning:accent);g.setFont(FontOptions(14));
        g.drawText(summary,box.getX()+14,box.getBottom()-42,overview.isValid()?box.getWidth()-515:box.getWidth()-208,30,Justification::centredLeft,true);
        if(overview.isValid())g.drawImageAt(overview,box.getRight()-488,box.getBottom()-43);
        g.setColour(keyWhite);g.drawText(ko(shelf?"Enter  삽입    Esc  닫기":"Enter  적용    Esc  닫기"),box.getRight()-178,box.getBottom()-42,160,30,Justification::centredRight);
    }
};
} // namespace hw
