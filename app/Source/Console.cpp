#include "SearchText.h"
#include "PixelIcons.h"
#include "SetupScan.h"
#include "Isolated22.h"
#include "BusRouting.h"
#include "InstrumentLabel.h"
#include "ProjectSearchText.h"
#include "Editors.h"
#include "SampleLibrary.h"
#include "Shortcuts.h"
#include "TempoDelay.h"
#include "MixState18.h"
#include "InsertEdit23.h"
#include "AutomationMonitor22.h"
#include "SignalPath12.h"
#include "Notice12.h"
#include <map>

namespace hw {
using namespace juce;

namespace {
using namespace studio_ui;

String ko(const char* value) { return String::fromUTF8(value); }

void caption(Graphics& g, Rectangle<int> area, const String& title, Colour colour = ink,
             Justification justify = Justification::centredLeft, int size = 14, bool bold = false) {
    g.setFont(FontOptions((float)size, bold ? Font::bold : Font::plain));
    g.setColour(colour);
    g.drawText(displayText(title), area, justify, true);
}

String busName(int bus) {
    return bus ? "Bus " + String::charToString('A' + bus - 1) : "Master";
}

String dbText(float level) {
    return level <= .0001f || !std::isfinite(level) ? String("--") : String(Decibels::gainToDecibels(level), 1);
}

const Colour consoleBase{0xff262532}, consolePanel{0xff302e3c}, consoleLine{0xff4a465a},
             consoleQuiet{0xffbbb7cf}, consoleField{0xff3b384b}, consoleTrack{0xff1f1e29},
             consoleMaster{0xffd1c8f4};

// Quiet controls leave the coloured channel names, meters and active states prominent.
struct ConsoleButton : TextButton {
    using TextButton::TextButton;
    enum Kind { toolbar, disclose, title, muteKey, soloKey, transport, tab, secondary } kind = toolbar;
    Colour tint = accent;
    void paintButton(Graphics& g,bool over,bool pressed) override {
        const bool on=getToggleState();
        const bool bright=on && (kind==muteKey || kind==soloKey);
        const auto hue=kind==muteKey?warning:kind==soloKey?trackColours[4]:tint;
        const auto idle = kind==toolbar || kind==title || kind==tab ? Colours::transparentBlack : consoleField;
        auto fill=bright?hue:on && kind!=title?consoleField.interpolatedWith(hue,.14f):idle;
        if(over || pressed)fill=(fill.isTransparent()?consolePanel:fill).interpolatedWith(ink,pressed?.18f:.09f);
        const auto text=(bright?consoleTrack:kind==title?hue.interpolatedWith(ink,.27f):
                         on?hue:over?ink:kind==tab?consoleQuiet:ink).withAlpha(isEnabled()?1.f:.42f);
        auto area=getLocalBounds();
        g.setColour(fill);
        g.fillRoundedRectangle(area.toFloat(),3.f);
        if(kind==tab && on){
            g.setColour(hue);
            g.fillRect(5,getHeight()-2,getWidth()-10,2);
        }
        if(kind==transport){
            auto centre=area.removeFromLeft(21).getCentre();
            int x=centre.getX()+2, y=centre.getY();
            g.setColour(accent);
            if(on){g.fillRect(x-4,y-5,3,10);g.fillRect(x+1,y-5,3,10);}
            else pixel::centred(g,pixel::play,(float)x,(float)y);
            area.removeFromRight(4);
        }else if(kind==disclose){
            auto p=area.removeFromLeft(24).getCentre();
            g.setColour(text);
            g.drawRect(p.x-5,p.y-5,13,11);
            g.fillRect(p.x+3,p.y-4,on?4:1,9);
            area.removeFromRight(4);
        }
        caption(g,area.reduced(2,0),getButtonText(),text,Justification::centred,
                kind==tab && getWidth()<76?13:14,kind==title || bright);
    }
};

// Browsing the list must not select a MIDI input, commit automation, or move
// the horizontal fader view. Only a confirmed result activates a real strip.
class MixerTrackSearch final : public Component, private ListBoxModel {
    struct Query final : TextEditor {
        std::function<bool(const KeyPress&)> navigation;
        bool keyPressed(const KeyPress& k) override {
            return (navigation && navigation(k)) || TextEditor::keyPressed(k);
        }
    };
    struct Item {
        String id, name, number, detail, route, searchText;
        Colour tint;
    };
    Studio& studio;
    Query query;
    std::vector<Item> tracks;
    std::vector<int> rows;
    ListBox list{ko("트랙 찾기")};
    TextButton go{ko("이동")},cancel{ko("취소")};
    uint64_t revision=0;
    size_t listed=0; // Tracks. The buses follow them.
    String filtered;
    bool ready=false;
    Rectangle<int> panelBounds;
    bool canJump() const {
        return !studio.busy() && !studio.audio.isRecording() && !studio.audio.midiRecording();
    }
    int getNumRows() override { return (int)rows.size(); }
    const Item* item(int row) const {
        return isPositiveAndBelow(row,(int)rows.size()) ? &tracks[(size_t)rows[(size_t)row]] : nullptr;
    }
    String getNameForRow(int row) override {
        if (auto* t=item(row)) return t->number+"  "+t->name;
        return {};
    }
    String getTooltipForRow(int row) override {
        if(auto* t=item(row))return t->name+"\n"+t->detail;
        return {};
    }
    void paintListBoxItem(int row,Graphics& g,int w,int h,bool selected) override {
        const auto* t=item(row);
        if(!t)return;
        g.fillAll(selected ? selection : keyBlack);
        g.setColour(t->tint);g.fillRect(0,4,3,h-8);
        caption(g,{11,0,30,h},t->number,t->tint,Justification::centredLeft,14,true);
        caption(g,{46,3,w-145,20},t->name,ink,Justification::centredLeft,15,true);
        caption(g,{46,23,w-145,18},t->detail,selected?ink:keyWhite,Justification::centredLeft,13);
        caption(g,{w-90,0,79,h},t->route,selected?accent:keyWhite,Justification::centredRight,13);
    }
    void listBoxItemClicked(int row,const MouseEvent& e) override {
        if(!e.mods.isPopupMenu() && item(row))accept(row);
    }
    void focusQuery() {
        if(query.isShowing())query.grabKeyboardFocus();
        query.selectAll();
    }
    void refresh(const String& prefer={}) {
        // Cache instrument labels and XML lookups while typing.
        const bool changed=revision!=studio.revision() || listed!=studio.project.tracks.size();
        if(changed){
            revision=studio.revision();
            tracks.clear();
            for(const auto& t:studio.project.tracks){
                const auto index=(int)tracks.size();
                String detail=instrumentLabel(t);
                if(t.instrument=="gm")
                    detail=t.midiChannel==10 ? String("GM Drum Kit") : "GM  "+String(MidiMessage::getGMInstrumentName(jlimit(0,127,t.gmProgram)));
                else if(isSampleLibrary(t.instrument) && t.samplePatch.isNotEmpty())
                    detail << ko("  ·  ") << samplePatchName(t.instrument,t.samplePatch);
                if(!t.layers.empty())detail << "  +" << String((int)t.layers.size()) << " Layer";
                if(t.folder.isNotEmpty())detail << ko("  ·  ") << t.folder;
                if(t.mute)detail << "   M";
                if(t.solo)detail << "   S";
                if(t.frozenFile.isNotEmpty())detail << "   Freeze";
                const auto route=t.reference ? "A/B" : t.sendsOnly ? "Sends" : busOut::destination(studio.project,t.bus);
                tracks.push_back({t.id,t.name,String(index+1).paddedLeft('0',2),detail,route,
                                  projectsearch::trackText(t,index)+" "+route,displayTrackColour(t.colour)});
            }
            for(int k=0;k<studio.project.busCount;++k){
                const auto* t=busOut::at(studio.project,k);
                const auto route=busOut::destination(studio.project,studio.project.busOutput[(size_t)k]);
                const auto title=busOut::name(studio.project,k);
                tracks.push_back({busOut::id(k),title,String::charToString((juce_wchar)('A'+k)),busOut::letter(k),route,
                                  title+" "+busOut::letter(k)+ko(" 버스 리턴 Return"),displayTrackColour(t?t->colour:busOut::colour(k))});
            }
            listed=studio.project.tracks.size();
        }
        filtered=query.getText().trim();
        auto terms=projectsearch::terms(filtered);
        int required=-1;
        for(int i=terms.size();--i>=0;){
            const auto& term=terms[i];
            if(!term.startsWithChar('#') || term.length()<=1 || !term.substring(1).containsOnly("0123456789"))continue;
            const int number=term.length()<=7 ? term.substring(1).getIntValue() : 0;
            required=required==-1 || number==required ? number : 0;
            terms.remove(i);
        }
        const auto words=terms.joinIntoString(" ");
        const bool numeric=filtered.isNotEmpty() && filtered.length()<=3 && filtered.containsOnly("0123456789");
        int chosen=0;
        rows.clear();
        for(int i=0;i<(int)tracks.size();++i){
            const auto& t=tracks[(size_t)i];
            if(required>=0 && (required!=i+1||i>=(int)listed))continue;
            if(!projectsearch::matches(t.searchText,words))continue;
            if((prefer.isNotEmpty() && t.id==prefer) ||
               (prefer.isEmpty() && numeric && filtered.getIntValue()==i+1))
                chosen=(int)rows.size();
            rows.push_back(i);
        }
        list.updateContent();
        list.setVisible(!rows.empty());
        if(rows.empty())list.deselectAllRows();
        else {list.selectRow(chosen);list.scrollToEnsureRowIsOnscreen(chosen);}
        list.repaint();
        ready=canJump();
        go.setEnabled(!rows.empty() && ready);
        repaint();
    }
    void accept(int row) {
        if(!isVisible() || !canJump())return;
        if(filtered!=query.getText().trim()) {
            refresh();row=list.getSelectedRow();
        }
        auto* result=item(row);
        if(!result)return;
        // A track may have been removed or reordered in another window.
        const auto id=result->id;
        if(revision!=studio.revision() || listed!=studio.project.tracks.size()){
            refresh(id);
            if(auto* revised=item(list.getSelectedRow());!revised || revised->id!=id)return;
        }
        if(finish)finish(id);
    }
public:
    std::function<void(String)> finish;
    explicit MixerTrackSearch(Studio& s):studio(s){
        setComponentID("mixSearch");
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        query.setComponentID("mixQuery");
        query.setTitle(ko("트랙 검색"));
        query.setTextToShowWhenEmpty(ko("트랙 이름 · 악기 · 폴더 · #트랙 번호"),keyWhite);
        query.setInputRestrictions(100);
        query.setFont(FontOptions(16));
        query.setJustification(Justification::centredLeft);query.setIndents(4,0);
        query.navigation=[this](const KeyPress& k){return keyPressed(k);};
        query.onTextChange=[this]{if(isVisible() && filtered!=query.getText().trim())refresh();};
        query.onReturnKey=[this]{accept(list.getSelectedRow());};
        query.onEscapeKey=[this]{if(isVisible() && finish)finish({});};
        list.setComponentID("mixResults");
        list.setRowHeight(44);
        list.setRowSelectedOnMouseDown(false);
        list.setMultipleSelectionEnabled(false);
        list.setWantsKeyboardFocus(false);
        list.setColour(ListBox::backgroundColourId,keyBlack);
        list.setOutlineThickness(0);
        list.setModel(this);
        go.setComponentID("mixGo");cancel.setComponentID("mixCancel");
        go.setColour(TextButton::buttonColourId,accent);
        go.setColour(TextButton::textColourOffId,keyBlack);
        go.onClick=[this]{accept(list.getSelectedRow());};
        cancel.onClick=[this]{if(finish)finish({});};
        for(auto* b:{&go,&cancel})b->setWantsKeyboardFocus(false);
        for(auto* c:std::initializer_list<Component*>{&query,&list,&go,&cancel})addAndMakeVisible(c);
    }
    ~MixerTrackSearch() override {list.setModel(nullptr);}
    void open() {
        if(!isVisible()){
            setVisible(true);
            toFront(false);
            tracks.clear();listed=~size_t(0);
            query.setText({},false);
            refresh(studio.mixerTrack()?studio.mixerTrack()->id:String{});
        }
        focusQuery();
    }
    void update() {
        if(!isVisible())return;
        if(revision!=studio.revision() || listed!=studio.project.tracks.size()){
            auto* old=item(list.getSelectedRow());
            refresh(old?String(old->id):String{});
        }
        if(ready!=canJump()){
            ready=canJump();
            go.setEnabled(!rows.empty() && ready);
            repaint();
        }
    }
    bool keyPressed(const KeyPress& k) override {
        if(!isVisible())return false;
        if(k==KeyPress::escapeKey){if(finish)finish({});return true;}
        if(k==KeyPress::returnKey){accept(list.getSelectedRow());return true;}
        if(k.getKeyCode()=='F' && k.getModifiers().isCommandDown()){focusQuery();return true;}
        if(k==KeyPress::upKey || k==KeyPress::downKey || k==KeyPress::pageUpKey || k==KeyPress::pageDownKey){
            if(filtered!=query.getText().trim())refresh();
            if(!rows.empty()){
                const int step=k==KeyPress::pageUpKey || k==KeyPress::pageDownKey ? jmax(1,list.getHeight()/list.getRowHeight()) : 1;
                const int delta=k==KeyPress::upKey || k==KeyPress::pageUpKey ? -step : step;
                list.selectRow(jlimit(0,getNumRows()-1,list.getSelectedRow()+delta));
            }
            return true;
        }
        return false;
    }
    void mouseDown(const MouseEvent& e) override {
        if(!panelBounds.contains(e.getPosition()) && finish)finish({});
    }
    void resized() override {
        const int visibleRows=jlimit(1,9,(getHeight()-174)/44);
        panelBounds=getLocalBounds().withSizeKeepingCentre(jmin(getWidth()-40,576),146+visibleRows*44);
        auto area=panelBounds.reduced(16,0).withTrimmedTop(43);
        query.setBounds(area.removeFromTop(32));
        area.removeFromTop(9);
        list.setBounds(area.removeFromTop(visibleRows*44));
        auto footer=area.withTrimmedTop(14).withHeight(31);
        go.setBounds(footer.removeFromRight(84));
        cancel.setBounds(footer.withTrimmedRight(6).removeFromRight(77));
    }
    void paint(Graphics& g) override {
        g.fillAll(Colours::black.withAlpha(.52f));
        g.setColour(panel);g.fillRoundedRectangle(panelBounds.toFloat(),6);
        g.setColour(line);g.drawRoundedRectangle(panelBounds.toFloat().reduced(.5f),6,1);
        auto title=panelBounds.reduced(16,0).withHeight(43);
        caption(g,title,ko("트랙 찾기"),ink,Justification::centredLeft,17,true);
        caption(g,title,ko("트랙 ")+String(getNumRows())+ko("개"),accent,Justification::centredRight);
        if(rows.empty())caption(g,list.getBounds(),ko("일치하는 트랙이 없습니다."),keyWhite,Justification::centred);
        auto info=go.getBounds().withX(query.getX()).withRight(cancel.getX()-8);
        caption(g,info,ready?ko("↑ ↓   선택     Enter   이동     Esc   취소"):ko("녹음이나 내보내기가 끝나면 이동할 수 있습니다."),muted,Justification::centredLeft,13);
    }
};

// Only checkpoint the first actual change in a drag. Typing a number is one edit.
class MixerSlider : public Slider {
public:
    MixerSlider() {
        setScrollWheelEnabled(false);
        setWantsKeyboardFocus(false);
        onDragStart = [this] { dragging = true; finished=false; if(startGroup)startGroup(); };
        onDragEnd = [this] { dragging = checkpointed = false; };
    }

    std::function<void()> startGroup;
    // Asked before the undo step and before a write to a lane. A refused control goes back.
    std::function<bool(double)> allow;
    bool isDragging()const { return dragging; }
    int automationId=-1;
    void automate(Studio& studio,int parameter,String track={},bool db=false) {
        automationId=parameter;
        if(parameter<0)return;
        write=[this,&studio,parameter,track,db] {
            auto* selected=studio.mixerTrack();
            // Kit channels have no automation lanes. Their controls are always manual.
            if(track.isEmpty()&&studio.mixerBus()<0&&selected!=studio.track())return false;
            const float value=(float)(db?Decibels::decibelsToGain(getValue(),-72.):getValue());
            return (selected||!track.isEmpty())&&studio.writeMixerValue(track.isEmpty()?selected->id:track,parameter,value);
        };
        onDragEnd=[this,&studio]{
            if(recording)studio.endMixerWrite();
            dragging=checkpointed=recording=finished=false;
        };
    }
    void bind(Studio& studio, std::function<void(double)> apply) {
        onValueChange = [this, &studio, apply = std::move(apply)] {
            if (studio.busy()) return;
            if(allow&&!allow(getValue())){setValue(getMinimum(),dontSendNotification);return;}
            if(dragging && write && !checkpointed){
                if(!finished && write()){recording=true;return;}
                if(recording){finished=true;return;}
            }
            if (!checkpointed) studio.checkpoint();
            checkpointed = dragging;
            apply(getValue());
        };
    }

    void follow(double value) {
        if (!dragging && !hasKeyboardFocus(true))
            setValue(value, dontSendNotification);
    }

private:
    std::function<bool()> write;
    bool dragging = false, checkpointed = false, recording=false, finished=false;
};

class ChannelFader : public MixerSlider {
public:
    Colour tint = accent;
    ChannelFader() {
        setSliderStyle(LinearVertical);
        setTextBoxStyle(TextBoxBelow, false, 82, 23);
        setColour(Slider::textBoxBackgroundColourId,consoleTrack);
        setColour(Slider::textBoxOutlineColourId,Colours::transparentBlack);
        setRange(-72., Decibels::gainToDecibels(1.5), 0);
        setSkewFactorFromMidPoint(-15.);
        setDoubleClickReturnValue(true, 0.);
        setTitle("Level");
        setTooltip(ko("더블클릭하면 0 dB로 돌아갑니다."));
        textFromValueFunction = [](double v) {
            if (v <= -72) return ko("−∞ dB");
            return (v > .05 ? "+" : "") + String(v, 1) + " dB";
        };
        valueFromTextFunction = [](const String& text) {
            if (text.containsChar(0x221e) || text.containsIgnoreCase("inf")) return -72.;
            return replaceText(text,ko("−"),"-").getDoubleValue();
        };
        updateText();
    }

    float centreX() const { return jmax(42.f,getWidth() * .44f); }
    bool hitTest(int x,int y) override {
        // The strip's meter can overlap this component, but it must never set gain.
        return y>=getHeight()-25 || std::abs(x-centreX())<=20.f;
    }
    void paint(Graphics& g) override {
        const float centre = centreX();
        const float lo = getPositionOfValue(getMinimum());
        const float hi = getPositionOfValue(getMaximum());
        const auto pos = getPositionOfValue(getValue());
        g.setColour(consoleTrack);
        g.fillRect(centre - 3, hi, 6.f, lo - hi);
        g.setColour(tint.withAlpha(.65f));
        g.fillRect(centre - 1, pos, 2.f, lo - pos);
        float previous = -100.f;
        for (const int dB : {0, -3, -6, -12, -18, -24, -36, -48, -60}) {
            const auto y = getPositionOfValue(dB);
            if (y - previous < 14.f) continue;
            previous = y;
            const Colour c = dB == 0 ? ink : consoleQuiet;
            g.setColour(dB==0?tint:consoleQuiet.withAlpha(.56f));
            g.drawHorizontalLine(roundToInt(y), centre - 14, centre - 7);
            g.drawHorizontalLine(roundToInt(y), centre + 7, centre + 14);
            caption(g, {0, roundToInt(y) - 8, roundToInt(centre) - 17, 16},
                    String(dB), c, Justification::centredRight, 13);
        }
        g.setColour(consoleTrack);
        g.fillRoundedRectangle(centre - 14, pos - 9, 28.f, 19.f, 2.f);
        g.setColour(isMouseOverOrDragging() ? ink : tint.interpolatedWith(ink,.23f));
        g.fillRoundedRectangle(centre - 13, pos - 8, 26.f, 16.f, 2.f);
        g.setColour(consoleTrack);
        g.fillRect(centre - 13, pos - 1, 26.f, 2.f);
    }
};

class PeakMeter final : public Component {
public:
    explicit PeakMeter(const ChannelFader& channel) : fader(channel) {
        setInterceptsMouseClicks(false, false);
    }

