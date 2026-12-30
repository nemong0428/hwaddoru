#include "Editors.h"
#include "VelocityControl25.h"
#include "SampleLibrary.h"
#include "InstrumentLabel.h"
#include "SetupScan.h"
namespace hw {
using namespace juce;
namespace {
using namespace studio_ui;
void label(Graphics& g,String s,Rectangle<int> r,Colour c=ink,float size=14){g.setColour(c);g.setFont(FontOptions(size));g.drawText(s,r,Justification::centredLeft,true);}
void setupSlider(Slider& s,double lo,double hi,double step){s.setRange(lo,hi,step);s.setSliderStyle(Slider::LinearHorizontal);s.setTextBoxStyle(Slider::TextBoxRight,false,62,24);}
class SampleKeyboard final : public MidiKeyboardComponent {
public:
    explicit SampleKeyboard(MidiKeyboardState& state) : MidiKeyboardComponent(state,horizontalKeyboard) {
        clearKeyMappings();
        setOctaveForMiddleC(4);
        setScrollButtonsVisible(false);
    }

    void showRange(Range<int> notes,const std::map<int,String>& switches) {
        playable=notes.isEmpty()?Range<int>(0,128):notes;
        keyswitches=switches;
        int low=playable.getStart(), high=playable.getEnd()-1;
        if (!switches.empty()) {
            low=jmin(low,switches.begin()->first);
            high=jmax(high,switches.rbegin()->first);
        }
        // Narrow percussion maps still need enough surrounding keys for orientation.
        if (high-low<35) {
            low=jlimit(0,92,(low+high-35)/2);
            high=low+35;
        }
        if (MidiMessage::isMidiNoteBlack(low)) --low;
        if (MidiMessage::isMidiNoteBlack(high)) ++high;
        setAvailableRange(low,high);
        fitKeys();
        repaint();
    }

