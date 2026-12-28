#pragma once
// Included by StudioTools.cpp only. Alias actions always re-enter the
// existing command handler so recording rules and Undo remain identical.
#include "Studio.h"

namespace hw::keybindings {
using namespace juce;
using namespace studio_ui;
using Map=std::map<int,int>;
String label(const char* text){return String::fromUTF8(text);}

struct Action {
    String id,title;
    int code,flags=0,area=0;
    String button;
    KeyPress primary()const{return KeyPress(code,flags,0);}
};
#include "EditorKeys21.h"
const std::vector<Action>& actions(){
    static const auto entries=[]{
    constexpr int shift=ModifierKeys::shiftModifier,cmd=ModifierKeys::commandModifier;
    std::vector<Action> values{
        {"play",label("재생 · 일시정지"),KeyPress::spaceKey},
        {"mute","Mute",'M'},{"solo","Solo",'S'},
        {"loop",label("루프"),'L'},{"click",label("메트로놈"),'C'},
        {"follow","Follow",'F'},{"pattern",label("Song · Pattern"),'P'},
        {"muteOff",label("모든 Mute 해제"),'M',shift},{"soloOff",label("모든 Solo 해제"),'S',shift},
        {"start",label("처음으로"),KeyPress::homeKey},{"end",label("끝으로"),KeyPress::endKey},
        {"loopStart",label("루프 시작으로"),KeyPress::homeKey,shift},
        {"previous",label("이전 트랙"),KeyPress::upKey,ModifierKeys::altModifier},
        {"next",label("다음 트랙"),KeyPress::downKey,ModifierKeys::altModifier},
        {"newTrack",label("트랙 추가"),'T',cmd|shift},{"rename",label("트랙 이름 변경"),KeyPress::F2Key},
        {"renamePart",label("파트 이름 변경"),KeyPress::F2Key,shift},
        {"mutePart",label("파트 음소거"),'M',ModifierKeys::altModifier},
        {"split",label("파트 나누기"),'E',cmd},{"duplicate",label("복제"),'D',cmd},
        {"linked",label("연결 반복"),'D',cmd|shift},{"fit",label("선택에 맞춤"),'Z'},
        {"fitSong",label("곡 전체에 맞춤"),'Z',shift},{"same",label("같은 트랙의 파트 선택"),'H'},
        {"invert",label("선택 반전"),'I'},{"search",label("프로젝트 검색"),'F',cmd},
        {"editor",label("선택 파트 편집"),KeyPress::F7Key},
        {"instrument",label("악기 편집"),KeyPress::F4Key},
        {"rack","Channel Rack",KeyPress::F6Key},{"browser","Browser",KeyPress::F8Key},
        {"mixer","Mixer",KeyPress::F9Key},{"timeline",label("타임라인 편집기"),KeyPress::F10Key},
        {"arranger","Arranger",'R',shift},{"layers","Layer",KeyPress::F11Key},
        {"reference",label("레퍼런스 비교"),KeyPress::F12Key},{"automation","Automation",'A'},
        {"partAutomation",label("파트 Automation"),'A',shift},
        {"fx","Sound FX",KeyPress::F9Key,shift},{"master",label("Master 출력 설정"),KeyPress::F10Key,shift},
        {"undo",label("실행 취소"),'Z',cmd},{"redo",label("다시 실행"),'Z',cmd|shift},
        {"save",label("저장"),'S',cmd},{"saveAs",label("다른 이름으로 저장"),'S',cmd|shift},
        {"midiIn",label("MIDI 불러오기"),'I',cmd},{"midiOut",label("MIDI 내보내기"),'E',cmd|shift},
        {"help",label("도움말"),KeyPress::F1Key},
        {"inspect",label("트랙 설정"),KeyPress::F3Key,shift},
        {"favorites",label("즐겨찾기"),KeyPress::F8Key,shift},
        {"playlist","Playlist",KeyPress::F5Key},
        {"folder",label("폴더 지정"),'G',cmd},{"unfolder",label("폴더 해제"),'G',cmd|shift},
        {"linkedParts",label("연결된 파트 선택"),'H',shift},
        {"open",label("프로젝트 열기"),'O',cmd},{"new",label("새 프로젝트"),'N',cmd}
    };
    appendEditorActions(values);
    return values;
    }();
    return entries;
}
// Portable low byte ASCII + three modifier bits. Convert Cmd to Ctrl on
// Windows and vice versa, without treating macOS Control as Cmd.
constexpr int shiftFlag=256,altFlag=512,cmdFlag=1024;
int pack(const KeyPress& k){
    int code=k.getKeyCode();
    const auto mods=k.getModifiers();
    if(mods.getRawFlags()&~(ModifierKeys::commandModifier|ModifierKeys::shiftModifier|ModifierKeys::altModifier))return 0;
    if(code>='a'&&code<='z')code-=32;
    if(!((code>='A'&&code<='Z')||(code>='0'&&code<='9')))return 0;
    return code|(mods.isCommandDown()?cmdFlag:0)|(mods.isAltDown()?altFlag:0)|(mods.isShiftDown()?shiftFlag:0);
}
KeyPress unpack(int key){
    const int mods=(key&cmdFlag?ModifierKeys::commandModifier:0)|
                   (key&altFlag?ModifierKeys::altModifier:0)|(key&shiftFlag?ModifierKeys::shiftModifier:0);
    return KeyPress(key&255,mods,0);
}
// The low eleven bits encode a chord. Higher bits separate independent editor
// windows, keeping Playlist keys and the v1 in-memory map unchanged.
constexpr int areaStride=4096;
int binding(int area,int chord){return area*areaStride+chord;}
bool available(int chord,int area=0){
    if(!chord||pack(unpack(chord))!=chord)return false;
    const auto key=unpack(chord);
    if(shortcutFor(key)!=Shortcut::none)return false;
    for(auto& action:actions())if(action.code&&(action.area==0||action.area==area)&&pack(action.primary())==chord)return false;
    const int code=key.getKeyCode(),flags=chord&~255;
    if(flags==cmdFlag||flags==(shiftFlag|cmdFlag)){
        // Preserve editing, navigation and system/window commands.
        if(String("ACDFGHILMNOQSTVWXYZ").containsChar((juce_wchar)code))return false;
        if((flags&shiftFlag)&&code>='3'&&code<='5')return false;
    }
    if(flags==shiftFlag&&code=='H')return false;
    if(area){
        if((flags&cmdFlag)&&code=='Y')return false;
        if(area==(int)Area::piano&&flags==shiftFlag&&String("012345FIJN").containsChar((juce_wchar)code))return false;
        if(area==(int)Area::eq&&code>='1'&&code<='6')return false;
        // SANA's built-in JUCE keyboard uses the home keys for note input.
        if(area==(int)Area::sana&&!flags&&String("AWSEDFTGYHUJKOLP").containsChar((juce_wchar)code))return false;
    }
    // Alt+M is a part command; Ctrl+Alt can be AltGr on Windows.
    if((flags&altFlag)&&(flags&cmdFlag))return false;
    return true;
}
String keyText(const KeyPress& k){
    return k.getTextDescription().replace(" + ","+");
}
int lookup(const Map& keys,const KeyPress& key,bool editing,int area=0){
    if(editing||keys.empty())return -1;
    const auto chord=pack(key);
    auto it=keys.find(binding(area,chord));
    if(it==keys.end()||!isPositiveAndBelow(it->second,(int)actions().size())||actions()[it->second].area!=area||!available(chord,area))return -1;
    return it->second;
}
int assigned(const Map& keys,int action){
    for(auto [key,id]:keys)if(id==action)return key%areaStride;
    return 0;
}
enum class Match { allowed,invalid,reserved,conflict };
Match assignAlias(Map& keys,int action,int chord){
    if(!isPositiveAndBelow(action,(int)actions().size())||!chord||pack(unpack(chord))!=chord)return Match::invalid;
    const int area=actions()[action].area,slot=binding(area,chord);
    if(!available(chord,area))return Match::reserved;
    if(keys.contains(slot)&&keys.at(slot)!=action)return Match::conflict;
    keys.erase(binding(area,assigned(keys,action)));keys[slot]=action;
    return Match::allowed;
}
bool read(const File& file,Map& keys){
    if(!file.existsAsFile()||file.isSymbolicLink()||file.getSize()>65536)return false;
    auto data=JSON::parse(file);
    if(!data.isObject()||!data["version"].isInt())return false;
    const int version=(int)data["version"];
    if(version!=1&&version!=2)return false;
    const auto* rows=data["bindings"].getArray();
    if(!rows||rows->size()>(int)actions().size())return false;
    Map next;
    for(auto& entry:*rows){
        if(!entry.isObject()||!entry["id"].isString()||!entry["key"].isInt())return false;
        const auto id=entry["id"].toString();
        if(version==2&&!entry["scope"].isString())return false;
        const auto scope=version==1?String("playlist"):entry["scope"].toString();
        const auto it=std::find_if(actions().begin(),actions().end(),[&](const auto& a){
            return a.id==id&&scope==editors[a.area].id;
        });
        if(it==actions().end())return false;
        const int index=(int)(it-actions().begin());
        if(assigned(next,index)||assignAlias(next,index,(int)entry["key"])!=Match::allowed)return false;
    }
    keys=std::move(next);return true;
}
bool write(const File& file,const Map& keys){
    if(file.isSymbolicLink()||file.getParentDirectory().createDirectory().failed())return false;
    Array<var> rows;
    for(auto [slot,index]:keys){
        if(!isPositiveAndBelow(index,(int)actions().size()))return false;
        const auto& action=actions()[index];
        const int chord=slot%areaStride;
        if(slot!=binding(action.area,chord)||!available(chord,action.area))return false;
        var row(new DynamicObject);
        row.getDynamicObject()->setProperty("id",action.id);
        row.getDynamicObject()->setProperty("scope",String(editors[action.area].id));
        row.getDynamicObject()->setProperty("key",chord);
        rows.add(row);
    }
    var data(new DynamicObject);
    data.getDynamicObject()->setProperty("version",2);
    data.getDynamicObject()->setProperty("bindings",rows);
    TemporaryFile temp(file);
    Map test;
    return temp.getFile().replaceWithText(JSON::toString(data,false),false,false,"\n")&&
           read(temp.getFile(),test)&&test==keys&&temp.overwriteTargetFileWithTemporary();
}

class KeyPanel final : public Component, private ListBoxModel {
    Studio& studio;
    File file;
    Map draft;
    ComboBox scope;
    ListBox list{"Shortcuts"};
    int area()const{return jmax(0,scope.getSelectedId()-1);}
    struct SearchEditor final : TextEditor {
        std::function<void()> activated;
        void focusGained(FocusChangeType type)override{
            TextEditor::focusGained(type);
            if(activated)activated();
        }
    } search;
    TextButton capture{label("키 지정")},clear{label("해제")},reset{label("이 창 초기화")},apply{label("적용")},cancel{label("닫기")};
    String status;
    std::vector<int> order;
    bool listening=false,error=false;
    int action()const{
        const int i=list.getSelectedRow();return isPositiveAndBelow(i,(int)order.size())?order[i]:-1;
    }
    bool hasKeys()const{
        auto pos=draft.lower_bound(binding(area(),0));
        return pos!=draft.end()&&pos->first/areaStride==area();
    }
    void update(String message={},bool invalid=false){
        error=invalid;status=message;
        capture.setButtonText(label(listening?"입력 대기 중":"키 지정"));
        capture.setEnabled(action()>=0);
        clear.setEnabled(!listening&&assigned(draft,action())!=0);
        reset.setEnabled(!listening&&hasKeys());
        scope.setEnabled(!listening);
        apply.setEnabled(!listening&&draft!=studio.customKeys);
        cancel.setButtonText(label(listening?"취소":"닫기"));
        list.repaint();repaint();
    }
    void filter(){
        listening=false;
        const auto query=search.getText().trim();
        order.clear();
        for(int i=0;i<(int)actions().size();++i){
            const auto& a=actions()[i];
            if(a.area!=area())continue;
            if(query.isEmpty()||a.title.containsIgnoreCase(query)||a.id.containsIgnoreCase(query))order.push_back(i);
        }
        list.deselectAllRows();list.updateContent();
        if(!order.empty())list.selectRow(0);
        update();
    }
    void begin(){
        if(action()<0)return;
        listening=true;
        if(isShowing())grabKeyboardFocus();
        update(label("추가할 키를 누르세요. Esc로 취소합니다."));
    }
    void close(){
        if(listening){listening=false;update();return;}
        if(auto* w=findParentComponentOfClass<DocumentWindow>())w->closeButtonPressed();
    }
    void save(){
        if(listening)return;
        if(!write(file,draft)){update(label("단축키 파일을 저장하지 못했습니다."),true);return;}
        studio.customKeys=draft;
        update(label("변경한 단축키를 저장했습니다."));
    }
    int getNumRows()override{return (int)order.size();}
    void paintListBoxItem(int i,Graphics& g,int w,int h,bool selected)override{
        if(!isPositiveAndBelow(i,(int)order.size()))return;
        const int index=order[i];
        auto& a=actions()[index];
        g.fillAll(selected?selection:i%2?panel:bg);
        const int split=w*43/100,right=w*72/100;
        auto draw=[&](String text,int x,int width,Colour colour){
            g.setColour(colour);g.setFont(FontOptions(14));
            g.drawText(text,x,0,width-7,h,Justification::centredLeft,true);
        };
        draw(a.title,12,split-12,ink);
        draw(a.code?keyText(a.primary()):String("-"),split,right-split,selected?ink:keyWhite);
        const int chord=assigned(draft,index);
        draw(listening&&action()==index?label("입력 대기 중"):chord?keyText(unpack(chord)):String("-"),
             right,w-right,listening&&action()==index?warning:chord?accent:keyWhite);
    }
    void selectedRowsChanged(int)override{listening=false;update();}
    void listBoxItemDoubleClicked(int i,const MouseEvent&)override{list.selectRow(i);begin();}
    void returnKeyPressed(int)override{begin();}
public:
    KeyPanel(Studio& s,File f):studio(s),file(std::move(f)),draft(s.customKeys){
        setComponentID("shortcutPanel");
        setWantsKeyboardFocus(true);
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        auto add=[this](Component& c,const char* id){c.setComponentID(id);addAndMakeVisible(c);};
        add(scope,"keyScope");scope.setTitle(label("편집창 선택"));scope.setScrollWheelEnabled(false);
        for(int i=0;i<(int)Area::count;++i){
           #if !JUCE_MAC
            if(i==(int)Area::fami)continue; // vendor UI, no access to its shortcuts
           #endif
            if(std::any_of(actions().begin(),actions().end(),[&](auto& a){return a.area==i;}))
                scope.addItem(label(editors[i].name),i+1);
        }
        scope.setSelectedId(1,dontSendNotification);
        scope.onChange=[this]{search.setText({},false);filter();};
        add(search,"keySearch");add(list,"keyActions");add(capture,"keyCapture");add(clear,"keyClear");
        add(reset,"keyReset");add(apply,"keyApply");add(cancel,"keyCancel");
        for(auto* b:{&capture,&clear,&reset,&apply,&cancel})b->setWantsKeyboardFocus(false);
        list.setModel(this);list.setRowHeight(32);list.setColour(ListBox::backgroundColourId,bg);
        list.setOutlineThickness(1);list.setColour(ListBox::outlineColourId,line);
        search.setFont(FontOptions(15));search.setJustification(Justification::centredLeft);search.setInputRestrictions(96);
        search.setTextToShowWhenEmpty(label("기능 이름 검색"),keyWhite);
        search.onTextChange=[this]{filter();};
        search.onReturnKey=[this]{if(isShowing())list.grabKeyboardFocus();};
        search.onEscapeKey=[this]{if(search.isEmpty())close();else search.clear();};
        search.activated=[this]{if(listening){listening=false;update();}};
        capture.onClick=[this]{if(listening)close();else begin();};
        clear.onClick=[this]{draft.erase(binding(area(),assigned(draft,action())));update(label("추가 키 해제 · 적용하면 저장됩니다."));};
        reset.onClick=[this]{
            draft.erase(draft.lower_bound(binding(area(),0)),draft.lower_bound(binding(area()+1,0)));
            update(scope.getText()+label(" 추가 키 해제 · 적용하면 저장됩니다."));
        };
        apply.onClick=[this]{save();};
        cancel.onClick=[this]{close();};
        apply.setColour(TextButton::buttonColourId,accent);apply.setColour(TextButton::textColourOffId,keyBlack);
        reset.setTooltip(label("선택한 창의 추가 키 모두 해제\n‘적용’을 눌러야 저장됩니다."));
        cancel.setTooltip(label("적용하지 않은 변경은 저장하지 않습니다."));
        filter();setSize(810,520);
    }
    ~KeyPanel()override{list.setModel(nullptr);}
    void resized()override{
        const int w=getWidth(),h=getHeight();
        const int sw=jlimit(178,225,w/4+15);
        scope.setBounds(14,12,sw,30);
        search.setBounds(22+sw,12,w-258-sw,30);
        capture.setBounds(w-226,12,123,30);clear.setBounds(w-95,12,81,30);
        list.setBounds(14,82,w-28,h-187);
        reset.setBounds(14,h-46,126,32);cancel.setBounds(w-199,h-46,84,32);apply.setBounds(w-107,h-46,93,32);
    }
    void paint(Graphics& g)override{
        const int w=getWidth(),h=getHeight();
        g.fillAll(panel);
        auto draw=[&](const String& s,int x,int y,int width,Colour colour){
            g.setColour(colour);g.setFont(FontOptions(14));g.drawText(s,x,y,width,24,Justification::centredLeft,true);
        };
        const int span=w-44;
        draw(label("기능"),26,51,span*4/10,accent);
        draw(label("기본 단축키"),14+span*43/100,51,span/4,accent);
        draw(label("추가 단축키"),14+span*72/100,51,span/4,accent);
        if(order.empty())draw(label("일치하는 기능이 없습니다."),27,93,w-56,keyWhite);
        draw(label("영문 A–Z 또는 숫자 0–9   ·   Shift, Alt, Cmd/Ctrl 조합 가능"),14,h-103,w-28,keyWhite);
        draw(status.isEmpty()?label("창마다 같은 추가 키를 쓸 수 있습니다. 기본 키는 유지됩니다."):status,
             14,h-80,w-28,error?warning:accent);
    }
    bool keyPressed(const KeyPress& k)override{
        if(k.getKeyCode()==KeyPress::escapeKey){close();return true;}
        if(!listening){
            if(k.getKeyCode()==KeyPress::returnKey){begin();return true;}
            if(k.getModifiers().isCommandDown()&&k.getKeyCode()=='F'){
                if(isShowing()){search.grabKeyboardFocus();search.selectAll();}
                return true;
            }
            return false;
        }
        const int chord=pack(k);
        switch(assignAlias(draft,action(),chord)){
            case Match::invalid:update(label("영문 또는 숫자 키를 사용하세요."),true);break;
            case Match::reserved:update(label("기본 단축키나 시스템에 예약된 조합입니다."),true);break;
            case Match::conflict:update(label("이미 사용 중인 키입니다.    ")+actions()[draft.at(binding(area(),chord))].title,true);break;
            case Match::allowed:listening=false;update(keyText(unpack(chord))+label(" 지정됨 · 적용하면 저장됩니다."));break;
        }
        return true;
    }
};
} // namespace hw::keybindings