    void update(float gain) {
        auto now = Time::getMillisecondCounter();
        if (now - lastUpdate > 1000 && held > -72) reset();
        lastUpdate = now;
        const float input = Decibels::gainToDecibels(gain, -72.f);
        const float decayed = jmax(input, db - 1.25f);
        if (input <= -72 && db <= -72 && held <= -72) return;
        db = decayed;
        if (input >= held) {
            held = input;
            hold = 22;
        } else if (--hold <= 0) {
            held = jmax(db, held - 1.f);
        }
        repaint();
    }

    void reset() {
        db = held = -72;
        hold = 0;
        repaint();
    }

    void paint(Graphics& g) override {
        auto area = getLocalBounds();
        caption(g, area.removeFromTop(20), dbText(Decibels::decibelsToGain(held, -72.f)),
                held >= 0 ? warning : consoleQuiet, Justification::centred, 13);
        // Keep the peak meter on the same non-linear dB scale as the adjacent fader.
        auto y = [&](double level) {
            return jlimit(area.getY(), area.getBottom(), fader.getY() - getY() +
                           roundToInt(fader.getPositionOfValue(level)));
        };
        const int top = y(fader.getMaximum()), bottom = y(fader.getMinimum());
        auto rail = area.withSizeKeepingCentre(13, area.getHeight()).withTop(top).withBottom(bottom);
        g.setColour(consoleTrack);
        g.fillRect(rail);
        const int level = y(db), hot = y(-3), warm = y(-9);
        for (int point = bottom; point > level; point -= 4) {
            g.setColour(point <= hot ? trackColours[5] : point <= warm ? warning : trackColours[4]);
            g.fillRect(rail.getX(), jmax(top, point - 3), rail.getWidth(), 3);
        }
        if (held > -72) {
            g.setColour(held >= 0 ? trackColours[5] : accent);
            g.fillRect(rail.getX() - 1, y(held), rail.getWidth() + 2, 2);
        }
    }

private:
    const ChannelFader& fader;
    uint32 lastUpdate = 0;
    float db = -72, held = -72;
    int hold = 0;
};

struct Dial {
    const char* title;
    float Track::*field;
    double min, max, step, reset;
    const char* suffix;
    double mid = 0;
};

constexpr Dial tone[] = {
    {"High-pass", &Track::highPassHz, 0, 1000, 1, 0, " Hz", 150},
    {"Low  200 Hz", &Track::eqLow, -18, 18, .1, 0, " dB"},
    {"Mid  1.2 kHz", &Track::eqMid, -18, 18, .1, 0, " dB"},
    {"High  6 kHz", &Track::eqHigh, -18, 18, .1, 0, " dB"},
    {"Reverb", &Track::space, 0, 1, .01, 0, ""},
    {"Delay mix", &Track::delayMix, 0, 1, .01, 0, ""},
    {"Feedback", &Track::delayFeedback, 0, .85, .01, .3, ""},
    {"High Cut", &Track::delayHighCutHz, 0, 20000, 10, 0, " Hz", 4000}
};

constexpr Dial compressor[] = {
    {"Threshold", &Track::compressorThreshold, -60, 0, .1, 0, " dB"},
    {"Ratio", &Track::compressorRatio, 1, 20, .1, 4, " : 1", 4},
    {"Attack", &Track::compressorAttack, .1, 100, .1, 10, " ms", 10},
    {"Release", &Track::compressorRelease, 10, 1000, 1, 120, " ms", 150},
    {"Makeup", &Track::makeupDb, 0, 18, .1, 0, " dB"}
};

void percentage(Slider& slider) {
    slider.textFromValueFunction = [](double v) { return String(roundToInt(v * 100)) + " %"; };
    slider.valueFromTextFunction = [](const String& text) { return text.getDoubleValue() / 100.; };
    slider.updateText();
}

void panText(Slider& slider) {
    slider.textFromValueFunction = [](double v) {
        const int percent = roundToInt(v * 100);
        if (!percent) return String("C");
        return String(percent < 0 ? "L " : "R ") + String(std::abs(percent));
    };
    slider.valueFromTextFunction = [](const String& value) {
        const auto text = value.trim().toUpperCase();
        const double n = text.retainCharacters("0123456789.-").getDoubleValue() / 100.;
        return text.containsChar('L') ? -std::abs(n) : n;
    };
    slider.updateText();
}

// Both displays use dB, with a reduction meter that grows from the right.
class InlineMeter final : public Component {
public:
    void update(float value, bool showReduction = false) {
        const float db = showReduction ? value : Decibels::gainToDecibels(value, -60.f);
        const int next = std::isfinite(db) ? roundToInt(db * 10.f) : (showReduction ? 0 : -600);
        if (reduction == showReduction && tenths == next) return;
        reduction = showReduction;
        tenths = next;
        repaint();
    }

    void paint(Graphics& g) override {
        const float dB = tenths * .1f;
        auto r = getLocalBounds();
        auto reading = reduction ? String(tenths == 0 ? 0.f : -dB, 1) + " dB"
                                 : (tenths <= -600 ? String("--") : String(dB, 1));
        caption(g, r.removeFromRight(reduction ? 78 : 47), reading,
                reduction ? warning : dB >= 0.f ? trackColours[5] : ink, Justification::centredRight, 13);
        auto rail = r.reduced(2, 0).withSizeKeepingCentre(r.getWidth() - 4, 8);
        g.setColour(keyBlack);
        g.fillRect(rail);
        const float fraction = jlimit(0.f, 1.f, reduction ? dB / 24.f : (dB + 60.f) / 66.f);
        const int size = roundToInt(rail.getWidth() * fraction);
        g.setColour(reduction ? warning : dB >= 0.f ? trackColours[5] : trackColours[4]);
        g.fillRect(reduction ? rail.removeFromRight(size) : rail.removeFromLeft(size));
        g.setColour(panel);
        for (int x = r.getX() + 6; x < r.getRight() - 2; x += 5)
            g.drawVerticalLine(x, (float)rail.getY(), (float)rail.getBottom());
    }

private:
    bool reduction = false;
    int tenths = -600;
};
} // namespace

// Eight schematic delay taps. Width and amplitude show the manual timing and
// regeneration settings at the current tempo. Filtering is not simulated.
class DelayDisplay18 final: public Component,public SettableTooltipClient {
    int milliseconds=-1;
    float feedback=0,mix=0;
    bool ping=false,bypass=false;
public:
    DelayDisplay18(){
        setComponentID("delayPreview");
        setTooltip(ko("현재 BPM에서의 반복 간격과 좌우 위치\n막대는 Mix와 Feedback 기준의 예상 크기입니다.\nHigh Cut과 입력 신호는 표시되지 않습니다."));
    }
    void update(const Track& t,const Project& p,double beat,bool playing,Component* lane=nullptr) {
        const int ms=roundToInt(1000.*jmin(8.,60.*t.delayBeats/jmax(1.,p.tempoAt(beat))));
        const float amount=playing?automation::monitor22(lane,t,automation::delayMix,beat):t.delayMix;
        if(milliseconds==ms&&t.delayFeedback==feedback&&t.delayPingPong==ping&&
           std::abs(amount-mix)<.001f&&bypass==t.fxBypass)return;
        milliseconds=ms;mix=amount;feedback=t.delayFeedback;ping=t.delayPingPong;bypass=t.fxBypass;
        repaint();
    }
    void paint(Graphics& g) override {
        auto box=getLocalBounds().reduced(2);
        g.setColour(keyBlack);g.fillRoundedRectangle(box.toFloat(),3);
        const auto shade=bypass||mix<=0?keyWhite:accent;
        const int centre=getHeight()/2;
        auto label=box.removeFromLeft(74).reduced(8,1);
        caption(g,label.withHeight(20),String(milliseconds)+" ms",shade,Justification::centredRight,13,true);
        caption(g,label.withTrimmedTop(18),bypass?"Bypass":mix<=0?"Off":String(roundToInt(feedback*100))+"% FB",
                keyWhite,Justification::centredRight,12);
        auto head=box.removeFromLeft(20);
        caption(g,head.withBottom(centre),"L",accent,Justification::centred,12);
        caption(g,head.withTop(centre),"R",warning,Justification::centred,12);
        const float step=(box.getWidth()-6.f)/8.f;
        float level=bypass?0.f:mix;
        for(int i=0;i<8;++i){
            const int x=box.getX()+roundToInt((i+.5f)*step);
            g.setColour(line);g.drawVerticalLine(x,6.f,getHeight()-6.f);
            const int h=roundToInt(std::sqrt(level)*(centre-6));
            if(!ping||!(i%2)){g.setColour(accent);g.fillRect(x-3,centre-h-1,6,h);}
            if(!ping||  i%2 ){g.setColour(warning);g.fillRect(x-3,centre+1,6,h);}
            level*=feedback;
        }
        g.setColour(line);g.drawHorizontalLine(centre,(float)box.getX(),(float)box.getRight()-5);
    }
};

class MixingConsole final : public Component, private Timer {
    enum class Page { tone, compression, inserts, routing, path };
    Studio& studio;
    float atHead(const Track& t,int param)const{
        return studio.audio.isPlaying()?automation::monitor22(studio.automationLane.get(),t,param,studio.audio.position())
                                      :automation::baseline(t,param);
    }
    bool masterSelected = false, inspectorOpen = false;
    Rectangle<int> inspectorBounds;
    int sendTop = 0;
    String selectedId;
    Page page = Page::tone, trackPage = Page::tone;

    std::set<String> linked;
    std::set<String> folded; // Kits whose channels are hidden. Their sound is not affected.
    String anchor;
    struct TrackButton final: ConsoleButton {
        ModifierKeys clickModifiers;
        bool doubleClick=false, popup=false;
        void mouseDown(const MouseEvent& e) override {
            doubleClick=e.getNumberOfClicks()==2;
            popup=e.mods.isPopupMenu();
            TextButton::mouseDown(e);
        }
        void clicked(const ModifierKeys& mods) override {clickModifiers=mods;}
    };
    struct Strip final : Component {
        MixingConsole& owner;
        const String id;
        const bool master, channel;
        const int bus; // From 0, or -1.
        int indexHint=-1;
        int children=0;
        ChannelFader gain;
        MixerSlider pan;
        TrackButton name;
        mix18::GroupGesture gainGroup,panGroup;
        ConsoleButton mute{"M"}, solo{"S"}, protect{ko("출력 보호")}, masterFx{"Master FX"}, fold;
        PeakMeter meter{gain};
        String route, panLabel, number, keyLabel, tag;
        bool silent12=false;
        Colour colour = accent;
        bool active = false;

        Strip(MixingConsole& console, const String& trackId, bool isMaster = false, bool isChannel = false)
            : owner(console), id(trackId), master(isMaster), channel(isChannel), bus(busOut::index(trackId)) {
            setOpaque(true);
            addAndMakeVisible(name);
            name.kind=ConsoleButton::title;
            name.setMouseCursor(MouseCursor::PointingHandCursor);
            mute.kind=ConsoleButton::muteKey;
            solo.kind=ConsoleButton::soloKey;
            protect.kind=masterFx.kind=ConsoleButton::secondary;
            addAndMakeVisible(gain);
            addAndMakeVisible(meter);
            for (auto* button : std::initializer_list<TextButton*>{&name, &mute, &solo, &protect})
                button->setWantsKeyboardFocus(false);
            name.onClick = [this] {
                const auto mods=name.clickModifiers;
                name.clickModifiers={};
                const bool expand=std::exchange(name.doubleClick,false);
                if(std::exchange(name.popup,false) || mods.isPopupMenu()) { owner.channelMenu(*this); return; }
                select(mods);
                if(expand && !mods.isAnyModifierKeyDown())owner.showInspector(true);
            };
            if(!master){
                name.setComponentID(bus>=0?"mixBus"+String(bus+1):channel?"mixDrumChannel":"mixTrack");
                addChildComponent(fold);
                fold.setComponentID("mixFold");fold.kind=ConsoleButton::secondary;
                fold.setWantsKeyboardFocus(false);
                fold.setTooltip(ko("드럼 개별 채널 접기 · 펼치기"));
                fold.onClick=[this]{owner.foldKit(id);};
                gain.setComponentID("mixGain");pan.setComponentID("mixPan");
                mute.setComponentID("mixMute");solo.setComponentID("mixSolo");
                gain.startGroup=[this]{owner.beginGroup(gainGroup,id,false);};
                pan.startGroup=[this]{owner.beginGroup(panGroup,id,true);};
            }
            if(!channel)gain.automate(owner.studio,automation::level,master?owner.studio.project.master.id:id,true);
            if(bus>=0){
                // A bus could always go up to 200%.
                gain.setRange(-72.,Decibels::gainToDecibels(2.),0);gain.setSkewFactorFromMidPoint(-15.);
            }
            gain.bind(owner.studio, [this](double value) {
                const float level = (float)Decibels::decibelsToGain(value, -72.);
                if (master) owner.studio.project.master.gain = level;
                else if (auto* t = track()) {
                    if (!owner.groupValue(gainGroup,id,false,level,gain.isDragging()))t->gain=level;
                    if (bus>=0) busEdit::store(owner.studio.project,bus);
                }
                else return;
                owner.studio.mixerChanged();
            });
            if (master) {
                setComponentID("mixMaster");
                name.setComponentID("mixMasterTitle");
                masterFx.setComponentID("mixMasterFx");
                colour=name.tint=gain.tint=consoleMaster;
                name.setButtonText("Master");
                name.setTooltip(ko("더블클릭   Master와 그룹 Bus 설정\n우클릭   설정 메뉴"));
                addAndMakeVisible(protect);
                addAndMakeVisible(masterFx);
                masterFx.setWantsKeyboardFocus(false);
                masterFx.onClick = [this] {
                    select();
                    owner.showPage(Page::inserts);
                };
                protect.setTooltip(ko("마스터 피크가 0 dBFS를 넘지 않게 제한합니다."));
                protect.onClick = [this] {
                    owner.studio.checkpoint();
                    auto& enabled = owner.studio.project.protectOutput;
                    enabled = !enabled;
                    owner.studio.mixerChanged();
                    sync();
                };
            } else {
                addAndMakeVisible(pan);
                addAndMakeVisible(mute);
                addAndMakeVisible(solo);
                mute.setTooltip(bus>=0?ko("Mute · 이 Bus 음소거"):ko("Mute · 이 트랙 음소거"));
                solo.setTooltip(bus>=0?ko("Solo · 이 Bus를 지나는 소리만 듣기"):ko("Solo · 이 트랙만 듣기"));
                mute.onClick = [this] { toggle(false); };
                solo.onClick = [this] { toggle(true); };
                pan.setRange(-1, 1, .01);
                pan.setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
                pan.setTitle("Pan");
                pan.setDoubleClickReturnValue(true, 0);
                pan.setTooltip(ko("Pan · 더블클릭하면 중앙으로 돌아갑니다."));
                if(!channel)pan.automate(owner.studio,automation::pan,id);
                pan.bind(owner.studio, [this](double v) {
                    if (auto* t = track()) {
                        if(!owner.groupValue(panGroup,id,true,(float)v,pan.isDragging()))t->pan=(float)v;
                        if(bus>=0)busEdit::store(owner.studio.project,bus);
                        owner.studio.mixerChanged();
                    }
                });
            }
        }

        int index() const {
            const auto& tracks = owner.studio.project.tracks;
            if(channel)return drumOut::locate(owner.studio.project,id).track;
            if(isPositiveAndBelow(indexHint,(int)tracks.size()) && tracks[(size_t)indexHint].id==id)return indexHint;
            auto it = std::find_if(tracks.begin(), tracks.end(), [this](const Track& t) { return t.id == id; });
            return it == tracks.end() ? -1 : (int)(it - tracks.begin());
        }

        Track* track() const {
            if(bus>=0)return bus<owner.studio.project.busCount?&busOut::strip(owner.studio.project,bus):nullptr;
            const int i = index();
            if(i<0)return nullptr;
            auto& t=owner.studio.project.tracks[(size_t)i];
            return channel ? &t.channels[(size_t)drumOut::find(t,id)] : &t;
        }

        void select(ModifierKeys mods={}) {
            if (master) {
                owner.linked.clear();owner.anchor.clear();
                if (!owner.masterSelected) owner.trackPage = owner.page;
                owner.masterSelected = true;
            } else if (bus>=0) {
                if(!track())return;
                owner.linked.clear();owner.anchor.clear();
                if (owner.masterSelected) owner.page = owner.trackPage;
                owner.masterSelected = false;
                owner.studio.mixerChannel=id;
            } else if (int i = index(); i >= 0) {
                if(channel){owner.linked.clear();owner.anchor.clear();}
                else i=owner.chooseTrack(i,mods);
                if (owner.masterSelected) owner.page = owner.trackPage;
                owner.masterSelected = false;
                if (i != owner.studio.selectedTrack) {
                    auto& t = owner.studio.project.tracks[(size_t)i];
                    int index = t.clips.empty() ? -1 : 0;
                    if (auto* current = owner.studio.clip()) {
                        for (size_t k = 0; k < t.clips.size(); ++k)
                            if (std::abs(t.clips[k].start - current->start) < 1.e-7 &&
                                std::abs(t.clips[k].length - current->length) < 1.e-7) {
                                index = (int)k;
                                break;
                            }
                    }
                    owner.studio.arrangement.clearSelection();
                    owner.studio.select(i, index);
                }
                owner.studio.mixerChannel=channel?id:String();
            }
            owner.syncSelection();
            owner.syncLinked();
        }

        void mouseDown(const MouseEvent& e) override {
            if(e.mods.isPopupMenu()) {owner.channelMenu(*this);return;}
            select(e.mods);
            if(e.getNumberOfClicks()==2 && !e.mods.isAnyModifierKeyDown())owner.showInspector(true);
        }

        void toggle(bool isSolo) {
            if(owner.studio.busy())return;
            if(owner.linked.contains(id)){owner.groupFlag(id,isSolo);return;}
            if (auto* t = track()) {
                owner.studio.checkpoint();
                auto& flag = isSolo ? t->solo : t->mute;
                flag = !flag;
                if(bus>=0)busEdit::store(owner.studio.project,bus);
                owner.studio.mixerChanged();
                owner.studio.arrangement.repaint();
                sync();
            }
        }

