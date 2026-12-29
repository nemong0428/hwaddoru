#include "Layers.h"
#include "LayerZones.h"
#include "ChipPanel13.h"
#include "Studio.h"
#include "InstrumentLabel.h"
#include "SampleLibrary.h"
namespace hw {
using namespace juce;
namespace {
using namespace studio_ui;
String ko(const char* s){return String::fromUTF8(s);}
bool editable(Studio& s){
    auto* t=s.track();
    return t&&t->instrument!="audio"&&!t->reference&&t->frozenFile.isEmpty()
        &&!s.busy()&&!s.audio.isRecording()&&!s.audio.midiRecording();
}
String voiceName(const Track& t){
    InstrumentLayer l;
    if(layerPatch(t,l))return layerName(l);
    if(t.instrument=="vst3")if(auto xml=parseXML(t.pluginXml)){
        PluginDescription d;if(d.loadFromXml(*xml))return d.name;
    }
    return instrumentLabel(t);
}
struct LayerRow {
    TextButton mute{"M"},solo{"S"};
    Slider db,pan,transpose,low,high,soft,hard,fade,curve,offset;
    void visible(bool on,bool extra){
        for(auto* b:{&mute,&solo})b->setVisible(on);
        for(auto* s:{&db,&pan})s->setVisible(on);
        for(auto* s:{&transpose,&low,&high,&soft,&hard,&fade,&curve,&offset})s->setVisible(on&&extra);
    }
};
struct Comparison {
    LayerTone tone;
    std::vector<InstrumentLayer> layers;
    float space;
    explicit Comparison(const Track& t):tone(t.tone),layers(t.layers),space(t.space){}
    bool matches(const Track& t)const{return layers==t.layers&&tone==t.tone&&space==t.space;}
    void apply(Track& t)const{t.tone=tone;t.layers=layers;t.space=space;}
};
struct Dimmer final:Component{
    void paint(Graphics& g)override{g.fillAll(Colours::black.withAlpha(.52f));}
};
class LayerPanel final:public Component,private Timer{
    Studio& studio;
    TextButton browse{"Browser"},add{ko("+ 음색")},calibrate{ko("레벨 맞춤")},headroom{"Headroom"},
               reset{ko("초기화")},play{ko("미리 듣기")},edit{ko("악기 편집")},presets{ko("프리셋")},
               keyMode{"Key"},velMode{"Velocity"},a{"A"},b{"B"},copy{"A > B"},
               patch{ko("음색 변경")},remove{ko("삭제")},chip{"SANA"},clearRange{ko("초기화")};
    std::array<LayerRow,4> rows;
    std::array<TextButton,4> quick;
    int quickY()const{return top(2)+(rowHeight-29)/2;}
    layerui::Zone zones[4]{layerui::Zone(0),layerui::Zone(1),layerui::Zone(2),layerui::Zone(3)};
    layerui::Keys keys;
    Slider strength;
    std::array<Slider,4> macro;
    String trackId,notice,mainId;
    std::optional<Comparison> other,displayed;
    bool selecting=false;
    uint64_t seen=0,displayRevision=0;
    int lastCount=-1,focus=0;
    bool active=false,dragging=false,began=false,refreshing=false,velocity=false,second=false;
    Dimmer dim;
    juce::uint64 auditionId=0;
    std::unique_ptr<Component> synth;
    int rowHeight=52,observed=-1;
    std::array<float,4> meters{};
    void setMonitor(int track){
        if(observed==track)return;
        observed=track;studio.audio.monitorLayers(track);meters.fill(0);
    }
    void updateMeters(){
        setMonitor(active&&isShowing()?studio.selectedTrack:-1);
        if(observed<0)return;
        for(int i=0;i<=jmin(3,lastCount);++i){
            const float value=studio.audio.readLayerPeak(i);
            const float next=jlimit(0.f,1.f,1.f+Decibels::gainToDecibels(value,-60.f)/60.f);
            const float lit=jmax(next,meters[i]-.035f);
            if(lit!=meters[i]){
                meters[i]=lit;
                repaint(levelX(),top(i)+(rowHeight-30)/2+29,panX()-levelX(),5);
            }
        }
    }
    bool small()const{return getHeight()<555;}
    int top(int i)const{return (small()?74:86)+i*rowHeight;}
    int zoneX()const{return jlimit(384,545,roundToInt(getWidth()*.51));}
    int zoneEnd()const{return getWidth()-112;}
    int levelX()const{return zoneX()-(getWidth()<912?203:244);}
    int panX()const{return zoneX()-(getWidth()<912?94:113);}
    int macroY()const{return getHeight()-(small()?108:126);}
    int details()const{return macroY()-(small()?73:88);}
    int keyTop()const{return top(4)+3;}
    int step()const{return (getWidth()-210)/8;}
    Track* target(){
        return !refreshing&&editable(studio)&&studio.track()->id==trackId?studio.track():nullptr;
    }
    void timerCallback() override{
        updateMeters();
        auto* t=studio.track();
        if((t?t->id:String())!=trackId||active!=editable(studio)||seen!=studio.revision()||
           (active&&t&&std::abs(macro[3].getValue()-t->space*100)>.51)||
           (t&&lastCount!=(int)t->layers.size()))refresh();
    }
    void refresh(){
        const auto* t=studio.track();
        refreshing=true;active=editable(studio);seen=studio.revision();
        const auto id=t?t->id:String();
        const auto primary=t?t->instrument+"|"+t->pluginXml+"|"+t->samplePatch+"|"+String(t->gmProgram):String();
        const bool switched=trackId!=id||mainId!=primary;
        if(switched){
            notice.clear();other.reset();displayed.reset();second=false;keys.pitch=60;
            if(t&&isSampleLibrary(t->instrument)){
                const int key=samplePreviewNote(t->instrument,t->samplePatch,t->sampleSwitch,96);
                if(isPositiveAndBelow(key,128))keys.pitch=key;
            }else if(t&&t->instrument=="drumsampler")keys.pitch=t->drumPads.empty()?36:t->drumPads.begin()->first;
            else if(t&&t->instrument=="gm"&&t->midiChannel==10)keys.pitch=36;
        }
        // Undo/Redo can restore the other side of a comparison from project history.
        if(active&&!selecting&&seen!=displayRevision&&other&&displayed&&other->matches(*t)&&!displayed->matches(*t)){
            other=std::move(displayed);second=!second;
        }
        displayRevision=seen;
        if(active)displayed.emplace(*t);
        const int count=t?(int)t->layers.size():-1;
        if(switched||lastCount!=count||!active){
            meters.fill(0);
            for(auto& z:zones)z.cancel();
            hideChip();
        }
        if(switched||lastCount<count)focus=count>0?(switched?1:count):0;
        focus=jlimit(0,jmax(0,count),focus);
        trackId=id;mainId=primary;lastCount=count;
        for(auto* btn:{&play,&headroom,&calibrate,&reset,&edit,&add,&a,&b,&copy,&presets})btn->setEnabled(active);
        add.setEnabled(active&&count<3);
        for(auto& btn:quick)btn.setVisible(active&&count==0);
        a.setToggleState(!second,dontSendNotification);b.setToggleState(second,dontSendNotification);
        copy.setButtonText(second?"B > A":"A > B");
        for(Component* c:std::initializer_list<Component*>{&velMode,&keyMode,&keys,&strength,&edit,&play,&reset,&headroom,&calibrate})c->setVisible(active);
        for(auto* btn:{&patch,&remove,&clearRange})btn->setVisible(active&&focus>0);
        chip.setVisible(active&&(focus?t->layers[focus-1].instrument:t->instrument)=="sana");
        keyMode.setToggleState(!velocity,dontSendNotification);velMode.setToggleState(velocity,dontSendNotification);
        headroom.setToggleState(t&&t->tone.headroom,dontSendNotification);
        for(auto& s:macro)s.setVisible(active);
        for(int i=0;i<4;++i){
            auto& r=rows[i];const bool show=active&&i<=count;
            r.visible(show,i>0&&i==focus);
            zones[i].setVisible(show);
            if(!show)continue;
            const auto* extra=i?&t->layers[(size_t)i-1]:nullptr;
            const auto& m=extra?extra->mix:t->tone.main;
            r.db.setValue(m.db,dontSendNotification);r.pan.setValue(m.pan*100,dontSendNotification);
            r.mute.setToggleState(m.mute,dontSendNotification);r.solo.setToggleState(m.solo,dontSendNotification);
            const auto title=extra?layerName(*extra):voiceName(*t);
            r.db.setTooltip(title+"  ·  Level (dB)");r.pan.setTooltip(title+"  ·  Pan");
            if(extra){
                r.transpose.setValue(extra->transpose,dontSendNotification);
                r.low.setValue(extra->low,dontSendNotification);
                r.high.setValue(extra->high,dontSendNotification);
                r.soft.setValue(extra->velocityLow,dontSendNotification);r.hard.setValue(extra->velocityHigh,dontSendNotification);
                r.fade.setValue(extra->velocityFade,dontSendNotification);
                r.curve.setValue(extra->velocityCurve,dontSendNotification);r.offset.setValue(extra->delayMs,dontSendNotification);
            }
        }
        if(active){
            macro[0].setValue(t->tone.brightness*100,dontSendNotification);
            macro[1].setValue(t->tone.texture*100,dontSendNotification);
            macro[2].setValue(t->tone.length*100,dontSendNotification);
            macro[3].setValue(t->space*100,dontSendNotification);
        }
        refreshing=false;syncZones();updateMeters();repaint();
    }
    bool passes(const Track& t,int i)const{
        const auto& m=i?t.layers[i-1].mix:t.tone.main;
        if(m.mute||(!m.solo&&(t.tone.main.solo||std::any_of(t.layers.begin(),t.layers.end(),[](auto& l){return l.mix.solo;}))))return false;
        if(!i)return true;
        const auto& p=t.layers[i-1];
        return keys.pitch>=p.low&&keys.pitch<=p.high&&isPositiveAndBelow(keys.pitch+p.transpose,128)&&layerVelocity(p,(int)strength.getValue())>0;
    }
    void syncZones(){
        auto* t=target();if(!t)return;
        for(int i=0;i<=jmin(3,(int)t->layers.size());++i)
            zones[i].sync(i?&t->layers[i-1]:nullptr,velocity,passes(*t,i),keys.pitch,(int)strength.getValue());
        keys.repaint();repaint();
    }
    void hear(int note){
        if(!target()||!isPositiveAndBelow(note,128))return;
        keys.pitch=note;syncZones();
        studio.audio.preview(studio.selectedTrack,note,(float)(strength.getValue()/127.));
    }
    void hideChip(){
        if(auditionId){studio.audio.stopSamplePreview(auditionId);auditionId=0;}
        dim.setVisible(false);synth.reset();
    }
    bool load(const Comparison& next){
        auto* t=target();if(!t)return false;
        if(next.matches(*t))return true;
        // Validate a patch and prepare its instruments before changing history.
        if(next.layers!=t->layers){
            auto temp=studio.project;next.apply(temp.tracks[studio.selectedTrack]);
            auto err=studio.audio.setProject(temp);
            if(err.isNotEmpty()&&!next.layers.empty()&&!studio.audio.layerReady(studio.selectedTrack)){
                studio.audio.setProject(studio.project);studio.showError(err);return false;
            }
        }
        studio.checkpoint();next.apply(*t);studio.changed(true);return true;
    }
    void swapSound(bool chooseB){
        auto* t=target();if(!t||second==chooseB)return;
        Comparison now(*t);
        if(other&&!load(*other))return;
        other=std::move(now);second=chooseB;notice.clear();const ScopedValueSetter<bool> switching(selecting,true);refresh();
    }
    Result auditionChip(const String& state,int shift){
        if(!target())return Result::fail(ko("트랙을 확인하세요."));
        double sr=0;
        auditionId=studio.audio.requestSamplePreview(sr);
        if(!auditionId||sr<8000||sr>384000)return Result::fail(ko("지금은 미리 들을 수 없습니다."));
        auto xml=chip13::readState(state);
        if(!xml)return Result::fail(ko("음색을 확인하세요."));
        MemoryBlock data;AudioProcessor::copyXmlToBinary(*xml,data);
        auto p=std::make_unique<PluginProcessor>();
        constexpr int block=512;
        p->setRateAndBufferSizeDetails(sr,block);p->setNonRealtime(true);
        p->setStateInformation(data.getData(),(int)data.getSize());p->prepareToPlay(sr,block);
        const int key=jlimit(0,127,keys.pitch+shift);
        AudioBuffer<float> out(2,roundToInt(sr*1.35)),temp(2,block);
        const int release=roundToInt(sr*.68);
        MidiBuffer events;
        for(int n=0;n<out.getNumSamples();n+=block){
            temp.clear();events.clear();
            if(n==0)events.addEvent(MidiMessage::noteOn(1,key,(juce::uint8)strength.getValue()),0);
            if(n<=release&&n+block>release)events.addEvent(MidiMessage::noteOff(1,key),release-n);
            p->processBlock(temp,events);
            for(int ch=0;ch<2;++ch)out.copyFrom(ch,n,temp,ch,0,jmin(block,out.getNumSamples()-n));
        }
        p->releaseResources();
        const float peak=out.getMagnitude(0,out.getNumSamples());
        if(!std::isfinite(peak)||peak<1.e-7f)return Result::fail(ko("무음 · 파형과 Level 확인"));
        if(peak>.38f)out.applyGain(.38f/peak);
        const int fade=roundToInt(sr*.045);
        out.applyGainRamp(out.getNumSamples()-fade,fade,1,0);
        return studio.audio.playSamplePreview(auditionId,out,sr)?Result::ok():Result::fail(ko("다시 시도하세요."));
    }
    // The native F4 window can still be edited while the chip panel is open.
    // Compare the actual processor state, without mutating the project on Cancel.
    String mainChipState(){
        if(auto* processor=studio.audio.processor(studio.selectedTrack)){
            MemoryBlock data;processor->getStateInformation(data);
            if(data.getSize())return data.toBase64Encoding();
        }
        return studio.track()->pluginState;
    }
    void showChip(){
        auto* t=target();const int i=focus-1;
        if(!t||synth||i>=(int)t->layers.size()||(i<0?t->instrument:t->layers[i].instrument)!="sana")return;
        const auto original=i<0?InstrumentLayer{}:t->layers[i];
        const auto source=i<0?mainChipState():original.state;
        dim.setVisible(true);dim.toFront(false);
        synth.reset(makeChipPanel13(source,[this,i,original,source,id=trackId](const auto& state){
            auto* now=target();
            if(!now||now->id!=id)return false;
            if(i<0)return now->instrument=="sana"&&mainChipState()==source&&
                         (source==state||studio.applyMainChip(state));
            if(i>=(int)now->layers.size()||now->layers[i]!=original)return false;
            if(original.state==state)return true;
            Comparison next(*now);next.layers[i].state=state;
            if(!load(next))return false;
            refresh();return true;
        },[this]{hideChip();if(isShowing())grabKeyboardFocus();},
        [this,shift=i<0?0:original.transpose](const auto& state){return auditionChip(state,shift);},i<0));
        addAndMakeVisible(*synth);synth->toFront(false);resized();
        if(synth->isShowing())synth->grabKeyboardFocus();
    }
    template<typename Action>
    void change(int index,bool rebuild,Action action){
        auto* t=target();if(!t||index>(int)t->layers.size())return;
        if(!dragging||!began){studio.checkpoint();began=true;}
        action(*t);notice.clear();const ScopedValueSetter<bool> editing(selecting,true);
        if(rebuild)studio.changed(true);else studio.mixerChanged();
        refresh();
    }
    void button(TextButton& b,bool toggle=false){
        addAndMakeVisible(b);b.setWantsKeyboardFocus(false);b.setClickingTogglesState(toggle);
    }
    void slider(Slider& s,String id,double min,double max,double step,double normal,int size){
        addAndMakeVisible(s);s.setComponentID(id);
        s.setSliderStyle(size>0?Slider::LinearHorizontal:Slider::IncDecButtons);
        s.setTextBoxStyle(size>0?Slider::TextBoxRight:Slider::TextBoxLeft,false,std::abs(size),24);
        s.setRange(min,max,step);s.setDoubleClickReturnValue(true,normal);
        s.setScrollWheelEnabled(false);
        s.onDragStart=[this]{dragging=true;began=false;};
        s.onDragEnd=[this]{dragging=false;began=false;refresh();};
    }
    void setupRow(int i){
        auto& r=rows[i];button(r.mute,true);button(r.solo,true);
        r.mute.setTooltip("Mute");r.solo.setTooltip("Solo");styleMute(r.mute);styleSolo(r.solo);
        slider(r.db,"level"+String(i),-48,12,.1,0,51);
        slider(r.pan,"pan"+String(i),-100,100,1,0,44);
        r.pan.textFromValueFunction=[](double n){return n==0?String("C"):String(n<0?"L":"R")+String(std::abs((int)n));};
        r.pan.valueFromTextFunction=[](String s){return s.containsIgnoreCase("L")?-std::abs(s.retainCharacters("0123456789").getDoubleValue()):s.retainCharacters("-0123456789").getDoubleValue();};
        r.pan.updateText();
        auto update=[this,i]{
            if(i)focus=i;
            change(i,false,[&](Track& t){
                const auto& row=rows[i];auto& m=i?t.layers[i-1].mix:t.tone.main;
                m={(float)row.db.getValue(),(float)row.pan.getValue()*.01f,row.mute.getToggleState(),row.solo.getToggleState()};
            });
        };
        r.mute.onClick=update;r.solo.onClick=update;r.db.onValueChange=update;r.pan.onValueChange=update;
        r.db.setColour(Slider::trackColourId,trackColour(i));
        addAndMakeVisible(zones[i]);
        zones[i].select=[this,i]{if(target()&&i&&focus!=i){focus=i;refresh();}};
        zones[i].commit=[this,i](bool vel,int lo,int hi){
            if(!i)return;
            auto* t=target();
            if(!t||i>(int)t->layers.size())return;
            auto& cur=t->layers[i-1];
            if(vel?cur.velocityLow==lo&&cur.velocityHigh==hi:cur.low==lo&&cur.high==hi)return;
            change(i,!vel,[&](Track& tr){
                auto& l=tr.layers[i-1];
                if(vel){l.velocityLow=lo;l.velocityHigh=hi;}else{l.low=lo;l.high=hi;}
            });
        };
        if(!i)return;
        slider(r.transpose,"transpose"+String(i),-24,24,1,0,-31);
        slider(r.low,"low"+String(i),0,127,1,0,-34);
        slider(r.high,"high"+String(i),0,127,1,127,-34);
        for(auto* s:{&r.low,&r.high}){
            s->textFromValueFunction=[](double n){return pitchName((int)n);};
            s->updateText();
            s->valueFromTextFunction=[](String value){
                for(int key=0;key<128;++key)if(pitchName(key).equalsIgnoreCase(value.trim()))return (double)key;
                return value.getDoubleValue();
            };
        }
        auto mapping=[this,i]{
            focus=i;change(i,true,[&](Track& t){
                auto& p=t.layers[i-1];auto& controls=rows[i];
                p.transpose=(int)controls.transpose.getValue();
                int low=(int)controls.low.getValue(),high=(int)controls.high.getValue();
                if(low>high){if(low!=p.low)high=low;else low=high;}
                p.low=low;p.high=high;
            });
        };
        r.transpose.onValueChange=mapping;r.low.onValueChange=mapping;r.high.onValueChange=mapping;
        slider(r.soft,"soft"+String(i),1,127,1,1,-32);
        slider(r.hard,"hard"+String(i),1,127,1,127,-32);
        slider(r.fade,"fade"+String(i),0,63,1,0,-32);
        slider(r.curve,"curve"+String(i),-100,100,1,0,-38);
        slider(r.offset,"offset"+String(i),0,100,1,0,-32);
        r.low.setTooltip(ko("최저 입력 음표"));r.high.setTooltip(ko("최고 입력 음표"));
        r.soft.setTooltip(ko("가장 약한 입력 Velocity"));r.hard.setTooltip(ko("가장 강한 입력 Velocity"));
        r.transpose.setTooltip(ko("반음 단위로 음높이 조절"));
        r.fade.setTooltip(ko("Velocity 경계에서 점차 약해지는 구간\n최솟값 1과 최댓값 127에는 적용하지 않음"));
        r.curve.setTooltip(ko("강약 반응 조절\n양수는 약한 입력을 키우고 음수는 줄임"));
        r.offset.setTooltip(ko("추가 음색만 0~100 ms 늦추기"));
        const auto response=[this,i]{
            focus=i;
            change(i,false,[&](Track& t){
                auto& p=t.layers[i-1];auto& c=rows[i];
                int lo=(int)c.soft.getValue(),hi=(int)c.hard.getValue();
                if(lo>hi){if(lo!=p.velocityLow)hi=lo;else lo=hi;}
                p.velocityLow=lo;p.velocityHigh=hi;p.velocityFade=(int)c.fade.getValue();
                p.velocityCurve=(int)c.curve.getValue();p.delayMs=(int)c.offset.getValue();
            });
        };
        for(auto* s:{&r.soft,&r.hard,&r.fade,&r.curve,&r.offset})s->onValueChange=response;
    }
    void replaceMenu(){
        auto* t=target();int i=focus-1;
        if(!t||!isPositiveAndBelow(i,(int)t->layers.size()))return;
        PopupMenu menu;
        menu.addItem(1,"SANA 8BIT");menu.addItem(2,"Salamander Grand Piano");
        PopupMenu gm;for(int group=0;group<16;++group){
            PopupMenu family;
            for(int n=8*group;n<8*group+8;++n)family.addItem(100+n,MidiMessage::getGMInstrumentName(n));
            gm.addSubMenu(MidiMessage::getGMInstrumentBankName(group),family);
        }
        menu.addSubMenu("General MIDI",gm);
        StringArray names,ids;
        for(auto& lib:StringArray{"vcsl","vsco2"}){
            PopupMenu sub;
            std::map<String,PopupMenu> byGroup;
            for(auto& id:samplePatches(lib)){
                names.add(lib);ids.add(id);
                auto group=samplePatchGroup(lib,id);
                byGroup[group.isEmpty()?sampleLibraryName(lib):group].addItem(300+ids.size(),samplePatchName(lib,id));
            }
            for(auto& [name,list]:byGroup)sub.addSubMenu(name,list);
            menu.addSubMenu(sampleLibraryName(lib),sub);
        }
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&patch),
            [safe=SafePointer<LayerPanel>(this),id=trackId,i,current=t->layers[i],names,ids](int result){
                if(!safe||!result||safe->trackId!=id)return;
                auto* t=safe->target();if(!t||i>=(int)t->layers.size()||t->layers[i]!=current)return;
                auto fresh=current;
                fresh.samplePatch={};fresh.state={};fresh.gmProgram=0;fresh.sampleSwitch=-1;fresh.drums=false;
                if(result==1)fresh.instrument="sana";
                else if(result==2)fresh.instrument="salamander";
                else if(result<300){fresh.instrument="gm";fresh.gmProgram=result-100;}
                else{
                    fresh.instrument=names[result-301];fresh.samplePatch=ids[result-301];
                    fresh.sampleSwitch=sampleDefaultSwitch(fresh.instrument,fresh.samplePatch);
                }
                Comparison next(*t);next.layers[i]=fresh;
                if(safe->load(next))safe->refresh();
            });
    }
    void addMenu(){
        if(!target())return;
        PopupMenu m;m.addItem(1,"SANA 8BIT");m.addItem(2,"Salamander Grand Piano");
        m.addItem(3,String::fromUTF8("GM   ·   Music Box"));m.addItem(4,String::fromUTF8("GM   ·   Warm Pad"));
        m.addSeparator();m.addItem(5,ko("Browser에서 찾기…"));
        StringArray ids;int count=0;
        for(const auto& t:studio.project.tracks){
            InstrumentLayer l;
            if(t.reference||!layerPatch(t,l))continue;
            if(!count++)m.addSectionHeader(ko("트랙의 기본 음색 복사"));
            ids.add(t.id);m.addItem(9+ids.size(),displayText(t.name)+"   ·   "+voiceName(t));
        }
        m.showMenuAsync(PopupMenu::Options().withTargetComponent(&add),
            [safe=SafePointer<LayerPanel>(this),id=trackId,ids](int choice){
                if(!safe||!choice||id!=safe->trackId||!safe->target())return;
                auto& s=safe->studio;
                if(choice==5){s.openBrowser();return;}
                Track patch;
                if(choice>=10){
                    s.audio.captureStates(s.project);
                    const auto& tracks=s.project.tracks;
                    auto it=std::find_if(tracks.begin(),tracks.end(),[&](const auto& t){return t.id==ids[choice-10];});
                    if(it==tracks.end())return;
                    patch=*it;
                }else{
                    patch.instrument=choice==1?"sana":choice==2?"salamander":"gm";
                    patch.gmProgram=choice==3?10:89;
                }
                if(s.addInstrumentLayer(patch)&&safe)safe->refresh();
            });
    }
public:
    explicit LayerPanel(Studio& s):studio(s){
        button(browse);button(add);button(calibrate);button(headroom,true);button(reset);button(play);button(edit);
        headroom.setTooltip(ko("레이어 수만큼 전체 레벨 보정\n2개 −3 dB   ·   4개 −6 dB"));
        calibrate.setTooltip(ko("기본 음색과 추가 Layer를 같은 세기로 측정\n트랙 페이더는 유지"));
        reset.setTooltip(ko("Brightness, Texture, Length, Space 초기화"));
        browse.onClick=[this]{studio.openBrowser();};
        edit.onClick=[this]{if(target())studio.openInstrument();};
        add.onClick=[this]{addMenu();};
        const char* choices[]={"+ SANA 8BIT","+ Music Box","+ Warm Pad","+ Piano"};
        for(int k=0;k<4;++k){
            auto& quickAdd=quick[k];button(quickAdd);quickAdd.setButtonText(choices[k]);
            quickAdd.setComponentID("quickLayer"+String(k));
            quickAdd.onClick=[this,k]{
                auto* t=target();if(!t||!t->layers.empty())return;
                Track extra;extra.instrument=k==0?"sana":k==3?"salamander":"gm";
                extra.gmProgram=k==1?10:k==2?89:0;
                if(studio.addInstrumentLayer(extra))refresh();
            };
        }
        headroom.onClick=[this]{change(0,false,[this](Track& t){t.tone.headroom=headroom.getToggleState();});};
        play.onClick=[this]{hear(keys.pitch);};
        calibrate.onClick=[this]{
            if(!target())return;
            studio.audio.captureStates(studio.project);
            auto copy=*target();const int count=matchLayerLevels(copy,studio.audio);
            if(count)change(0,false,[&](Track& t){
                t.tone.main.db=copy.tone.main.db;
                for(size_t k=0;k<t.layers.size();++k)t.layers[k].mix.db=copy.layers[k].mix.db;
            });
            notice=ko("측정 완료  ")+String(count)+ko("개");
            if(count!=(int)copy.layers.size()+1)notice+=ko("   미측정 음색 유지");
            repaint();
        };
        reset.onClick=[this]{change(0,true,[](Track& t){
            t.tone.brightness=t.tone.texture=0;t.tone.length=1;t.space=.15f;
        });};
        for(int i=0;i<4;++i){
            setupRow(i);
            slider(macro[i],"macro"+String(i),i==0?-100:i==2?10:0,i==2?200:100,1,i==2?100:i==3?15:0,53);
            macro[i].setTextValueSuffix("%");
            macro[i].onValueChange=[this,i]{
                change(0,i==2,[&](Track& t){
                    (i==0?t.tone.brightness:i==1?t.tone.texture:i==2?t.tone.length:t.space)=(float)(macro[i].getValue()/100.);
                });
            };
        }
        macro[0].setTooltip(ko("고음의 밝기"));
        macro[1].setTooltip(ko("부드러운 Saturation"));
        macro[2].setTooltip(ko("파트 안에서 MIDI 음표를 재생할 길이"));
        macro[3].setTooltip(ko("트랙 Reverb"));
        for(auto* btn:{&presets,&keyMode,&velMode,&a,&b,&copy,&patch,&remove,&chip,&clearRange})button(*btn);
        presets.onClick=[this]{studio.openPresets();};
        presets.setTooltip(ko("프리셋 라이브러리 열기"));
        a.setComponentID("layerA");b.setComponentID("layerB");copy.setComponentID("layerCopy");
        a.onClick=[this]{swapSound(false);};b.onClick=[this]{swapSound(true);};
        copy.onClick=[this]{if(auto* t=target()){
            other.emplace(*t);notice=second?ko("A에 설정 복사됨"):ko("B에 설정 복사됨");repaint();
        }};
        for(auto* btn:{&a,&b})btn->setTooltip(ko("창을 닫거나 트랙을 바꾸기 전까지 두 설정 비교\n현재 선택한 설정만 프로젝트에 저장"));
        copy.setTooltip(ko("현재 설정으로 반대쪽 덮어쓰기"));
        keyMode.onClick=[this]{velocity=false;refresh();};
        velMode.onClick=[this]{velocity=true;refresh();};
        patch.onClick=[this]{replaceMenu();};
        remove.setComponentID("layerDelete");remove.onClick=[this]{
            if(!focus)return;
            change(focus,true,[this](Track& t){
                t.layers.erase(t.layers.begin()+focus-1);
                if(t.layers.empty()){t.tone.main.solo=false;t.tone.main.mute=false;}
            });
        };
        chip.setComponentID("editChip");chip.onClick=[this]{showChip();};
        chip.setTooltip(ko("선택한 SANA 8BIT의 파형과 Envelope 편집"));
        clearRange.setTooltip(ko("선택한 Layer의 Pitch, 음역, Velocity, 지연 초기화"));
        clearRange.onClick=[this]{if(focus)change(focus,true,[this](Track& t){
            auto& l=t.layers[focus-1];l.transpose=l.low=l.velocityCurve=l.velocityFade=l.delayMs=0;
            l.high=l.velocityHigh=127;l.velocityLow=1;
        });};
        addAndMakeVisible(keys);keys.play=[this](int n){hear(n);};
        slider(strength,"previewVelocity",1,127,1,96,38);
        strength.setValue(96,dontSendNotification);strength.onValueChange=[this]{syncZones();};
        strength.setTooltip(ko("건반 미리 듣기 세기\n선택한 음표와 세기가 통과하는 줄을 색상으로 표시"));
        addChildComponent(dim);
        add.setColour(TextButton::buttonColourId,accent);add.setColour(TextButton::textColourOffId,bg);
        setWantsKeyboardFocus(true);setSize(1040,636);refresh();startTimerHz(24);
    }
    ~LayerPanel()override{stopTimer();setMonitor(-1);hideChip();}
    void visibilityChanged()override{updateMeters();}
    bool keyPressed(const KeyPress& key)override{
        if(synth){if(key==KeyPress::escapeKey)hideChip();return !(key.getModifiers().isCommandDown()&&key.getKeyCode()=='S');}
        if(key==KeyPress::spaceKey){studio.togglePlayback();return true;}
        if(key==KeyPress::returnKey){hear(keys.pitch);return true;}
        if(!key.getModifiers().isAnyModifierKeyDown()&&key.getKeyCode()=='A'){swapSound(false);return true;}
        if(!key.getModifiers().isAnyModifierKeyDown()&&key.getKeyCode()=='B'){swapSound(true);return true;}
        if(key.getModifiers().isCommandDown()&&key.getKeyCode()=='Z'){
            if(key.getModifiers().isShiftDown())studio.redo();else studio.undo();refresh();return true;
        }
        if(key==KeyPress::upKey||key==KeyPress::downKey){
            if(lastCount>0){focus=jlimit(0,lastCount,focus+(key==KeyPress::upKey?-1:1));refresh();}
            return true;
        }
        return false;
    }
    void mouseDown(const MouseEvent& e)override{
        if(!target()||synth||!e.mods.isLeftButtonDown())return;
        if(e.y<top(0)||e.y>=top(4))return;
        const int i=(e.y-top(0))/rowHeight;
        if(i>lastCount){if(i==lastCount+1)addMenu();return;}
        focus=i;notice.clear();refresh();
    }
    void mouseDoubleClick(const MouseEvent& e)override{
        if(!target()||synth||e.y<top(0)||e.y>=top(4)||e.x>=levelX()-64)return;
        const int i=(e.y-top(0))/rowHeight;
        if(i==0){
            focus=0;refresh();
            if(chip.isVisible())showChip();else studio.openInstrument();
        }
        else if(i<=lastCount){
            focus=i;refresh();
            if(chip.isVisible())showChip();else replaceMenu();
        }
    }
    void resized()override{
        const int w=getWidth(),h=getHeight(),x=zoneX(),lx=levelX(),px=panX(),end=zoneEnd();
        rowHeight=(details()-top(0)-(small()?44:61))/4;
        const int title=small()?9:12;
        add.setBounds(w-99,title,82,29);browse.setBounds(w-198,title,91,29);
        presets.setBounds(w-287,title,81,29);
        a.setBounds(w-445,title,34,29);b.setBounds(w-406,title,34,29);copy.setBounds(w-366,title,62,29);
        keyMode.setBounds(x,top(0)-32,52,25);velMode.setBounds(x+56,top(0)-32,79,25);
        for(int i=0;i<4;++i){
            auto& r=rows[i];const int y=top(i)+(rowHeight-30)/2;
            r.mute.setBounds(lx-62,y,26,27);r.solo.setBounds(lx-32,y,26,27);
            r.db.setBounds(lx,y,px-lx-6,27);r.pan.setBounds(px,y,x-px-8,27);
            zones[i].setBounds(x,y-1,end-x,29);
            if(!i)continue;
            int dx=19;
            for(auto* slider:{&r.transpose,&r.low,&r.high,&r.soft,&r.hard,&r.fade,&r.curve,&r.offset}){
                int width=slider==&r.curve?step()+4:step();
                slider->setBounds(dx,details()+(small()?30:38),jmin(86,width-6),29);
                dx+=width;
            }
        }
        const int buttonW=jmin(158,(w-56)/4);
        for(int n=0;n<4;++n)quick[n].setBounds((w-4*buttonW)/2+n*buttonW+3,quickY(),buttonW-6,29);
        edit.setBounds(w-104,top(0)+(rowHeight-30)/2,86,27);
        const int bottom=details()-7;
        keys.setBounds(x,keyTop(),end-x,bottom-keyTop());
        play.setBounds(w-104,keyTop()+(bottom-keyTop()-28)/2,86,28);
        strength.setBounds(lx,keyTop()+(bottom-keyTop()-28)/2,x-lx-10,28);
        const int right=19+8*step()+9;
        const int dy=details()+(small()?30:38);
        clearRange.setBounds(right,details()+(small()?3:6),56,24);
        remove.setBounds(right+62,details()+(small()?3:6),48,24);
        patch.setBounds(right,dy,82,29);chip.setBounds(right+88,dy,61,29);
        const int width=(w-30)/4;
        for(int i=0;i<4;++i)macro[i].setBounds(18+i*width,macroY()+(small()?26:31),width-14,29);
        headroom.setBounds(18,h-44,107,30);calibrate.setBounds(132,h-44,104,30);
        reset.setBounds(w-98,h-44,80,30);
        dim.setBounds(getLocalBounds());if(synth)synth->setCentrePosition(w/2,h/2);
    }
    void paint(Graphics& g)override{
        g.fillAll(bg);const int w=getWidth(),x=zoneX(),lx=levelX(),px=panX(),end=zoneEnd();
        auto label=[&](String s,int l,int y,int width,int h,Colour c,int size=14,bool bold=false){
            if(width<=0)return;
            g.setFont(FontOptions((float)size,bold?Font::bold:Font::plain));g.setColour(c);
            g.drawText(s,l,y,width,h,Justification::centredLeft,true);
        };
        auto* t=studio.track();
        const int title=small()?7:10;
        label("LAYER",17,title,77,34,accent,18,true);
        label(t?displayText(t->name):ko("트랙 없음"),98,title,w-552,34,ink,16);
        if(!active||!t){
            auto why=t&&t->frozenFile.isNotEmpty()?ko("편집하려면 Freeze를 해제하세요."):
                     studio.busy()||studio.audio.isRecording()||studio.audio.midiRecording()?ko("녹음과 내보내기가 끝난 뒤 편집할 수 있습니다."):
                     ko("악기를 겹쳐 연주할 MIDI 트랙을 선택하세요.");
            label(why,22,85,w-44,46,muted,16);return;
        }
        const int caption=top(0)-33;
        label(ko("음색"),19,caption,76,26,muted);
        label("Level   dB",lx+4,caption,100,26,muted);label("Pan",px+4,caption,74,26,muted);
        label(velocity?ko("강약 범위"):ko("입력 음역"),end+14,caption,88,26,muted);
        const int count=jmin(3,(int)t->layers.size());
        for(int i=0;i<=count;++i){
            const int y=top(i);const auto c=trackColour(i);
            const bool picked=i==focus;
            auto box=Rectangle<float>(12,(float)y,(float)w-24,(float)rowHeight-4);
            g.setColour(picked?panel.interpolatedWith(c,.105f):panel);g.fillRoundedRectangle(box,4);
            if(picked){g.setColour(c.withAlpha(.45f));g.drawRoundedRectangle(box,4,1);}
            g.setColour(passes(*t,i)?c:c.withAlpha(.21f));g.fillRect(16,y+6,3,rowHeight-16);
            const int meterY=y+(rowHeight-30)/2+29;
            const int meterW=px-lx-13;
            g.setColour(bg.darker(.35f));g.fillRect(lx+4,meterY,meterW,3);
            g.setColour(meters[i]>=1.f?trackColour(5):c);
            g.fillRect(lx+4,meterY,roundToInt(meters[i]*meterW),3);
            label(i?String("0")+String(i):String("MAIN"),25,y+2,lx-91,(rowHeight-5)/2,c,12,true);
            auto name=i?layerName(t->layers[(size_t)i-1]):voiceName(*t);
            if(lx<271&&name=="Salamander Grand Piano")name="Salamander";
            label(name,25,y+rowHeight/2-4,lx-90,rowHeight/2-1,ink,w<912?13:15);
            if(i){
                const auto& layer=t->layers[i-1];
                auto range=velocity?String(layer.velocityLow)+" - "+String(layer.velocityHigh)
                                   :pitchName(layer.low)+" - "+pitchName(layer.high);
                label(range,end+11,y-2,88,rowHeight,passes(*t,i)?ink:ink.withAlpha(.55f),13);
            }
        }
        if(count<3){
            auto left=top(count+1);
            g.setColour(line.withAlpha(.6f));g.drawHorizontalLine(left+rowHeight/2,140.f,(float)w-21);
            label(ko("+ 음색 추가"),25,left,108,rowHeight,muted);
        }
        label(pitchName(keys.pitch),20,keyTop(),58,details()-keyTop()-7,ink,15,true);
        label("Velocity",lx-70,keyTop(),70,details()-keyTop()-7,muted,14);
        const int y=details();
        const bool layerSelected=focus>0&&focus<=count;
        if(layerSelected||chip.isVisible()){
            g.setColour(panel);g.fillRoundedRectangle(12.f,(float)y,(float)w-24,(float)macroY()-y-5,4);
        }
        if(layerSelected){
            const char* fields[]{"Pitch","Key Min","Key Max","Vel Min","Vel Max","Fade","Curve","Time ms"};
            int dx=19;
            for(int k=0;k<8;++k){
                label(fields[k],dx+1,y+(small()?1:4),step()-2,28,trackColour(focus),13);
                dx+=step()+(k==6?4:0);
            }
        }else if(chip.isVisible()){
            label(ko("MAIN · SANA 8BIT"),22,y,w-134,macroY()-y-5,muted);
        }
        const int width=(w-30)/4;
        const char* titles[]{"Brightness","Texture","Length","Space"};
        for(int i=0;i<4;++i)label(titles[i],20+width*i,macroY()+(small()?1:5),width-16,25,ink,14);
        label(notice,248,getHeight()-45,w-355,32,muted);
    }
};
}
bool Studio::applyMainChip(const String& state) {
    if(!editable(*this)||track()->instrument!="sana")return false;
    auto* current=audio.processor(selectedTrack);
    if(!current)return false;
    // Only close the editor that owns this processor. An unrelated F4 window
    // can stay open, and its live changes must survive the restore pass.
    auto* editor=current->getActiveEditor();
    if(editor){
        auto view=instrumentViews.find(track()->id);
        if(view==instrumentViews.end()||view->second.window->getContentComponent()!=editor)return false;
        instrumentViews.erase(view);
    }
    audio.captureStates(project);
    auto candidate=project;
    candidate.tracks[(size_t)selectedTrack].pluginState=state;
    auto error=audio.setProject(candidate,true);
    if(!audio.processor(selectedTrack)){
        audio.setProject(project,true);
        if(error.isNotEmpty())showError(error);
        return false;
    }
    // The original snapshot is already in project. Do not capture the newly
    // loaded processor into the history entry while another editor is open.
    recordUndo();
    track()->pluginState=state;
    changed(true);
    return true;
}
bool Studio::addInstrumentLayer(const Track& patch){
    if(!editable(*this)||track()->layers.size()>=3)return false;
    InstrumentLayer layer;
    if(!layerPatch(patch,layer)){showStatus(ko("이 음색은 기본 악기에서만 사용할 수 있습니다."));return false;}
    layer.mix.db=-6.f;
    // Avoid adding an unavailable sample or plug-in, or committing a failed edit to history.
    auto candidate=project;
    candidate.tracks[(size_t)selectedTrack].layers.push_back(layer);
    const auto error=audio.setProject(candidate);
    if(error.isNotEmpty()&&!audio.layerReady(selectedTrack)){
        audio.setProject(project);
        showError(error);return false;
    }
    checkpoint();track()->layers.push_back(std::move(layer));
    dirty=true;refreshInspector();arrangement.repaint();piano.repaint();return true;
}
Component* makeLayers(Studio& studio){return new LayerPanel(studio);}
}
