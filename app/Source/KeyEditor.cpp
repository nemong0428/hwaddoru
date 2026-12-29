#include "Editors.h"
#include "VelocityEditor.h"
#include "NoteFilterPanel17.h"
#include "NoteTools18.h"
#include "EventEditor22.h"

namespace hw {
using namespace juce;

int PianoRoll::previewVelocity(const Velocity15& shape,bool apply,bool show) {
    syncLayers();
    clearTimingPreview();
    if(!canEditTiming() || selection.empty())return 0;
    const auto& notes=layers.flat.notes;
    const VelocitySpan span(notes,selection);
    // A preview only needs the affected notes, including when editing multiple parts.
    std::optional<Clip> edited;
    int changed=0;
    for(int i:selection){
        if(!isPositiveAndBelow(i,(int)notes.size()))continue;
        auto n=notes[(size_t)i];
        const auto velocity=shape.transform(n.velocity,span.fraction(n.start));
        if(velocity==n.velocity)continue;
        ++changed;
        n.velocity=velocity;
        if(apply){
            if(!edited)edited=layers.flat;
            edited->notes[(size_t)i]=n;
        }else if(show)timingNotes.push_back(n);
    }
    if(edited)commitEdit(std::move(*edited),selection);
    else if(show)repaint();
    return changed;
}

bool verifyVelocity15(){
    Velocity15 v{Velocity15::absolute,15,115};
    auto result=[&](int old,double position){return roundToInt(127*v.transform(old/127.f,position));};
    if(result(90,0)!=15||result(90,.25)!=40||result(90,1)!=115)return false;
    v.curve=25;
    if(result(90,.5)!=40)return false;
    v.smooth=true;
    const auto a=v.valueAt(.2);
    std::swap(v.first,v.last);v.curve=-v.curve;
    if(std::abs(v.valueAt(.8)-a)>1.e-8)return false;
    v={Velocity15::offset,-15,45};
    if(result(65,.5)!=80||result(85,.5)!=100||result(2,0)!=1||result(120,1)!=127)return false;
    v={Velocity15::percent,50,150,0,50};
    if(result(80,0)!=60||result(80,1)!=100||v.transform(.748f,.5)!=.748f)return false;
    v.strength=0;
    if(v.transform(.3487f,.2)!=.3487f)return false;
    std::vector<Note> notes(5);
    notes[0].start=10;notes[1].start=notes[3].start=12;notes[2].start=18;notes[4].start=25;
    const VelocitySpan span(notes,{0,1,2,3,6});
    return span.fraction(notes[1].start)==.25&&span.fraction(notes[3].start)==.25&&
           VelocitySpan(notes,{1,3}).single()&&!VelocitySpan(notes,{}).single();
}
namespace {
using namespace studio_ui;

String ko(const char* text) {
    return String::fromUTF8(text);
}

class KeyEditor final : public Component, private Timer {
public:
    explicit KeyEditor(Studio& owner) : studio(owner), piano(owner.piano) {
        setWantsKeyboardFocus(true);
        for (Component* component : std::initializer_list<Component*>{
                 &part, &multi, &percentage, &lengthScale, &velocityScale, &piano, &play, &smart, &pen, &tool, &snap, &grid, &quantize,
                 &ghost,    &follow,       &more,       &remove, &copy,          &minus,
                 &plus,     &fit,          &strength,   &swing,  &root,          &scale,
                 &chordBox, &scaleApply,   &insert,     &legato, &human,         &glue,
                 &trim,     &velocityDown, &velocityUp, &info,   &strengthTitle, &swingTitle})
            addAndMakeVisible(component);

        for (auto* button :
             {&undo, &redo, &smart, &pen, &part, &multi, &play, &snap, &quantize, &ghost, &follow, &more, &remove, &copy, &minus, &plus, &fit,
              &scaleApply, &insert, &legato, &human, &glue, &trim, &velocityDown, &velocityUp, &lengthScale, &velocityScale})
            button->setWantsKeyboardFocus(false);
        addAndMakeVisible(undo);
        addAndMakeVisible(redo);
        play.getProperties().set("hwTool","play");
        undo.getProperties().set("hwTool","undo");
        redo.getProperties().set("hwTool","redo");
        for(auto* tab:{&smart,&pen})tab->getProperties().set("hwTool","nav");
        for(auto* action:{&snap,&quantize,&ghost,&multi,&follow,&more,&midiToggle,&minus,&plus,&fit,&copy,&remove,&findNotes,&noteActions})
            action->getProperties().set("hwTool","text");
        undo.setTooltip(ko("실행 취소   Cmd/Ctrl+Z"));
        redo.setTooltip(ko("다시 실행   Cmd/Ctrl+Shift+Z"));
        undo.onClick=[this]{piano.historyStep(false);};
        redo.onClick=[this]{piano.historyStep(true);};
        play.onClick = [this] { piano.playPart(); };
        play.setTooltip(ko("재생 · 일시정지   Space"));
        smart.setComponentID("smartTool");
        pen.setComponentID("drawTool");
        smart.setTooltip(ko("기본   0\n빈 곳 클릭으로 음표 입력\n드래그로 영역 선택"));
        pen.setTooltip(ko("그리기   2\n빈 곳에서 오른쪽으로 끌어 음표 길이 지정"));
        smart.onClick = [this] { choose(PianoRoll::Smart); };
        pen.onClick = [this] { choose(PianoRoll::Draw); };
        tool.setTitle(ko("다른 도구"));editor21::style(tool);editor21::style(grid);
        tool.setComponentID("pianoTools");
        tool.setTooltip(ko("선택   1   음표 위에서도 영역 드래그\n지우기   3\n나누기   4\n브러시   5\n마우스와 표시 설정"));
        for(int i : {1,3,4,5})tool.addItem(toolName(i,false),i+1);
        tool.addSeparator();
        tool.addItem(ko("마우스와 표시 설정…"),100);
        tool.addItem(ko("마지막 편집 위치    Shift+Home"),101);
        tool.onChange = [this] {
            const int id = tool.getSelectedId();
            if (id==100 || id==101) {
                syncTool();
                if (id==100) piano.mouseOptions(tool);
                else { piano.jumpToEdit(); piano.grabKeyboardFocus(); }
            } else if (id>0 && id<=6) choose(static_cast<PianoRoll::Tool>(id-1));
        };
        grid.addItemList({"1/4", "1/8", "1/16", "1/32", "1/64", "1/8 T", "1/16 T", "1/32 T"}, 1);
        grid.onChange = [this] {
            const int index = grid.getSelectedId() - 1;
            if (isPositiveAndBelow(index, (int)grids.size())) piano.setGrid(grids[(size_t)index]);
            piano.grabKeyboardFocus();
        };
        setupToggle(snap, piano.snapEnabled, ko("격자에 맞추기   B\nAlt를 누른 채 드래그하면 자유롭게 이동"));
        setupToggle(ghost, piano.ghosts, ko("다른 트랙의 음표 표시   G\nCmd/Ctrl+Alt+클릭으로 해당 음표 편집"));
        part.setTitle(ko("입력 트랙 선택"));
        part.setComponentID("pianoPart27");
        part.onClick = [this] { piano.pickTrack(part); };
        multi.setTooltip(ko("같은 위치와 길이의 MIDI 파트 함께 편집   T\n음표를 더블클릭해 입력 트랙 전환"));
        multi.onClick = [this] {
            piano.setMulti(!piano.isMulti());
            sync();
            piano.grabKeyboardFocus();
        };
        setupToggle(follow, piano.follow, ko("재생 위치를 따라 연속 스크롤 · F\n재생 중 직접 가로로 이동하면 Follow가 꺼집니다"));
        quantize.onClick = [this] { piano.quantize(); };
        quantize.setTooltip(ko("선택한 음표를 격자에 맞추기   Q"));
        copy.onClick = [this] { piano.duplicateSelected(); };
        remove.onClick = [this] { piano.removeSelected(); };
        minus.onClick = [this] { piano.zoom(.8); };
        plus.onClick = [this] { piano.zoom(1.25); };
        fit.onClick = [this] { piano.fitPart(); };
        fit.setTooltip(ko("파트 전체 보기"));
        setupTiming();
        more.setClickingTogglesState(true);
        more.onClick = [this] {
            if(more.getToggleState()&&timingOpen)showTiming(false);
            resized();
            repaint();
        };

        setupPercent(strength, strengthTitle, "Strength", piano.strength);
        setupPercent(swing, swingTitle, "Swing", piano.swing);
        root.addItemList({"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"}, 1);
        root.setSelectedId(piano.scaleRoot + 1, dontSendNotification);
        root.onChange = [this] {
            piano.scaleRoot = root.getSelectedId() - 1;
            piano.repaint();
            piano.grabKeyboardFocus();
        };
        root.setComponentID("scaleRoot");
        scale.setComponentID("scaleType");
        scale.addItemList({"Chromatic", "Major", "Natural Minor", "Harmonic Minor", "Dorian", "Lydian",
                           "Phrygian","Mixolydian","Locrian","Melodic Minor","Major Pentatonic",
                           "Minor Pentatonic","Blues","Whole Tone"}, 1);
        addAndMakeVisible(scaleSnap);
        scaleSnap.setComponentID("scaleSnap");
        scaleSnap.setWantsKeyboardFocus(false);
        setupToggle(scaleSnap,piano.scaleSnap,ko("그리기와 브러시, 음표를 끌 때 음계에 맞추기\n그룹은 잡은 음표를 기준으로 이동합니다."));
        scaleSnap.setEnabled(piano.scaleType!=0);
        scale.setSelectedId(piano.scaleType + 1, dontSendNotification);
        scale.onChange = [this] {
            piano.scaleType = scale.getSelectedId() - 1;
            scaleSnap.setEnabled(piano.scaleType!=0);
            piano.repaint();
            piano.grabKeyboardFocus();
        };
        chordBox.addItemList({"Major", "Minor", "Maj7", "Min7"}, 1);
        chordBox.setSelectedId(1, dontSendNotification);
        insert.onClick = [this] { piano.chord(chordBox.getSelectedId() - 1); };
        scaleApply.onClick = [this] { piano.scaleNotes(); };
        legato.onClick = [this] { piano.legato(); };
        human.onClick = [this] { piano.humanize(); };
        glue.onClick = [this] { piano.glueSelected(); };
        glue.setTooltip(ko("같은 높이의 선택 음표 잇기   Shift+G"));
        trim.onClick = [this] { piano.trimSelected(); };
        trim.setTooltip(ko("같은 높이에서 겹치는 음표의 끝 정리   J"));
        velocityDown.onClick = [this] { piano.adjustVelocity(-5); };
        velocityUp.onClick = [this] { piano.adjustVelocity(5); };
        percentage.setTitle(ko("선택 음표 배율"));
        percentage.setFont(FontOptions(14));percentage.setJustification(Justification::centred);percentage.setIndents(4,0);
        percentage.setInputRestrictions(3,"0123456789");
        percentage.setText("80",false);
        percentage.setSelectAllWhenFocused(true);
        percentage.onReturnKey = [this] { piano.grabKeyboardFocus(); };
        percentage.onEscapeKey = [this] { piano.grabKeyboardFocus(); };
        percentage.setTooltip(ko("1~400%\n‘길이’ 또는 ‘Velocity’ 버튼을 눌러 적용"));
        auto apply = [this](bool toVelocity) {
            const auto factor=jlimit(1,400,percentage.getText().getIntValue());
            if (percentage.getText().isEmpty()) return;
            percentage.setText(String(factor),false);
            piano.scaleSelected(factor/100.,toVelocity);
            piano.grabKeyboardFocus();
        };
        lengthScale.onClick=[apply] {apply(false);};
        velocityScale.onClick=[apply] {apply(true);};
        lengthScale.setTooltip(ko("선택한 음표 길이에 배율 적용\n시작 위치는 유지합니다."));
        velocityScale.setTooltip(ko("선택한 음표의 Velocity에 배율 적용"));
        const StringArray titles{"Start", "Length", "Pitch", "Velocity", "Pan"};
        for (int i = 0; i < 5; ++i) {
            auto& title = names[(size_t)i];
            auto& field = values[(size_t)i];
            addAndMakeVisible(title);
            addAndMakeVisible(field);
            title.setText(titles[i], dontSendNotification);
            title.setFont(FontOptions(13));
            field.setTitle(titles[i]);
            field.setComponentID("note"+titles[i]);
            field.setFont(FontOptions(14));field.setJustification(Justification::centredLeft);field.setIndents(4,0);
            field.setInputRestrictions(i==4?4:10, i == 4 ? "-0123456789" : i >= 2 ? "0123456789" : "0123456789.");
            field.setSelectAllWhenFocused(true);
            field.onEscapeKey = [this] { piano.grabKeyboardFocus(); };
            field.onReturnKey = [this, i] {
                const auto text = values[(size_t)i].getText().trim();
                if (text.isNotEmpty() && text != "." && text != "-" && text.lastIndexOfChar('-')<=0 &&
                    text.indexOfChar('.') == text.lastIndexOfChar('.'))
                    piano.setNoteValue(i, text.getDoubleValue());
                piano.grabKeyboardFocus();
            };
        }
        values[0].setTooltip(ko("파트 시작부터의 위치 · beat"));
        values[1].setTooltip(ko("음표 길이 · beat"));
        values[2].setTooltip(ko("MIDI 음높이 · 0~127"));
        values[3].setTooltip(ko("Velocity · 1~127"));
        values[4].setTooltip(ko("Note Pan   N\n왼쪽 -100 · 가운데 0 · 오른쪽 100\nSalamander, VCSL, VSCO 2 CE, GM, Drum Sampler 전용"));
        addAndMakeVisible(findNotes);
        findNotes.setComponentID("findNotes");
        findNotes.setWantsKeyboardFocus(false);
        findNotes.setTooltip(ko("음표 찾기   Cmd/Ctrl+F\n음높이 · Velocity · 길이 · 루프"));
        addChildComponent(filter);
        filter.layoutChanged=[this] {
            resized();
            if(!filter.isVisible())piano.timingDirty=true;
            repaint();
        };
        piano.openNoteFilter=[this]{
            if(!piano.canEditTiming()||filter.isVisible())return;
            filter.start();
            if(filter.isVisible()) {
                piano.clearTimingPreview();
                piano.timingDirty=true;
            }
        };
        findNotes.onClick=piano.openNoteFilter;
        addAndMakeVisible(noteActions);addChildComponent(noteTools);
        noteActions.setComponentID("noteActions");
        noteActions.setWantsKeyboardFocus(false);
        noteActions.setTooltip(ko("길이 · Velocity · 위치 일괄 편집   Shift+T\n모티프 보관함   Shift+B\n선택 음표 Mute   M"));
        piano.openNoteTools=[this](bool shelf){
            if(filter.isVisible()||!piano.canEditTiming())return;
            if(timingOpen)showTiming(false);
            if(more.getToggleState()){more.setToggleState(false,dontSendNotification);resized();}
            noteTools.start(shelf);
        };
        noteActions.onClick=[this]{piano.openNoteTools(piano.selection.empty());};
        addChildComponent(events22);
        piano.openEvents22=[this](bool groove){
            if(!piano.canEditTiming()||filter.isVisible()||noteTools.isVisible())return;
            if(timingOpen)showTiming(false);
            events22.start(groove);
        };
        info.setFont(FontOptions(13));
        info.setColour(Label::textColourId, muted);
        info.setJustificationType(Justification::centredRight);
        piano.gestureFinished=[this]{ sync(); };
        setSize(1100, 720);
        sync();
        startTimerHz(10);
    }

