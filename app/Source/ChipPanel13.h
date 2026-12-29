#pragma once
#include "Appearance.h"
#include "WaveMemory16.h"
#include "PluginProcessor.h"
#include "DSP/Waveforms.h"

namespace hw::chip13 {
using namespace juce;
inline String label(const char* s){return String::fromUTF8(s);}

// SANA stores a flat list of parameter values. Patch a private copy so a
// cancelled edit cannot touch the playing synth or erase unexposed settings.
inline String encodeState(const XmlElement& xml){
    MemoryBlock b;
    AudioProcessor::copyXmlToBinary(xml,b);
    return b.toBase64Encoding();
}

inline std::unique_ptr<XmlElement> readState(const String& saved){
    auto synth=std::make_unique<PluginProcessor>();
    MemoryBlock data;
    if(saved.isEmpty()){
        *synth->chipOscParameters.Attack=.003f;
        *synth->chipOscParameters.Release=.04f;
        synth->getStateInformation(data);
    }else{
        // Check JUCE's length prefix before asking MemoryBlock to allocate.
        auto dot=saved.indexOfChar('.');
        if(dot<1||dot>5||!saved.substring(0,dot).containsOnly("0123456789"))return {};
        int bytes=saved.substring(0,dot).getIntValue();
        if(bytes<10||bytes>32768||saved.length()!=dot+1+(bytes*8+5)/6||
           !data.fromBase64Encoding(saved)||data.toBase64Encoding()!=saved)return {};
        auto* raw=static_cast<const char*>(data.getData());
        if(ByteOrder::littleEndianInt(raw+4)!=static_cast<uint32>(bytes-9)||raw[bytes-1]!=0||
           !CharPointer_UTF8::isValidString(raw+8,bytes-9))return {};
        auto body=String::fromUTF8(raw+8,bytes-9);
        if(body.contains("<!")||body.containsChar('&')||body.getNumBytesAsUTF8()!=size_t(bytes-9))return {};
    }
    auto xml=AudioProcessor::getXmlFromBinary(data.getData(),(int)data.getSize());
    if(!xml||!xml->hasTagName("SimpleSynthParameters")||xml->getNumChildElements()!=0)return {};
    for(auto* p:synth->getParameters()){
        auto* param=dynamic_cast<RangedAudioParameter*>(p);
        if(!param)return {};
        const auto& id=param->paramID;
        const auto& attr=xml->getStringAttribute(id);
        auto cursor=attr.getCharPointer();
        double v=CharacterFunctions::readDoubleValue(cursor);
        const auto& range=param->getNormalisableRange();
        if(attr.isEmpty()||!cursor.isEmpty()||!std::isfinite(v)||
           v<range.start-1.e-6||v>range.end+1.e-6||(range.interval==1.f&&std::floor(v)!=v))return {};
        // The pattern type table has four entries even though SANA's generic
        // integer parameter accepts a larger range.
        if(id.startsWith("WavePattern")&&!id.startsWith("WavePatternType")&&v>3)return {};
    }
    return xml;
}

struct Controls {
    bool operator==(const Controls&)const=default;
    int wave=0,voicing=0;
    bool vibrato=false,pattern=false;
    std::array<int,32> memory{};
    // Level, Glide, Depth, Attack, Decay, Sustain, Release.
    std::array<double,7> values{};
    static constexpr const char* keys[]{"VOLUME","STEP_TIME","VIBRATO_DEPTH",
        "AMPENV_ATTACK","AMPENV_DECAY","AMPENV_SUSTAIN","AMPENV_RELEASE"};
    static Controls fromXml(const XmlElement& xml){
        Controls c;
        c.wave=xml.getIntAttribute("OSC_WAVE_TYPE");c.voicing=xml.getIntAttribute("VOICING_TYPE");
        c.vibrato=xml.getBoolAttribute("VIBRATO_ENABLE");c.pattern=xml.getBoolAttribute("PATTERN_ENABLE");
        for(int i=0;i<32;++i)c.memory[i]=xml.getIntAttribute("w"+String(i));
        for(int i=0;i<7;++i)c.values[i]=xml.getDoubleAttribute(keys[i]);
        return c;
    }
    bool writeTo(XmlElement& xml)const{
        const auto previous=fromXml(xml);
        bool changed=false;
        auto set=[&](const String& key,int value,int old){
            if(value!=old){xml.setAttribute(key,value);changed=true;}
        };
        set("OSC_WAVE_TYPE",wave,previous.wave);set("VOICING_TYPE",voicing,previous.voicing);
        set("VIBRATO_ENABLE",vibrato,previous.vibrato);set("PATTERN_ENABLE",pattern,previous.pattern);
        for(int i=0;i<32;++i)set("w"+String(i),memory[i],previous.memory[i]);
        for(int i=0;i<7;++i){
            double step=i==0?.01:.0001;
            if(std::abs(values[i]-previous.values[i])>step*.51){
                xml.setAttribute(keys[i],values[i]);changed=true;
            }
        }
        return changed;
    }
};

enum class Transform { left, right, reverse, invert, smooth, normalize };

// One period of SANA's 4-bit wavetable. Read neighbours from the unmodified
// table, including across the wrap point. Never normalise a constant signal.
inline Cells transform(const Cells& source,Transform op){
    auto out=source;
    switch(op){
        case Transform::left:std::rotate(out.begin(),out.begin()+1,out.end());break;
        case Transform::right:std::rotate(out.begin(),out.end()-1,out.end());break;
        case Transform::reverse:std::reverse(out.begin(),out.end());break;
        case Transform::invert:for(auto& x:out)x=15-jlimit(0,15,x);break;
        case Transform::smooth:
            for(int i=0;i<32;++i)out[i]=jlimit(0,15,(source[(i+31)%32]+2*source[i]+source[(i+1)%32]+2)/4);
            break;
        case Transform::normalize:{
            const auto [lo,hi]=std::minmax_element(source.begin(),source.end());
            if(*hi>*lo)for(auto& x:out)x=roundToInt(15.*(x-*lo)/(*hi-*lo));
            break;
        }
    }
    return out;
}
inline void lineToCell(Cells& cells,int from,int level,int to,int end){
    if(from!=to){
        const int step=from<to?1:-1;
        for(int x=from;x!=to;x+=step)cells[x]=roundToInt(level+double(end-level)*(x-from)/(to-from));
    }
    cells[to]=end;
}

// Each comparison slot has independent, bounded history. The project history
// receives exactly one change on Apply, regardless of how many strokes we draw.
struct Draft {
    std::vector<Controls> entries;
    size_t index=0;
    const Controls& current()const{return entries[index];}
    bool canUndo()const{return index>0;}
    bool canRedo()const{return index+1<entries.size();}
    void record(const Controls& c){
        if(!entries.empty()&&current()==c)return;
        if(canRedo())entries.resize(index+1);
        if(entries.size()==65)entries.erase(entries.begin());
        entries.push_back(c);index=entries.size()-1;
    }
};

class OscillatorView final : public Component, public SettableTooltipClient {
    int index=0,prev=-1,prevY=0;
    bool straight=false;
    Cells before{};
    bool editable()const{return index==16&&isEnabled();}
    // Draw two periods of the selected oscillator. This is a static shape,
    // independent of transport, note events or the audio thread.
    float shape(Waveforms& f,int pixel)const{
        constexpr float delta=MathConstants<float>::twoPi/144.f;
        float angle=(pixel%144)*delta;
        switch(index){
            case 0:return f.nesSquare(angle);   case 1:return f.nesSquare25(angle);
            case 2:return f.nesSquare125(angle);case 3:return f.nesTriangle(angle);
            case 4:return f.longNoise(delta);   case 5:return f.shortNoise(delta);
            case 6:return f.square(angle);      case 7:return f.square25(angle);
            case 8:return f.square125(angle);   case 9:return f.triangle(angle);
            case 10:return f.sine(angle);       case 11:return f.saw(angle);
            case 12:return f.noise(delta);      case 13:return f.roughSine(angle);
            case 14:return f.roughSaw(angle);   case 15:return f.lobitNoise(delta);
            default:return 0;
        }
    }
    void drawAt(Point<int> p){
        if(!editable())return;
        auto col=jlimit(0,31,p.x*32/getWidth()),value=15-jlimit(0,15,p.y*16/getHeight());
        if(straight)cells=before;
        if(prev>=0)lineToCell(cells,prev,prevY,col,value);
        else cells[col]=value;
        if(prev<0||!straight){prev=col;prevY=value;}
        repaint();
        if(onDraw)onDraw(col,value);
    }
public:
    Cells cells{};
    std::function<void(int,int)> onDraw;
    std::function<void()> onFinish;
    void display(int i,bool pattern){
        index=i;prev=-1;setEnabled(!pattern);
        setMouseCursor(editable()?MouseCursor::CrosshairCursor:MouseCursor::NormalCursor);
        setTooltip(editable()?label("드래그로 파형 그리기\nShift를 누른 채 드래그하면 직선으로 그립니다."):String());
        repaint();
    }
    void mouseDown(const MouseEvent& e)override{
        if(!editable()||!e.mods.isLeftButtonDown())return;
        before=cells;straight=e.mods.isShiftDown();prev=-1;drawAt(e.getPosition());
    }
    void mouseDrag(const MouseEvent& e)override{if(prev>=0)drawAt(e.getPosition());}
    void mouseUp(const MouseEvent&)override{if(prev>=0&&onFinish)onFinish();prev=-1;}
    void paint(Graphics& g)override{
        using namespace studio_ui;
        const float w=(float)getWidth(),h=(float)getHeight();
        g.fillAll(bg);
        if(!isEnabled()){
            g.setColour(muted);g.setFont(FontOptions(14.f));
            g.drawText(label("Wave Pattern 사용 중"),getLocalBounds(),Justification::centred);return;
        }
        g.setColour(line.withAlpha(.65f));
        for(int i=1;i<8;++i)g.drawVerticalLine(roundToInt(w*i/8),0,h);
        g.drawHorizontalLine(getHeight()/2,0,w);
        g.setColour(accent);
        if(index==16){
            g.setColour(line.withAlpha(.38f));
            for(int i=1;i<16;++i)g.drawHorizontalLine(roundToInt(h*i/16),0,w);
            for(int i=0;i<32;++i){
                float top=h*(15-jmin(15,cells[i]))/16.f;
                auto r=Rectangle<float>(w*i/32.f+.5f,top,w/32.f-1.f,h-top);
                g.setColour(accent.withAlpha(.32f));g.fillRect(r);
                g.setColour(accent);g.fillRect(r.withHeight(2.f));
            }
        }else{
            Waveforms f;Path path;
            for(int i=0;i<288;++i){
                float y=h*(.5f-.33f*shape(f,i));
                if(i==0)path.startNewSubPath(0,y);else path.lineTo(w*i/287.f,y);
            }
            g.strokePath(path,PathStrokeType(1.7f,PathStrokeType::curved));
        }
        g.setColour(line);g.drawRect(getLocalBounds());
    }
};

class Panel final : public Component {
    String original,status;
    bool primary=false,sliding=false;
    int slot=0;
    Draft drafts[2];
    TextButton bankA{"A"},bankB{"B"},copy{"A > B"},undo{label("실행 취소")},redo{label("다시 실행")},memory{"Memory"};
    std::array<TextButton,6> tools;
    TextButton library{label("파형 보관함")};
    File waveRoot;
    std::unique_ptr<waves::Shelf> shelf;
    std::vector<Component*> covered;