    void fitKeys() {
        if (getWidth()<=0) return;
        int whiteKeys=0;
        for (int n=getRangeStart();n<=getRangeEnd();++n)
            if (!MidiMessage::isMidiNoteBlack(n)) ++whiteKeys;
        setKeyWidth((float)getWidth()/(float)jmax(1,whiteKeys));
    }

private:
    Range<int> playable;
    std::map<int,String> keyswitches;
    void markKey(Graphics& g,int note,Rectangle<float> area) {
        if (keyswitches.count(note)) {
            g.setColour(accent);
            g.fillRect(area.reduced(1,0).removeFromBottom(5));
        } else if (!playable.contains(note)) {
            g.setColour(bg.withAlpha(.72f));
            g.fillRect(area);
        }
    }
    void drawWhiteNote(int note,Graphics& g,Rectangle<float> key,bool down,bool over,Colour edge,Colour text) override {
        MidiKeyboardComponent::drawWhiteNote(note,g,key,down,over,edge,text);
        markKey(g,note,key);
    }
    void drawBlackNote(int note,Graphics& g,Rectangle<float> key,bool down,bool over,Colour fill) override {
        MidiKeyboardComponent::drawBlackNote(note,g,key,down,over,fill);
        markKey(g,note,key);
    }
};

class SampleEditor final : public Component, private ListBoxModel, private MidiKeyboardState::Listener, private Timer {
public:
    SampleEditor(Studio& owner,const String& kind)
        : studio(owner), trackId(owner.track()->id), library(kind), monginst(kind=="monginst"),
          patches(monginst?monginstSounds():samplePatches(kind)), current(playing(*owner.track())) {
        for (auto* component : std::initializer_list<Component*>{&keyboard,&audition,&velocity,&level,&pan,&reverb,&curve,&suggest})
            addAndMakeVisible(component);

        if (hasBrowser()) {
            addChildComponent(group);
            addChildComponent(search);
            group.setVisible(hasFilters());
            search.setVisible(hasFilters());
            addAndMakeVisible(results);
            group.setTitle(String::fromUTF8("악기군"));
            group.addItem(String::fromUTF8("전체 악기군"),1);
            for (const auto& id : patches) {
                const auto category=groupOf(id);
                if (category.isNotEmpty()) groups.addIfNotAlreadyThere(category);
            }
            groups.sortNatural();
            group.addItemList(groups,2);
            group.setSelectedId(1,dontSendNotification);
            group.onChange=[this]{ filter(); };
            search.setTitle(String::fromUTF8("음색 검색"));
            search.setTextToShowWhenEmpty(String::fromUTF8("음색 검색"),muted);
            search.setFont(FontOptions(15));search.setJustification(Justification::centredLeft);search.setIndents(4,0);
            search.onTextChange=[this]{ filter(); };
            search.onEscapeKey=[this]{ search.clear(); results.grabKeyboardFocus(); };
            search.onReturnKey=[this]{
                if (matches.isEmpty()) return;
                results.selectRow(0);
                results.grabKeyboardFocus();
            };
            results.setRowHeight(38);
            results.setColour(ListBox::backgroundColourId,panel);
            results.setColour(ListBox::outlineColourId,line);
            results.setOutlineThickness(1);
        }
        setupTrackSlider(level,&Track::gain,0,1.5,.7,"Level");
        setupTrackSlider(pan,&Track::pan,-1,1,0,"Pan");
        setupTrackSlider(reverb,&Track::space,0,1,0,"Reverb");
        setupTrackSlider(curve,&Track::velocityCurve25,.25,4,1,"Curve");
        sound25::setupCurve(curve);
        suggest.setComponentID(monginst?"monginstEditor":"sampleGain25");
        suggest.setTooltip(monginst?String::fromUTF8("프리셋과 노브가 있는 Monginst 창 열기"):
            String::fromUTF8("이 음색의 권장 Level을 트랙에 적용합니다.\nCmd/Ctrl+Z로 되돌릴 수 있습니다."));
        suggest.onClick=[this]{
            const int index=trackIndex();
            if(index<0||studio.busy())return;
            if(monginst){
                if(studio.selectedTrack!=index)studio.select(index,0);
                studio.openInstrument();
                return;
            }
            auto& t=studio.project.tracks[(size_t)index];
            const auto gain=sampleGain25(library,t.samplePatch);
            if(t.gain==gain)return;
            studio.checkpoint();t.gain=gain;studio.mixerChanged();timerCallback();
        };
        setupSlider(velocity,1,127,1);
        velocity.setTitle("Velocity");
        velocity.setValue(100,dontSendNotification);
        velocity.onValueChange=[this]{ keyboard.setVelocity((float)velocity.getValue()/127.f,false); };
        velocity.onValueChange();
        audition.onClick=[this]{
            const int strength=roundToInt(velocity.getValue());
            const int target=monginst?60:samplePreviewNote(library,current,articulation.getSelectedId()-1,
                                                sound25::velocity(strength,(float)curve.getValue()));
            preview(target,(float)strength/127.f);
        };
        addChildComponent(articulation);
        articulation.setTitle("Keyswitch");
        articulation.setTextWhenNothingSelected("Keyswitch");
        articulation.onChange=[this]{
            if (articulation.getSelectedId()<=0) return;
            chooseArticulation(articulation.getSelectedId()-1);
            audition.onClick();
        };
        keys.addListener(this);
        updateRange();
        timerCallback();
        setSize(hasFilters()?900:760,hasFilters()?514:390);
        if (hasBrowser()) filter();
        startTimerHz(8);
    }

    ~SampleEditor() override {
        stopTimer();
        keys.removeListener(this);
        results.setModel(nullptr);
    }