    ~KeyEditor() override {
        stopTimer();
        piano.rememberPartView();
        piano.gestureFinished={};
        piano.openNoteFilter={};piano.openNoteTools={};piano.openEvents22={};
        filter.detach();
        piano.timingPanel={};
        piano.velocityPanel={};
        piano.clearTimingPreview();
        removeChildComponent(&piano);
    }

    void paint(Graphics& g) override {
        g.fillAll(panel);
        g.setColour(bg);
        g.fillRect(0,42,getWidth(),37);
        g.setColour(line);
        g.drawHorizontalLine(piano.getY() - 1, 0, (float)getWidth());
        if (percentage.isVisible()) {
            g.setColour(keyWhite);
            g.setFont(FontOptions(14));
            g.drawText("%", percentage.getRight()+4,percentage.getY(),16,percentage.getHeight(),Justification::centredLeft);
        }
    }

    void resized() override {
        auto row = getLocalBounds().reduced(12, 0).withY(10).withHeight(28);
        auto place = [](Component& item, Rectangle<int>& area, int width, int gap = 6) {
            item.setBounds(area.removeFromLeft(width));
            area.removeFromLeft(gap);
        };
        const bool narrow = getWidth() < 1100;
        if (compactTool!=int(narrow)) {
            compactTool=int(narrow);
            tool.setTextWhenNothingSelected(ko(narrow?"도구":"다른 도구"));
            for (int i : {1,3,4,5}) tool.changeItemText(i+1,toolName(i,narrow));
            syncTool();
        }
        // Transport, editing, grid, viewing options and zoom have stable anchor points.
        place(play,row,34,narrow?3:5);
        place(undo,row,narrow?27:29,narrow?2:3);
        place(redo,row,narrow?27:29,narrow?8:14);
        place(smart,row,narrow?50:63,narrow?2:4);
        place(pen,row,narrow?61:74,narrow?2:4);
        place(tool,row,narrow?82:108,narrow?9:14);
        place(snap,row,narrow?44:54,narrow?3:4);
        place(grid,row,narrow?65:78,narrow?9:14);
        place(ghost,row,narrow?51:58,narrow?2:4);
        place(multi,row,narrow?64:76,narrow?2:4);
        place(follow,row,narrow?53:65,narrow?8:12);
        place(midiToggle,row,narrow?78:86,narrow?3:4);
        place(more,row,narrow?70:86,narrow?7:11);
        auto zoomRow=row.removeFromRight(narrow?123:130);
        place(minus,zoomRow,32,3);
        place(fit,zoomRow,zoomRow.getWidth()-35,3);
        place(plus,zoomRow,32,0);

        // Contextual fields use the same row as the part name. Showing them must
        // never shift the pitch grid under the pointer during a selection sweep.
        auto fields=getLocalBounds().reduced(12,0).withY(47).withHeight(26);
        place(part,fields,narrow?110:140,narrow?7:8);
        const int labels[]{41,51,40,58,34};
        const int widths[]{64,64,42,42,43};
        const int wideLabels[]{42,52,42,60,34};
        const int wideWidths[]{73,73,45,45,47};
        for (int i=0;i<5;++i) {
            place(names[(size_t)i],fields,narrow?labels[i]:wideLabels[i],0);
            place(values[(size_t)i],fields,narrow?widths[i]:wideWidths[i],i==4?(narrow?7:8):(narrow?3:5));
        }
        place(quantize,fields,narrow?70:78,narrow?3:4);
        place(copy,fields,narrow?43:48,narrow?3:4);
        place(remove,fields,narrow?43:48,narrow?6:10);
        noteActions.setButtonText(ko(narrow?"변형":"변형 · 보관함"));
        noteActions.setBounds(fields.removeFromRight(narrow?52:103));
        fields.removeFromRight(narrow?3:5);
        findNotes.setButtonText(ko(narrow?"찾기":"음표 찾기"));
        findNotes.setBounds(fields.removeFromRight(narrow?54:70));
        layoutReadout();
        noteTools.setBounds(getLocalBounds());events22.setBounds(getLocalBounds());
        filter.setBounds(getLocalBounds());
        const bool expanded = more.getToggleState();
        for (Component* item : std::initializer_list<Component*>{
                 &scaleSnap,&strength, &strengthTitle, &swing, &swingTitle, &root, &scale, &chordBox, &legato, &human,
                 &scaleApply, &insert, &glue, &trim, &velocityDown, &velocityUp, &percentage, &lengthScale, &velocityScale})
            item->setVisible(expanded);
        if (expanded) {
            auto edits = getLocalBounds().reduced(12, 0).withY(83).withHeight(27);
            place(strengthTitle, edits, 74, 0);
            place(strength, edits, 145, 10);
            place(swingTitle, edits, 54, 0);
            place(swing, edits, 145, 12);
            place(legato, edits, 64);
            place(scaleSnap, edits, 98);
            place(human, edits, 91, 5);
            place(glue, edits, 58);
            place(trim, edits, 86);
            auto guides = getLocalBounds().reduced(12, 0).withY(119).withHeight(27);
            place(root, guides, 70);
            place(scale, guides, 146);
            place(scaleApply, guides, 94, 8);
            place(chordBox, guides, 104);
            place(insert, guides, 93, 12);
            place(velocityDown, guides, 69);
            place(velocityUp, guides, 69, 12);
            place(percentage, guides, 44, 22);
            place(lengthScale, guides, 50);
            place(velocityScale, guides, 50);
        }
        layoutTiming();
        piano.setBounds(getLocalBounds().withTrimmedTop(filter.isVisible() || (timingOpen && timingIndex==4) ? 219 : expanded || timingOpen ? 157 : 82));
    }

