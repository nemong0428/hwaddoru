#include "Appearance.h"
#include "PixelIcons.h"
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
juce::Font galmuri(float height,bool bold){
    auto face=bold?boldTypeface():regularTypeface();
    if(face)return juce::Font(juce::FontOptions(face).withHeight(height));
    return juce::Font(juce::FontOptions(height,bold?juce::Font::bold:juce::Font::plain));
}
Theme::Theme():studio_ui::LookAndFeel(regularTypeface(),boldTypeface()){}
juce::Font Theme::getTextButtonFont(juce::TextButton&,int height){
    return galmuri(juce::jlimit(1.f,16.f,height*.6f));
}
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
void Theme::drawComboBox(Graphics& g,int w,int h,bool,int,int,int,int,ComboBox& b){
    const auto r=Rectangle<float>(.5f,.5f,w-1.f,h-1.f);
    g.setColour(b.findColour(ComboBox::backgroundColourId));g.fillRoundedRectangle(r,3);
    g.setColour(b.hasKeyboardFocus(true)?studio_ui::accent:b.findColour(ComboBox::outlineColourId));g.drawRoundedRectangle(r,3,1);
    g.setColour(studio_ui::muted.withMultipliedAlpha(b.isEnabled()?1.f:.4f));
    pixel::centred(g,pixel::down,w-14.f,h*.5f);
}
// This text names what the menu is for, so it must not look switched off.
void Theme::drawComboBoxTextWhenNothingSelected(Graphics& g,ComboBox& box,Label& label){
    g.setColour(box.findColour(ComboBox::textColourId).withMultipliedAlpha(box.isEnabled()?1.f:.5f));
    g.setFont(getLabelFont(label));
    g.drawFittedText(box.getTextWhenNothingSelected(),getLabelBorderSize(label).subtractedFrom(label.getLocalBounds()),
                     label.getJustificationType(),1,label.getMinimumHorizontalScale());
}
static void lit(TextButton& b,Colour colour){
    b.setColour(TextButton::buttonOnColourId,colour);b.setColour(TextButton::textColourOnId,studio_ui::bg);
}
void styleMute(TextButton& b){lit(b,studio_ui::warning);}
void styleSolo(TextButton& b){lit(b,studio_ui::trackColour(4));}
void Theme::drawToggleButton(Graphics& g,ToggleButton& b,bool over,bool){
    const auto opacity=b.isEnabled()?1.f:.4f;
    const Rectangle<int> box(2,b.getHeight()/2-7,14,14);
    g.setColour((b.getToggleState()?studio_ui::accent:studio_ui::control).withAlpha(opacity));g.fillRect(box);
    g.setColour((over||b.hasKeyboardFocus(false)?studio_ui::accent:studio_ui::line).withAlpha(opacity));g.drawRect(box);
    if(b.getToggleState()){g.setColour(studio_ui::bg);pixel::draw(g,pixel::tick,3.f,(float)box.getY()+2);}
    g.setColour(studio_ui::ink.withAlpha(opacity));g.setFont(galmuri(14.f));
    g.drawFittedText(b.getButtonText(),b.getLocalBounds().withTrimmedLeft(24),Justification::centredLeft,1,.86f);
}
void Theme::drawPopupMenuItem(Graphics& g,const Rectangle<int>& area,bool separator,bool active,bool highlighted,bool ticked,
                              bool subMenu,const String& text,const String& keys,const Drawable* icon,const Colour* colour){
    studio_ui::LookAndFeel::drawPopupMenuItem(g,area,separator,active,highlighted,false,false,text,keys,icon,colour);
    if(separator||(!ticked&&!subMenu))return;
    const auto normal=colour?*colour:findColour(PopupMenu::textColourId);
    g.setColour(highlighted&&active?findColour(PopupMenu::highlightedTextColourId):normal.withMultipliedAlpha(active?1.f:.5f));
    if(ticked&&!icon)pixel::centred(g,pixel::tick,area.getX()+13.f,(float)area.getCentreY());
    if(subMenu)pixel::centred(g,pixel::right,area.getRight()-11.f,(float)area.getCentreY());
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
    g.setColour(tint);
    if(warning)pixel::centred(g,{"....##....","....##....","...####...","...#..#...","..##..##..","..##..##..",".########.",".###..###.","##########","##########"},icon.getCentreX(),icon.getCentreY(),4);
    else if(type==MessageBoxIconType::InfoIcon)
        pixel::centred(g,{"..######..",".########.","####..####","##########","####..####","####..####","####..####","####..####",".########.","..######.."},icon.getCentreX(),icon.getCentreY(),4);
    else pixel::centred(g,{"..######..",".##....##.","###.##.###","######.###","#####.####","####.#####","##########","####.#####",".########.","..######.."},icon.getCentreX(),icon.getCentreY(),4);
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
        g.setFont(galmuri(14.f));
        g.drawFittedText(b.getButtonText(),area.reduced(2,0),Justification::centred,1,.86f);
    };
    if(key=="text"||key=="nav"||key=="field"){label(r);return;}
    bool withLabel=key=="inspect"||key=="playlist"||key=="loop";
    if(withLabel)label(r.withTrimmedLeft(22));
    const float x=withLabel?14.f:r.getWidth()*.5f,y=r.getHeight()*.5f;
    g.addTransform(AffineTransform::translation(std::floor(x),std::floor(y)));
    auto dots=[&](pixel::Rows icon){pixel::centred(g,icon,0.f,0.f);};
    if(key=="play"){
        if(on)dots({"........",".##..##.",".##..##.",".##..##.",".##..##.",".##..##.",".##..##.","........"});
        else dots({".#......",".###....",".#####..",".#######",".#######",".#####..",".###....",".#......"});
    }else if(key=="home")dots({"........","#.....#.","#...###.","#.#####.","#.#####.","#...###.","#.....#.","........"});
    else if(key=="stop"||(key=="record"&&on))dots({"........",".######.",".######.",".######.",".######.",".######.",".######.","........"});
    else if(key=="record")dots({"..####..",".######.","########","########","########","########",".######.","..####.."});
    else if(key=="loop")dots({".....#..",".######.","#....#..","#.......",".......#","..#....#",".######.","..#....."});
    else if(key=="undo")dots({"...#....","..##....",".#######","########",".###..##","..##...#","...#...#","........"});
    else if(key=="redo")dots({"....#...","....##..","#######.","########","##..###.","#...##..","#...#...","........"});
    else if(key=="search")dots({"..####..",".#....#.",".#....#.",".#....#.",".#....#.","..####..",".....##.","......##"});
    else if(key=="save")dots({"#######.","##.#..#.","##.#..##","#......#","#.####.#","#.#..#.#","#.#..#.#","########"});
    else if(key=="star")dots(pixel::starOutline);
    else if(key=="inspect")dots({"........","########","#....###","#....###","#....###","#....###","########","........"});
    else if(key=="playlist")dots({"........","#.####..","........","#...####","........","#.#####.","........","........"});
    else if(key=="settings")dots({"....##..","###.##.#","....##..","........","..##....","#.##.###","..##....","........"});
    else if(key=="more")dots(pixel::down);
    else if(key=="click")dots({"..###..#","..#.#.#.",".#...#..",".#..#.#.",".#.#..#.","#######.","#######.","........"});
    if(key=="save")if(const int state=b.getProperties()["state25"];state>0){
        g.setColour(Colour(0xff302e3c));g.fillRect(3,-11,8,8);
        g.setColour(state==2?studio_ui::accent:Colour(0xfff5b890));g.fillRect(5,-9,4,4);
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