    void resized() override {
        auto bounds=getLocalBounds().reduced(18,0);
        auto header=bounds.removeFromTop(50);
        trackTitle=header.removeFromRight(jmin(220,header.getWidth()/3));
        heading=header.withTrimmedRight(10);
        bounds.removeFromBottom(16);
        keyboard.setBounds(bounds.removeFromBottom(76));
        keyboard.fitKeys();
        auto previewRow=bounds.removeFromBottom(48).reduced(0,9);
        audition.setBounds(previewRow.removeFromRight(104));
        previewRow.removeFromRight(8);
        suggest.setBounds(previewRow.removeFromRight(137));
        previewRow.removeFromRight(8);
        velocity.setBounds(previewRow.removeFromRight(160));
        velocityTitle=previewRow.removeFromRight(68);
        rangeTitle=previewRow.withTrimmedRight(8);
        if (hasBrowser()) {
            auto browser=bounds.removeFromLeft(bounds.getWidth()-jlimit(254,390,bounds.getWidth()/3));
            bounds.removeFromLeft(18);
            auto filters=browser.removeFromTop(30);
            if (hasFilters()) {
                group.setBounds(filters.removeFromLeft(jmin(210,filters.getWidth()/2)));
                search.setBounds(filters.withTrimmedLeft(8));
            } else {
                bankTitle=filters;
                browser.setHeight(jmin(browser.getHeight(),results.getRowHeight()*patches.size()+11));
            }
            results.setBounds(browser.withTrimmedTop(9));
        }
        patchTitle=bounds.removeFromTop(36);
        if (articulation.isVisible()) articulation.setBounds(bounds.removeFromTop(32).reduced(0,2));
        const auto rowHeight=jmin(52,bounds.getHeight()/4);
        for (auto* slider : {&level,&pan,&reverb,&curve}) {
            auto row=bounds.removeFromTop(rowHeight);
            const int indent=slider==&curve?96:66;
            slider->setBounds(row.withTrimmedLeft(indent).withSizeKeepingCentre(row.getWidth()-indent,jmin(28,rowHeight)));
        }
    }

    void paint(Graphics& g) override {
        g.fillAll(bg);
        g.setColour(panel);
        g.fillRect(0,0,getWidth(),42);
        g.setColour(line);
        g.drawHorizontalLine(42,0,(float)getWidth());
        g.setColour(ink);
        g.setFont(FontOptions(18,Font::bold));
        g.drawText(monginst?String("Monginst"):sampleLibraryName(library),heading.translated(0,-4),Justification::centredLeft,true);
        g.setColour(muted);
        g.setFont(FontOptions(14));
        g.drawText(name,trackTitle.translated(0,-4),Justification::centredRight,true);
        g.setColour(accent);
        g.setFont(FontOptions(16,Font::bold));
        g.drawFittedText(current.isEmpty()?String::fromUTF8("왼쪽에서 음색을 고르세요"):titleOf(current),patchTitle,Justification::centredLeft,2,.85f);
        if (!hasFilters() && hasBrowser()) label(g,monginst?String::fromUTF8("음색"):groupOf(current),bankTitle,muted,16);
        for (auto* slider : {&level,&pan,&reverb})
            label(g,slider->getTitle(),{patchTitle.getX(),slider->getY(),65,28});
        label(g,"Curve",{patchTitle.getX(),curve.getY(),59,curve.getHeight()});
        sound25::drawCurve(g,{curve.getX()-34,curve.getY(),30,curve.getHeight()},(float)curve.getValue());
        label(g,"Velocity",velocityTitle);
        label(g,rangeText,rangeTitle,muted);
        if (hasBrowser() && matches.isEmpty())
            label(g,String::fromUTF8("검색 결과 없음"),results.getBounds().reduced(14),muted);
    }

    bool keyPressed(const KeyPress& key) override {
        if (key==KeyPress::escapeKey) {
            if (auto* window=findParentComponentOfClass<DocumentWindow>()) window->closeButtonPressed();
            return true;
        }
        if (search.hasKeyboardFocus(true)) return false;
        const auto action=shortcutFor(key,dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent())!=nullptr);
        if (action==Shortcut::play || action==Shortcut::save || action==Shortcut::undo || action==Shortcut::redo)
            return studio.keyPressed(key);
        return false;
    }

private:
    Studio& studio;
    const String trackId,library;
    const bool monginst;
    const StringArray patches;
    String current,name,rangeText;
    StringArray groups,matches;
    ComboBox group,articulation;
    TextEditor search;
    ListBox results{String::fromUTF8("음색 목록"),this};
    TextButton audition{String::fromUTF8("미리 듣기")};
    Slider velocity,level,pan,reverb,curve;
    TextButton suggest;
    MidiKeyboardState keys;
    SampleKeyboard keyboard{keys};
    Rectangle<int> heading,trackTitle,patchTitle,rangeTitle,velocityTitle,bankTitle;
    bool filtering=false;