    bool keyPressed(const KeyPress& key) override {
        if(events22.isVisible())return events22.keyPressed(key);
        if(noteTools.isVisible())return noteTools.keyPressed(key);
        if(filter.isVisible())return filter.keyPressed(key);
        return piano.keyPressed(key);
    }

private:
    Studio& studio;
    PianoRoll& piano;
    notefilter::Panel filter{piano};
    NoteToolsPanel noteTools{piano};
    EventEditor22 events22{piano};
    int compactTool=-1;
    int lastWidth27=-1;
    String lastHeader27;
    static String toolName(int number,bool narrow){
        const char* modes[]{"기본","선택","그리기","지우기","나누기","브러시"};
        return ko(modes[number])+(narrow?String{}:"  ["+String(number)+"]");
    }
    void syncTool() {
        smart.setToggleState(piano.tool==PianoRoll::Smart,dontSendNotification);
        pen.setToggleState(piano.tool==PianoRoll::Draw,dontSendNotification);
        tool.setSelectedId(smart.getToggleState()||pen.getToggleState()?0:int(piano.tool)+1,dontSendNotification);
    }
    void choose(PianoRoll::Tool next) {
        piano.tool=next;
        syncTool();
        piano.grabKeyboardFocus();
    }
    void layoutReadout(){
        const auto left=(remove.isVisible()?remove:part).getRight()+8;
        const auto width=findNotes.getX()-left-6;
        info.setVisible(width>=64);
        info.setBounds(left,part.getY(),jmax(0,width),part.getHeight());
        info.setJustificationType(remove.isVisible()?Justification::centredRight:Justification::centredLeft);
    }
    TextButton noteActions;
    TextButton findNotes{ko("음표 찾기")};
    TextButton scaleSnap{"Scale Snap"},midiToggle{ko("MIDI 도구")},midiApply{ko("적용")},
        midiExit{ko("닫기")},preview{ko("미리 보기")},capture{ko("Groove 추출")},reroll{ko("다시 섞기")};
    VelocityEditor velocity;
    ComboBox midiMode,flavour;
    ToggleButton option;
    Label result;
    std::array<Label,3> timingTitles;
    std::array<Slider,3> timingSliders;
    std::array<edit::Timing,4> memory{};
    bool timingOpen=false,configuring=false,wasBlocked=false;
    int timingIndex=0;
    double currentGrid=0;
    uint64_t timingRevision=~uint64_t{};
    edit::Selection timingSelection;