    std::optional<Cells> currentWave()const{
        if(!pattern.getToggleState()&&wave.getSelectedId()==17&&waves::valid(osc.cells))return osc.cells;
        return {};
    }
    void loadWave(const Cells& next,bool mixed=false){
        if(!waves::valid(next))return;
        osc.cells=next;
        pattern.setToggleState(false,dontSendNotification);
        wave.setSelectedId(17,dontSendNotification);
        sync();record();
        status=label(mixed?"파형 섞기 적용됨":"파형 불러옴");repaint();
    }
    void openShelf(){
        if(!shelf){
            shelf=std::make_unique<waves::Shelf>(waveRoot,[this](std::optional<Cells> next){
                shelf->setVisible(false);
                for(auto* item:covered)item->setVisible(true);
                covered.clear();
                if(next)loadWave(*next,shelf->isBlending());
                if(isShowing())grabKeyboardFocus();
            });
            addChildComponent(*shelf);
            shelf->setBounds(getLocalBounds());
        }
        if(shelf->isVisible())return;
        for(auto* item:getChildren())if(item->isVisible())covered.push_back(item);
        for(auto* item:covered)item->setVisible(false);
        shelf->open(slot,currentWave());
    }
    std::unique_ptr<XmlElement> initial;
    std::function<bool(const String&)> apply;
    std::function<void()> close;
    std::function<Result(const String&)> listen;
    TextButton audition{label("미리 듣기")};
    OscillatorView osc;
    ComboBox wave,voicing;
    ToggleButton vibrato{"Vibrato"},pattern{"Wave Pattern"};
    std::array<Slider,7> sliders;
    TextButton revert{label("원래대로")},cancel{label("취소")},commit{label("적용")};
    void initSlider(int i,const char* id,double lo,double hi,double start){
        auto& s=sliders[i];addAndMakeVisible(s);s.setComponentID(id);
        s.setName(String(id).substring(4));
        s.setSliderStyle(Slider::LinearHorizontal);
        s.setTextBoxStyle(Slider::TextBoxRight,false,88,26);
        s.setRange(lo,hi,i==0?.01:.0001);s.setDoubleClickReturnValue(true,start);
        s.setScrollWheelEnabled(false);
        if(i==0)s.setTextValueSuffix(" dB");
        else if(i==5){
            s.textFromValueFunction=[](double x){return String(x*100.,2)+"%";};
            s.valueFromTextFunction=[](const String& text){return text.getDoubleValue()/100.;};
        }else if(i!=2){
            s.setSkewFactorFromMidPoint(.14);
            s.textFromValueFunction=[](double x){return String(x,4)+" s";};
            s.valueFromTextFunction=[](const String& text){
                return text.getDoubleValue()*(text.trim().endsWithIgnoreCase("ms")?.001:1.);
            };
            s.setTooltip(label("초 단위로 입력하거나 뒤에 ms를 붙이세요."));
        }else s.setSkewFactorFromMidPoint(1.);
        s.updateText();
        s.onDragStart=[this]{sliding=true;};
        s.onDragEnd=[this]{sliding=false;record();};
        s.onValueChange=[this]{
            if(!sliding)record();
            else{status.clear();repaint();}
        };
    }
    Controls settings()const{
        Controls c;
        c.wave=wave.getSelectedItemIndex();c.voicing=voicing.getSelectedItemIndex();
        c.pattern=pattern.getToggleState();c.vibrato=vibrato.getToggleState();
        c.memory=osc.cells;
        for(int i=0;i<7;++i)c.values[i]=sliders[i].getValue();
        return c;
    }
    void updateActions(){
        undo.setEnabled(drafts[slot].canUndo());redo.setEnabled(drafts[slot].canRedo());
        bankA.setToggleState(!slot,dontSendNotification);bankB.setToggleState(slot!=0,dontSendNotification);
        copy.setButtonText(slot?"B > A":"A > B");
        const bool editing=wave.isEnabled()&&wave.getSelectedId()==17;
        memory.setToggleState(editing,dontSendNotification);
        for(auto& tool:tools)tool.setEnabled(editing);
        status.clear();repaint();
    }
    void record(){
        drafts[slot].record(settings());updateActions();
    }
    void travel(bool forward){
        auto& d=drafts[slot];
        if(forward?d.canRedo():d.canUndo()){
            if(forward)++d.index;else --d.index;
            restore(d.current());
        }
    }
    void select(int next){
        if(next==slot)return;
        slot=next;restore(drafts[slot].current());
    }
    void sync(){
        const bool running=pattern.getToggleState();
        wave.setEnabled(!running);osc.display(wave.getSelectedItemIndex(),running);
        sliders[1].setEnabled(voicing.getSelectedId()==3);
        sliders[2].setEnabled(vibrato.getToggleState());
        updateActions();
    }
    void restore(const Controls& c){
        wave.setSelectedItemIndex(c.wave,dontSendNotification);osc.cells=c.memory;
        voicing.setSelectedItemIndex(c.voicing,dontSendNotification);
        vibrato.setToggleState(c.vibrato,dontSendNotification);
        pattern.setToggleState(c.pattern,dontSendNotification);
        for(int i=0;i<7;++i)sliders[i].setValue(c.values[i],dontSendNotification);
        sync();
    }
    void dismiss(){auto fn=close;if(fn)fn();}
    void save(bool preview=false){
        if(!initial)return;
        const auto c=settings();
        if(c.wave<0||c.voicing<0)return;
        if(c.wave==16&&!c.pattern&&std::all_of(c.memory.begin(),c.memory.end(),[&](int x){return x==c.memory[0];})){
            status=label("파형을 그린 뒤 적용하세요.");repaint();return;
        }
        XmlElement updated(*initial);
        auto next=c.writeTo(updated)?encodeState(updated):original;
        if(preview){
            if(listen){
                const auto result=listen(next);
                status=result.failed()?result.getErrorMessage():String();
                repaint();
            }
            return;
        }
        auto fn=apply;
        SafePointer<Panel> safe(this);
        if(fn&&fn(next)){if(safe)safe->dismiss();return;}
        if(safe){safe->status=label("음색이 바뀌었습니다. 창을 다시 여세요.");safe->repaint();}
    }
    void drawEnvelope(Graphics& g){
        using namespace studio_ui;
        g.setColour(bg);g.fillRect(336,88,288,96);
        const auto duration=[&](int i){return 12.f+200.f*(float)sliders[i].getValue();};
        float scale=220.f/(duration(3)+duration(4)+duration(6));
        float a=342.f+duration(3)*scale,d=a+duration(4)*scale,s=176.f-80.f*(float)sliders[5].getValue();
        std::array<Point<float>,5> points{{{342,176},{a,96},{d,s},{d+56,s},{618,176}}};
        Path p;p.startNewSubPath(points[0]);g.setColour(line);
        for(int i=1;i<5;++i){
            if(i<4)g.drawVerticalLine(roundToInt(points[i].x),89,183);
            p.lineTo(points[i]);
        }
        g.setColour(trackColour(4));g.strokePath(p,PathStrokeType(1.7f,PathStrokeType::curved));
        for(int i=1;i<4;++i)g.fillRect(points[i].x-2,points[i].y-2,4.f,4.f);
        g.setColour(line);g.drawRect(336,88,288,96);
    }
public:
    Panel(const String& state,std::function<bool(const String&)> onApply,std::function<void()> onClose,std::function<Result(const String&)> onListen,bool main=false,File folder={})
        :original(state),primary(main),initial(readState(state)),apply(std::move(onApply)),close(std::move(onClose)),listen(std::move(onListen)){
        setName("SANA 8BIT");setComponentID("chipPanel13");setOpaque(true);setWantsKeyboardFocus(true);
        setSize(640,426);
        auto add=[this](Component& item,const char* id,int x,int y,int w,int h){
            item.setComponentID(id);item.setBounds(x,y,w,h);addAndMakeVisible(item);
            if(dynamic_cast<Button*>(&item))item.setWantsKeyboardFocus(false);
        };
        add(cancel,"chipCancel",initial?438:536,383,88,30);
        cancel.onClick=[this]{dismiss();};
        if(!initial){cancel.setButtonText(label("닫기"));return;}
        if(listen){
            add(audition,"chipListen",329,383,99,30);
            audition.setTooltip(label("Space로 편집 중인 SANA 한 음만 미리 듣기\n트랙의 FX, 음역과 강약 설정은 제외"));
            audition.onClick=[this]{save(true);};
        }
        add(commit,"chipApply",536,383,88,30);
        add(revert,"chipRevert",16,383,100,30);
        add(pattern,"chipPattern",483,6,141,28);
        pattern.setVisible(initial->getBoolAttribute("PATTERN_ENABLE"));
        add(bankA,"chipA",208,6,34,28);add(bankB,"chipB",247,6,34,28);
        add(copy,"chipCopy",286,6,60,28);
        add(undo,"chipUndo",358,6,66,28);add(redo,"chipRedo",430,6,66,28);
        for(auto* bank:{&bankA,&bankB})bank->setTooltip(label("창 안에서 A와 B를 비교합니다.\n적용할 때 선택한 쪽만 저장됩니다."));
        bankA.onClick=[this]{select(0);};bankB.onClick=[this]{select(1);};
        copy.setTooltip(label("반대쪽에 현재 음색을 복사합니다.\n복사한 쪽에서 Undo로 되돌릴 수 있습니다."));
        copy.onClick=[this]{drafts[1-slot].record(settings());status=slot?label("A에 복사됨"):label("B에 복사됨");repaint();};
        undo.setTooltip(label("현재 음색에서 마지막 편집 취소"));redo.setTooltip(label("취소한 편집 다시 실행"));
        undo.onClick=[this]{travel(false);};redo.onClick=[this]{travel(true);};
        waveRoot=folder==File()?File::getSpecialLocation(File::userApplicationDataDirectory)
            .getChildFile("Hwaddoru/Waveforms"):folder;
        add(library,"chipWaveLibrary",490,48,134,30);
        library.setTooltip(label("Memory 파형 저장, 불러오기, 섞기\n파형 코드 복사와 붙여넣기   Cmd/Ctrl+C · V"));
        library.onClick=[this]{openShelf();};
        add(memory,"chipMemory",16,334,96,29);
        memory.setTooltip(label("Waveform Memory로 전환\n32칸에 16단계로 파형을 그립니다."));
        memory.onClick=[this]{
            pattern.setToggleState(false,dontSendNotification);
            wave.setSelectedId(17,dontSendNotification);sync();record();
        };
        struct Tool {const char* id;const char* text;int width;Transform op;const char* hint;};
        const Tool specs[]{
            {"chipLeft","<",42,Transform::left,"왼쪽으로 한 칸 순환 이동"},
            {"chipRight",">",42,Transform::right,"오른쪽으로 한 칸 순환 이동"},
            {"chipReverse","좌우 반전",93,Transform::reverse,"파형의 순서를 뒤집습니다."},
            {"chipInvert","상하 반전",93,Transform::invert,"16단계의 높이를 위아래로 뒤집습니다."},
            {"chipSmooth","Smooth",99,Transform::smooth,"양옆의 값과 섞어 파형을 부드럽게 만듭니다."},
            {"chipNormalize","Normalize",107,Transform::normalize,"최저점을 0, 최고점을 15에 맞춥니다."}
        };
        int x=118;
        for(int i=0;i<6;++i){
            auto& button=tools[i];const auto& spec=specs[i];
            add(button,spec.id,x,334,spec.width,29);x+=spec.width+6;
            button.setButtonText(label(spec.text));button.setTooltip(label(spec.hint));
            button.onClick=[this,op=spec.op]{osc.cells=transform(osc.cells,op);osc.repaint();record();};
        }
        add(wave,"chipWave",86,48,218,30);
        add(osc,"chipScope",16,88,288,96);
        add(voicing,"chipVoicing",99,191,205,28);
        add(vibrato,"chipVibrato",14,290,85,28);
        wave.setName("Wave");voicing.setName("Voicing");
        for(const auto& name:OSC_WAVE_TYPES)
            wave.addItem(name.replace("_"," ").replace("Square","Square "),wave.getNumItems()+1);
        voicing.addItemList({"Poly","Mono","Portamento"},1);
        initSlider(0,"chipVolume",-32,8,-20);initSlider(1,"chipGlide",0,3,.5);
        initSlider(2,"chipDepth",0,12,.5);initSlider(3,"chipAttack",0,10,.003);
        initSlider(4,"chipDecay",0,10,0);initSlider(5,"chipSustain",0,1,1);
        initSlider(6,"chipRelease",0,10,.04);
        sliders[0].setBounds(99,257,205,28);sliders[1].setBounds(99,224,205,28);
        sliders[2].setBounds(99,290,205,28);sliders[2].setTooltip(label("Vibrato 깊이"));
        for(int i=3;i<7;++i)sliders[i].setBounds(416,191+33*(i-3),208,28);
        pattern.setTooltip(label("Wave Pattern을 끄면 파형 하나만 사용합니다."));
        pattern.onClick=vibrato.onClick=voicing.onChange=wave.onChange=[this]{sync();record();};
        osc.onDraw=[this](int col,int level){status=String(col+1)+" / 32    Level "+String(level);repaint(124,384,200,28);};
        osc.onFinish=[this]{record();};
        revert.onClick=[this]{restore(Controls::fromXml(*initial));record();};
        commit.onClick=[this]{save();};
        commit.setColour(TextButton::buttonColourId,studio_ui::selection);
        commit.setColour(TextButton::textColourOffId,studio_ui::accent);
        restore(Controls::fromXml(*initial));
        for(auto& draft:drafts)draft.record(settings());
    }
    bool keyPressed(const KeyPress& k)override{
        if(shelf&&shelf->isVisible()){shelf->keyPressed(k);return true;}
        if(k==KeyPress::spaceKey&&initial&&listen){save(true);return true;}
        if(k==KeyPress::escapeKey){dismiss();return true;}
        if(k==KeyPress::returnKey){if(initial)save();else dismiss();return true;}
        if(!initial)return false;
        const auto mods=k.getModifiers();
        if(mods.isCommandDown()&&!mods.isAltDown()&&!mods.isShiftDown()){
            if(k.getKeyCode()=='C'){
                if(auto shape=currentWave()){
                    SystemClipboard::copyTextToClipboard(waves::encode(*shape));status=label("파형 코드 복사됨");
                }else status=label("Memory 파형을 먼저 그리세요.");
                repaint();return true;
            }
            if(k.getKeyCode()=='V'){
                if(auto shape=waves::decode(SystemClipboard::getTextFromClipboard()))loadWave(*shape);
                else{status=label("올바른 파형 코드가 아닙니다.");repaint();}
                return true;
            }
        }
        if(k.getModifiers().isCommandDown()&&(k.getKeyCode()=='Z'||k.getKeyCode()=='Y')){
            travel(k.getModifiers().isShiftDown()||k.getKeyCode()=='Y');return true;
        }
        if(!k.getModifiers().isAnyModifierKeyDown()&&(k.getKeyCode()=='A'||k.getKeyCode()=='B')){
            select(k.getKeyCode()=='B'?1:0);return true;
        }
        return false;
    }
    void paint(Graphics& g)override{
        using namespace studio_ui;
        g.fillAll(panel);g.setColour(line);
        g.drawHorizontalLine(40,1,639);g.drawHorizontalLine(325,1,639);g.drawHorizontalLine(372,1,639);
        auto text=[&](String name,Colour color,int x,int y,int width,int size=14,bool bold=false){
            g.setFont(FontOptions((float)size,bold?Font::bold:Font::plain));
            g.setColour(color);g.drawText(name,x,y,width,28,Justification::centredLeft,true);
        };
        g.setColour(accent.withAlpha(.62f));g.drawRect(getLocalBounds());
        text("SANA 8BIT",accent,16,6,126,18,true);
        text(primary?"MAIN":"Layer",ink,144,6,60);
        if(!initial){
            text(label("저장된 SANA 음색을 읽을 수 없어 값을 변경하지 않았습니다."),warning,24,152,590);
            return;
        }
        g.setColour(line);g.drawVerticalLine(320,52,314);
        text("Wave",ink,16,49,68);text("Voicing",ink,16,191,80);
        text("Glide",ink.withAlpha(sliders[1].isEnabled()?1.f:.5f),16,224,80);
        text("Level",ink,16,257,80);
        text("Amp Envelope",ink,336,49,148,15,true);drawEnvelope(g);
        const char* titles[]{"Attack","Decay","Sustain","Release"};
        for(int i=0;i<4;++i)text(titles[i],ink,336,191+33*i,78);
        if(status.isNotEmpty())text(status,warning,124,384,200,12);
        else if(wave.isEnabled()&&wave.getSelectedId()==17)
            text(label("Shift + 드래그로 직선 그리기"),muted,124,384,200,13);
    }
};
}