    String titleOf(const String& id) const { return monginst?id:samplePatchName(library,id); }
    String groupOf(const String& id) const { return monginst?String("Piano"):samplePatchGroup(library,id); }
    bool owns(const Track& t) const { return (monginst?isMonginst(t):t.instrument==library) && t.frozenFile.isEmpty(); }
    // Empty while the track still plays another instrument.
    String playing(const Track& t) const {
        if (monginst) return isMonginst(t)?soundLabel(t):String();
        return t.samplePatch.isEmpty()&&!patches.isEmpty()?patches[0]:t.samplePatch;
    }
    bool hasBrowser() const { return monginst || patches.size()>1; }
    bool hasFilters() const { return patches.size()>2; }
    int trackIndex() const {
        for (size_t i=0;i<studio.project.tracks.size();++i) {
            const auto& t=studio.project.tracks[i];
            if (t.id==trackId && owns(t)) return (int)i;
        }
        return -1;
    }

    void setupTrackSlider(Slider& slider,float Track::*field,double low,double high,double reset,const String& title) {
        setupSlider(slider,low,high,.01);
        slider.setTitle(title);
        slider.setDoubleClickReturnValue(true,reset);
        slider.onDragStart=[this]{ studio.checkpoint(); };
        slider.onValueChange=[this,&slider,field]{
            const int index=trackIndex();
            if (index<0) return;
            if (!slider.isMouseButtonDown()) studio.checkpoint();
            studio.project.tracks[(size_t)index].*field=(float)slider.getValue();
            studio.mixerChanged();
            if(&slider==&curve)repaint();
        };
    }

    void timerCallback() override {
        const int index=trackIndex();
        if (monginst) {
            // The list stays usable, so a sound can be picked before the track has one.
            for (auto* c : std::initializer_list<Component*>{&keyboard,&audition,&velocity,&level,&pan,&reverb,&curve,&suggest})
                c->setEnabled(index>=0);
        } else setEnabled(index>=0);
        const auto found=std::find_if(studio.project.tracks.begin(),studio.project.tracks.end(),[&](const Track& t){ return t.id==trackId; });
        if (found==studio.project.tracks.end() || (index<0 && !monginst)) return;
        const auto& track=*found;
        if (name!=track.name) { name=track.name; repaint(); }
        auto sync=[](Slider& slider,float value){
            if (!slider.isMouseButtonDown() && !slider.hasKeyboardFocus(true)) slider.setValue(value,dontSendNotification);
        };
        const String actual=playing(track);
        if(actual!=current){current=actual;updateRange();if(hasBrowser())filter();}
        if(!curve.isMouseButtonDown()&&!curve.hasKeyboardFocus(true)&&std::abs(curve.getValue()-track.velocityCurve25)>.00001){
            curve.setValue(track.velocityCurve25,dontSendNotification);repaint();
        }
        sync(level,track.gain);
        sync(pan,track.pan);
        sync(reverb,track.space);
    }

    void updateRange() {
        suggest.setButtonText(monginst?String::fromUTF8("악기 편집"):String::fromUTF8("권장 ")+Decibels::toString(Decibels::gainToDecibels(sampleGain25(library,current)),1));
        const auto range=monginst?Range<int>(21,109):sampleNoteRange(library,current);
        const auto switches=sampleSwitchMap(library,current);
        rangeText.clear();
        if (!range.isEmpty()) {
            rangeText=pitchName(range.getStart());
            if (range.getLength()>1) rangeText+=String::fromUTF8(" – ")+pitchName(range.getEnd()-1);
        }
        articulation.clear(dontSendNotification);
        for (const auto& [note,title] : switches)
            articulation.addItem(pitchName(note)+String::fromUTF8(" · ")+title,note+1);
        if (!switches.empty()) {
            const int index=trackIndex();
            const int saved=index>=0 ? studio.project.tracks[(size_t)index].sampleSwitch : -1;
            const int initial=switches.count(saved) ? saved : sampleDefaultSwitch(library,current);
            articulation.setSelectedId(initial+1,dontSendNotification);
        }
        articulation.setVisible(!switches.empty());
        keyboard.showRange(range,switches);
        if (getWidth()>0) resized();
        repaint();
    }