    void setupTiming(){
        memory[1]={edit::TimingTool::strum,40,0,8,.25,0,1,true};
        memory[2]={edit::TimingTool::legato,100,0,0,.25,0,1,false};
        memory[3]={edit::TimingTool::groove,100,25,0,.25,0,1,false};
        for(auto* button:{&midiToggle,&midiApply,&midiExit,&preview,&capture,&reroll}){
            addAndMakeVisible(button);button->setWantsKeyboardFocus(false);
        }
        midiToggle.setTooltip(ko("Humanize · Strum · Legato · Groove   Shift+Q\nVelocity 곡선   Shift+V\n이벤트 · MPE   Shift+E"));
        midiToggle.onClick=[this]{showTiming(!timingOpen);};
        midiApply.setComponentID("midiApply");
        midiExit.setComponentID("midiExit");
        midiMode.setComponentID("midiMode");
        flavour.setComponentID("midiChoice");
        option.setComponentID("midiOption");
        result.setComponentID("midiStatus");
        capture.setComponentID("midiCapture");
        midiApply.setColour(TextButton::buttonColourId,accent);
        midiApply.setColour(TextButton::textColourOffId,bg);
        piano.timingPanel=[this](bool close){
            if(close&&!timingOpen)return false;
            showTiming(!close&&!timingOpen);return true;
        };
        for(auto* c:std::initializer_list<Component*>{&midiMode,&flavour,&option,&result})
            addAndMakeVisible(c);
        addChildComponent(velocity);
        velocity.onChange=[this]{if(timingOpen&&timingIndex==4)refreshTiming();};
        piano.velocityPanel=[this]{
            timingIndex=4;
            midiMode.setSelectedId(5,dontSendNotification);
            showTiming(true);
        };
        midiMode.addItemList({"Humanize","Strum","Legato","Groove","Velocity"},1);
        midiMode.addSeparator();midiMode.addItem(ko("이벤트 · MPE"),6);midiMode.addItem(ko("Groove 편집"),7);
        midiMode.setScrollWheelEnabled(false);flavour.setScrollWheelEnabled(false);
        midiMode.setSelectedId(1,dontSendNotification);
        midiMode.onChange=[this]{
            const int id=midiMode.getSelectedId();
            if(id>=6){
                midiMode.setSelectedId(timingIndex+1,dontSendNotification);
                if(piano.openEvents22)piano.openEvents22(id==7);
                return;
            }
            timingIndex=jlimit(0,4,id-1);
            updateControls();resized();refreshTiming();
        };
        result.setColour(Label::textColourId,warning);result.setFont(FontOptions(13));
        auto settingsChanged=[this]{
            if(configuring||!timingOpen||timingIndex==4)return;
            auto& p=memory[timingIndex];
            p.first=timingSliders[0].getValue();p.second=timingSliders[1].getValue();
            p.third=timingSliders[2].getValue();p.choice=jmax(0,flavour.getSelectedId()-1);
            p.option=option.getToggleState();
            refreshTiming();
        };
        for(int i=0;i<3;++i){
            auto& label=timingTitles[i];auto& s=timingSliders[i];
            addAndMakeVisible(label);addAndMakeVisible(s);
            label.setFont(FontOptions(13));label.setColour(Label::textColourId,muted);
            s.setComponentID("midi"+String(i+1));s.setSliderStyle(Slider::LinearHorizontal);
            s.setTextBoxStyle(Slider::TextBoxRight,false,67,24);s.setScrollWheelEnabled(false);
            s.onValueChange=settingsChanged;
        }
        flavour.onChange=[this,settingsChanged]{
            if(configuring)return;
            if(timingIndex==3){
                auto& p=memory[3];p.choice=jmax(0,flavour.getSelectedId()-1);
                p.third=p.choice==1?100:0;
                updateControls();
            }
            settingsChanged();
        };
        option.onClick=settingsChanged;
        midiExit.onClick=[this]{showTiming(false);};
        preview.setComponentID("midiPreview");
        preview.setToggleState(true,dontSendNotification);
        preview.setTooltip(ko("변경될 위치와 강약을 노란색으로 표시\n재생은 적용한 뒤 바뀝니다."));
        preview.onClick=[this]{preview.setToggleState(!preview.getToggleState(),dontSendNotification);refreshTiming();};
        midiApply.onClick=[this]{
            if(!piano.canEditTiming())return;
            const auto count=timingIndex==4?piano.previewVelocity(velocity.settings(),true,false):piano.previewTiming(currentTiming(),true,false);
            if(count>0){
                studio.showStatus(ko("MIDI 편집 · ")+String(count)+ko("개 적용"));
                showTiming(false);
            }else refreshTiming();
        };
        reroll.onClick=[this]{
            auto& seed=memory[0].seed;seed=seed>=1000000?1:seed+1;refreshTiming();
        };
        capture.setTooltip(ko("선택한 음표의 시작 오차와 상대 강약을 16칸으로 추출\n피치와 음표는 복사하지 않습니다."));
        capture.onClick=[this]{
            if(!piano.captureGroove())return;
            auto& p=memory[3];p.choice=1;p.second=0;p.third=100;
            updateControls();
            // Extraction takes no undo step. Select another passage to apply it.
            refreshTiming();
            result.setText(ko("추출 완료 · ")+String((int)piano.groove.used.count())+ko("칸"),dontSendNotification);
        };
        updateControls();
    }