        void sync() {
            auto& s = owner.studio;
            const int i = master||bus>=0 ? -1 : index();
            const auto* t = master ? nullptr : track();
            if (!master && !t) return;
            if (const auto next=owner.pathTag(id); next!=tag) {tag=next;repaint();}
            if(const bool none=i>=0&&!channel&&s.instrumentMissing12(i);none!=silent12){silent12=none;repaint();}
            const auto* kit = channel ? &s.project.tracks[(size_t)i] : nullptr;
            const int inside = kit ? drumOut::find(*kit,id) : -1;
            const float level=owner.atHead(t?*t:s.project.master,automation::level);
            gain.follow(Decibels::gainToDecibels(level, -72.f));
            const bool chosen = master ? owner.masterSelected : !owner.masterSelected && (id == owner.selectedId || owner.linked.contains(id));
            if (active != chosen) {
                active = chosen;
                name.setToggleState(active, dontSendNotification);
                repaint();
            }
            meter.update(master ? s.audio.level() : bus>=0 ? s.audio.busLevel(bus) : s.audio.trackLevel(drumOut::engineIndex(s.project,i,inside)));
            if (master) {
                protect.setToggleState(s.project.protectOutput, dontSendNotification);
                return;
            }
            const auto text=displayText(t->name);
            const auto where=bus>=0&&busOut::named(s.project,bus)?text+"  ("+busOut::letter(bus)+")":kit?displayText(kit->name)+" / "+text:text;
            if (name.getButtonText() != text || name.getTooltip().upToFirstOccurrenceOf("\n",false,false)!=where) {
                name.setButtonText(text);
                name.setTooltip(where+ko("\n더블클릭   채널 설정\n우클릭   EQ · Insert · Send · Routing\nCmd/Ctrl+클릭   추가 · 제외\nShift+클릭   연속 선택\nEsc   묶기 해제"));
            }
            const auto balanceAtHead=owner.atHead(*t,automation::pan);
            pan.follow(balanceAtHead);
            mute.setToggleState(t->mute, dontSendNotification);
            solo.setToggleState(t->solo, dontSendNotification);
            auto nextColour = displayTrackColour(t->colour);
            if(children!=(int)t->channels.size()||fold.getToggleState()!=owner.folded.contains(id)){
                children=(int)t->channels.size();
                const bool closed=owner.folded.contains(id);
                fold.setVisible(children>0);
                fold.setToggleState(closed,dontSendNotification);
                fold.setButtonText((closed?ko("▸ "):ko("◂ "))+String(children));
                repaint(0,0,getWidth(),90);
            }
            const auto nextRoute = bus>=0 ? busOut::destination(s.project,s.project.busOutput[(size_t)bus]) : kit ? ko("키트") : t->reference ? String("A/B") : t->sendsOnly ? String("Sends") : busOut::destination(s.project,t->bus);
            const auto nextKey = t->sidechainId.isEmpty() ? String{} : String("SC");
            const int balance = roundToInt(balanceAtHead * 100);
            const String nextPan = balance ? String(balance < 0 ? "L " : "R ") + String(std::abs(balance)) : "C";
            const auto nextNumber = bus>=0 ? String::charToString((juce_wchar)('A'+bus)) : String(i + 1).paddedLeft('0', 2)+(kit?"-"+String(inside+1):String());
            if (colour != nextColour || route != nextRoute || panLabel != nextPan ||
                number != nextNumber || keyLabel != nextKey) {
                const bool changedTint=colour!=nextColour || number.isEmpty();
                if(changedTint){
                    colour=name.tint=gain.tint=nextColour;
                    pan.setColour(Slider::thumbColourId,colour);
                    pan.setColour(Slider::trackColourId,colour);
                    pan.setColour(Slider::backgroundColourId,consoleLine);
                }
                route = nextRoute;
                keyLabel = nextKey;
                panLabel = nextPan;
                number = nextNumber;
                repaint(0, 0, getWidth(), changedTint?getHeight():90);
            }
        }

        void resized() override {
            const int w=getWidth(),h=getHeight();
            const int pad=jlimit(7,18,w/13);
            name.setBounds(5, 26, w - 10, 27);
            if (master) {
                protect.setBounds(pad, 62, w - 2*pad, 28);
                masterFx.setBounds(pad, h - 38, w - 2*pad, 28);
            } else {
                pan.setBounds(pad, 72, w - 2*pad, 23);
                fold.setBounds(pad, 55, 40, 18);
                mute.setBounds(pad, h - 38, w/2-pad-3, 28);
                solo.setBounds(w/2 + 3, h - 38, w/2-pad-3, 28);
            }
            auto faderBounds=getLocalBounds().withSizeKeepingCentre(jmin(w-6,156),h);
            gain.setBounds(faderBounds.getX(),117,faderBounds.getWidth(),h-163);
            const int meterCentre=jmin(w-22,roundToInt(gain.getX()+gain.centreX()+gain.getWidth()*.38f));
            meter.setBounds(meterCentre-22,98,44,h-167);
        }

        void paint(Graphics& g) override {
            const auto base=master?consolePanel.interpolatedWith(consoleMaster,.045f):consolePanel;
            g.fillAll(active ? base.interpolatedWith(colour,.12f) : base);
            g.setColour(colour);
            g.fillRect(0, 0, getWidth(), 3);
            if(active){
                g.setColour(colour.withAlpha(.75f));
                g.drawRect(getLocalBounds());
            }else if(tag.isNotEmpty()){
                g.setColour(accent);g.drawRect(getLocalBounds(),2);
            }
            auto row = getLocalBounds().reduced(9, 0).withY(6).withHeight(19);
            caption(g, row, master ? "OUT" : number, colour.interpolatedWith(ink,.25f), Justification::centredLeft, 13, true);
            const bool compactLabel=!master&&keyLabel.isNotEmpty()&&number.length()>2&&row.getWidth()<99;
            caption(g, row, tag.isNotEmpty() ? tag : silent12 ? ko("악기 없음") : master ? "Stereo" : route, tag.isNotEmpty() ? accent : silent12 ? warning : consoleQuiet, Justification::centredRight, compactLabel?12:13);
            if (!master) {
                caption(g, row.withTrimmedLeft(number.length()>2?27:21), keyLabel, warning, Justification::centredLeft, 12, true);
                auto r=pan.getBounds().withY(55).withHeight(19).reduced(4,0);
                if(!children)caption(g, r, "Pan", consoleQuiet, Justification::centredLeft, 13);
                caption(g, r, panLabel, ink, Justification::centredRight, 13);
            }
            caption(g, {gain.getX()+5, 98, 45, 20}, "Peak", consoleQuiet, Justification::centredLeft, 12);
        }
    };

    Component bank, details;
    Viewport stripView, detailView;
    Strip master{*this, {}, true};
    std::vector<std::unique_ptr<Strip>> strips;
    StringArray ids;
    ConsoleButton inspect{ko("채널 설정")},findTrack{ko("트랙 찾기")},compare{ko("믹스 A/B")};
    TextButton saveA{ko("A 담기")},saveB{ko("B 담기")},
        loadA{ko("A 적용")},loadB{ko("B 적용")},ungroup{ko("묶기 해제")},
        copyStrip{ko("FX 복사")},pasteStrip{ko("FX 붙여넣기")};
    Label mixStatus;
    std::optional<mix18::Snapshot> snapshots[2];
    std::optional<mix18::StripFx> copiedFx;
    String copiedFrom;
    bool toolsOpen=false;
    MixerTrackSearch search{studio};
    TextButton soundFx{"Sound FX"},masterTools{ko("출력 설정")};
    TextButton masterLane{"Automation"};
    ConsoleButton matrix{ko("그룹 · Send")},analysis{ko("분석")};
    ConsoleButton play, clearMute{ko("Mute 해제")}, clearSolo{ko("Solo 해제")}, reset{ko("미터 초기화")};
    ConsoleButton toneTab{ko("EQ · FX")}, compressionTab{"Comp"}, insertsTab{"Insert"}, routingTab{"Routing"}, pathTab{ko("경로")};
    TextButton bypass{"FX Bypass"}, addFx{ko("+ FX 추가")}, scan{ko("플러그인 관리")};
    ComboBox output, panLaw, sidechain, busEffect, delayMode, delaySync;
    ComboBox extraKeys, multiOut;
    TextButton manageBuses{ko("Bus 추가 · 제거")};
    int visibleBusCount=0, multiKind=0;
    bool shownChannel=false;
    String multiOwner;
    uint64_t multiRevision=~uint64_t(0);
    struct Port {String id;int pair;};
    std::vector<Port> ports;
    TextButton openBuses{ko("Bus 설정")}, parametric{"Parametric EQ"}, presets{ko("프리셋")};
    MixerSlider send, busLevel, busBalance, delay, keyTrim;
    DelayDisplay18 delayPreview;
    TextButton clearKey{ko("해제")}, keyTap, reverbTap, reverbMute{"M"}, makeReturn{ko("리턴 만들기…")}, busLane{"Automation"};
    ToggleButton compLink{ko("Comp 연결")};
    Label keyStatus, sendStatus;
    InlineMeter reduction;
    StringArray keyIds, keyNames;
    String keyOwner;
    uint64_t keyRevision = 0;
    struct BusControls {
        MixerSlider level, balance, send;
        TextButton mute{"M"}, solo{"S"}, tap, sendMute{"M"};
        ComboBox fx,route;
        InlineMeter meter;
    };
    std::array<MixerSlider, std::size(tone)> toneSliders;
    std::array<MixerSlider, std::size(compressor)> compSliders;
    std::array<BusControls, limits21::buses> buses;
    // Dragged up or down, the name of a slot moves the slot.
    struct SlotName final : TextButton {
        std::function<void(int)> drag;
        std::function<void(int,bool)> drop;
        bool moving=false;
        void mouseDown(const MouseEvent& e) override {moving=false;TextButton::mouseDown(e);}
        void mouseDrag(const MouseEvent& e) override {
            if(!moving&&isEnabled()&&std::abs(e.getDistanceFromDragStartY())>7){moving=true;setState(buttonNormal);}
            if(!moving){TextButton::mouseDrag(e);return;}
            if(drag)drag(getY()+e.y);
        }
        void mouseUp(const MouseEvent& e) override {
            if(!std::exchange(moving,false)){TextButton::mouseUp(e);return;}
            setState(buttonNormal);
            if(drop)drop(getY()+e.y,contains(e.getPosition().withX(jlimit(0,getWidth()-1,e.x))));
        }
    };
    struct Slot {
        SlotName editor;
        TextButton enable, options{"..."};
        String xml, name;
    };
    std::array<Slot, limits21::inserts> slots;
    int shownSlots=1, slotTop=0;
    struct DropMark final : Component {
        void paint(Graphics& g) override {g.fillAll(accent);}
    } dropMark;
    // One connection on the path page. A click goes there.
    struct PathRow final : TextButton {
        path12::Link link;
        float level=0;
        String info;
        void paintButton(Graphics& g,bool over,bool) override {
            g.setColour(over&&isEnabled()?consoleField.brighter(.12f):consoleField);
            g.fillRoundedRectangle(getLocalBounds().toFloat(),3.f);
            const int w=getWidth();
            caption(g,{8,0,w-150,getHeight()-5},displayText(link.name),link.muted?consoleQuiet:ink);
            caption(g,{w-142,0,134,getHeight()-5},link.muted?ko("음소거"):info,link.muted?warning:consoleQuiet,Justification::centredRight,13);
            g.setColour(consoleTrack);g.fillRect(8,getHeight()-6,w-16,3);
            const float db=Decibels::gainToDecibels(level,-60.f);
            g.setColour(db>0?warning:accent);g.fillRect(8,getHeight()-6,roundToInt((w-16)*jlimit(0.f,1.f,(db+60.f)/60.f)),3);
        }
    };
    std::vector<std::unique_ptr<PathRow>> pathRows;
    std::vector<path12::Link> path;
    std::map<String,String> pathTags;
    uint64_t pathRevision=~uint64_t(0);
    String pathOwner{"-"};
    int shownKind=-1, shownBus=-1;
    String shownBuses;
    bool allBuses=false; // Strips of buses that nothing uses.
    BusRouting::Mask busMask=0;
    uint64_t busRevision=~uint64_t(0);
    int busTotal=-1;
    Label loudness, header, channelName;
    std::vector<std::unique_ptr<Label>> labels;
    int labelIndex = 0;

public:
    explicit MixingConsole(Studio& owner) : studio(owner) {
        setWantsKeyboardFocus(true);
        setOpaque(true);
        for (auto* child : std::initializer_list<Component*>{&stripView, &detailView, &master, &play, &clearMute,
             &clearSolo, &reset, &matrix,&analysis,&masterLane,&soundFx,&masterTools,&loudness, &header, &channelName, &toneTab, &compressionTab, &insertsTab, &routingTab, &pathTab, &busLane, &bypass, &parametric, &presets})
            addAndMakeVisible(child);
        stripView.setViewedComponent(&bank, false);
        stripView.setComponentID("mixView");
        detailView.setComponentID("mixDetail");
        inspect.setComponentID("mixInspect");
        inspect.kind=ConsoleButton::disclose;
        inspect.setWantsKeyboardFocus(false);
        inspect.setTooltip(ko("선택한 채널 설정 열기 · 닫기\n채널 이름을 더블클릭해도 열립니다."));
        inspect.onClick=[this]{showInspector(!inspectorOpen);};
        addAndMakeVisible(inspect);
        play.kind=ConsoleButton::transport;
        for(auto* tab:{&toneTab,&compressionTab,&insertsTab,&routingTab,&pathTab})tab->kind=ConsoleButton::tab;
        toneTab.setComponentID("mixTone");
        compressionTab.setComponentID("mixComp");
        insertsTab.setComponentID("mixInserts");
        routingTab.setComponentID("mixRouting");pathTab.setComponentID("mixPath");
        addAndMakeVisible(findTrack);
        findTrack.setComponentID("mixFind");
        findTrack.setWantsKeyboardFocus(false);
        findTrack.setTooltip(ko("트랙 찾기   Cmd/Ctrl+F\n이름 · 악기 · 폴더 · Bus · #번호"));
        findTrack.onClick=[this]{search.open();};
        setupComparison();
        addChildComponent(search);
        search.finish=[this](String id){
            search.setVisible(false);
            if(id.isNotEmpty()&&reveal(id)){
                for(auto& strip:strips)
                    if(stripView.getViewArea().intersects(strip->getBounds()))strip->sync();
                master.sync();
            }
            if(isShowing())grabKeyboardFocus();
        };
        stripView.setScrollBarsShown(false, true);
        stripView.setScrollBarThickness(12);
        stripView.setSingleStepSizes(36, 36);
        detailView.setViewedComponent(&details, false);
        detailView.setScrollBarsShown(true, false);
        detailView.setScrollBarThickness(10);
        for (auto* button : std::initializer_list<TextButton*>{&play, &clearMute, &clearSolo, &reset, &toneTab, &compressionTab, &insertsTab,
                             &routingTab, &pathTab, &busLane, &clearKey, &keyTap, &reverbTap, &reverbMute, &makeReturn, &addFx, &scan, &bypass})
            button->setWantsKeyboardFocus(false);
        channelName.setFont(FontOptions(15,Font::bold));
        header.setFont(FontOptions(14));
        header.setColour(Label::textColourId,consoleQuiet);
        loudness.setFont(FontOptions(14));
        loudness.setJustificationType(Justification::centredRight);
        loudness.setColour(Label::textColourId, accent);
        play.onClick = [this] { studio.togglePlayback(); };
        matrix.onClick=[this]{studio.openRoutingMatrix();};
        analysis.onClick=[this]{studio.openAnalysis();};
        soundFx.onClick=[this]{studio.openSoundFx();};
        masterTools.onClick=[this]{studio.openMasterTools();};
        soundFx.setTooltip(ko("Filter, Drive, Crusher, Chorus, Reverb와 Stereo\nShift+F9"));
        masterTools.setTooltip(ko("Master 출력 보호와 모니터 설정\nShift+F10"));
        soundFx.setColour(TextButton::textColourOffId,accent);
        masterTools.setColour(TextButton::textColourOffId,accent);
        masterLane.onClick=[this]{studio.openMasterAutomation();};
        for(auto* b:std::initializer_list<TextButton*>{&matrix,&analysis,&masterLane,&soundFx,&masterTools,&parametric,&presets})b->setWantsKeyboardFocus(false);
        analysis.setTooltip(ko("Spectrum, 스테레오 폭, 위상 상관계수"));
        matrix.setTooltip(ko("여러 트랙의 Output과 Send 한눈에 편집"));
        masterLane.setTooltip(ko("Master Level과 Insert Automation 편집"));
        clearMute.onClick = [this] { studio.clearTrackFlags(false); };
        clearSolo.onClick = [this] { studio.clearTrackFlags(true); };
        clearMute.setTooltip(ko("트랙과 Bus의 Mute를 모두 해제합니다.  Shift+M"));
        clearSolo.setTooltip(ko("트랙과 Bus의 Solo를 모두 해제합니다.  Shift+S"));
        reset.onClick = [this] {
            studio.audio.resetMeters();
            master.meter.reset();
            for (auto& strip : strips) strip->meter.reset();
        };
        bypass.onClick = [this] {
            if (auto* t = inspectedTrack()) {
                studio.checkpoint();
                t->fxBypass = !t->fxBypass;
                studio.mixerChanged();
                syncInspector();
            }
        };
        toneTab.onClick = [this] { showPage(Page::tone); };
        compressionTab.onClick = [this] { showPage(Page::compression); };
        insertsTab.onClick = [this] { showPage(Page::inserts); };
        routingTab.onClick = [this] { showPage(Page::routing); };
        pathTab.onClick = [this] { showPage(Page::path); };
        pathTab.setTooltip(ko("신호 경로 보기"));
        busLane.setComponentID("mixBusLane");
        busLane.onClick=[this]{if(studio.mixerBus()>=0)studio.openBusAutomation(studio.mixerBus());};
        busLane.setTooltip(ko("이 Bus의 Automation 편집"));
        studio.mixerReveal=[safe=SafePointer<MixingConsole>(this)](const String& id){
            if(!safe)return;
            if(id.isEmpty())safe->master.select();else safe->reveal(id);
        };
        toneTab.setTooltip(ko("EQ, Reverb, Delay"));
        compressionTab.setTooltip(ko("Compressor와 Sidechain"));
        routingTab.setTooltip(ko("출력과 Send 설정"));
        for (auto* combo : {&output, &panLaw, &sidechain})
            combo->setScrollWheelEnabled(false);
        for (auto* status : {&keyStatus, &sendStatus}) {
            status->setFont(FontOptions(13));
            status->setColour(Label::textColourId, warning);
        }
        setupKeys();
        parametric.onClick=[this] {studio.openEq(masterSelected);};
        presets.onClick=[this] {studio.openPresets(masterSelected);};
        parametric.setTooltip(ko("6밴드 EQ와 실시간 스펙트럼"));
        presets.setTooltip(ko("악기 · EQ · Insert 프리셋"));
        setupBuses();
        openBuses.setWantsKeyboardFocus(false);
        openBuses.setTooltip(ko("Master에서 Bus별 FX, Level, Pan과 Mute, Solo를 조절합니다."));
        openBuses.onClick = [this] {
            auto* t=inspectedTrack();
            const int outputBus=t&&!t->sendsOnly?t->bus:0;
            master.select();showPage(Page::tone);
            if(outputBus>0&&outputBus<=limits21::buses)
                detailView.setViewPosition(0,jmax(0,buses[(size_t)outputBus-1].meter.getY()-5));
        };
        setupBusFx(busEffect);
        busEffect.onChange = [this] {
            if (busSelected()) {chooseBusFx((size_t)studio.mixerBus(), busEffect.getSelectedId() - 1);return;}
            if (auto* t = inspectedTrack(); t && !t->reference && t->bus > 0)
                chooseBusFx((size_t)t->bus - 1, busEffect.getSelectedId() - 1);
        };
        rebuildBusMenus();
        manageBuses.setWantsKeyboardFocus(false);
        manageBuses.onClick=[this]{studio.openRoutingMatrix();};
        multiOut.setComponentID("multiOut");multiOut.setScrollWheelEnabled(false);
        multiOut.onChange=[this]{editPort();};
        output.setTooltip(ko("Sends only는 원음을 끄고 Send로만 출력합니다."));
        output.onChange = [this] {
            if (busSelected()) {
                chooseBusOutput((size_t)studio.mixerBus(),output.getSelectedId()-1);return;
            }
            if (auto* t = inspectedTrack()) {
                const int bus = output.getSelectedId() - 1;
                if (studio.busy() || t->reference || bus < 0 || (bus>studio.project.busCount&&bus!=BusRouting::sendsOnly) || (t->sendsOnly?BusRouting::sendsOnly:t->bus)==bus) return;
                studio.checkpoint();
                t->sendsOnly=bus==BusRouting::sendsOnly;
                t->bus=t->sendsOnly?0:bus;
                studio.mixerChanged();
                studio.arrangement.repaint();
                syncInspector();
            }
        };
        setupSlider(send, 0, 1, .01, 0);
        send.setTextBoxStyle(Slider::TextBoxRight, false, 58, 24);
        percentage(send);
        send.automate(studio,automation::send);
        send.bind(studio, [this](double v) {
            if (auto* t = inspectedTrack()) {
                t->send = (float)v;
                studio.mixerChanged();
            }
        });
        reverbTap.setTooltip(ko("Pre는 트랙 Level을 따르지 않습니다.\nPost는 트랙과 출력 Bus의 Level을 따릅니다."));
        reverbTap.onClick = [this] {
            if (auto* t = inspectedTrack(); t && !t->reference && !studio.busy()) {
                studio.checkpoint();
                t->reverbPre = !t->reverbPre;
                studio.mixerChanged();
                syncInspector();
            }
        };
        styleMute(reverbMute);
        reverbMute.setTooltip(ko("Reverb Send 음소거"));
        reverbMute.onClick=[this]{
            if(auto* t=inspectedTrack();t&&!t->reference&&!studio.busy()){
                studio.checkpoint();t->reverbMute=!t->reverbMute;studio.mixerChanged();syncInspector();
            }
        };
        makeReturn.setComponentID("mixMakeReturn");
        makeReturn.onClick=[this]{chooseReturn();};
        setupBusControls(busLevel, busBalance);
        busLevel.setTooltip(ko("선택한 출력 Bus 전체의 음량입니다.\n같은 Bus를 쓰는 트랙에 함께 적용됩니다."));
        busBalance.setTooltip(ko("선택한 출력 Bus 전체의 좌우 균형입니다.\n더블클릭하면 중앙으로 돌아갑니다."));
        busLevel.bind(studio, [this](double v) {
            if (auto* t = inspectedTrack(); t && t->bus > 0) {
                studio.project.busLevels[(size_t)t->bus - 1] = (float)v;
                studio.mixerChanged();
            }
        });
        busBalance.bind(studio, [this](double v) {
            if (auto* t = inspectedTrack(); t && t->bus > 0) {
                studio.project.busPan[(size_t)t->bus - 1] = (float)v;
                studio.mixerChanged();
            }
        });
        for (int law : {0, 3, 6})
            panLaw.addItem(String(-law) + " dB", law + 1);
        panLaw.onChange = [this] {
            const int law = panLaw.getSelectedId() - 1;
            if (!masterSelected || law < 0 || law == studio.project.panLaw) return;
            studio.checkpoint();
            studio.project.panLaw = law;
            studio.mixerChanged();
        };
        for (size_t i = 0; i < toneSliders.size(); ++i) configure(toneSliders[i], tone[i]);
        for (size_t i = 0; i < compSliders.size(); ++i) configure(compSliders[i], compressor[i]);
        delayMode.setComponentID("delayMode");
        delayMode.setScrollWheelEnabled(false);
        delayMode.addItemList({"Stereo", "Ping Pong"},1);
        delayMode.setTooltip(ko("Stereo는 좌우를 따로 반복합니다.\nPing Pong은 첫 반사음을 왼쪽에서 시작해 좌우로 번갈아 보냅니다."));
        delayMode.onChange=[this] {
            auto* t=inspectedTrack();
            const int id=delayMode.getSelectedId();
            if (!t||studio.busy()||!id||t->delayPingPong==(id==2)) return;
            studio.checkpoint();
            t->delayPingPong=id==2;
            studio.mixerChanged();
        };
        delaySync.setComponentID("delaySync");
        delaySync.setScrollWheelEnabled(false);
        delaySync.setTextWhenNothingSelected(ko("사용자 설정"));
        for (int i=0;i<(int)std::size(hw::delay::times);++i) {
            if (i==7||i==12) delaySync.addSeparator();
            delaySync.addItem(hw::delay::times[i].name,i+1);
        }
        delaySync.setTooltip(ko("BPM에 맞춰 Delay 간격 선택\nDotted는 점음표, Triplet은 셋잇단음표"));
        delaySync.onChange=[this] {
            auto* t=inspectedTrack();
            const int id=delaySync.getSelectedId();
            if (!t||studio.busy()||!isPositiveAndBelow(id-1,(int)std::size(hw::delay::times))) return;
            const double beats=hw::delay::times[id-1].beats;
            if (t->delayBeats==beats) return;
            studio.checkpoint();
            t->delayBeats=beats;
            delay.follow(beats);
            studio.mixerChanged();
        };
        setupSlider(delay, .0625, 4, 0, .5);
        delay.setComponentID("delayBeats");
        delay.setNumDecimalPlacesToDisplay(4);
        delay.setTooltip(ko("4분음표 기준 박자 수 직접 입력\n한 번의 반복 간격은 최대 8초"));
        toneSliders.back().setComponentID("delayHighCut");
        toneSliders.back().setTooltip(ko("두 번째 반복부터 고역을 깎습니다.\n더블클릭하면 Off"));
        delay.bind(studio, [this](double value) {
            if (auto* t = inspectedTrack()) {
                t->delayBeats = value;
                delaySync.setSelectedId(hw::delay::division(value),dontSendNotification);
                studio.mixerChanged();
            }
        });
        scan.onClick = [this] { studio.openPluginManager(); };
        addFx.onClick = [this] { chooseEffect(); };
        for (int i = 0; i < (int)slots.size(); ++i) {
            auto& slot = slots[(size_t)i];
            slot.options.setTooltip(ko("Wet · 병렬 처리 · Sidechain\n슬롯 이동 · 복제 · 다른 채널로 복사"));
            slot.options.setComponentID("mixInsertMenu"+String(i+1));
            slot.editor.setComponentID("mixInsertEdit"+String(i+1));
            slot.options.setWantsKeyboardFocus(false);
            slot.editor.onClick = [this, i] { openEffect(i); };
            slot.editor.drag=[this,i](int y){
                const auto* rack=inspectedRack();
                if(!rack||i>=(int)rack->size())return;
                const int to=slotAt(y);
                details.addChildComponent(dropMark);
                dropMark.setInterceptsMouseClicks(false,false);
                dropMark.setBounds(54,slotTop+35*(to>i?to+1:to)-4,jmax(0,details.getWidth()-96),2);
                dropMark.setVisible(to!=i);dropMark.toFront(false);
            };
            slot.editor.drop=[this,i](int y,bool){
                dropMark.setVisible(false);
                auto* rack=inspectedRack();
                if(!rack||i>=(int)rack->size()||!unlocked())return;
                const int to=slotAt(y);
                if(to==i)return;
                insert23::apply(studio,masterSelected?String{}:selectedId,i,(*rack)[(size_t)i].uid,insert23::Edit::move,to);
                syncInspector();
            };
            slot.enable.onClick = [this, i] {
                auto* rack = inspectedRack();
                if (!rack || i >= (int)rack->size()) return;
                studio.checkpoint();
                auto& fx = (*rack)[(size_t)i];
                fx.bypass = !fx.bypass;
                studio.mixerChanged();
                syncInspector();
            };
            slot.options.onClick = [this, i] { effectMenu(i); };
        }
        setSize(1080, 650);
        timerCallback();
        startTimerHz(20);
    }