namespace hw {
inline juce::Component* makeChipPanel13(const juce::String& initialState,
                                      std::function<bool(const juce::String&)> apply,
                                      std::function<void()> close,
                                      std::function<juce::Result(const juce::String&)> listen={},bool main=false,juce::File folder={}){
    return new chip13::Panel(initialState,std::move(apply),std::move(close),std::move(listen),main,std::move(folder));
}
// Headless check. The UI probe covers the actual callbacks and hit targets.
inline bool verifyChipPanel13(){
    using namespace chip13;
    Cells table{};
    lineToCell(table,7,15,2,5);
    for(int i=0;i<32;++i)if(table[i]!=(i>=2&&i<=7?2*i+1:0))return false;
    lineToCell(table,0,0,0,12);
    if(table[0]!=12||transform(table,Transform::left)[31]!=12||
       transform(transform(table,Transform::left),Transform::right)!=table||
       transform(transform(table,Transform::reverse),Transform::reverse)!=table||
       transform(transform(table,Transform::invert),Transform::invert)!=table)return false;
    const auto smoothed=transform(table,Transform::smooth);
    if(smoothed[31]!=3||smoothed[0]!=6||smoothed[1]!=4)return false;
    table.fill(5);
    if(transform(table,Transform::normalize)!=table)return false;
    table[5]=10;table[12]=7;const auto scaled=transform(table,Transform::normalize);
    if(scaled[0]!=0||scaled[5]!=15||scaled[12]!=6)return false;
    if(!waves::verifyStorage(scaled,smoothed))return false;
    Draft a,b;
    Controls test;
    a.record(test);b.record(test);test.wave=16;test.memory=scaled;
    a.record(test);a.record(test);
    if(a.entries.size()!=2||b.canUndo()||b.current().wave!=0)return false;
    b.record(a.current());--b.index;
    if(!b.canRedo()||b.current().wave!=0||a.current().wave!=16)return false;
    test.memory=smoothed;b.record(test);
    if(b.canRedo()||b.current().memory!=smoothed||a.current().memory!=scaled)return false;
    const auto before=a.current();
    auto mixed=before;
    mixed.memory=waves::blend(before.memory,b.current().memory,30);
    a.record(mixed);
    if(!a.canUndo()||a.entries.size()!=3||a.current()!=mixed||b.current()!=test)return false;
    --a.index;
    if(!a.canRedo()||a.current()!=before||b.current()!=test)return false;
    for(int i=0;i<100;++i){test.values[5]=i*.01;a.record(test);}
    if(a.entries.size()!=65||!a.canUndo()||a.canRedo())return false;
    auto base=readState({});
    if(!base||readState("bad")||readState("9999999999.x"))return false;
    auto init=Controls::fromXml(*base);
    if(std::abs(init.values[3]-.003)>1e-6||std::abs(init.values[6]-.04)>1e-6||init.writeTo(*base))return false;
    base->setAttribute("PITCH_STANDARD",442);
    base->setAttribute("VIBRATO_SPEED",4.75);
    base->setAttribute("w15",11);
    auto source=readState(encodeState(*base));
    if(!source)return false;
    auto changed=Controls::fromXml(*source);
    changed.wave=3;changed.voicing=1;changed.vibrato=true;changed.values[3]=.025;changed.memory[2]=13;
    if(!changed.writeTo(*source)||!readState(encodeState(*source)))return false;
    auto synth=std::make_unique<PluginProcessor>();
    juce::MemoryBlock block;juce::AudioProcessor::copyXmlToBinary(*source,block);
    synth->setStateInformation(block.getData(),(int)block.getSize());
    if(synth->chipOscParameters.OscWaveType->getIndex()!=3||
       std::abs(synth->chipOscParameters.Attack->get()-.025f)>1e-6f||
       synth->voicingParameters.VoicingSwitch->getIndex()!=1||
       !synth->vibratoParameters.VibratoEnable->get()||
       synth->optionsParameters.PitchStandard->get()!=442||
       std::abs(synth->vibratoParameters.VibratoSpeed->get()-4.75f)>1.e-6f||
       synth->waveformMemoryParameters.WaveSamplesArray[2]->get()!=13||
       synth->waveformMemoryParameters.WaveSamplesArray[15]->get()!=11)return false;
    source->setAttribute("OSC_WAVE_TYPE",17);
    if(readState(encodeState(*source)))return false;
    source->setAttribute("OSC_WAVE_TYPE",0);source->setAttribute("AMPENV_RELEASE","nan");
    return !readState(encodeState(*source));
}
}