    void showTiming(bool open){
        timingOpen=open;
        midiToggle.setToggleState(open,dontSendNotification);
        if(open){
            more.setToggleState(false,dontSendNotification);
            updateControls();
        }else{
            piano.clearTimingPreview();
            timingSelection.clear();
        }
        resized();repaint();
        if(open)refreshTiming();
        if(piano.isShowing())piano.grabKeyboardFocus();
    }
    edit::Timing currentTiming(){
        auto p=memory[(size_t)timingIndex];p.grid=studio.snap;return p;
    }
    void refreshTiming(){
        if(!timingOpen)return;
        const bool ready=piano.canEditTiming();
        if(!ready&&wasBlocked&&!piano.timingDirty)return;
        wasBlocked=!ready;
        piano.timingDirty=false;
        timingRevision=studio.revision();timingSelection=piano.selection;currentGrid=studio.snap;
        const bool show=preview.getToggleState();
        const int count=timingIndex==4?piano.previewVelocity(velocity.settings(),false,show):piano.previewTiming(currentTiming(),false,show);
        if(timingIndex==4)velocity.selectionChanged(VelocitySpan(piano.displayedNotes(),piano.selection).single());
        midiApply.setEnabled(ready&&count>0);
        capture.setEnabled(ready&&!piano.selection.empty());
        String state;
        if(!ready)state=ko("편집 대기");
        else if(piano.selection.empty())state=ko("음표 선택");
        else if(count==0)state=timingIndex==1?ko("동시음 선택"):ko("변경 없음");
        else state=String(count)+ko("개 변경 예정");
        result.setText(state,dontSendNotification);
    }
    void updateControls(){
        if(timingIndex==4){piano.setControllerLane(-1);piano.timingDirty=true;return;}
        configuring=true;
        const auto& p=memory[timingIndex];
        const double v[3]{p.first,p.second,p.third};
        auto param=[&](int i,const char* title,int min,int max,const char* suffix,const char* tip){
            auto& s=timingSliders[(size_t)i];
            timingTitles[i].setText(ko(title),dontSendNotification);
            s.setRange(min,max,1);s.setTextValueSuffix(suffix);s.setValue(v[i],dontSendNotification);
            s.setTitle(ko(title));s.setTooltip(ko(tip));s.updateText();
        };
        flavour.clear(dontSendNotification);
        switch(timingIndex){
        case 0:
            flavour.addItemList({ko("앞뒤로"),ko("늦게만"),ko("빠르게만")},1);
            option.setButtonText(ko("동시음 유지"));
            param(0,"Timing",0,100," ms","시작 위치를 흔드는 최대 시간");
            param(1,"Velocity",0,64,"","강약 변화 범위");
            param(2,"Length",0,90,"%","길이 변화 범위");
            break;
        case 1:
            flavour.addItemList({ko("저음부터"),ko("고음부터"),ko("저음 · 교대"),ko("고음 · 교대")},1);
            option.setButtonText(ko("끝 위치 유지"));
            param(0,"폭",0,500," ms","첫 음부터 마지막 음까지 벌릴 시간");
            param(1,"Vel 차이",-100,100,"","양수는 마지막 음을 더 세게, 음수는 더 약하게");
            param(2,"묶기",0,120," ms","첫 음에서 이 시간 안에 시작한 음을 함께 조절");
            break;
        case 2:
            flavour.addItemList({ko("다음 음표"),ko("같은 높이"),ko("선택 안에서")},1);
            option.setButtonText(ko("파트 끝까지"));
            param(0,"Strength",0,100,"%","음표 길이를 목표에 맞추는 비율");
            param(1,"겹침",-250,250," ms","음수는 다음 음과 간격을 둡니다.");
            param(2,"최대 쉼",0,2000," ms","현재 음의 끝과 다음 음의 시작 사이가 이 값보다 길면 건너뜁니다.\n0은 제한 없음");
            break;
        default:
            flavour.addItemList({ko("기본 격자"),ko("추출한 리듬")},1);
            flavour.setItemEnabled(2,piano.groove.used.any());
            option.setButtonText(ko("끝 위치 유지"));
            param(0,"Strength",0,100,"%","격자 또는 추출한 타이밍에 맞추는 비율");
            param(1,"Swing",-95,100,"%","두 번째 칸마다 늦추거나 당기는 정도");
            if(p.choice==1)param(2,"Accent",0,100,"%","추출한 상대 강약을 반영하는 정도");
            else param(2,"Vel 차이",-64,64,"","두 번째 칸마다 강약을 더하거나 뺍니다.");
            break;
        }
        flavour.setSelectedId(1+p.choice,dontSendNotification);
        option.setToggleState(p.option,dontSendNotification);
        configuring=false;
    }
    void layoutTiming(){
        for(auto* c:std::initializer_list<Component*>{&midiMode,&flavour,&option,&result,&preview,&midiApply,&midiExit})
            c->setVisible(timingOpen);
        capture.setVisible(timingOpen&&timingIndex==3);
        reroll.setVisible(timingOpen&&timingIndex==0);
        const auto standard=timingOpen&&timingIndex!=4;
        for(auto& l:timingTitles)l.setVisible(standard);
        for(auto& s:timingSliders)s.setVisible(standard);
        option.setVisible(standard);
        flavour.setVisible(standard);
        velocity.setVisible(timingOpen&&!standard);
        result.setJustificationType(standard?Justification::centredLeft:Justification::centred);
        if(!timingOpen)return;
        if(timingIndex==4){
            const int x=getWidth()-132;
            midiMode.setBounds(12,83,144,27);
            velocity.setBounds(12,83,x-24,126);
            result.setBounds(x,83,120,27);preview.setBounds(x,116,120,27);
            midiApply.setBounds(x,149,120,27);midiExit.setBounds(x,182,120,27);
            return;
        }
        auto lineA=getLocalBounds().reduced(12,0).withY(83).withHeight(27);
        auto lineB=getLocalBounds().reduced(12,0).withY(119).withHeight(27);
        midiMode.setBounds(lineA.removeFromLeft(144));lineA.removeFromLeft(8);
        const int width=lineA.getWidth()/3;
        for(int i=0;i<3;++i){
            auto field=lineA.removeFromLeft(width);
            timingTitles[i].setBounds(field.removeFromLeft(67));
            timingSliders[i].setBounds(field.withTrimmedRight(7));
        }
        flavour.setBounds(lineB.removeFromLeft(144));lineB.removeFromLeft(9);
        option.setBounds(lineB.removeFromLeft(132));lineB.removeFromLeft(4);
        if(timingIndex==0)reroll.setBounds(lineB.removeFromLeft(104));
        if(timingIndex==3)capture.setBounds(lineB.removeFromLeft(131));
        midiExit.setBounds(lineB.removeFromRight(70));lineB.removeFromRight(6);
        midiApply.setBounds(lineB.removeFromRight(82));lineB.removeFromRight(6);
        preview.setBounds(lineB.removeFromRight(109));
        result.setBounds(lineB.reduced(10,0));
    }