    ~MixingConsole() override {
        stopTimer();
        studio.mixerReveal=nullptr;
        stripView.setViewedComponent(nullptr, false);
        detailView.setViewedComponent(nullptr, false);
    }

    void paint(Graphics& g) override {
        g.fillAll(consoleBase);
        g.setColour(consolePanel);
        g.fillRect(0, 0, getWidth(), 48);
        const int extra=toolsOpen?39:0;
        if(toolsOpen)g.fillRect(0,48,getWidth(),extra);
        if(inspectorOpen)g.fillRect(inspectorBounds);
        g.setColour(consoleLine);
        g.drawHorizontalLine(47, 0, (float)getWidth());
        if(toolsOpen)g.drawHorizontalLine(86,0,(float)getWidth());
        if (strips.empty())
            caption(g, stripView.getBounds(), ko("트랙이 없습니다"), keyWhite, Justification::centred);
    }

    bool keyPressed(const KeyPress& key) override {
        if (search.isVisible()){
            search.keyPressed(key);
            return true;
        }
        if (dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent())) return false;
        if (key.getKeyCode()=='F' && key.getModifiers().isCommandDown() &&
            !key.getModifiers().isAltDown() && !key.getModifiers().isShiftDown()){
            search.open();
            return true;
        }
        if(!masterSelected && key.getKeyCode()=='A' && key.getModifiers().getRawFlags()==ModifierKeys::commandModifier) {
            linkAll();return true;
        }
        if(toolsOpen && !key.getModifiers().isAnyModifierKeyDown() && (key.getKeyCode()=='A'||key.getKeyCode()=='B')) {
            recall(key.getKeyCode()=='B');return true;
        }
        if(!masterSelected&&!linked.empty()&&linked.contains(selectedId)){
            const auto action=shortcutFor(key);
            if(action==Shortcut::mute||action==Shortcut::solo){groupFlag(selectedId,action==Shortcut::solo);return true;}
        }
        if (key == KeyPress::escapeKey) {
            if (studio.finishAutomation(true))return true;
            if (!linked.empty()){releaseGroup();return true;}
            if (toolsOpen){showComparison(false);return true;}
            if (auto* window = findParentComponentOfClass<DocumentWindow>()) window->closeButtonPressed();
            return true;
        }
        if (masterSelected) {
            // These commands target the selected project track. Master is not a track.
            switch (shortcutFor(key)) {
                case Shortcut::deleteTrack: case Shortcut::rename: case Shortcut::split:
                case Shortcut::mute: case Shortcut::solo: case Shortcut::editor:
                case Shortcut::instrument: return true;
                default: break;
            }
        }
        if (busSelected()) {
            // The arranged track that was selected before is not the target.
            const int row=ids.indexOf(selectedId);
            switch (const auto action=shortcutFor(key)) {
                case Shortcut::mute: case Shortcut::solo:
                    if(row>=0)strips[(size_t)row]->toggle(action==Shortcut::solo);
                    return true;
                case Shortcut::deleteTrack: removeBus(); return true;
                case Shortcut::rename: renameChannel(); return true;
                case Shortcut::split: case Shortcut::editor: case Shortcut::instrument: return true;
                default: break;
            }
        }
        if (channelSelected()) {
            // The track under this channel must not be muted, split or deleted instead.
            const int row=ids.indexOf(selectedId);
            switch (const auto action=shortcutFor(key)) {
                case Shortcut::mute: case Shortcut::solo:
                    if(row>=0)strips[(size_t)row]->toggle(action==Shortcut::solo);
                    return true;
                case Shortcut::deleteTrack: removeChannel(); return true;
                case Shortcut::rename: renameChannel(); return true;
                case Shortcut::split: return true;
                default: break;
            }
        }
        return studio.keyPressed(key);
    }