#include "EditorDispatch21.h"

namespace hw {
void Studio::loadShortcuts(){
    const auto file=studioData("shortcuts-v2.json");
    keybindings::read(file.existsAsFile()?file:studioData("shortcuts-v1.json"),customKeys);
}
bool Studio::dispatchShortcut(const juce::KeyPress& key){
    auto* focus=juce::Component::getCurrentlyFocusedComponent();
    if(focus&&focus!=this&&!isParentOf(focus))return false;
    const int index=keybindings::lookup(customKeys,key,dynamic_cast<juce::TextEditor*>(focus)!=nullptr);
    return index>=0&&keyPressed(keybindings::actions()[index].primary());
}
juce::Component* Studio::makeShortcutPanel(const juce::File& file){
    return new keybindings::KeyPanel(*this,file);
}
void Studio::editShortcuts(){
    if(busy())return;
    if(settingsWindow&&dynamic_cast<keybindings::KeyPanel*>(settingsWindow->getContentComponent())){
        settingsWindow->toFront(true);return;
    }
    openUtility(juce::String::fromUTF8("단축키 설정"),makeShortcutPanel(studioData("shortcuts-v2.json")));
    settingsWindow->setResizeLimits(640,385,1800,1440);
}
void Studio::favoriteMenu(){
    using namespace juce;
    using namespace keybindings;
    if(busy())return;
    PopupMenu m,edit;
    const auto& items=actions();
    for(int i=0;i<(int)items.size();++i){
        auto& a=items[(size_t)i];
        if(a.area==0&&a.id!="favorites")edit.addItem(1000+i,a.title,true,workspace.favorites.contains(a.id));
    }
    for(auto& id:workspace.favorites) {
        auto it=std::find_if(items.begin(),items.end(),[&](const auto& a){return a.area==0&&a.id==id;});
        if(it==items.end()||id=="favorites")continue;
        const int index=int(it-items.begin()),chord=assigned(customKeys,index);
        m.addItem(1+index,it->title+"     "+keyText(chord?unpack(chord):it->primary()));
    }
    if(m.getNumItems())m.addSeparator();
    m.addSubMenu(label("즐겨찾기 편집"),edit);
    m.addItem(901,label("툴바 · 창 배치…"));
    m.addItem(900,label("단축키 설정…"));
    m.showMenuAsync(PopupMenu::Options().withTargetComponent(&favoritesButton),
        [safe=Component::SafePointer<Studio>(this)](int choice){
            if(!safe||!choice||safe->busy())return;
            if(choice==901){safe->openWorkspace23();return;}
            if(choice==900){safe->editShortcuts();return;}
            auto& catalog=actions();
            if(choice>=1000){
                if(!isPositiveAndBelow(choice-1000,(int)catalog.size()))return;
                auto& action=catalog[(size_t)choice-1000];
                auto& favorites=safe->workspace.favorites;
                const bool remove=favorites.contains(action.id);
                if(remove)favorites.removeString(action.id);else favorites.add(action.id);
                safe->workspace.height=safe->arrangement.rowHeight;
                if(!safe->workspace.save())safe->showStatus(label("즐겨찾기를 저장할 수 없음"));
                else safe->showStatus(action.title+label(remove?" · 즐겨찾기 해제":" · 즐겨찾기에 추가됨"));
            }else if(isPositiveAndBelow(choice-1,(int)catalog.size())){
                if(safe->isShowing())safe->arrangement.grabKeyboardFocus();
                safe->keyPressed(catalog[(size_t)choice-1].primary());
            }
        });
}
bool verifyCustomKeys18(const juce::File& dir){
    using namespace keybindings;
    using namespace juce;
    for(auto& entry:actions())if(entry.code&&available(pack(entry.primary()),entry.area))return false;
    Map trial,restored;
    const auto cmd=ModifierKeys::commandModifier;
    const auto key=KeyPress('9'),modified=KeyPress('B',cmd|ModifierKeys::shiftModifier,0);
    if(assignAlias(trial,1,pack(KeyPress('M')))!=Match::reserved||
       assignAlias(trial,1,pack(KeyPress('R',ModifierKeys::shiftModifier,0)))!=Match::reserved||
       assignAlias(trial,1,pack(KeyPress('S',cmd,0)))!=Match::reserved||
       assignAlias(trial,1,pack(KeyPress(KeyPress::deleteKey)))!=Match::invalid||
       assignAlias(trial,1,pack(key))!=Match::allowed||assignAlias(trial,2,pack(key))!=Match::conflict||
       assignAlias(trial,2,pack(modified))!=Match::allowed||
       lookup(trial,key,false)!=1||lookup(trial,key,true)!=-1||lookup(trial,modified,false)!=2)return false;
    auto file=dir.getChildFile("shortcut-test-"+Uuid().toString()+".json");
    TemporaryFile temp(file);
    const auto& path=temp.getFile();
    if(!write(path,trial)||!read(path,restored)||trial!=restored)return false;
    if(!path.replaceWithText("{\"version\":1,\"bindings\":[{\"id\":\"play\",\"key\":77}]}")||
       read(path,restored)||restored!=trial)return false;
    if(!path.replaceWithText(R"({"version":1,"bindings":[{"id":"mute","key":57}]})")||
       !read(path,restored)||restored.size()!=1||lookup(restored,key,false)!=1)return false;
    std::set<String> unique;
    std::set<int> mapped;
    for(int i=0;i<(int)actions().size();++i){
        const auto& a=actions()[i];
        if(!unique.insert(String(a.area)+"/"+a.id).second)return false;
        if(!a.area||!mapped.insert(a.area).second)continue;
        if(assignAlias(restored,i,pack(key))!=Match::allowed||
           lookup(restored,key,false,a.area)!=i||lookup(restored,key,true,a.area)!=-1||
           lookup(restored,key,false)!=1)return false;
    }
    if(mapped.size()<22||!write(path,restored)||!read(path,trial)||restored!=trial)return false;
    if(!path.replaceWithText(R"({"version":2,"bindings":[{"scope":"piano","id":"draw","key":51}]})")||
       read(path,restored)||restored!=trial)return false;
    return write(path,{})&&read(path,restored)&&restored.empty();
}
} // namespace hw
