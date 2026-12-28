#include "Appearance.h"
#include <HwaddoruFonts.h>
namespace hw {
namespace {
juce::Typeface::Ptr regularTypeface() {
    static auto face=juce::Typeface::createSystemTypefaceFor(HwaddoruFonts::Galmuri11_ttf,HwaddoruFonts::Galmuri11_ttfSize);
    return face;
}
juce::Typeface::Ptr boldTypeface() {
    static auto face=juce::Typeface::createSystemTypefaceFor(HwaddoruFonts::Galmuri11Bold_ttf,HwaddoruFonts::Galmuri11Bold_ttfSize);
    return face;
}
}
Theme::Theme():studio_ui::LookAndFeel(regularTypeface(),boldTypeface()){}
}

namespace hw {
using namespace juce;
void Theme::drawButtonBackground(Graphics& g,Button& b,const Colour& c,bool over,bool down){
    const auto r=b.getLocalBounds().toFloat().reduced(.5f);
    const auto key=b.getProperties()["hwTool"].toString();
    if(!b.isEnabled())over=down=false;
    if(key.isNotEmpty()){
        const bool active=b.getToggleState();
        if(active||over||down||b.hasKeyboardFocus(false)||key=="field"||key=="inspect"){
            auto fill=active?Colour(0xff41465c):Colour(0xff3e3b50);
            if(active&&key=="record")fill=Colour(0xff683647);
            g.setColour(down?fill.darker(.3f):over?fill.brighter(.12f):fill);
            g.fillRoundedRectangle(r,3);
        }
        if(b.hasKeyboardFocus(false)){
            g.setColour(studio_ui::accent.withAlpha(.84f));g.drawRoundedRectangle(r,3,1);
        }
        if(active&&(key=="nav"||key=="playlist"||key=="inspect")){
            g.setColour(studio_ui::accent);
            g.fillRect(7,b.getHeight()-2,b.getWidth()-14,2);
        }
        return;
    }
    g.setColour(c.withMultipliedBrightness(down?.85f:over?1.14f:1.f).withMultipliedAlpha(b.isEnabled()?1.f:.60f));
    g.fillRoundedRectangle(r,3);
    g.setColour(b.hasKeyboardFocus(false)?studio_ui::accent:(b.getToggleState()||over)?studio_ui::accent.withAlpha(.65f):studio_ui::line.withAlpha(.62f));
    g.drawRoundedRectangle(r,3,1);
}
// The input level in the audio settings. JUCE paints unlit blocks at half strength,
// so a silent input looks like a full one.
void Theme::drawLevelMeter(Graphics& g,int width,int height,float level){
    constexpr int blocks=7;
    const int lit=roundToInt(blocks*jlimit(0.f,1.f,level));
    const auto step=(float)width/blocks;
    for(int i=0;i<blocks;++i){
        g.setColour(i>=lit?studio_ui::line.withAlpha(.5f):i==blocks-1?studio_ui::warning:studio_ui::accent);
        g.fillRoundedRectangle((float)i*step+1.f,2.f,step-2.f,(float)height-4.f,1.f);
    }
}
bool verifyLevelMeter(){
    Theme theme;
    auto lit=[&](float level,Colour colour){
        Image image(Image::ARGB,70,20,true,SoftwareImageType());
        {Graphics g(image);g.fillAll(studio_ui::bg);theme.drawLevelMeter(g,70,20,level);}
        int count=0;
        for(int i=0;i<7;++i)count+=image.getPixelAt(i*10+5,10)==colour;
        return count;
    };
    const auto normal=studio_ui::accent,loud=studio_ui::warning;
    return lit(0,normal)+lit(0,loud)==0&&lit(.5f,normal)==4&&lit(.5f,loud)==0&&
           lit(1.f,normal)==6&&lit(1.f,loud)==1&&lit(3.f,normal)==6&&lit(3.f,loud)==1;
}
// JUCE's own version lets a large icon run off the corner and under the text.
// Keep it inside the 80 px column that AlertWindow leaves beside the message.
void Theme::drawAlertBox(Graphics& g,AlertWindow& alert,const Rectangle<int>& area,TextLayout& text){
    const auto type=alert.getAlertType();
    if(type==MessageBoxIconType::NoIcon){studio_ui::LookAndFeel::drawAlertBox(g,alert,area,text);return;}
    const auto bounds=alert.getLocalBounds().reduced(1);
    g.fillAll(alert.findColour(AlertWindow::backgroundColourId)); // opaque window, corners included
    g.setColour(alert.findColour(AlertWindow::outlineColourId));
    g.drawRect(alert.getLocalBounds());
    const Rectangle<float> icon(22.f,26.f,40.f,40.f);
    const bool warning=type==MessageBoxIconType::WarningIcon;
    const auto tint=warning?studio_ui::warning:studio_ui::accent;
    Path shape;
    if(warning){
        shape.addTriangle(icon.getCentreX(),icon.getY(),icon.getRight(),icon.getBottom()-3,icon.getX(),icon.getBottom()-3);
        shape=shape.createPathWithRoundedCorners(4.f);
    }else shape.addEllipse(icon);
    g.setColour(tint.withAlpha(.22f));g.fillPath(shape);
    g.setColour(tint);g.strokePath(shape,PathStrokeType(1.5f));
    g.setFont(FontOptions(22.f,Font::bold));
    g.drawText(warning?"!":type==MessageBoxIconType::InfoIcon?"i":"?",icon.translated(0.f,warning?4.f:0.f),Justification::centred,false);
    g.setColour(alert.findColour(AlertWindow::textColourId));
    text.draw(g,{(float)bounds.getX()+80.f,30.f,(float)bounds.getWidth(),(float)(bounds.getHeight()-getAlertWindowButtonHeight()-20)});
}
void Theme::drawButtonText(Graphics& g,TextButton& b,bool over,bool down){
    const String key=b.getProperties()["hwTool"];
    if(key.isEmpty()){studio_ui::LookAndFeel::drawButtonText(g,b,over,down);return;}
    bool on=b.getToggleState();
    auto fg=on?studio_ui::accent:over?studio_ui::ink:Colour(0xffdedbed);
    if(key=="play")fg=on?Colour(0xff8dd894):studio_ui::ink;
    if(key=="record")fg=Colour(0xffff91a2);
    if(!b.isEnabled())fg=fg.withAlpha(.38f);
    auto r=b.getLocalBounds();
    g.setColour(fg);
    auto label=[&](Rectangle<int> area) {
        g.setFont(FontOptions(14.f));
        g.drawText(b.getButtonText(),area.reduced(2,0),Justification::centred,true);
    };
    if(key=="text"||key=="nav"||key=="field"){label(r);return;}
    bool withLabel=key=="inspect"||key=="playlist"||key=="loop";
    if(withLabel)label(r.withTrimmedLeft(22));
    const float x=withLabel?14.f:r.getWidth()*.5f,y=r.getHeight()*.5f;
    g.addTransform(AffineTransform::translation(std::floor(x),std::floor(y)));
    auto dots=[&](std::array<unsigned,8> icon){
        for(int row=0;row<8;++row)for(int col=0;col<8;++col)
            if(icon[(size_t)row]&(128u>>col))g.fillRect(col*2-8,row*2-8,2,2);
    };
    Path p;
    auto stroke=[&]{g.strokePath(p,PathStrokeType(1.55f,PathStrokeType::curved,PathStrokeType::rounded));};
    if(key=="play"){
        if(on)dots({0,102,102,102,102,102,102,0});
        else dots({64,112,124,127,127,124,112,64});
    }else if(key=="home")dots({0,130,142,190,190,142,130,0});
    else if(key=="stop")dots({0,126,126,126,126,126,126,0});
    else if(key=="record"){
        if(on)dots({0,126,126,126,126,126,126,0});
        else dots({60,126,255,255,255,255,126,60});
    }else if(key=="loop"){
        p.startNewSubPath(-7,0);p.lineTo(-7,-2);p.quadraticTo(-7,-4, -4,-4);p.lineTo(5,-4);
        p.startNewSubPath(2,-7);p.lineTo(5,-4);p.lineTo(2,-1);
        p.startNewSubPath(7,0);p.lineTo(7,2);p.quadraticTo(7,4,4,4);p.lineTo(-5,4);
        p.startNewSubPath(-2,1);p.lineTo(-5,4);p.lineTo(-2,7);stroke();
    }else if(key=="undo"||key=="redo"){
        if(key=="redo")g.addTransform(AffineTransform::scale(-1.f,1.f));
        dots({16,48,127,255,115,49,17,0});
    }else if(key=="search"){
        dots({60,66,66,66,66,60,6,3});
    }else if(key=="save"){
        dots({254,210,211,129,189,165,165,255});
    }else if(key=="star"){
        p.addStar({0,0},5,3.6f,8.f);stroke();
    }else if(key=="inspect"){
        g.drawRoundedRectangle(-7,-6,14,12,1.5,1.5f);g.drawLine(2,-6,2,6,1.6f);
    }else if(key=="playlist"){
        for(int i=0;i<3;++i){g.fillRect(-7,-6+5*i,2,2);g.fillRect(-3+3*(i%2),-6+5*i,10-3*(i%2),2);}
    }else if(key=="settings"){
        for(int i=0;i<3;++i){
            auto u=(float)(i*5-5),v=i==1?3.f:-2.f;
            g.drawLine(-7,u,7,u,1.25f);g.fillEllipse(v-2,u-2,4,4);
        }
    }else if(key=="more"){
        p.startNewSubPath(-3,-2);p.lineTo(0,1);p.lineTo(3,-2);stroke();
    }else if(key=="click"){
        p.startNewSubPath(-6,6);p.lineTo(-2,-6);p.lineTo(1,-6);p.lineTo(5,6);p.closeSubPath();
        p.startNewSubPath(-1,3);p.lineTo(6,-5);stroke();g.fillEllipse(3,-5,3,3);
    }
}
}
namespace hw {
void notice(juce::MessageBoxIconType icon,const juce::String& title,const juce::String& text,
            const juce::String& button,juce::Component* owner,std::function<void()> closed) {
    juce::AlertWindow::showMessageBoxAsync(icon,title,text,button,owner,
        juce::ModalCallbackFunction::create([closed=std::move(closed)](int){if(closed)closed();}));
}
void Notices::add(const juce::String& text) {
    if(texts.isEmpty()&&!open)juce::MessageManager::callAsync([weak=juce::WeakReference<Notices>(this)]{if(weak)weak->show();});
    texts.addIfNotAlreadyThere(text);
}
void Notices::after(std::function<void()> next) {
    if(texts.isEmpty()&&!open)next();else waiting=std::move(next);
}
void Notices::show() {
    constexpr int most=6;
    auto text=texts.joinIntoString("\n\n",0,most);
    if(texts.size()>most)text<<juce::String::fromUTF8("\n\n외 ")<<texts.size()-most<<juce::String::fromUTF8("개");
    texts.clear();open=true;
    notice(juce::MessageBoxIconType::WarningIcon,"Hwaddoru",text,{},nullptr,
        [weak=juce::WeakReference<Notices>(this)]{
            if(!weak)return;
            weak->open=false;
            if(!weak->texts.isEmpty())weak->show(); // Added while the box was up.
            else if(auto next=std::exchange(weak->waiting,{}))next();
        });
}
bool verifyNotice() {
    // Closes the box as soon as it is up, so one that blocks cannot hang the checks.
    struct Closer final : juce::Timer {
        int boxes=0;std::function<void()> opened;
        void timerCallback() override {
            auto& modal=*juce::ModalComponentManager::getInstance();
            if(modal.getNumModalComponents()==0)return;
            boxes+=modal.getNumModalComponents();if(opened)opened();
            modal.cancelAllModalComponents();
        }
    } closer;
    auto& modal=*juce::ModalComponentManager::getInstance();
    if(modal.getNumModalComponents()!=0)return false;
    Notices errors;juce::String order;
    errors.after([&]{order<<"now ";});
    closer.opened=[&]{
        order<<"box ";
        if(closer.boxes==1){errors.after([&]{order<<"last";});errors.add("late");}
    };
    closer.startTimer(20);
    errors.add("one");errors.add("two");errors.add("one");
    errors.after([&]{order<<"first ";});
    const bool returned=closer.boxes==0&&order=="now ";
    for(int i=0;i<250&&(modal.getNumModalComponents()!=0||!order.endsWith("last"));++i)
        juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    return returned&&closer.boxes==2&&order=="now box box last"&&modal.getNumModalComponents()==0;
}
}
