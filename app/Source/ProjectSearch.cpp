#include "Studio.h"
#include "ProjectSearchText.h"
#include "Patterns.h"
#include "Folders21.h"

namespace hw {
using namespace juce;
namespace projectsearch {
using namespace studio_ui;

static String ko(const char* text) {return String::fromUTF8(text);}
enum class Kind { all, track, midi, audio, marker, bar };
struct Hit {
    Kind kind=Kind::track;
    int track=-1,part=-1;
    double beat=0;
    String title,context;
    Colour colour;
    bool isPart()const{return kind==Kind::midi||kind==Kind::audio;}
};
static String caption(Kind k){
    switch(k){
        case Kind::track:return ko("트랙");
        case Kind::midi:return "MIDI";
        case Kind::audio:return "Audio";
        case Kind::marker:return ko("마커");
        case Kind::bar:return ko("마디");
        default:return ko("전체");
    }
}
static String route(const Track& t){
    String v=t.folder;
    if(v.isNotEmpty())v<<ko("  ·  ");
    if(t.reference)v<<ko("레퍼런스");
    else if(t.sendsOnly)v<<"Sends";
    else if(t.bus>=1&&t.bus<=limits21::buses)v<<"Bus "<<String::charToString('A'+t.bus-1);
    else v<<"Master";
    return displayText(v);
}
static String voice(const Track& t){
    String s=instrumentLabel(t);
    if(t.instrument=="vst3") {
        if(isMonginst(t))s=soundLabel(t);
        else if(auto xml=parseXML(t.pluginXml))s=xml->getStringAttribute("name",s);
    }else if(t.instrument=="gm"){
        s=t.midiChannel==10?String("GM Drum Kit"):String(MidiMessage::getGMInstrumentName(jlimit(0,127,t.gmProgram)));
    }else if(isSampleLibrary(t.instrument)&&t.samplePatch.isNotEmpty())s=samplePatchName(t.instrument,t.samplePatch);
    if(!t.layers.empty())s << "  +" << String((int)t.layers.size())<<" Layer";
    return displayText(s);
}

struct Results {
    static constexpr int limit=350;
    std::vector<Hit> rows;
    int count=0;
    void add(Kind k,int track,int part,double beat,const String& title,const String& detail,Colour tint) {
        if(++count<=limit)rows.push_back({k,track,part,beat,displayText(title),detail,tint});
    }
    void fill(const Project& p, String input, Kind filter){
        count=0;rows.clear();
        auto words=terms(input);
        int number=-1;
        auto integerToken=[](const String& word){
            return word.length()>1&&word.length()<=7&&word.substring(1).containsOnly("0123456789");
        };
        if(words.size()==1&&words[0].startsWithChar('@')&&integerToken(words[0])){
            const auto bar=words[0].substring(1).getIntValue();
            const auto at=p.beatForBar(bar-1.);
            if(bar>=1&&at>=0&&at<65536)
                add(Kind::bar,-1,-1,at,String(bar)+ko("마디로 이동"),String(p.tempoAt(at),1)+" BPM",warning);
            return;
        }
        for(int i=words.size();--i>=0;){
            if(words[i].startsWithChar('#')&&integerToken(words[i])){
                const auto n=words[i].substring(1).getIntValue();
                if(n<1||n>(int)p.tracks.size()||(number!=-1&&number!=n-1))return;
                number=n-1;words.remove(i);
            }
        }
        auto accepts=[&](Kind k){return filter==Kind::all||filter==k;};
        auto remaining=[](const StringArray& query,const String& text){
            StringArray missing;
            for(auto& q:query)if(!text.containsIgnoreCase(q))missing.add(q);
            return missing;
        };
        auto ok=[](const StringArray& query,const String& text){
            for(auto& q:query)if(!text.containsIgnoreCase(q))return false;
            return true;
        };
        // List matches by category. Track names and patches are evaluated once
        // per query, so clips only have to match the remaining search terms.
        std::vector<StringArray> extra(p.tracks.size());
        std::vector<String> labels(p.tracks.size());
        for(int i=0;i<(int)p.tracks.size();++i){
            if(number>=0&&number!=i)continue;
            const auto& t=p.tracks[i];
            auto text=trackText(t,i);
            const auto no=String(i+1).paddedLeft('0',2);
            labels[i]=no+"   "+displayText(t.name);
            extra[i]=remaining(words,text);
            if(accepts(Kind::track)&&extra[i].isEmpty()){
                auto info=voice(t)+ko("  ·  ")+route(t);
                if(t.mute)info+="   M";
                if(t.solo)info+="   S";
                if(t.frozenFile.isNotEmpty())info+="   Freeze";
                add(Kind::track,i,-1,0,labels[i],info,displayTrackColour(t.colour));
            }
        }
        if(accepts(Kind::marker)&&number<0){
            for(const auto& m:p.markers)if(ok(words,displayText(m.name)))
                add(Kind::marker,-1,-1,m.beat,m.name,ko("타임라인"),warning);
        }
        for(int i=0;i<(int)p.tracks.size();++i){
            if(number>=0&&number!=i)continue;
            const auto& t=p.tracks[i];const auto& q=extra[i];
            auto consider=[&](Kind k,int part,double at,const String& title,bool muted,bool linked){
                if(!q.isEmpty()&&!ok(q,displayText(title)))return;
                if(count>=limit){++count;return;}
                String detail=labels[i];
                if(muted)detail+="   M";
                if(linked)detail<<ko("   연결");
                add(k,i,part,at,title,detail,displayTrackColour(t.colour));
            };
            if(accepts(Kind::midi))for(int j=0;j<(int)t.clips.size();++j){
                const auto& c=t.clips[j];
                consider(Kind::midi,j,c.start,c.name,c.muted,c.patternId.isNotEmpty());
            }
            if(accepts(Kind::audio))for(int j=0;j<(int)t.audioClips.size();++j){
                const auto& c=t.audioClips[j];
                consider(Kind::audio,-2-j,c.start,c.name,c.muted,false);
            }
        }
    }
};

class Search final : public Component,private ListBoxModel,private Timer {
    struct Field final : TextEditor {
        std::function<bool(const KeyPress&)> shortcut;
        bool keyPressed(const KeyPress& k)override{
            if(shortcut&&shortcut(k))return true;
            return TextEditor::keyPressed(k);
        }
    };
    Studio& studio;
    Field field;
    TextButton cancel{ko("닫기")}, go{ko("선택")}, edit{ko("편집창 열기")},seek{ko("위치로 이동")};
    std::array<TextButton,5> tabs;
    Kind filter=Kind::all;
    Results results;
    ListBox list{"Project search"};
    Rectangle<int> box;
    uint64_t seen=0;
    String lastQuery;
    bool refreshing=false;
    const Hit* current() const {
        int index=list.getSelectedRow();
        return isPositiveAndBelow(index,(int)results.rows.size())?&results.rows[(size_t)index]:nullptr;
    }
    bool ready()const{return !studio.busy()&&!studio.audio.midiRecording()&&!studio.audio.isRecording();}
    void updateButtons(){
        const auto* r=current();
        const bool active=r&&ready();
        go.setEnabled(active);
        go.setButtonText(r&&r->track<0?ko("이동"):ko("선택"));
        const bool part=r&&r->isPart();
        edit.setVisible(part);
        seek.setVisible(part);
        edit.setEnabled(active&&part);
        seek.setEnabled(active&&part);
    }
    void refresh(){
        if(refreshing)return;
        const ScopedValueSetter<bool> guard(refreshing,true);
        seen=studio.revision();lastQuery=field.getText();
        results.fill(studio.project,lastQuery,filter);
        list.deselectAllRows();list.updateContent();
        if(!results.rows.empty()){
            list.selectRow(0);list.scrollToEnsureRowIsOnscreen(0);
        }
        for(int i=0;i<(int)tabs.size();++i)tabs[i].setToggleState(i==(int)filter,dontSendNotification);
        updateButtons();list.repaint();repaint();
    }
    void accept(bool move,bool open){
        if(!ready())return;
        // Do not act on row numbers after another editor changed the project.
        if(seen!=studio.revision()){refresh();return;}
        if(lastQuery!=field.getText())refresh();
        auto* row=current();if(!row)return;
        const Hit hit=*row;
        if(studio.revealSearchResult(hit.track,hit.part,hit.beat,move&&hit.isPart(),open&&hit.isPart()))
            studio.closeProjectSearch();
    }
    int getNumRows()override{return (int)results.rows.size();}
    void selectedRowsChanged(int) override {updateButtons();repaint(box.withTop(box.getBottom()-48));}
    void listBoxItemDoubleClicked(int row,const MouseEvent&) override {
        list.selectRow(row);accept(false,true);
    }
    void returnKeyPressed(int)override {accept(false,false);}
    void paintListBoxItem(int row,Graphics& g,int w,int h,bool selected)override {
        if(!isPositiveAndBelow(row,getNumRows()))return;
        const auto& r=results.rows[row];
        g.fillAll(selected?selection:keyBlack);
        g.setColour(line.withAlpha(.65f));g.drawHorizontalLine(h-1,0,(float)w);
        g.setColour(r.colour);g.fillRect(0,5,3,h-10);
        g.setFont(FontOptions(13));g.drawText(caption(r.kind),11,0,61,h,Justification::centredLeft);
        int mid=jmin(345,jmax(180,w*38/100));
        g.setColour(ink);g.setFont(FontOptions(15));
        g.drawText(r.title,74,0,mid-86,h,Justification::centredLeft,true);
        g.setFont(FontOptions(13));g.setColour(selected?accent:keyWhite);
        g.drawText(r.context,mid,0,w-mid-105,h,Justification::centredLeft,true);
        if(r.kind!=Kind::track){
            auto& p=studio.project;
            auto meter=p.meterAt(r.beat);
            auto pulse=1+(int)std::floor((r.beat-p.barStart(r.beat))*meter.denominator/4.+1.e-8);
            g.setColour(r.track<0?warning:ink);
            g.drawText(String(p.barNumber(r.beat))+" . "+String(pulse),w-100,0,83,h,Justification::centredRight);
        }
    }
    String getTooltipForRow(int row)override{
        if(!isPositiveAndBelow(row,getNumRows()))return {};
        auto& r=results.rows[(size_t)row];
        return r.title+"\n"+r.context;
    }
    void timerCallback()override{
        if(seen!=studio.revision()||lastQuery!=field.getText())refresh();
        else updateButtons();
    }
public:
    explicit Search(Studio& s):studio(s){
        setComponentID("projectSearch");
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        list.setWantsKeyboardFocus(false);
        addAndMakeVisible(field);addAndMakeVisible(list);
        field.setComponentID("findText");list.setComponentID("findResults");
        list.setModel(this);list.setRowHeight(36);list.setMultipleSelectionEnabled(false);
        list.setColour(ListBox::backgroundColourId,keyBlack);list.setOutlineThickness(0);
        field.setFont(FontOptions(16));field.setInputRestrictions(120);
        field.setIndents(9,7);
        field.setTextToShowWhenEmpty(ko("이름, 악기, 폴더   ·   #12 트랙 찾기   ·   @32 마디 이동"),keyWhite);
        field.onTextChange=[this]{if(lastQuery!=field.getText())refresh();};
        field.shortcut=[this](const KeyPress& k){return keyPressed(k);};
        for(int i=0;i<(int)tabs.size();++i){
            auto& b=tabs[i];addAndMakeVisible(b);
            b.setComponentID("findTab"+String(i));
            b.setButtonText(caption((Kind)i));b.setWantsKeyboardFocus(false);
            b.onClick=[this,i]{filter=(Kind)i;refresh();if(isShowing())field.grabKeyboardFocus();};
        }
        for(auto* b:{&cancel,&go,&edit,&seek}){addAndMakeVisible(b);b->setWantsKeyboardFocus(false);}
        cancel.setComponentID("findClose");go.setComponentID("findSelect");
        seek.setComponentID("findSeek");edit.setComponentID("findEdit");
        cancel.onClick=[this]{studio.closeProjectSearch();};
        go.onClick=[this]{accept(false,false);};
        seek.onClick=[this]{accept(true,false);};
        edit.onClick=[this]{accept(false,true);};
        go.setColour(TextButton::buttonColourId,accent);go.setColour(TextButton::textColourOffId,keyBlack);
        go.setTooltip(ko("선택한 항목을 Playlist에서 보기   Enter"));
        seek.setTooltip(ko("파트 시작으로 재생 위치 이동   Shift+Enter"));
        edit.setTooltip(ko("선택한 파트 편집   Cmd/Ctrl+Enter"));
    }
    ~Search()override{stopTimer();list.setModel(nullptr);}
    void start(){
        filter=Kind::all;field.clear();
        refresh();startTimerHz(6);
        if(isShowing())field.grabKeyboardFocus();
    }
    void visibilityChanged()override{if(!isVisible())stopTimer();}
    bool keyPressed(const KeyPress& k)override{
        auto code=k.getKeyCode();auto mods=k.getModifiers();
        if(code==KeyPress::escapeKey){studio.closeProjectSearch();return true;}
        if(mods.isCommandDown()&&code=='F'){
            if(isShowing())field.grabKeyboardFocus();field.selectAll();return true;
        }
        if(code==KeyPress::returnKey){accept(mods.isShiftDown(),mods.isCommandDown());return true;}
        if(!mods.isAnyModifierKeyDown()&&(code==KeyPress::downKey||code==KeyPress::upKey||
           code==KeyPress::pageUpKey||code==KeyPress::pageDownKey)){
            const int step=code==KeyPress::pageUpKey||code==KeyPress::pageDownKey?jmax(1,list.getHeight()/36):1;
            if(getNumRows()>0){
                auto n=jlimit(0,getNumRows()-1,list.getSelectedRow()+((code==KeyPress::upKey||code==KeyPress::pageUpKey)?-step:step));
                list.selectRow(n);list.scrollToEnsureRowIsOnscreen(n);
            }
            return true;
        }
        return false;
    }
    void mouseDown(const MouseEvent& e)override {if(!box.contains(e.getPosition()))studio.closeProjectSearch();}
    void resized()override{
        const int width=jmin(790,getWidth()-48),height=jmin(504,getHeight()-48);
        box=getLocalBounds().withSizeKeepingCentre(width,height);
        const int x=box.getX()+18,y=box.getY()+14,right=box.getRight()-18;
        cancel.setBounds(right-64,y,64,26);
        field.setBounds(x,y+37,right-x,35);
        int xx=x;
        for(auto& b:tabs){b.setBounds(xx,y+82,77,26);xx+=82;}
        list.setBounds(x,y+119,right-x,height-191);
        int bottom=box.getBottom()-45;
        go.setBounds(right-87,bottom,87,29);
        edit.setBounds(right-203,bottom,108,29);
        seek.setBounds(right-327,bottom,116,29);
    }
    void paint(Graphics& g)override{
        g.fillAll(Colours::black.withAlpha(.52f));
        g.setColour(panel);g.fillRoundedRectangle(box.toFloat(),6);
        g.setColour(line);g.drawRoundedRectangle(box.toFloat().reduced(.5f),6,1);
        const int x=box.getX()+18,y=box.getY()+14;
        g.setColour(ink);g.setFont(FontOptions(17,Font::bold));
        g.drawText(ko("프로젝트 검색"),x,y,240,26,Justification::centredLeft);
        g.setColour(accent);g.setFont(FontOptions(14));
        auto count=String(results.count)+ko("개");
        if(results.count>Results::limit)count<<ko(" 중 상위 ")<<Results::limit<<ko("개");
        g.drawText(count,box.getRight()-240,y+82,220,26,Justification::centredRight);
        g.setColour(muted);g.setFont(FontOptions(13));
        const auto* hit=current();
        const auto hints=!hit?ko("Esc  닫기"):hit->track<0?ko("↑ ↓  탐색     Enter  이동     Esc  닫기"):ko("↑ ↓  탐색     Enter  선택     Esc  닫기");
        g.drawText(hints,x,box.getBottom()-45,box.getWidth()-378,29,Justification::centredLeft);
    }
    void paintOverChildren(Graphics& g)override{
        if(results.rows.empty()){
            g.setColour(keyWhite);g.setFont(FontOptions(15));
            g.drawText(ko("일치하는 항목이 없습니다."),list.getBounds(),Justification::centred);
        }
    }
};

bool verify(){
    auto p=emptyProject();p.tracks[0].folder=ko("건반");
    auto& t=p.tracks[0];t.name=ko("밤하늘");t.bus=2;t.clips[0].name="Pulse";
    t.layers.emplace_back().instrument="sana";
    p.markers.push_back({8,"Lights"});
    Track second;second.name="Fx";second.instrument="audio";second.mute=true;
    auto& c=second.audioClips.emplace_back();c.name="Take";c.start=4;c.duration=2;
    p.tracks.push_back(second);
    Results r;
    r.fill(p,ko("건반 칩튠 pULSe"),Kind::all);
    if(r.count!=1||r.rows[0].part!=0)return false;
    r.fill(p,"Bus A",Kind::track);if(r.count)return false;
    r.fill(p,ko("버스 B"),Kind::track);if(r.count!=1)return false;
    p.tracks[0].bus=limits21::buses;p.tracks[0].folder="Score/Keys/Soft";
    r.fill(p,"Score soft Bus P",Kind::track);if(r.count!=1||r.rows.front().track!=0)return false;
    r.fill(p,"Bus G",Kind::track);if(r.count)return false;
    r.fill(p,"#2 Mute",Kind::track);
    if(r.count!=1||r.rows[0].track!=1)return false;
    r.fill(p,"#2 take",Kind::all);
    if(r.count!=1||r.rows[0].part!=-2)return false;
    r.fill(p,"#1 take",Kind::all);if(r.count)return false;
    r.fill(p,"lights",Kind::marker);if(r.count!=1||r.rows[0].beat!=8)return false;
    p.meters={{4.,3,4,1}};p.rebuildTimeline();
    r.fill(p,"@4",Kind::all);if(r.count!=1||r.rows[0].beat!=10.)return false;
    r.fill(p,"@0",Kind::all);if(r.count)return false;
    r.fill(p,"#99999",Kind::all);if(r.count)return false;
    p.tracks[0].clips.resize(500);
    r.fill(p,"",Kind::midi);
    return r.count==500&&r.rows.size()==Results::limit&&matches(trackText(second,1),"Audio mute");
}
} // namespace projectsearch

void Studio::openProjectSearch(){
    if(busy()||audio.isRecording()||audio.midiRecording()){
        showStatus(String::fromUTF8("녹음이나 내보내기가 끝난 뒤 검색하세요."));return;
    }
    if(arrangement.gesture!=Arrangement::Drag::none)return;
    if(!projectSearch){
        projectSearch=std::make_unique<projectsearch::Search>(*this);
        addChildComponent(*projectSearch);
    }
    projectSearch->setBounds(getLocalBounds());projectSearch->setVisible(true);
    projectSearch->toFront(false);
    static_cast<projectsearch::Search&>(*projectSearch).start();
}
void Studio::closeProjectSearch(){
    if(!projectSearch||!projectSearch->isVisible())return;
    projectSearch->setVisible(false);
    if(arrangement.isShowing())arrangement.grabKeyboardFocus();
}
bool Studio::revealSearchResult(int ti,int part,double beat,bool move,bool edit){
    if(busy()||audio.isRecording()||audio.midiRecording())return false;
    if(ti==-1){
        if(!std::isfinite(beat)||beat<0||beat>65536)return false;
        if(inPatternMode())setPatternMode(false);
        seekFromTimeline(beat);
        return true;
    }
    if(!isPositiveAndBelow(ti,(int)project.tracks.size()))return false;
    if(part!=-1&&!patterns::valid(project,{ti,part}))return false;
    const auto& t=project.tracks[(size_t)ti];
    bool folder=folders21::collapsed(project,t.folder).isNotEmpty();
    bool bus=t.bus>0&&t.bus<=limits21::buses&&project.folded[(size_t)t.bus-1];
    arrangement.clearSelection();
    if(folder||bus){
        checkpoint();
        if(folder)folders21::reveal(project,t.folder);
        if(bus)project.folded[(size_t)t.bus-1]=false;
        arrangement.resized();changed(true);
    }
    if(part==-1){
        select(ti,-1);
        selectedAudio=-1;
        arrangement.selectedHeaders.insert(t.id);arrangement.headerAnchor=t.id;
        refreshInspector();
    }else{
        const double at=patterns::start(project,{ti,part});
        arrangement.focusPart({ti,part});
        arrangement.parts.emplace(ti,part);
        arrangement.showBeat(at);
        if(move)audio.seek(at);
        if(edit){
            closeProjectSearch();
            openEditor();
        }
    }
    arrangement.repaint();
    return true;
}
} // namespace hw