    void resized() override {
        search.setBounds(getLocalBounds());
        const bool compact=getWidth()<780;
        auto top = getLocalBounds().removeFromTop(48).reduced(compact?7:10, 9);
        const int gapX=compact?2:4;
        auto place=[&](Component& c, int width) {
            c.setBounds(top.removeFromLeft(width));
            top.removeFromLeft(gapX);
        };
        place(play,compact?74:79);
        place(clearMute,compact?69:75);
        place(clearSolo,compact?69:75);
        place(matrix,compact?79:86);
        place(analysis,compact?42:51);
        place(findTrack,compact?68:78);
        place(compare,compact?76:86);
        inspect.setBounds(top.removeFromRight(compact?88:96));
        top.removeFromRight(gapX);
        reset.setBounds(top.removeFromRight(compact?80:93));
        layoutComparison();
        top.removeFromRight(8);
        loudness.setVisible(top.getWidth()>=174);
        loudness.setBounds(top);
        auto area = getLocalBounds().withTrimmedTop(toolsOpen?87:48).reduced(10);
        // Keep Master at the same screen coordinates while the inspector toggles.
        const int count=(int)strips.size();
        const int masterWidth=jlimit(106,compact?116:212,(area.getWidth()-8)/jmax(5,count+1)-4);
        auto pinned=area.removeFromRight(masterWidth);
        area.removeFromRight(8);
        if(inspectorOpen){
            inspectorBounds = area.removeFromRight(jlimit(302, 362, getWidth() / 3));
            area.removeFromRight(8);
        }
        // Size a whole number of strips to the available bank. For larger projects
        // the scrollbar, not a cropped channel, indicates the rest of the bank.
        const int capacity=jmax(1,(area.getWidth()+5)/111);
        const int pitch=jmin(220,(area.getWidth()+5)/jlimit(1,capacity,count));
        const int bankWidth=jmax(area.getWidth(),count*pitch-5);
        const int h=jmax(1,area.getHeight()-(bankWidth>area.getWidth()?14:0));
        master.setBounds(pinned.withHeight(h));
        stripView.setBounds(area);
        bank.setSize(bankWidth,h);
        for(int i=0;i<count;++i)
            strips[(size_t)i]->setBounds(i*pitch,0,pitch-5,h);
        for(auto* child:std::initializer_list<Component*>{&detailView,&channelName,&header,&masterLane,&bypass,
                &soundFx,&masterTools,&parametric,&presets,&toneTab,&compressionTab,&insertsTab,&routingTab,&pathTab,&busLane})
            child->setVisible(inspectorOpen);
        if(!inspectorOpen)return;
        auto inspector=inspectorBounds;
        inspector.reduce(10, 7);
        auto title = inspector.removeFromTop(28);
        masterLane.setVisible(masterSelected);
        if(masterSelected)masterLane.setBounds(title.removeFromRight(108));
        if (!masterSelected) bypass.setBounds(title.removeFromRight(96));
        channelName.setBounds(title);
        auto info=inspector.removeFromTop(22);
        busLane.setVisible(busSelected());
        if(busSelected())busLane.setBounds(info.removeFromRight(96));
        header.setBounds(info);
        inspector.removeFromTop(4);
        auto buttons=inspector.removeFromTop(26);
        soundFx.setVisible(!masterSelected);masterTools.setVisible(masterSelected);
        auto fxButton=buttons.removeFromLeft(jlimit(80,103,buttons.getWidth()*3/10));
        soundFx.setBounds(fxButton);masterTools.setBounds(fxButton);
        buttons.removeFromLeft(4);
        parametric.setButtonText(buttons.getWidth()<217?"EQ":"Parametric EQ");
        parametric.setBounds(buttons.removeFromLeft(buttons.getWidth()*55/100));
        buttons.removeFromLeft(6);
        presets.setBounds(buttons);
        inspector.removeFromTop(7);
        auto tabs = inspector.removeFromTop(28);
        const int gap = 4;
        const int width = (tabs.getWidth() + gap) / (masterSelected ? 3 : 5);
        toneTab.setBounds(tabs.removeFromLeft(width - gap));
        tabs.removeFromLeft(gap);
        if (!masterSelected) {
            compressionTab.setBounds(tabs.removeFromLeft(width - gap));
            tabs.removeFromLeft(gap);
            insertsTab.setBounds(tabs.removeFromLeft(width - gap));
            tabs.removeFromLeft(gap);
            routingTab.setBounds(tabs.removeFromLeft(width - gap));
            tabs.removeFromLeft(gap);
        } else {
            insertsTab.setBounds(tabs.removeFromLeft(width - gap));
            tabs.removeFromLeft(gap);
        }
        pathTab.setBounds(tabs);
        inspector.removeFromTop(10);
        detailView.setBounds(inspector);
        layoutDetails();
    }

private:
    bool unlocked() const {
        return !studio.busy()&&!studio.audio.midiRecording()&&!studio.audio.isRecording();
    }
    void beginGroup(mix18::GroupGesture& gesture,const String& id,bool pan){
        gesture.start.clear();
        if(!masterSelected && linked.contains(id))gesture.begin(studio.project,linked,pan);
    }
    bool groupValue(mix18::GroupGesture& gesture,const String& id,bool pan,float value,bool dragging){
        if(masterSelected||!linked.contains(id))return false;
        if(!dragging||!gesture.start.contains(id))beginGroup(gesture,id,pan);
        if(gesture.start.size()<2)return false;
        gesture.apply(studio.project,id,pan,value);
        return true;
    }
    void groupFlag(const String& id,bool solo){
        if(!unlocked())return;
        const auto& tracks=studio.project.tracks;
        auto it=std::find_if(tracks.begin(),tracks.end(),[&](const Track& t){return t.id==id&&!t.reference;});
        if(it==tracks.end()||!linked.contains(id))return;
        const bool next=!(solo?it->solo:it->mute);
        studio.checkpoint();
        for(auto& t:studio.project.tracks)if(linked.contains(t.id)&&!t.reference)
            (solo?t.solo:t.mute)=next;
        studio.mixerChanged();studio.arrangement.repaint();syncLinked();
    }
    void releaseGroup(){
        linked.clear();anchor=selectedId;syncLinked();
    }
    void linkAll(){
        if(!unlocked()||masterSelected)return;
        linked.clear();
        int first=-1;
        for(int i=0;i<(int)studio.project.tracks.size();++i){
            const auto& t=studio.project.tracks[(size_t)i];
            if(t.reference)continue;
            if(first<0)first=i;
            linked.insert(t.id);
        }
        if(linked.size()<2){releaseGroup();return;}
        if(!linked.contains(selectedId))studio.select(first,studio.project.tracks[(size_t)first].clips.empty()?-1:0);
        syncSelection();anchor=selectedId;syncLinked();
    }
    int chooseTrack(int index,ModifierKeys mods){
        const auto& tracks=studio.project.tracks;
        const auto& clicked=tracks[(size_t)index];
        const bool add=mods.isCommandDown();
        if(masterSelected||clicked.reference||(!mods.isShiftDown()&&!add)||!unlocked()){
            linked.clear();anchor=clicked.id;return index;
        }
        if(linked.empty() && studio.track()&&!studio.track()->reference)
            linked.insert(studio.track()->id);
        if(mods.isShiftDown()){
            int start=drumOut::locate(studio.project,anchor).track;
            if(!isPositiveAndBelow(start,(int)tracks.size()))start=studio.selectedTrack;
            if(!isPositiveAndBelow(start,(int)tracks.size()))start=index;
            if(!add)linked.clear();
            for(int k=jmin(start,index);k<=jmax(start,index);++k)
                if(!tracks[(size_t)k].reference)linked.insert(tracks[(size_t)k].id);
        }else if(linked.contains(clicked.id)){
            linked.erase(clicked.id);
            if(!linked.empty()){
                if(linked.contains(selectedId))index=studio.selectedTrack;
                else for(int i=0;i<(int)tracks.size();++i)
                    if(linked.contains(tracks[(size_t)i].id)){index=i;break;}
            }
            anchor=tracks[(size_t)index].id;
        }else{
            linked.insert(clicked.id);anchor=clicked.id;
        }
        if(linked.size()<2)linked.clear();
        return index;
    }
    void syncLinked(){
        updateComparison();
        for(auto& strip:strips)
            if(stripView.getViewArea().intersects(strip->getBounds()))strip->sync();
        master.sync();
    }
    void message(const String& value){
        mixStatus.setText(value,dontSendNotification);mixStatus.setTooltip(value);
        studio.showStatus(value);
    }
    void showComparison(bool show){
        toolsOpen=show;compare.setToggleState(show,dontSendNotification);
        resized();updateComparison();repaint();
    }
    void capture(int slot){
        if(!unlocked())return;
        snapshots[slot]=mix18::Snapshot::read(studio.project);
        updateComparison();
        message(String(slot?"B":"A")+ko("에 저장됨"));
    }
    void recall(int slot){
        if(!unlocked()||!snapshots[slot])return;
        const auto& image=*snapshots[slot];
        const auto difference=image.compare(studio.project);
        if(!difference.found&&!image.channels.empty()){
            message(ko("일치하는 트랙 없음"));return;
        }
        if(!difference.edits){message(ko("현재 믹스와 같음"));return;}
        studio.checkpoint();
        image.put(studio.project);
        studio.mixerChanged();studio.arrangement.repaint();syncSelection();syncLinked();
        message(String(slot?"B":"A")+ko(" 적용 · ")+String(difference.found)+ko("트랙"));
    }
    void duplicateFx(){
        if(auto* t=inspectedTrack();t&&unlocked()){
            copiedFx=mix18::StripFx::read(*t);
            copiedFrom=displayText(t->name);updateComparison();
            message(ko("FX 복사 · ")+copiedFrom);
        }
    }
    void applyFx(){
        auto* target=inspectedTrack();
        if(!copiedFx||!target||!unlocked())return;
        int count=0;
        drumOut::each(studio.project.tracks,[&](Track& t){
            if(t.id!=target->id && (!linked.contains(t.id)||t.reference))return;
            if(mix18::StripFx::read(t)==*copiedFx)return;
            if(!count)studio.checkpoint();
            copiedFx->put(t);
            ++count;
        });
        if(count){studio.mixerChanged();syncInspector();message(String(count)+ko("트랙에 적용됨"));}
        else message(ko("같은 FX 설정"));
    }
    void setupComparison(){
        auto add=[this](TextButton& b,const char* id,const char* hint,std::function<void()> act){
            addChildComponent(b);b.setComponentID(id);b.setWantsKeyboardFocus(false);
            b.setTooltip(ko(hint));b.onClick=std::move(act);
        };
        add(compare,"mixCompare","믹스 A/B와 채널 FX 복사\n트랙 이름을 Cmd/Ctrl 또는 Shift와 함께 클릭해 여러 채널을 조절하세요.",
            [this]{showComparison(!toolsOpen);});
        compare.setVisible(true);
        add(saveA,"mixSaveA","현재 수동 믹스를 A에 담기\n기존 A를 교체하며 비교용 기록은 창을 닫으면 사라집니다.",[this]{capture(0);});
        add(saveB,"mixSaveB","현재 수동 믹스를 B에 담기\n기존 B를 교체하며 비교용 기록은 창을 닫으면 사라집니다.",[this]{capture(1);});
        add(loadA,"mixRecallA","A 적용   A\nLevel · Pan · M/S · Send · 내장 FX · Master EQ · Bus\n외부 Insert · Automation · 라우팅 제외",[this]{recall(0);});
        add(loadB,"mixRecallB","B 적용   B\nLevel · Pan · M/S · Send · 내장 FX · Master EQ · Bus\n외부 Insert · Automation · 라우팅 제외",[this]{recall(1);});
        add(ungroup,"mixUngroup","채널 묶기 해제    Esc",[this]{releaseGroup();});
        add(copyStrip,"mixStripCopy","선택 트랙의 EQ · Comp · Delay · Sound FX 복사\n외부 Insert, 음량과 라우팅은 유지됩니다.",[this]{duplicateFx();});
        add(pasteStrip,"mixStripPaste","복사한 내장 FX를 선택한 트랙에 적용\n여러 트랙을 묶으면 함께 적용됩니다.",[this]{applyFx();});
        addChildComponent(mixStatus);mixStatus.setFont(FontOptions(13));mixStatus.setColour(Label::textColourId,accent);
        mixStatus.setText(ko("창을 닫으면 비교 기록이 사라집니다."),dontSendNotification);
        mixStatus.setTooltip(ko("믹스 기록은 이 창에서만 유지됩니다.\n현재 적용한 믹스는 프로젝트에 저장됩니다."));
    }
    void layoutComparison(){
        auto bar=getLocalBounds().reduced(12,0).withY(53).withHeight(28);
        const bool small=getWidth()<870;
        auto place=[&](TextButton& b,int width,int gap=5){
            b.setVisible(toolsOpen);
            b.setBounds(bar.removeFromLeft(width));
            bar.removeFromLeft(gap);
        };
        place(saveA,small?58:70);place(loadA,small?58:70,10);
        place(saveB,small?58:70);place(loadB,small?58:70,10);
        place(copyStrip,small?69:82);place(pasteStrip,small?91:108,10);
        place(ungroup,small?75:100);
        mixStatus.setVisible(toolsOpen);mixStatus.setBounds(bar);
    }
    void updateComparison(){
        const bool grouped=linked.size()>1;
        compare.setButtonText(!toolsOpen&&grouped?String("A/B  ")+String((int)linked.size())+ko("개"):ko("믹스 A/B"));
        if(!toolsOpen)return;
        const bool safe=unlocked();
        saveA.setEnabled(safe);saveB.setEnabled(safe);
        loadA.setEnabled(safe&&snapshots[0].has_value());loadB.setEnabled(safe&&snapshots[1].has_value());
        copyStrip.setEnabled(safe&&inspectedTrack());
        pasteStrip.setEnabled(safe&&copiedFx.has_value()&&inspectedTrack());
        ungroup.setEnabled(grouped);
        ungroup.setButtonText(grouped?String((int)linked.size())+ko("개 해제"):ko("묶기 해제"));
    }
    Track* inspectedTrack() const {
        if (masterSelected) return nullptr;
        if (auto* t = studio.mixerTrack(); t && t->id == selectedId) return t;
        return nullptr;
    }
    bool busSelected() const {return !masterSelected&&studio.mixerBus()>=0;}
    bool channelSelected() const {return !masterSelected&&!busSelected()&&studio.mixerTrack()!=studio.track();}
    // Which controls the inspector needs.
    int stripKind() const {return masterSelected?0:busSelected()?3:channelSelected()?2:1;}
    // For captureStates: the selected strip, or everything where it is a bus.
    int captureRow() const {return masterSelected?-1:busSelected()?-2:studio.selectedTrack;}
    int slotAt(int y) const {
        const auto* rack=inspectedRack();
        return jlimit(0,jmax(0,rack?(int)rack->size()-1:0),(y-slotTop)/35);
    }
    bool reveal(const String& id){
        if(id.isEmpty()){master.select();return true;}
        if(const int k=busOut::index(id);k>=0){
            if(k>=studio.project.busCount)return false;
            busMask|=BusRouting::Mask(1)<<k;studio.mixerChannel=id;
        }else if(const auto at=drumOut::locate(studio.project,id);at.channel>=0)
            folded.erase(studio.project.tracks[(size_t)at.track].id);
        // Never use a cached strip index after an insert or a reorder.
        syncStrips();
        const int i=ids.indexOf(id);
        if(!isPositiveAndBelow(i,(int)strips.size()))return false;
        strips[(size_t)i]->select();
        revealStrip(i);
        return true;
    }
    String pathTag(const String& id) const {
        const auto it=pathTags.find(id);
        return it==pathTags.end()?String{}:it->second;
    }
    bool refused(const String& loop,Component& at){
        if(loop.isEmpty())return false;
        studio.showStatus(busEdit::refusal(loop));
        showNotice12(at,busEdit::refusal(loop));
        return true;
    }
    void chooseBusOutput(size_t bus,int to){
        auto& p=studio.project;
        if(studio.busy()||to<0||to>p.busCount||(int)bus>=p.busCount||to==p.busOutput[bus]||to==(int)bus+1)return;
        if(refused(busEdit::loopAfter(p,[&](Project& q){q.busOutput[bus]=to;}),busSelected()?static_cast<Component&>(output):buses[bus].route)){syncInspector();return;}
        studio.checkpoint();
        p.busOutput[bus]=to;studio.mixerChanged();syncInspector();
    }
    // A new bus with an effect, fed by the selected strips. Their sends start at zero.
    void chooseReturn(){
        if(!unlocked()||!inspectedTrack())return;
        PopupMenu m;
        m.addItem(2,"Reverb");m.addItem(3,"Delay 1/4");m.addSeparator();m.addItem(1,ko("빈 리턴"));
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(&makeReturn),
            [safe=SafePointer<MixingConsole>(this),id=selectedId](int choice){
                if(!safe||!choice||!safe->targetMatches(id)||!safe->unlocked())return;
                auto& s=safe->studio;
                std::set<String> chosen=safe->linked;
                chosen.insert(id);
                if(s.project.busCount>=limits21::buses&&[&]{auto copy=s.project;return busEdit::spare(copy)<0;}()){
                    s.showStatus(ko("Bus는 16개까지"));return;
                }
                s.checkpoint();
                std::vector<Track*> sources;
                busEdit::eachSource(s.project,[&](Track& t,const String&){if(chosen.contains(t.id))sources.push_back(&t);});
                const int bus=busEdit::makeReturn(s.project,sources,choice-1,choice==2?"Reverb Return":choice==3?"Delay Return":"Return");
                if(bus<0)return;
                s.mixerChanged();
                safe->syncStrips();safe->layoutDetails();safe->syncInspector();
                safe->message(busOut::name(s.project,bus)+ko(" 추가됨 · Send 0%"));
            });
    }
    void removeBus(){
        const int bus=studio.mixerBus();
        if(!busSelected()||!unlocked())return;
        if(studio.project.busCount<2){studio.showStatus(ko("마지막 Bus는 삭제할 수 없음"));return;}
        const auto effects=busEdit::impact(studio.project,bus);
        AlertWindow::showAsync(MessageBoxOptions().withIconType(MessageBoxIconType::QuestionIcon)
            .withTitle(ko("Bus 삭제 · ")+busOut::name(studio.project,bus)).withMessage(effects.text())
            .withButton(ko("삭제")).withButton(ko("취소")).withAssociatedComponent(this),
            [safe=SafePointer<MixingConsole>(this),id=selectedId,bus,rev=studio.revision()](int choice){
                if(!safe||choice!=1||!safe->targetMatches(id)||safe->studio.revision()!=rev||!safe->unlocked())return;
                auto& s=safe->studio;
                s.finishAutomation();
                s.audio.captureStates(s.project);
                s.checkpoint();
                if(!busEdit::remove(s.project,bus))return;
                s.mixerChannel.clear();
                s.changed(true);
                safe->syncStrips();safe->syncSelection();
            });
    }
    int engineRow() const {return masterSelected?-1:studio.mixerRow();}

    void foldKit(const String& id){
        if(!folded.erase(id)){
            folded.insert(id);
            // A hidden strip must not stay the target of the inspector and the keys.
            if(channelSelected()&&studio.track()->id==id)studio.mixerChannel.clear();
        }
        syncStrips();syncSelection();syncLinked();
    }
    void renameChannel(){
        auto* t=inspectedTrack();
        if(!t||(!channelSelected()&&!busSelected())||!unlocked())return;
        studio.inputValue(ko("채널 이름 변경"),{},t->name,[safe=SafePointer<MixingConsole>(this),id=t->id](String text){
            if(!safe||!safe->targetMatches(id))return;
            // Without a name a bus goes by its letter again.
            if(text.isEmpty()&&safe->busSelected())text=busOut::letter(safe->studio.mixerBus());
            if(text.isEmpty())return;
            auto* target=safe->inspectedTrack();
            text=text.substring(0,96);
            if(target->name==text)return;
            safe->studio.checkpoint();target->name=text;
            safe->studio.changed();safe->syncInspector();
        });
    }
    void removeChannel(){
        if(!channelSelected()||!unlocked())return;
        const auto& kit=*studio.track();
        const auto id=studio.mixerTrack()->id;
        StringArray pads;
        for(int key:drumOut::padsOf(kit,id)){
            const auto& pad=kit.drumPads.at(key);
            pads.add(pitchName(key)+" "+(pad.name.isNotEmpty()?pad.name:File(pad.file).getFileNameWithoutExtension()));
        }
        const auto keys=drumOut::listeners(studio.project,id);
        String text=ko("합산으로 복귀할 패드 · ")+(pads.isEmpty()?ko("없음"):pads.joinIntoString(", "))+
            ko("\n해제할 Sidechain · ")+(keys.isEmpty()?ko("없음"):keys.joinIntoString(", "));
        AlertWindow::showAsync(MessageBoxOptions().withIconType(MessageBoxIconType::QuestionIcon)
            .withTitle(ko("채널 삭제 · ")+studio.mixerTrack()->name).withMessage(text)
            .withButton(ko("삭제")).withButton(ko("취소")).withAssociatedComponent(this),
            [safe=SafePointer<MixingConsole>(this),id,rev=studio.revision()](int choice){
                if(!safe||choice!=1||!safe->targetMatches(id)||safe->studio.revision()!=rev||!safe->unlocked())return;
                auto& s=safe->studio;
                s.audio.captureStates(s.project,s.selectedTrack);
                s.checkpoint();
                drumOut::remove(s.project,*s.track(),drumOut::find(*s.track(),id));
                s.mixerChannel.clear();
                s.changed(true);
                safe->syncStrips();safe->syncSelection();
            });
    }

    std::vector<EffectSlot>* inspectedRack() const {
        if (masterSelected) return &studio.project.master.inserts;
        if (auto* t = inspectedTrack()) return &t->inserts;
        return nullptr;
    }

    static void setupSlider(MixerSlider& slider, double lo, double hi, double step, double resetValue) {
        slider.setRange(lo, hi, step);
        slider.setSliderStyle(Slider::LinearHorizontal);
        slider.setTextBoxStyle(Slider::TextBoxRight, false, 82, 24);
        slider.setDoubleClickReturnValue(true, resetValue);
    }

    static void setupBusControls(MixerSlider& level, MixerSlider& pan) {
        setupSlider(level, 0, 2, .01, 1);
        percentage(level);
        setupSlider(pan, -1, 1, .01, 0);
        panText(pan);
    }

    static void setupBusFx(ComboBox& box) {
        box.setScrollWheelEnabled(false);
        box.addItemList({"Off", "Reverb", "Delay 1/4", "Compressor"}, 1);
        box.setTooltip(ko("Bus 전체에 적용됩니다.\nReverb와 Delay는 효과음만 출력합니다 (100% Wet).\n원음을 남기려면 Send로 보내고 Bus Level로 효과음의 크기를 조절하세요."));
    }

    void chooseBusFx(size_t index, int kind) {
        if (studio.busy() || index >= buses.size() || !isPositiveAndBelow(kind, 4)) return;
        auto& fx = studio.project.busFx[index];
        if (fx == kind) return;
        studio.checkpoint();
        fx = kind;
        studio.mixerChanged();
        syncInspector();
    }

    void setupBuses() {
        for (size_t i = 0; i < buses.size(); ++i) {
            auto& bus = buses[i];
            const auto name = busName((int)i + 1);
            setupBusControls(bus.level, bus.balance);
            setupBusFx(bus.fx);
            bus.route.setTitle(name+" Output");
            bus.route.setScrollWheelEnabled(false);

            bus.route.setTooltip(ko("다른 Bus에 연결해 그룹 전체를 한 번 더 믹싱합니다. 순환 경로는 선택할 수 없습니다."));
            bus.route.onChange=[this,i] {
                int dest=buses[i].route.getSelectedId()-1;
                auto& links=studio.project.busOutput;
                if(!masterSelected||studio.busy()||dest>studio.project.busCount||i>=(size_t)studio.project.busCount||dest==links[i])return;
                chooseBusOutput(i,dest);
            };
            bus.fx.setTitle(name + " FX");
            bus.fx.onChange = [this, i] {
                if (masterSelected) chooseBusFx(i, buses[i].fx.getSelectedId() - 1);
            };
            bus.level.bind(studio, [this, i](double v) {
                studio.project.busLevels[i] = (float)v;
                studio.mixerChanged();
            });
            bus.balance.bind(studio, [this, i](double v) {
                studio.project.busPan[i] = (float)v;
                studio.mixerChanged();
            });
            bus.level.setTooltip(name + ko(" · 더블클릭하면 100%로 돌아갑니다."));
            bus.balance.setTooltip(name + ko(" · 좌우 균형\n더블클릭하면 중앙으로 돌아갑니다."));
            bus.meter.setTitle(name + " Peak dBFS");
            bus.mute.setTitle(name + " Mute");
            bus.solo.setTitle(name + " Solo");
            bus.mute.setTooltip(name + ko(" 음소거"));
            bus.solo.setTooltip(name + ko("만 듣기\n여러 Bus를 함께 선택할 수 있습니다.\n트랙 Solo가 켜져 있으면 그 트랙만 입력됩니다."));
            styleMute(bus.mute);
            styleSolo(bus.solo);
            bus.mute.onClick = [this, i] { toggleBus(i, false); };
            bus.solo.onClick = [this, i] { toggleBus(i, true); };
            setupSlider(bus.send, 0, 1, .01, 0);
            percentage(bus.send);
            bus.send.setTextBoxStyle(Slider::TextBoxRight, false, 58, 24);
            bus.send.automate(studio,busSendTarget((int)i));
            bus.send.allow=[this,i](double v){
                auto* t=inspectedTrack();
                if(v<=0||!t||!busSelected()||t->busSends[i]>0)return true;
                if(studio.mixerBus()==(int)i)return false;
                return !refused(busEdit::loopAfter(studio.project,[&](Project& p){p.master.channels[(size_t)studio.mixerBus()].busSends[i]=1;}),buses[i].send);
            };
            bus.send.bind(studio, [this, i](double v) {
                if (auto* t = inspectedTrack(); t && !t->reference && t->bus != (int)i + 1) {
                    t->busSends[i] = (float)v;
                    studio.mixerChanged();
                }
            });
            styleMute(bus.sendMute);
            bus.sendMute.setTitle(name+" Send Mute");
            bus.sendMute.setTooltip(ko("이 Send 음소거"));
            bus.sendMute.onClick=[this,i]{
                if(auto* t=inspectedTrack();t&&!t->reference&&!studio.busy()&&t->bus!=(int)i+1){
                    studio.checkpoint();t->sendMute[i]=!t->sendMute[i];studio.mixerChanged();syncInspector();
                }
            };
            for (auto* button : {&bus.mute, &bus.solo, &bus.tap, &bus.sendMute})
                button->setWantsKeyboardFocus(false);
            bus.tap.setTitle(name + " Send Pre/Post");
            bus.tap.setTooltip(ko("Pre는 트랙 Level 조절 전, Post는 조절 후의 신호를 보냅니다."));
            bus.tap.onClick = [this, i] {
                if (auto* t = inspectedTrack(); t && !t->reference && !studio.busy() && t->bus != (int)i + 1) {
                    studio.checkpoint();
                    t->sendPre[i] = !t->sendPre[i];
                    studio.mixerChanged();
                    syncInspector();
                }
            };
        }
    }

    void toggleBus(size_t i, bool solo) {
        if (studio.busy() || !masterSelected) return;
        studio.checkpoint();
        auto& flag = (solo ? studio.project.busSolo : studio.project.busMute)[i];
        flag = !flag;
        studio.mixerChanged();
        syncInspector();
    }

    void rebuildBusMenus(){
        visibleBusCount=jlimit(1,limits21::buses,studio.project.busCount);
        auto fill=[&](ComboBox& menu){
            menu.hidePopup();menu.clear(dontSendNotification);
            for(int i=0;i<=visibleBusCount;++i)menu.addItem(busOut::destination(studio.project,i),i+1);
        };
        shownBuses=busOut::allTitles(studio.project);
        fill(output);
        output.addSeparator();output.addItem("Sends only",BusRouting::sendsOnly+1);
        for(int i=0;i<visibleBusCount;++i)fill(buses[(size_t)i].route);
    }

    int portKind(const Track* t)const{
        if(!t||t->reference||channelSelected()||busSelected())return 0;
        return t->instrument=="vst3"?1:t->instrument=="audio"?2:0;
    }
    void refreshPorts(const Track& t){
        if(multiKind==0)return;
        if(multiOwner==t.id&&multiRevision==studio.revision())return;
        multiOwner=t.id;multiRevision=studio.revision();
        multiOut.hidePopup();multiOut.clear(dontSendNotification);ports.clear();
        auto include=[&](const String& id,int pair,const String& label){
            ports.push_back({id,pair});multiOut.addItem(label,(int)ports.size());
        };
        int selected=0;
        if(multiKind==2){
            include({},0,ko("연결 안 함"));
            selected=t.outputPair?0:1;
        }
        const auto& tracks=studio.project.tracks;
        for(int i=0;i<(int)tracks.size();++i){
            const auto& item=tracks[(size_t)i];
            if(item.reference||item.instrument!="vst3"||item.frozenFile.isNotEmpty()||(multiKind==1&&item.id!=t.id))continue;
            const int pairs=studio.audio.outputPairs22(i);
            for(int pair=1;pair<pairs;++pair){
                const auto name=String(2*pair+1)+" / "+String(2*pair+2);
                if(multiKind==1){
                    const auto used=std::find_if(tracks.begin(),tracks.end(),[&](const auto& r){
                        return r.outputSourceId==t.id&&pair==r.outputPair;
                    });
                    include(t.id,pair,used==tracks.end()?"+   "+name:name+"    "+displayText(used->name));
                }else{
                    include(item.id,pair,String(i+1)+"  "+displayText(item.name)+ko("   ·   ")+name);
                    if(t.outputSourceId==item.id&&pair==t.outputPair)selected=(int)ports.size();
                }
            }
        }
        multiOut.setSelectedId(selected,dontSendNotification);
        multiOut.setTextWhenNothingSelected(multiKind==2?ko("입력 확인 필요"):
            ports.empty()?ko("추가 출력 없음"):ko("출력 트랙 추가…"));
        multiOut.setEnabled(unlocked()&&t.frozenFile.isEmpty()&&
            (multiKind==1?!ports.empty():ports.size()>1||t.outputPair>0));
        multiOut.setTooltip(multiKind==1?ko("악기의 추가 스테레오 출력을 별도 트랙으로 만듭니다. 연결된 출력은 해당 트랙으로 이동합니다."):
            ko("VST3의 추가 스테레오 출력을 이 트랙의 오디오와 합칩니다."));
    }
    void editPort(){
        auto* t=inspectedTrack();
        const int index=multiOut.getSelectedId()-1;
        if(!unlocked()||!t||t->id!=multiOwner||multiRevision!=studio.revision()||t->frozenFile.isNotEmpty()||
           !isPositiveAndBelow(index,(int)ports.size())){multiRevision=~uint64_t(0);return;}
        auto& p=studio.project;
        auto item=ports[(size_t)index];
        if(multiKind==1){
            if(!item.pair)return;
            multiOut.setSelectedId(0,dontSendNotification);
            auto other=std::find_if(p.tracks.begin(),p.tracks.end(),[&](auto& dest){
                return dest.outputSourceId==item.id&&dest.outputPair==item.pair;
            });
            if(other!=p.tracks.end()){
                studio.select((int)(other-p.tracks.begin()),-1);syncSelection();return;
            }
            if(p.tracks.size()>=limits21::tracks){studio.showStatus(ko("트랙 수 한도에 도달했습니다."));return;}
            Track dest;
            dest.name=t->name.substring(0,80)+"   "+String(item.pair*2+1)+"/"+String(item.pair*2+2);
            dest.instrument="audio";dest.outputSourceId=t->id;dest.outputPair=item.pair;
            dest.colour=t->colour;dest.gain=1;dest.space=0;
            studio.finishAutomation();
            studio.checkpoint();studio.arrangement.clearSelection();
            p.tracks.push_back(std::move(dest));
            studio.select((int)p.tracks.size()-1,-1);studio.changed(true);
            syncStrips();syncSelection();
        }else if(multiKind==2&&(item.id!=t->outputSourceId||item.pair!=t->outputPair)){
            studio.checkpoint();t->outputSourceId=item.id;t->outputPair=item.pair;
            studio.changed(true);syncInspector();
        }
    }

    void setupKeys() {
        extraKeys.setComponentID("sidechainExtra");extraKeys.setScrollWheelEnabled(false);
        extraKeys.setTooltip(ko("다른 입력을 선택해 추가하거나 제외합니다. 최대 8개 입력을 합산합니다."));
        extraKeys.onChange=[this]{
            const int i=extraKeys.getSelectedId()-1;
            auto* t=inspectedTrack();
            extraKeys.setSelectedId(0,dontSendNotification);
            if(!t||studio.busy()||t->id!=keyOwner||keyRevision!=studio.revision()||
               !isPositiveAndBelow(i,keyIds.size())||i==0||t->sidechainId.isEmpty()||keyIds[i]==t->sidechainId)return;
            auto& more=t->sidechainExtra;
            auto found=std::find(more.begin(),more.end(),keyIds[i]);
            if(found==more.end()&&more.size()>=7)return;
            if(found==more.end()&&busSelected()&&refused(busEdit::loopAfter(studio.project,[&](Project& p){
                p.master.channels[(size_t)studio.mixerBus()].sidechainExtra.push_back(keyIds[i]);}),extraKeys))return;
            // The test above put copies in place of the strips.
            t=inspectedTrack();
            studio.checkpoint();
            auto& list=t->sidechainExtra;
            if(const auto old=std::find(list.begin(),list.end(),keyIds[i]);old!=list.end())list.erase(old);else list.push_back(keyIds[i]);
            studio.mixerChanged();syncInspector();
        };
        sidechain.setTitle("Sidechain");
        sidechain.setTooltip(ko("Comp 또는 Insert로 보낼 신호를 고릅니다.\n외부 입력 없이 사용하려면 해제하세요."));
        sidechain.onChange = [this] {
            const auto index = sidechain.getSelectedId() - 1;
            if (keyOwner == selectedId && isPositiveAndBelow(index, keyIds.size()))
                chooseKey(keyIds[index]);
        };
        clearKey.setTooltip(ko("Sidechain을 해제하고 Comp는 현재 설정으로 자체 입력을 사용합니다.\n외부 입력이 켜진 Insert에는 무음이 전달됩니다."));
        clearKey.onClick = [this] { chooseKey({}); };
        compLink.setWantsKeyboardFocus(false);
        compLink.setTooltip(ko("켜면 이 트랙의 Comp가 선택한 Sidechain에 반응합니다.\n끄면 자체 입력을 사용하고 Insert의 연결은 그대로 둡니다."));
        compLink.onClick = [this] {
            if (auto* t = inspectedTrack(); t && !studio.busy() && t->sidechainId.isNotEmpty()) {
                studio.checkpoint();
                t->sidechainComp = !t->sidechainComp;
                setInitialThreshold(*t);
                studio.mixerChanged();
                syncInspector();
            }
        };
        setupSlider(keyTrim, -36., 24., .1, 0.);
        keyTrim.setTextBoxStyle(Slider::TextBoxRight, false, 72, 24);
        keyTrim.setTextValueSuffix(" dB");
        keyTrim.setTitle("Sidechain Key trim");
        keyTrim.setTooltip(ko("Sidechain에 보낼 신호의 세기입니다.\n원래 트랙의 음량은 유지됩니다."));
        keyTrim.automate(studio,automation::keyTrim);
        keyTrim.bind(studio, [this](double value) {
            if (auto* t = inspectedTrack(); t && !t->reference) {
                t->sidechainDb = (float)value;
                studio.mixerChanged();
            }
        });
        keyTap.setTitle("Sidechain Pre/Post");
        keyTap.setTooltip(ko("두 모드 모두 FX 전의 신호를 사용합니다.\nPost는 입력 트랙의 Level을 반영합니다.\n드럼 개별 채널은 FX를 거친 신호를 사용합니다."));
        keyTap.onClick = [this] {
            if (auto* t = inspectedTrack(); t && t->sidechainId.isNotEmpty() && !studio.busy()) {
                studio.checkpoint();
                t->sidechainPost = !t->sidechainPost;
                studio.mixerChanged();
                syncInspector();
            }
        };
    }

    static void setInitialThreshold(Track& t) {
        if (t.sidechainComp && t.compressorThreshold == 0.f)
            t.compressorThreshold = -24.f;
    }

    void chooseKey(const String& id) {
        auto* t = inspectedTrack();
        if (!t || studio.busy() || t->reference || t->sidechainId == id) return;
        if(channelSelected())return;
        if(busSelected()&&id.isNotEmpty()){
            const int bus=studio.mixerBus();
            if(!busOut::keySource(studio.project,bus,id))return;
            if(refused(busEdit::loopAfter(studio.project,[&](Project& p){p.master.channels[(size_t)bus].sidechainId=id;}),sidechain)){syncInspector();return;}
            t=inspectedTrack();
        }else if(id.isNotEmpty()){
            const auto at=drumOut::locate(studio.project,id);
            if(at.track<0||id==t->id||studio.project.tracks[(size_t)at.track].reference)return;
        }
        studio.checkpoint();
        // Assigning from Insert keeps the internal compressor on its own input.
        // Swapping keys leaves deliberate compressor settings untouched.
        if (id.isNotEmpty() && t->sidechainId.isEmpty()) {
            t->sidechainComp = page == Page::compression;
            setInitialThreshold(*t);
        }
        if(id.isEmpty())t->sidechainExtra.clear();
        else std::erase(t->sidechainExtra,id);
        t->sidechainId = id;
        studio.mixerChanged();
        syncInspector();
    }

    // Keep identity stable across renames, reorders and duplicate track names.
    void refreshKeyMenu(const Track& t) {
        if (keyOwner == t.id && keyRevision == studio.revision()) return;
        keyRevision = studio.revision();
        StringArray keys{String{}};
        StringArray names{ko("연결 안 함")};
        int index = 0;
        for (const auto& key : studio.project.tracks) {
            ++index;
            if (t.reference || key.reference) continue;
            const auto name=String(index).paddedLeft('0', 2) + "  " + displayText(key.name);
            if (key.id != t.id) {keys.add(key.id);names.add(name);}
            for (const auto& c : key.channels) {keys.add(c.id);names.add(name+" / "+displayText(c.name));}
        }
        if(busSelected())for(int k=0;k<studio.project.busCount;++k)if(k!=studio.mixerBus()){
            keys.add(busOut::id(k));
            names.add(busOut::letter(k)+(busOut::named(studio.project,k)?"  "+displayText(busOut::name(studio.project,k)):String()));
        }
        extraKeys.hidePopup();extraKeys.clear(dontSendNotification);
        StringArray summary;
        for(int i=1;i<keys.size();++i){
            if(keys[i]==t.sidechainId)continue;
            const bool connected=std::find(t.sidechainExtra.begin(),t.sidechainExtra.end(),keys[i])!=t.sidechainExtra.end();
            extraKeys.addItem(String(connected?"-   ":"+   ")+names[i],i+1);
            extraKeys.setItemEnabled(i+1,connected||t.sidechainExtra.size()<7);
            if(connected)summary.add(names[i]);
        }
        extraKeys.setTextWhenNothingSelected(summary.isEmpty()?ko("입력 더하기…"):
            "+"+String(summary.size())+"   "+summary.joinIntoString(",  "));
        extraKeys.setTooltip(summary.isEmpty()?ko("기본 입력 외에 다른 트랙도 합산합니다. 최대 8개를 연결합니다."):
            ko("추가 입력 · 다시 선택하면 해제됩니다.\n")+summary.joinIntoString("\n"));
        if (keyOwner != t.id || keys != keyIds || names != keyNames) {
            sidechain.hidePopup();
            keyOwner = t.id;
            keyNames = names;
            keyIds = keys;
            sidechain.clear(dontSendNotification);
            sidechain.addItemList(keyNames, 1);
        }
    }

    static void tapState(TextButton& tap, bool pre) {
        tap.setButtonText(pre ? "Pre" : "Post");
        tap.setToggleState(pre, dontSendNotification);
    }

    void configure(MixerSlider& slider, const Dial& spec) {
        setupSlider(slider, spec.min, spec.max, spec.step, spec.reset);
        if (spec.mid > 0) slider.setSkewFactorFromMidPoint(spec.mid);
        if (spec.field == &Track::highPassHz || spec.field == &Track::delayHighCutHz || spec.field == &Track::compressorThreshold) {
            const auto suffix = String(spec.suffix);
            slider.textFromValueFunction = [suffix](double v) {
                return v == 0 ? String("Off") : String(v, suffix == " Hz" ? 0 : 1) + suffix;
            };
            slider.updateText();
        } else if (spec.suffix[0]) {
            slider.setTextValueSuffix(spec.suffix);
        } else {
            percentage(slider);
        }
        int lane=spec.field==&Track::highPassHz?automation::highPass:
                 spec.field==&Track::space?automation::reverb:spec.field==&Track::delayMix?automation::delayMix:
                 spec.field==&Track::compressorThreshold?automation::threshold:spec.field==&Track::makeupDb?automation::makeup:-1;
        slider.automate(studio,lane);
        slider.bind(studio, [this, field = spec.field](double value) {
            if (auto* t = inspectedTrack()) {
                t->*field = (float)value;
                studio.mixerChanged();
            }
        });
    }

    void showInspector(bool open) {
        if(inspectorOpen==open)return;
        inspectorOpen=open;
        inspect.setToggleState(open,dontSendNotification);
        resized();
        if(!masterSelected)revealStrip(ids.indexOf(selectedId));
        syncInspector();
        repaint();
    }

    void showPage(Page next,bool focusSends=false) {
        page=next;
        if(!inspectorOpen)showInspector(true);
        else {layoutDetails();syncInspector();}
        detailView.setViewPosition(0,focusSends?sendTop:0);
    }

    // A menu action should not unexpectedly retarget another channel when the
    // Playlist is edited while the popup is open.
    void channelMenu(Strip& strip) {
        const bool outputChannel=strip.master, isBus=strip.bus>=0;
        PopupMenu menu;
        menu.addSectionHeader(strip.name.getButtonText());
        menu.addItem(1,outputChannel?ko("출력 · Bus"):ko("EQ · FX"));
        menu.addItem(2,"Parametric EQ");
        if(!outputChannel)menu.addItem(3,"Comp");
        menu.addItem(4,"Insert");
        if(!outputChannel){
            menu.addItem(5,"Send");
            if(!strip.channel)menu.addItem(6,"Routing");
        }
        if(strip.channel){
            menu.addSeparator();
            menu.addItem(7,ko("이름 변경…"),unlocked());
            menu.addItem(8,ko("채널 삭제…"),unlocked());
        }else if(isBus){
            menu.addSeparator();
            menu.addItem(11,"Automation");
            menu.addItem(7,ko("이름 변경…"),unlocked());
            menu.addItem(12,ko("Bus 삭제…"),unlocked()&&studio.project.busCount>1);
        }else if(strip.children){
            menu.addSeparator();
            menu.addItem(9,folded.contains(strip.id)?ko("개별 채널 펼치기"):ko("개별 채널 접기"));
        }
        menu.addItem(10,ko("신호 경로 보기"));
        menu.addSeparator();
        if(!outputChannel)menu.addItem(14,ko("리턴 만들기…"),unlocked());
        menu.addItem(13,ko("사용하지 않는 Bus 표시"),true,allBuses);
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&strip.name),
            [self=SafePointer<MixingConsole>(this),id=strip.id,outputChannel](int action){
                if(!self || !action || self->studio.busy())return;
                if(action==13){self->allBuses=!self->allBuses;self->syncStrips();return;}
                self->syncStrips();
                if(outputChannel)self->master.select();
                else {
                    const int index=self->ids.indexOf(id);
                    if(index<0)return;
                    self->strips[(size_t)index]->select();
                    if(!self->targetMatches(id))return;
                }
                switch(action){
                    case 1:self->showPage(Page::tone);break;
                    case 2:self->studio.openEq(outputChannel);break;
                    case 3:self->showPage(Page::compression);break;
                    case 4:self->showPage(Page::inserts);break;
                    case 5:case 6:self->showPage(Page::routing,action==5);break;
                    case 7:self->renameChannel();break;
                    case 8:self->removeChannel();break;
                    case 9:self->foldKit(id);break;
                    case 10:self->showPage(Page::path);break;
                    case 11:self->busLane.onClick();break;
                    case 12:self->removeBus();break;
                    case 14:self->showPage(Page::routing);self->chooseReturn();break;
                }
            });
    }

    void layoutDetails() {
        if (!inspectorOpen || detailView.getWidth() <= 0) return;
        labelIndex = 0;
        for (int i = 0; i < details.getNumChildComponents(); ++i)
            details.getChildComponent(i)->setVisible(false);
        const int width = detailView.getWidth() - 12;
        if(visibleBusCount!=studio.project.busCount||shownBuses!=busOut::allTitles(studio.project))rebuildBusMenus();
        multiKind=portKind(inspectedTrack());
        int y = 0;
        auto label = [&](String text, Rectangle<int> area, Colour c) {
            if (labelIndex == (int)labels.size()) {
                auto& l = labels.emplace_back(std::make_unique<Label>());
                l->setFont(FontOptions(14));
                details.addChildComponent(*l);
            }
            auto& l = *labels[(size_t)labelIndex++];
            l.setText(text, dontSendNotification);
            l.setColour(Label::textColourId, c);
            l.setBounds(area);
            l.setVisible(true);
        };
        auto section = [&](const String& title) {
            label(title, {0, y, width, 26}, accent);
            y += 27;
        };
        auto put = [&](Component& c, int x, int w, int h = 28) {
            details.addAndMakeVisible(c);
            c.setBounds(x, y, w, h);
        };
        auto row = [&](const String& title, Component& c) {
            label(title, {0, y, 99, 28}, ink);
            c.setTitle(title);
            put(c, 100, width - 100);
            y += 35;
        };

        auto sendRow = [&](const String& title, Component& slider, TextButton& off, TextButton& tap) {
            label(title, {0, y, 88, 28}, ink);
            slider.setTitle(title + " Send");
            put(slider, 88, width - 178);
            put(off, width - 86, 30);
            put(tap, width - 52, 52);
            y += 35;
        };
        toneTab.setButtonText(masterSelected ? ko("출력 · Bus") : ko("EQ · FX"));
        bypass.setVisible(!masterSelected);
        compressionTab.setVisible(!masterSelected);
        routingTab.setVisible(!masterSelected);
        toneTab.setToggleState(page == Page::tone, dontSendNotification);
        compressionTab.setToggleState(page == Page::compression, dontSendNotification);
        insertsTab.setToggleState(page == Page::inserts, dontSendNotification);
        routingTab.setToggleState(page == Page::routing, dontSendNotification);
        pathTab.setToggleState(page == Page::path, dontSendNotification);
        shownChannel=channelSelected();shownKind=stripKind();shownBus=studio.mixerBus();
        routingTab.setButtonText(shownChannel?"Send":"Routing");
        if (!masterSelected && !shownChannel && (page == Page::compression || page == Page::inserts)) {
            label("Sidechain", {0, y, width - 114, 28}, accent);
            put(compLink, width - 108, 108);
            y += 31;
            put(sidechain, 0, width - 58);
            put(clearKey, width - 52, 52);
            y += 35;
            row(ko("추가 입력"),extraKeys);
            label("Key trim", {0, y, 68, 28}, ink);
            put(keyTrim, 68, width - 126);
            put(keyTap, width - 52, 52);
            y += 31;
            put(keyStatus, 0, width);
            y += 31;
        }
        if (page == Page::inserts) {
            put(addFx, 0, (width - 6) / 2);
            put(scan, (width - 6) / 2 + 6, (width - 6) / 2);
            y += 42;
            const auto* rack=inspectedRack();
            shownSlots=jlimit(1,(int)slots.size(),rack?(int)rack->size():1);slotTop=y;
            for (int i=0;i<shownSlots;++i) {
                auto& slot=slots[(size_t)i];
                put(slot.enable, 0, 48);
                put(slot.editor, 54, width - 96);
                put(slot.options, width - 36, 36);
                y += 35;
            }
        } else if (page == Page::path) {
            layoutPath(y,width);
        } else if (masterSelected) {
            row("Pan law", panLaw);
            put(manageBuses,0,width);y+=35;
            for (size_t i = 0; i < (size_t)visibleBusCount; ++i) {
                auto& bus = buses[i];
                const auto name = busOut::destination(studio.project,(int)i + 1);
                label(name, {0, y, 65, 25}, accent);
                put(bus.meter, 66, width - 146, 25);
                put(bus.mute, width - 72, 34, 25);
                put(bus.solo, width - 34, 34, 25);
                y += 27;
                label("Output", {0, y, 64, 25}, ink);
                put(bus.route,64,width-64,25); y+=27;
                label("FX", {0, y, 64, 25}, ink);
                put(bus.fx, 64, width - 64, 25);
                y += 27;
                label("Level", {0, y, 64, 25}, ink);
                bus.level.setTitle(name + " Level");
                put(bus.level, 64, width - 64, 25);
                y += 26;
                label("Pan", {0, y, 64, 25}, ink);
                bus.balance.setTitle(name + " Pan");
                put(bus.balance, 64, width - 64, 25);
                y += 29;
            }
        } else if (page == Page::compression) {
            section("Compressor");
            row("GR", reduction);
            for (size_t i = 0; i < compSliders.size(); ++i) row(compressor[i].title, compSliders[i]);
        } else if (page == Page::routing) {
            label(ko("출력"), {0, y, width - 101, 28}, accent);
            put(openBuses, width - 94, 94);
            y += 35;
            if(!shownChannel){
                if(multiKind)row(multiKind==1?ko("추가 출력"):ko("악기 입력"),multiOut);
                row("Output", output);
                row("Bus FX", busEffect);
                if(!busSelected()){
                    row("Bus level", busLevel);
                    row("Bus pan", busBalance);
                }
            }
            sendTop=y;
            label("Send",{0,y,width-124,26},accent);
            put(makeReturn,width-118,118,26);
            y+=33;
            sendRow("Reverb", send, reverbMute, reverbTap);
            for (size_t i = 0; i < (size_t)visibleBusCount; ++i)
                if((int)i!=studio.mixerBus()||masterSelected)
                    sendRow(busOut::destination(studio.project,(int)i + 1), buses[i].send, buses[i].sendMute, buses[i].tap);
            put(sendStatus, 0, width);
            y += 28;
        } else {
            section("EQ");
            for (size_t i = 0; i < 4; ++i) row(tone[i].title, toneSliders[i]);
            section(ko("공간계 FX"));
            row(tone[4].title,toneSliders[4]);
            row(tone[5].title,toneSliders[5]);
            put(delayPreview,0,width,48);
            y+=54;
            row("Mode",delayMode);
            row("Sync",delaySync);
            row("Beats", delay);
            for (size_t i=6;i<toneSliders.size();++i) row(tone[i].title,toneSliders[i]);
        }
        details.setSize(width, y);
    }

    void revealStrip(int index) {
        if (!isPositiveAndBelow(index, (int)strips.size()))return;
        const auto bounds = strips[(size_t)index]->getBounds();
        const auto visible = stripView.getViewArea();
        if (bounds.getX() < visible.getX()) stripView.setViewPosition(bounds.getX(), 0);
        else if (bounds.getRight() > visible.getRight())
            stripView.setViewPosition(bounds.getRight() - visible.getWidth(), 0);
    }

    void syncSelection() {
        const auto current = studio.mixerTrack() ? studio.mixerTrack()->id : String{};
        if (current != selectedId) {
            if (!linked.contains(current)){linked.clear();anchor=current;}
            selectedId = current;
            if (masterSelected && current.isNotEmpty()) page = trackPage;
            masterSelected = current.isEmpty();
            revealStrip(ids.indexOf(current));
        }
        if (current.isEmpty()) masterSelected = true;
        if (masterSelected && page != Page::inserts && page != Page::path) page = Page::tone;
        syncPath();
        if (inspectorOpen && (bypass.isVisible() == masterSelected || busLane.isVisible() != busSelected())) {
            detailView.setViewPosition(0, 0);
            resized();
            repaint();
        }
        syncInspector();
    }

    void syncSource(const Track& t) {
        refreshKeyMenu(t);
        const int keyIndex = keyIds.indexOf(t.sidechainId);
        const bool assigned = keyIndex > 0;
        const auto at=drumOut::locate(studio.project,t.sidechainId);
        const auto* kit=at.track<0?nullptr:&studio.project.tracks[(size_t)at.track];
        const auto* source=!kit||at.channel<0?kit:&kit->channels[(size_t)at.channel];
        sidechain.setEnabled(!t.reference && keyIds.size() > 1);
        sidechain.setSelectedId(jmax(1, keyIndex + 1), dontSendNotification);
        extraKeys.setEnabled(assigned&&keyIds.size()>2);
        keyTrim.setEnabled(assigned);
        keyTap.setEnabled(assigned);
        compLink.setEnabled(assigned);
        clearKey.setEnabled(t.sidechainId.isNotEmpty());
        keyTrim.follow(atHead(t,automation::keyTrim));
        tapState(keyTap, !t.sidechainPost);
        compLink.setToggleState(assigned && t.sidechainComp, dontSendNotification);
        String status;
        const bool usesInsert = std::any_of(t.inserts.begin(), t.inserts.end(),
                                            [](const auto& slot) { return slot.sidechain; });
        const bool editingComp = page == Page::compression;
        if (t.reference) status = ko("레퍼런스는 Sidechain을 쓸 수 없습니다.");
        else if (t.fxBypass) status = ko("FX Bypass 켜짐");
        else if (usesInsert && !assigned) status = ko("Insert의 Sidechain 입력이 비어 있습니다.");
        else if (keyIds.size() == 1) status = ko("입력으로 쓸 트랙을 추가하세요.");
        else if (assigned&&!t.sidechainExtra.empty())status=ko("Sidechain 입력 ")+String((int)t.sidechainExtra.size()+1)+ko("개 합산");
        else if (assigned && source && (source->mute || kit->mute))
            status = ko("입력 트랙이 Mute 상태입니다.");
        else if (assigned && source && t.sidechainPost && source->gain == 0.f)
            status = ko("입력 트랙의 Level이 0입니다.");
        else if (!editingComp) {
            if (t.inserts.empty()) status = ko("먼저 외부 입력을 지원하는 FX를 추가하세요.");
            else if (!assigned) status = ko("입력 트랙을 고른 뒤 슬롯의 …을 여세요.");
            else if (!usesInsert) status = ko("슬롯의 …에서 Sidechain 입력을 켜세요.");
            else status = ko("플러그인에서도 외부 입력을 확인하세요.");
        } else if (t.compressorThreshold == 0.f && !assigned)
            status = ko("Comp 꺼짐 · 연결 시 Threshold −24 dB");
        else if (t.compressorThreshold == 0.f) status = ko("Comp 꺼짐 · Threshold를 낮추세요.");
        else if (t.compressorRatio <= 1.f) status = ko("Comp 꺼짐 · Ratio를 높이세요.");
        else if (assigned && t.sidechainComp) status = ko("Comp 입력 · Sidechain");
        else status = ko("Comp 입력 · 자체 신호");
        keyStatus.setText(status, dontSendNotification);
    }

    void syncRouting(const Track& t) {
        refreshPorts(t);
        const auto& p = studio.project;
        if(busSelected()){syncBusRouting(t);return;}
        const bool group = t.bus > 0 && !t.reference;
        output.setSelectedId(t.reference ? 1 : t.sendsOnly?BusRouting::sendsOnly+1:t.bus+1, dontSendNotification);
        output.setEnabled(!t.reference);
        busEffect.setEnabled(group);
        busEffect.setSelectedId(group ? p.busFx[(size_t)t.bus - 1] + 1 : 1, dontSendNotification);
        busLevel.setEnabled(group);
        busBalance.setEnabled(group);
        busLevel.follow(group ? p.busLevels[(size_t)t.bus - 1] : 1.f);
        busBalance.follow(group ? p.busPan[(size_t)t.bus - 1] : 0.f);
        send.setEnabled(!t.reference);
        reverbTap.setEnabled(!t.reference);
        send.follow(atHead(t,automation::send));
        tapState(reverbTap, t.reverbPre);
        for (size_t i = 0; i < buses.size(); ++i) {
            auto& bus = buses[i];
            const bool enabled = !t.reference && t.bus != (int)i + 1;
            bus.send.setEnabled(enabled);
            bus.tap.setEnabled(enabled);
            bus.send.follow(atHead(t,bus.send.automationId));
            tapState(bus.tap, t.sendPre[i]);
            bus.sendMute.setEnabled(enabled);
            bus.sendMute.setToggleState(t.sendMute[i],dontSendNotification);
        }
        reverbMute.setEnabled(!t.reference);
        reverbMute.setToggleState(t.reverbMute,dontSendNotification);
        const bool solo = std::any_of(p.busSolo.begin(), p.busSolo.end(), [](bool v) { return v; });
        String status;
        if (channelSelected()) status = displayText(studio.track()->name)+ko("로 합산");
        else if (t.reference) status = ko("레퍼런스는 Master로 바로 출력됩니다.");
        else if(t.sendsOnly)status=ko("원음 꺼짐 · Send로만 출력");
        else if (group && p.busMute[(size_t)t.bus - 1]) status = busOut::destination(p,t.bus) + ko(" 음소거 · Master에서 해제");
        else if (solo && (!group || !BusRouting(p).input[(size_t)t.bus - 1])) status = ko("Bus Solo 켜짐 · Master에서 해제");
        else if (group && (p.busFx[(size_t)t.bus - 1] == 1 || p.busFx[(size_t)t.bus - 1] == 2))
            status = busOut::destination(p,t.bus) + ko(" 출력 · 100% Wet (효과음만)");
        else if (group) status = busOut::destination(p,t.bus) + ko("로 출력 중 · 같은 Bus의 Send는 꺼짐");
        else status = ko("Bus의 Level과 Pan은 Master에서 조절");
        sendStatus.setText(status, dontSendNotification);
    }

    void syncBusRouting(const Track& t) {
        const auto& p=studio.project;
        const auto k=(size_t)studio.mixerBus();
        output.setEnabled(true);
        output.setSelectedId(p.busOutput[k]+1,dontSendNotification);
        busEffect.setEnabled(true);
        busEffect.setSelectedId(p.busFx[k]+1,dontSendNotification);
        send.setEnabled(true);reverbTap.setEnabled(true);reverbMute.setEnabled(true);
        send.follow(atHead(t,automation::send));
        tapState(reverbTap,t.reverbPre);
        reverbMute.setToggleState(t.reverbMute,dontSendNotification);
        for(size_t i=0;i<buses.size();++i){
            auto& bus=buses[i];
            const bool enabled=i!=k&&p.busOutput[k]!=(int)i+1;
            for(auto* c:std::initializer_list<Component*>{&bus.send,&bus.tap,&bus.sendMute})c->setEnabled(enabled);
            bus.send.follow(atHead(t,bus.send.automationId));
            tapState(bus.tap,t.sendPre[i]);
            bus.sendMute.setToggleState(t.sendMute[i],dontSendNotification);
        }
        String status;
        if(p.busMute[k])status=busOut::destination(p,(int)k+1)+ko(" 음소거");
        else if(!BusRouting(p).pass[k])status=ko("다른 Bus의 Solo 켜짐");
        else if(p.busFx[k]==1||p.busFx[k]==2)status=ko("100% Wet (효과음만)");
        else status=busOut::destination(p,p.busOutput[k])+ko("로 출력");
        sendStatus.setText(status,dontSendNotification);
    }
    static String latencyText(int samples,double rate){
        return samples<=0?String("0 ms"):String(samples*1000./jmax(1.,rate),1)+" ms";
    }
    int rowOf(const String& id) const {return insert23::row(studio.project,id);}
    float levelOf(const String& id) const {
        if(id.isEmpty())return studio.audio.level();
        if(const int k=busOut::index(id);k>=0)return studio.audio.busLevel(k);
        const int row=rowOf(id);
        return row<0?0.f:studio.audio.trackLevel(row);
    }
    int latencyOf(const String& id) const {
        const int k=busOut::index(id);
        return k>=0&&!busOut::used(studio.project)?0:studio.audio.latency12(id.isEmpty()?-1:rowOf(id));
    }
    // The connections of the selected strip and the marks on the strips at their other end.
    void syncPath(){
        const bool on=inspectorOpen&&page==Page::path;
        const auto id=masterSelected?String{}:selectedId;
        if(!on){
            if(!pathTags.empty())pathTags.clear();
            pathOwner="-";return;
        }
        if(pathRevision==studio.revision()&&pathOwner==id)return;
        pathRevision=studio.revision();pathOwner=id;
        path=path12::links(studio.project,id);
        pathTags.clear();
        for(const auto& link:path)if(link.jump){
            auto& tag=pathTags[link.id];
            const auto name=link.kind==path12::Kind::detector||link.kind==path12::Kind::listener?String("SC"):path12::title(link.kind);
            if(!tag.contains(name))tag=tag.isEmpty()?name:tag+" "+name;
        }
        layoutDetails();
    }
    void layoutPath(int& y,int width){
        while(pathRows.size()<path.size()){
            auto& row=pathRows.emplace_back(std::make_unique<PathRow>());
            row->setWantsKeyboardFocus(false);
            row->onClick=[this,button=row.get()]{
                if(!studio.busy()&&button->link.jump){const auto id=button->link.id;reveal(id);}
            };
            details.addChildComponent(*row);
        }
        const auto text=[&](const String& title,Colour colour){
            if(labelIndex==(int)labels.size()){
                auto& l=labels.emplace_back(std::make_unique<Label>());
                l->setFont(FontOptions(14));details.addChildComponent(*l);
            }
            auto& l=*labels[(size_t)labelIndex++];
            l.setText(title,dontSendNotification);l.setColour(Label::textColourId,colour);
            l.setBounds(0,y,width,25);l.setVisible(true);y+=26;
        };
        pathDelayLabel=labelIndex;
        text({},ink);
        for(auto kind:{path12::Kind::input,path12::Kind::output,path12::Kind::send,path12::Kind::detector,path12::Kind::listener}){
            bool titled=false;
            for(size_t i=0;i<path.size();++i)if(path[i].kind==kind){
                if(!titled){text(path12::title(kind),accent);titled=true;}
                auto& row=*pathRows[i];
                row.link=path[i];row.setTitle(path12::title(kind)+" "+path[i].name);
                row.setButtonText(path[i].name);row.setEnabled(path[i].jump);
                row.setTooltip(displayText(path[i].name));
                row.setBounds(0,y,width,32);row.setVisible(true);y+=36;
            }
            if(titled)y+=4;
        }
    }
    int pathDelayLabel=-1;
    void syncPathMeters(){
        const auto rate=studio.audio.rate();
        if(isPositiveAndBelow(pathDelayLabel,(int)labels.size()))
            labels[(size_t)pathDelayLabel]->setText(ko("누적 지연 · ")+latencyText(latencyOf(pathOwner),rate),dontSendNotification);
        for(size_t i=0;i<path.size()&&i<pathRows.size();++i){
            auto& row=*pathRows[i];
            if(!row.isVisible())continue;
            const auto& link=path[i];
            const float level=link.jump?levelOf(link.id):0.f;
            const auto info=link.detail.isNotEmpty()?link.detail:latencyText(latencyOf(link.id),rate);
            if(row.level!=level||row.info!=info){row.level=level;row.info=info;row.repaint();}
        }
    }

    void syncInspector() {
        if(!inspectorOpen)return;
        const auto* chain=page==Page::inserts?inspectedRack():nullptr;
        // The rows leave out the own bus, so another bus has other rows.
        if(shownKind!=stripKind()||shownBus!=studio.mixerBus()||(chain&&shownSlots!=jlimit(1,(int)slots.size(),(int)chain->size())))layoutDetails();
        if(page==Page::path){syncPath();syncPathMeters();}
        if(visibleBusCount!=studio.project.busCount||shownBuses!=busOut::allTitles(studio.project)||multiKind!=portKind(inspectedTrack())||shownChannel!=channelSelected())layoutDetails();
        presets.setEnabled(!channelSelected());
        soundFx.setEnabled(true);
        if (auto* t = inspectedTrack()) {
            channelName.setColour(Label::textColourId,displayTrackColour(t->colour).interpolatedWith(ink,.25f));
            channelName.setText(displayText(t->name), dontSendNotification);
            header.setText(busSelected()?busOut::letter(studio.mixerBus())+(t->fxReturn?ko(" · 리턴"):String()):channelSelected()?displayText(studio.track()->name)+ko(" · 드럼 개별 채널"):soundLabel(*t), dontSendNotification);
            bypass.setToggleState(t->fxBypass, dontSendNotification);
            if (!channelSelected() && (page == Page::compression || page == Page::inserts)) syncSource(*t);
            if (page == Page::routing) {
                syncRouting(*t);
            } else if (page == Page::tone) {
                for (size_t i = 0; i < toneSliders.size(); ++i) toneSliders[i].follow(toneSliders[i].automationId<0?t->*tone[i].field:atHead(*t,toneSliders[i].automationId));
                delay.follow(t->delayBeats);
                delayPreview.update(*t,studio.project,studio.audio.position(),studio.audio.isPlaying(),studio.automationLane.get());
                delayMode.setSelectedId(t->delayPingPong ? 2 : 1,dontSendNotification);
                delaySync.setSelectedId(hw::delay::division(t->delayBeats),dontSendNotification);
            } else if (page == Page::compression) {
                reduction.update(studio.audio.gainReduction(engineRow()), true);
                for (size_t i = 0; i < compSliders.size(); ++i)
                    compSliders[i].follow(compSliders[i].automationId<0?t->*compressor[i].field:atHead(*t,compSliders[i].automationId));
            }
        } else if (masterSelected) {
            channelName.setColour(Label::textColourId,consoleMaster);
            channelName.setText("Master", dontSendNotification);
            const auto peak = studio.audio.inputPeak.load();
            header.setText(ko("보호 전 Peak  ") + dbText(peak) + " dBFS", dontSendNotification);
            panLaw.setSelectedId(studio.project.panLaw + 1, dontSendNotification);
            if (page == Page::tone) {
                for (size_t i = 0; i < (size_t)visibleBusCount; ++i) {
                    auto& bus = buses[i];
                    bus.fx.setSelectedId(studio.project.busFx[i] + 1, dontSendNotification);
                    bus.route.setSelectedId(studio.project.busOutput[i]+1,dontSendNotification);
                    for(int dest=1;dest<=visibleBusCount;++dest)
                        bus.route.setItemEnabled(dest+1,BusRouting::accepts(studio.project.busOutput,(int)i,dest));
                    bus.level.follow(studio.project.busLevels[i]);
                    bus.balance.follow(studio.project.busPan[i]);
                    bus.mute.setToggleState(studio.project.busMute[i], dontSendNotification);
                    bus.solo.setToggleState(studio.project.busSolo[i], dontSendNotification);
                    bus.meter.update(studio.audio.busLevel((int)i));
                }
            }
        }
        if (page != Page::inserts) return;
        auto* rack = inspectedRack();
        if (!rack) return;
        addFx.setEnabled(rack->size() < slots.size());
        for (size_t i = 0; i < slots.size(); ++i) {
            auto& slot = slots[i];
            bool filled = i < rack->size();
            auto xml = filled ? (*rack)[i].xml : String{};
            if (xml != slot.xml || slot.editor.getButtonText().isEmpty()) {
                slot.xml = xml;
                PluginDescription description;
                if (filled) if (auto data = parseXML(xml)) description.loadFromXml(*data);
                slot.name = filled ? description.name : ko("빈 슬롯");
            }
            String tag, hint;
            using State=AudioEngine::Slot12;
            const auto state=filled?studio.audio.slotState12(engineRow(),(int)i):State::ok;
            slot.editor.setColour(TextButton::textColourOffId,state==State::ok?ink:warning);
            if(state!=State::ok){
                const auto why=studio.audio.safePlugins?ko("보호 모드"):state==State::missing?ko("열 수 없음"):
                    state==State::stopped?ko("중단됨"):ko("응답 지연");
                tag=why+"  ";
                hint=ko("\n")+why;
            }
            if (!masterSelected && filled && (*rack)[i].sidechain) {
                const int channels = studio.audio.sidechainChannels(engineRow(), (int)i);
                const bool ready = channels > 0 && inspectedTrack()->sidechainId.isNotEmpty();
                tag += ready ? "SC  " : "SC!  ";
                if (channels < 1) hint += ko("\nSidechain 비활성 · 외부 입력을 열 수 없음");
                else if (!ready) hint += ko("\nSidechain 입력이 비어 있습니다.");
                else hint += ko(channels == 1 ? "\nSidechain · Mono" : "\nSidechain · Stereo");
            }
            if(filled){
                const auto& fx=(*rack)[i];
                if(fx.parallelNext){tag+="A  ";hint+=ko("\n병렬 A · 다음 슬롯과 연결");}
                else if(i&&(*rack)[i-1].parallelNext){tag+="B  ";hint+=ko("\n병렬 B · 이전 슬롯과 연결");}
                const auto wet=String(roundToInt(fx.wet*100.f))+"%";
                if(fx.wet<.99999f)tag+=wet+"  ";
                hint+="\nWet   "+wet;
            }
            slot.editor.setButtonText(String((int)i + 1) + "   " + tag + slot.name);
            slot.editor.setTooltip(slot.name + hint);
            const bool on = filled && !(*rack)[i].bypass;
            slot.enable.setToggleState(on, dontSendNotification);
            slot.enable.setButtonText(on ? "On" : "Off");
            slot.enable.setEnabled(filled);
            slot.editor.setEnabled(filled);
            slot.options.setEnabled(filled);
        }
    }

    void syncStrips() {
        // A kit is followed by its channels unless it is folded.
        std::vector<std::pair<const Track*,int>> rows;
        for(int i=0;i<(int)studio.project.tracks.size();++i){
            const auto& t=studio.project.tracks[(size_t)i];
            rows.emplace_back(&t,i);
            if(!folded.contains(t.id))for(const auto& c:t.channels)rows.emplace_back(&c,-1);
        }
        // The buses follow the tracks. Those that nothing uses stay away unless they are wanted.
        auto& p=studio.project;
        if(busRevision!=studio.revision()||busTotal!=p.busCount){
            busRevision=studio.revision();busTotal=p.busCount;busMask=busEdit::inUse(p);
        }
        const int current=studio.mixerBus();
        for(int k=p.busCount;--k>=0;)if(allBuses||k==current||(busMask>>k&1)){busOut::strip(p,k);break;}
        for(int k=0;k<p.busCount;++k)if(allBuses||k==current||(busMask>>k&1))rows.emplace_back(&p.master.channels[(size_t)k],-1);
        if(strips.size()==rows.size()&&std::equal(strips.begin(),strips.end(),rows.begin(),
            [](const auto& strip,const auto& row){return strip->id==row.first->id;}))return;
        // Keep meter state and controls alive on reorder, insertion and deletion.
        std::map<String,std::unique_ptr<Strip>> previous;
        for(auto& strip:strips)previous.emplace(strip->id,std::move(strip));
        strips.clear();ids.clear();linked.clear();anchor.clear();
        strips.reserve(rows.size());
        for(const auto& [item,index]:rows){
            const auto& t=*item;
            ids.add(t.id);
            auto& strip=strips.emplace_back(std::move(previous[t.id]));
            if(!strip){
                strip=std::make_unique<Strip>(*this,t.id,false,index<0&&busOut::index(t.id)<0);
                bank.addAndMakeVisible(*strip);
            }
            strip->indexHint=index;
        }
        previous.clear();
        resized();
        repaint();
    }
    void timerCallback() override {
        syncStrips();
        search.update();
        syncSelection();
        if(!linked.empty()&&std::any_of(studio.project.tracks.begin(),studio.project.tracks.end(),
            [&](const auto& t){return t.reference&&linked.contains(t.id);}))linked.clear();
        updateComparison();
        master.sync();
        auto active = [&](bool solo) {
            const auto& flags = solo ? studio.project.busSolo : studio.project.busMute;
            return std::any_of(flags.begin(), flags.end(), [](bool flag) { return flag; })
                || std::any_of(studio.project.tracks.begin(), studio.project.tracks.end(), [solo](const Track& t) {
                       return (solo ? t.solo : t.mute) || std::any_of(t.channels.begin(), t.channels.end(),
                           [solo](const Track& c) { return solo ? c.solo : c.mute; });
                   });
        };
        clearMute.setToggleState(active(false), dontSendNotification);
        clearSolo.setToggleState(active(true), dontSendNotification);
        const auto visible = stripView.getViewArea();
        for (auto& strip : strips)
            if (visible.intersects(strip->getBounds())) strip->sync();
        play.setButtonText(studio.audio.isPlaying() ? ko("일시정지") : ko("재생"));
        play.setToggleState(studio.audio.isPlaying(), dontSendNotification);
        const auto integrated = studio.audio.loudness.integrated.load();
        const auto peak = studio.audio.loudness.truePeak.load();
        const auto lufs = std::isfinite(integrated) ? String(integrated, 1) : String("--");
        loudness.setText(lufs + " LUFS    " + dbText(peak) + " dBTP", dontSendNotification);
    }

    void openEffect(int slot) {
        if (!inspectedRack()) return;
        auto plugin = studio.audio.effectHandle(engineRow(), slot);
        if (!plugin) {
            // The Bypass key and the restart are one click away.
            if (studio.audio.slotState12(engineRow(), slot) == AudioEngine::Slot12::stopped) {effectMenu(slot);return;}
            studio.showError(ko("FX를 열 수 없습니다. 플러그인 관리에서 설치 경로를 확인하세요."));
            return;
        }
        if (auto* existing = plugin->getActiveEditor()) {
            studio.openUtility(plugin->getName(), existing, plugin);
            return;
        }
        auto* editor = plugin->hasEditor() ? plugin->createEditorAndMakeActive() : nullptr;
        if (!editor) editor = new GenericAudioProcessorEditor(*plugin);
        // openUtility starts a parameter watcher. Merely opening the editor
        // must not prompt to save a project that has not been changed.
        studio.openUtility(plugin->getName(), editor,plugin);
    }

    void chooseEffect() {
        auto* rack = inspectedRack();
        if (!rack || rack->size() >= slots.size()) return;
        if (const auto reason=insert23::crowded(); reason.isNotEmpty()) {studio.showStatus(reason);return;}
        auto types = studio.audio.plugins.getTypes();
        types.removeIf([](const PluginDescription& p) { return p.isInstrument; });
        PopupMenu menu,kh,others;
        for(int i=0;i<types.size();++i) {
            const auto& d=types.getReference(i);
            if(d.manufacturerName.containsIgnoreCase("kilohearts"))
                kh.addItem(i+1,d.name);
            else if(d.name.containsIgnoreCase("supermassive") || d.name.equalsIgnoreCase("OTT"))
                menu.addItem(i+1,d.name);
            else others.addItem(i+1,d.name+ko("  ·  ")+d.pluginFormatName);
        }
        if(kh.getNumItems())menu.addSubMenu("Kilohearts",kh);
        if(others.getNumItems())menu.addSubMenu(ko("다른 플러그인"),others);
        const auto available=setup::status(studio.audio.plugins);
        if(!available.complete()||!available.ott){
            menu.addSeparator();
            menu.addSectionHeader(ko("효과 추가 · 선택"));
            if(!available.supermassive)menu.addItem(types.size()+1,ko("공간감 · ValhallaSupermassive…"));
            if(!available.ott)menu.addItem(types.size()+2,ko("다이내믹 · Xfer OTT…"));
            if(!available.missing.isEmpty())menu.addItem(types.size()+3,ko("이펙트 번들 · Kilohearts Essentials…"));
        }
        menu.addSeparator();
        menu.addItem(types.size()+4,ko("플러그인 관리…"));
        const auto trackId = masterSelected ? String{} : selectedId;
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&addFx),
            [safe = SafePointer<MixingConsole>(this), types, trackId](int action) {
                if (!safe || action<1 || !safe->targetMatches(trackId)) return;
                auto& owner = safe->studio;
                // Browsing a recommendation must not insert an effect or alter a track.
                if(action>types.size()){
                    switch(action-types.size()){
                        case 1: owner.openSetup({setup::AddOn::supermassive});break;
                        case 2: owner.openSetup({setup::AddOn::ott});break;
                        case 3: owner.openSetup({setup::AddOn::essentials});break;
                        case 4: safe->scan.onClick();break;
                    }
                    return;
                }
                auto& rack = *safe->inspectedRack();
                if (rack.size() >= safe->slots.size()) return;
                owner.audio.captureStates(owner.project,safe->captureRow());
                auto candidate = owner.project;
                auto& proposed = insert23::track(candidate, trackId)->inserts;
                proposed.push_back({types[action - 1].createXml()->toString(), {}, false});
                const String error = owner.audio.setProject(candidate);
                if (owner.audio.effect(insert23::row(candidate,trackId), (int)rack.size()) && owner.audio.latencyExceeded()) {
                    owner.audio.setProject(owner.project);
                    owner.showStatus(ko("지연 한도 초과 · 채널마다 65,536샘플까지"));
                    return;
                }
                if (!owner.audio.effect(insert23::row(candidate,trackId), (int)rack.size())) {
                    owner.audio.setProject(owner.project);
                    owner.showError(error.isNotEmpty() ? error : ko("스테레오 FX를 불러올 수 없습니다."));
                    return;
                }
                owner.checkpoint();
                rack = std::move(proposed);
                owner.mixerChanged();
                safe->syncInspector();
            });
    }

    bool targetMatches(const String& id) const {
        if (studio.busy()) return false;
        if (masterSelected) return id.isEmpty();
        return inspectedTrack() && selectedId == id;
    }

    // A slot with curves asks what to do with them. Undo brings back both.
    void removeSlot(int index,const String& uid){
        const auto id=masterSelected?String{}:selectedId;
        auto* t=insert23::track(studio.project,id);
        if(!t||!unlocked())return;
        const int curves=insert23::curvesOf(*t,uid);
        const auto go=[safe=SafePointer<MixingConsole>(this),id,index,uid,rev=studio.revision()](int choice){
            if(!safe||choice<1||choice>2||!safe->targetMatches(id)||safe->studio.revision()!=rev||!safe->unlocked())return;
            insert23::apply(safe->studio,id,index,uid,insert23::Edit::remove,choice==2?1:0);
            safe->syncInspector();
        };
        if(!curves){go(1);return;}
        AlertWindow::showAsync(MessageBoxOptions().withIconType(MessageBoxIconType::QuestionIcon)
            .withTitle(ko("슬롯 제거 · ")+slots[(size_t)index].name).withMessage(ko("연결된 Automation 곡선 · ")+String(curves)+ko("개"))
            .withButton(ko("곡선 보관")).withButton(ko("곡선도 삭제")).withButton(ko("취소")).withAssociatedComponent(this),go);
    }

    void effectMenu(int index) {
        auto* rack = inspectedRack();
        if (!rack || index >= (int)rack->size()) return;
        PopupMenu menu;
        if (auto* track = inspectedTrack(); track && !channelSelected()) {
            const bool linked = (*rack)[(size_t)index].sidechain;
            const bool supported = studio.audio.sidechainSupported(engineRow(), index);
            const bool assigned = !track->reference && track->sidechainId.isNotEmpty();
            String label = ko("Sidechain 입력");
            if (!supported) label += ko("  ·  미지원");
            else if (!assigned) label += ko("  ·  입력 트랙 없음");
            else if (linked) {
                const int channels = studio.audio.sidechainChannels(engineRow(), index);
                label += ko(channels == 1 ? "  ·  Mono" : "  ·  Stereo");
            }

            menu.addItem(4, label, linked || (supported && assigned), linked);
            menu.addSeparator();
        }
        using State=AudioEngine::Slot12;
        if(const auto state=studio.audio.slotState12(engineRow(),index);state!=State::ok){
            menu.addSectionHeader(studio.audio.safePlugins?ko("보호 모드 · 외부 플러그인 중지"):state==State::missing?ko("플러그인을 열 수 없음"):
                state==State::stopped?ko("플러그인 처리 중단"):ko("플러그인 응답 지연"));
            menu.addItem(10,ko("이 슬롯 우회"),!(*rack)[(size_t)index].bypass);
            menu.addItem(9,ko("중단된 플러그인 다시 시작"),unlocked()&&!studio.audio.safePlugins);
            menu.addSeparator();
        }
        menu.addItem(5,ko("FX Automation…"),!channelSelected()&&studio.audio.effect(engineRow(),index)!=nullptr);
        const auto& clicked=(*rack)[(size_t)index];
        int wet=roundToInt(clicked.wet*100);
        PopupMenu blend;
        for(int percent:{0,10,20,25,30,40,50,60,70,75,80,90,100})
            blend.addItem(100+percent,String(percent)+"%",true,wet==percent);
        blend.addSeparator();blend.addItem(8,ko("직접 입력…"));
        menu.addSubMenu("Wet    "+String(wet)+"%",blend);
        const bool second=index>0&&(*rack)[(size_t)index-1].parallelNext;
        menu.addItem(6,second?ko("이전 슬롯과 병렬"):ko("다음 슬롯과 병렬"),
                     second||insert23::canPair(*rack,index),second||clicked.parallelNext);
        menu.addSeparator();
        menu.addItem(1, ko("위로 이동"), index > 0);
        menu.addItem(2, ko("아래로 이동"), index + 1 < (int)rack->size());
        PopupMenu positions;
        for(int j=0;j<(int)rack->size();++j)
            positions.addItem(20+j,String(j+1)+"   "+slots[(size_t)j].name,j!=index,j==index);
        menu.addSubMenu(ko("슬롯 위치로 이동"),positions,rack->size()>1);
        menu.addItem(7,ko("슬롯 복제"),rack->size()<slots.size());
        StringArray destinations;
        PopupMenu single,chain;
        auto addTarget=[&](const Track& t,int j,PopupMenu& one,PopupMenu& many,const String& kit={}){
            if((j<0?masterSelected:!masterSelected&&t.id==selectedId)||t.reference)return;
            const int n=destinations.size();
            destinations.add(j<0?String{}:t.id);
            auto name=(busOut::index(t.id)>=0?busOut::letter(busOut::index(t.id))+"   "+displayText(t.name).substring(0,30):j<0?String("Master"):String(j+1)+"   "+(kit+displayText(t.name)).substring(0,38))+
                "    ("+String((int)t.inserts.size())+"/"+String((int)slots.size())+")";
            one.addItem(10000+n,name,t.inserts.size()<slots.size());
            many.addItem(20000+n,name,t.inserts.size()+rack->size()<=slots.size());
        };
        addTarget(studio.project.master,-1,single,chain);
        {
            PopupMenu one,many;
            for(int k=0;k<studio.project.busCount;++k){
                const auto* t=busOut::at(studio.project,k);
                const auto blank=t?Track{}:busOut::make(k);
                addTarget(t?*t:blank,k,one,many);
            }
            if(one.getNumItems()){single.addSubMenu("Bus",one);chain.addSubMenu("Bus",many);}
        }
        const auto& tracks=studio.project.tracks;
        for(int a=0;a<(int)tracks.size();a+=20){
            PopupMenu one,many;
            int end=jmin(a+20,(int)tracks.size());
            for(int j=a;j<end;++j){
                const auto& row=tracks[(size_t)j];
                addTarget(row,j,tracks.size()>20?one:single,tracks.size()>20?many:chain);
                if(!row.reference)for(const auto& c:row.channels)
                    addTarget(c,j,tracks.size()>20?one:single,tracks.size()>20?many:chain,displayText(row.name).substring(0,18)+" / ");
            }
            if(one.getNumItems()){
                String range=ko("트랙 ")+String(a+1)+" – "+String(end);
                single.addSubMenu(range,one);chain.addSubMenu(range,many);
            }
        }
        menu.addSubMenu(ko("슬롯 복사해서 추가"),single,!destinations.isEmpty());
        menu.addSubMenu(ko("체인 복사해서 추가"),chain,!destinations.isEmpty());
        menu.addSeparator();
        menu.addItem(3, ko("슬롯 제거"));
        const auto trackId = masterSelected ? String{} : selectedId;
        const auto uid=clicked.uid;const auto revision=studio.revision();
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&slots[(size_t)index].options),
            [safe = SafePointer<MixingConsole>(this), index, trackId, uid, revision, destinations](int action) {
                if (!safe || !action || !safe->targetMatches(trackId)) return;
                auto& owner = safe->studio;
                auto& rack = *safe->inspectedRack();
                if (revision!=owner.revision()||!isPositiveAndBelow(index,(int)rack.size())||rack[(size_t)index].uid!=uid) return;
                if (action == 5) {owner.openFxAutomation(index,safe->masterSelected?Place12::master:safe->busSelected()?busPlace(owner.mixerBus()):Place12::track);return;}
                if (action == 9) {
                    MessageManager::callAsync([s=SafePointer<Studio>(&owner)]{if(s)s->retryProjectPlugins();});
                    return;
                }
                if (action == 10) {safe->slots[(size_t)index].enable.onClick();return;}
                if (action == 3) {safe->removeSlot(index,uid);return;}
                if (action == 4) {
                    auto* track = safe->inspectedTrack();
                    auto& slot = rack[(size_t)index];
                    if (!track || (!slot.sidechain &&
                        (track->reference || track->sidechainId.isEmpty() ||
                         !owner.audio.sidechainSupported(safe->engineRow(), index)))) return;
                    // A window retains its plug-in through a layout change.
                    // Retire only editors whose instance was actually replaced.
                    owner.audio.captureStates(owner.project,safe->captureRow());
                    owner.recordUndo();
                    slot.sidechain = !slot.sidechain;
                    owner.changed(true);
                    if (slot.sidechain && owner.audio.sidechainChannels(safe->engineRow(), index) < 1)
                        owner.showStatus(ko("이 FX의 Sidechain 입력을 열 수 없습니다."));
                    safe->syncInspector();
                    return;
                }
                using Edit=insert23::Edit;
                int from=index;
                if(action==8){
                    owner.inputValue("Wet",ko("처리한 신호의 비율  0~100%"),String(roundToInt(rack[(size_t)index].wet*100)),
                        [safe,trackId,index,uid,revision](String text){
                            if(!safe||!safe->targetMatches(trackId)||safe->studio.revision()!=revision)return;
                            if(text.isEmpty()||!text.containsOnly("0123456789")||text.length()>3||text.getIntValue()>100){
                                safe->studio.showStatus(ko("Wet은 0~100 사이의 정수로 입력하세요."));return;
                            }
                            insert23::apply(safe->studio,trackId,index,uid,Edit::wet,text.getIntValue());
                            safe->syncInspector();
                        });
                    return;
                }
                Edit op;int value=0;String dest;
                if(action==1||action==2){op=Edit::move;value=index+(action==1?-1:1);}
                else if(action==6){op=Edit::pair;if(index&&rack[(size_t)index-1].parallelNext)--from;}
                else if(action==7)op=Edit::duplicate;
                else if(action>=20&&action<20+limits21::inserts){op=Edit::move;value=action-20;}
                else if(action>=100&&action<=200){op=Edit::wet;value=action-100;}
                else if(action>=10000){
                    op=action<20000?Edit::appendSlot:Edit::appendChain;
                    const int key=action%10000;
                    if(key>=destinations.size())return;
                    dest=destinations[key];
                }else return;
                if(owner.audio.isRecording()||owner.audio.midiRecording())return;
                auto identity=rack[(size_t)from].uid;
                insert23::apply(owner,trackId,from,identity,op,value,dest);
                safe->syncInspector();
            });
    }
};

bool verifyMixer18(){return mix18::verify();}
Component* makeMixer(Studio& studio) { return new MixingConsole(studio); }
} // namespace hw