    void chooseArticulation(int note) {
        const int index=trackIndex();
        if (index<0 || articulation.indexOfItemId(note+1)<0) return;
        articulation.setSelectedId(note+1,dontSendNotification);
        const int next=note==sampleDefaultSwitch(library,current) ? -1 : note;
        if (studio.project.tracks[(size_t)index].sampleSwitch==next) return;
        studio.checkpoint();
        studio.project.tracks[(size_t)index].sampleSwitch=next;
        studio.changed(true);
    }

    void preview(int note,float amount) {
        const int index=trackIndex();
        if (index<0 || !isPositiveAndBelow(note,128)) return;
        // The arrangement may have changed articulation since the last preview.
        const int keyswitch=articulation.getSelectedId()-1;
        if (keyswitch>=0 && note!=keyswitch) studio.audio.preview(index,keyswitch,1.f);
        studio.audio.preview(index,note,amount);
    }
    void handleNoteOn(MidiKeyboardState*,int,int note,float amount) override {
        // The private keyboard state receives mouse events only, never audio callbacks.
        if (articulation.indexOfItemId(note+1)>=0) chooseArticulation(note);
        preview(note,amount);
    }
    void handleNoteOff(MidiKeyboardState*,int,int,float) override {}

    void filter() {
        const ScopedValueSetter<bool> guard(filtering,true);
        matches.clear();
        auto words=StringArray::fromTokens(search.getText().trim()," \t","");
        words.removeEmptyStrings();
        for (const auto& id : patches) {
            const auto category=groupOf(id);
            if (group.getSelectedId()>1 && category!=group.getText()) continue;
            const auto text=titleOf(id)+" "+category+" "+id;
            if (std::all_of(words.begin(),words.end(),[&](const String& word){ return text.containsIgnoreCase(word); }))
                matches.add(id);
        }
        results.updateContent();
        results.deselectAllRows();
        results.setVerticalPosition(0);
        if (const int row=matches.indexOf(current); row>=0) results.selectRow(row);
        results.setVisible(!matches.isEmpty());
        repaint();
    }
    int getNumRows() override { return matches.size(); }
    String getNameForRow(int row) override {
        return isPositiveAndBelow(row,matches.size()) ? titleOf(matches[row]) : String();
    }
    String getTooltipForRow(int row) override { return getNameForRow(row); }
    void paintListBoxItem(int row,Graphics& g,int width,int height,bool selected) override {
        if (!isPositiveAndBelow(row,matches.size())) return;
        if (selected) {
            g.fillAll(selection);
            g.setColour(accent);
            g.fillRect(0,6,3,height-12);
        }
        label(g,getNameForRow(row),{12,1,width-20,19},selected?accent:ink,15);
        label(g,groupOf(matches[row]),{12,20,width-20,16},muted,13);
    }
    void selectedRowsChanged(int row) override {
        if (filtering || !isPositiveAndBelow(row,matches.size()) || matches[row]==current || (trackIndex()<0 && !monginst)) return;
        if (monginst) {
            const Component::SafePointer<SampleEditor> safe(this);
            const bool loaded=studio.setInstrumentPlugin(setup::monginst(),trackId,patches.indexOf(matches[row]));
            if (!safe) return;
            if (!loaded) { filter(); return; }
            timerCallback();
            return;
        }
        if (!studio.setSamplePatch(trackId,library,matches[row])) { filter(); return; }
        current=matches[row];
        updateRange();
    }
    void returnKeyPressed(int row) override { if (row>=0) audition.triggerClick(); }
    void listBoxItemDoubleClicked(int row,const MouseEvent&) override { returnKeyPressed(row); }
};

}
Component* makeSampleEditor(Studio& s,const String& library){return new SampleEditor(s,library);}
}