    TextButton undo{ko("실행 취소")}, redo{ko("다시 실행")}, smart{ko("기본")}, pen{ko("그리기")};
    static constexpr std::array<double, 8> grids{1., .5, .25, .125, .0625, 1. / 3, 1. / 6, 1. / 12};
    ComboBox tool, grid, root, scale, chordBox;
    TextButton play{ko("재생")}, snap{"Snap"}, quantize{"Quantize"}, ghost{"Ghost"}, follow{"Follow"},
        more{ko("세부 설정")}, remove{ko("삭제")}, copy{ko("복제")}, minus{ko("−")}, plus{"+"},
        fit{ko("전체")}, legato{"Legato"}, human{"Humanize"}, scaleApply{ko("Scale 적용")},
        insert{ko("코드 삽입")}, glue{ko("잇기")}, trim{ko("겹침 정리")}, velocityDown{ko("Vel −5")},
        velocityUp{"Vel +5"};
    TextButton part, multi{"Multi"}, lengthScale{ko("길이")}, velocityScale{"Velocity"};
    TextEditor percentage;
    Slider strength, swing;
    Label info, strengthTitle, swingTitle;
    std::array<Label, 5> names;
    std::array<TextEditor, 5> values;

    void setupToggle(TextButton& button, bool& value, const String& tip) {
        button.setClickingTogglesState(true);
        button.setTooltip(tip);
        button.onClick = [this, &button, &value] {
            value = button.getToggleState();
            piano.repaint();
        };
    }

    static void setupPercent(Slider& control, Label& title, const String& name, double& target) {
        title.setText(name, dontSendNotification);
        title.setFont(FontOptions(13));
        control.setTitle(name);
        control.setRange(0, 100, 1);
        control.setSliderStyle(Slider::LinearHorizontal);
        control.setTextBoxStyle(Slider::TextBoxRight, false, 58, 24);
        control.setValue(target * 100, dontSendNotification);
        control.setTextValueSuffix(" %");
        control.onValueChange = [&control, &target] { target = control.getValue() / 100.; };
    }

    void timerCallback() override {
        if (isShowing()) sync();
    }

    void sync() {
        piano.syncRange();
        filter.sync();noteTools.sync();events22.sync();
        noteActions.setEnabled(piano.canEditTiming());
        findNotes.setEnabled(piano.canEditTiming());
        if(!filter.isVisible()&&timingOpen&&(piano.timingDirty||!piano.canEditTiming()||timingRevision!=studio.revision()||
                        timingSelection!=piano.selection||currentGrid!=studio.snap||wasBlocked))
            refreshTiming();
        undo.setEnabled(piano.canStep(false));
        redo.setEnabled(piano.canStep(true));
        syncTool();
        const bool showFields=studio.clip()&&!piano.selection.empty()&&
            isPositiveAndBelow(*piano.selection.begin(),(int)piano.displayedNotes().size());
        if(remove.isVisible()!=showFields){
            for(auto* action:{&quantize,&copy,&remove})action->setVisible(showFields);
            layoutReadout();
        }
        snap.setToggleState(piano.snapEnabled, dontSendNotification);
        ghost.setToggleState(piano.ghosts, dontSendNotification);
        multi.setToggleState(piano.isMulti(),dontSendNotification);
        multi.setButtonText(piano.isMulti()?String("Multi ")+String(piano.layerCount()):String("Multi"));
        if(const auto* t=studio.track(); t&&studio.clip()) {
            const auto number=String(studio.selectedTrack+1).paddedLeft('0',2);
            const auto name=displayText(t->name);
            const auto count=!piano.selection.empty()&&!info.isVisible()?String(piano.selectionCount())+ko("개"):String();
            const auto suffix=count.isEmpty()?String():ko("  ·  ")+count;
            const auto title=number+"  "+name+suffix;
            // Keep the count readable even when an imported track name is
            // much wider than the compact header. The tooltip keeps its name.
            if(lastHeader27!=title||lastWidth27!=part.getWidth()) {
                lastHeader27=title;lastWidth27=part.getWidth();
                const Font font(FontOptions(14.f));
                auto fits=[&](String s){return GlyphArrangement::getStringWidth(font,s)<=lastWidth27-9;};
                String visibleTitle=title;
                if(!fits(title)){
                    auto shortTitle=[&](int n){return number+"  "+name.substring(0,n)+ko("…")+suffix;};
                    int lo=0,hi=name.length();
                    while(lo<hi){
                        const int mid=(lo+hi+1)/2;
                        if(fits(shortTitle(mid)))lo=mid;else hi=mid-1;
                    }
                    visibleTitle=lo?shortTitle(lo):number+suffix;
                    if(!count.isEmpty()&&!fits(visibleTitle))visibleTitle=count;
                }
                part.setButtonText(visibleTitle);
            }
            part.setTooltip(title+ko("\n이 구간의 다른 트랙 선택   Page Up · Page Down"));
            const auto colour=displayTrackColour(t->colour);
            if (part.findColour(TextButton::textColourOffId)!=colour) part.setColour(TextButton::textColourOffId,colour);
        } else {
            lastHeader27={};
            part.setButtonText(ko("트랙 선택"));
            part.setTooltip({});
        }
        part.setEnabled(studio.clip() && !studio.busy());
        follow.setToggleState(piano.follow, dontSendNotification);
        play.setToggleState(studio.audio.isPlaying(), dontSendNotification);
        play.setButtonText(studio.audio.isPlaying() ? ko("일시정지") : ko("재생"));
        for (size_t i = 0; i < grids.size(); ++i)
            if (std::abs(grids[i] - studio.snap) < .00001)
                grid.setSelectedId((int)i + 1, dontSendNotification);
        const auto* clip = studio.clip();
        const auto& notes = piano.displayedNotes();
        const int first = piano.selection.empty() ? -1 : *piano.selection.begin();
        const bool selected = clip && isPositiveAndBelow(first, (int)notes.size());
        for (auto* button : {&quantize, &copy, &remove, &legato, &human, &glue, &trim, &velocityDown,
                             &velocityUp, &scaleApply, &velocityScale, &lengthScale})
            button->setEnabled(selected);
        glue.setEnabled(selected && piano.selection.size() > 1);
        scaleApply.setEnabled(selected && piano.scaleType != 0);
        std::array<String, 5> fields;
        String summary = clip ? displayText(clip->name) : String();
        if (selected) {
            const auto& n = notes[(size_t)first];
            fields = {String(n.start, 4), String(n.length, 4), String(n.pitch),
                      String(roundToInt(n.velocity * 127)), piano.supportsPan(first)?String(roundToInt(n.pan*100)):String()};
            summary = (n.muted?String("M "):String())+(n.probability<100?String(n.probability)+"% ":String())+pitchName(n.pitch) + ko(" · ") + String((int)piano.selection.size()) + ko("개");
            if (piano.isMulti()) {
                const auto ti=piano.noteTrack(first);
                if (isPositiveAndBelow(ti,(int)studio.project.tracks.size()))
                    summary = String(ti+1).paddedLeft('0',2)+"   "+summary;
            }
        }
        if (const auto lane = piano.laneReadout(); lane.isNotEmpty()) summary = lane;
        info.setText(summary, dontSendNotification);
        info.setTooltip(summary);
        const bool panEnabled=selected && std::any_of(piano.selection.begin(),piano.selection.end(),
                [this](int i){return piano.supportsPan(i);});
        for (int i = 0; i < 5; ++i) {
            auto& input = values[(size_t)i];
            const bool relevant=selected && (i!=4 || panEnabled);
            names[(size_t)i].setVisible(relevant);
            input.setVisible(relevant);
            input.setEnabled(relevant);
            if (!input.hasKeyboardFocus(false) && input.getText() != fields[(size_t)i])
                input.setText(fields[(size_t)i], false);
        }
    }
};
} // namespace
Component* makeKeyEditor(Studio& s) {
    return new KeyEditor(s);
}
} // namespace hw
