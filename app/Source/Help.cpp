#include "SearchText.h"
#include "Help.h"
#include "Appearance.h"
#include "GuidePractice.h"
#include <HwaddoruFonts.h>
#include "Language.h"

namespace hw {
namespace {
using namespace juce;
using namespace studio_ui;

String ko(const char* text){return String::fromUTF8(text);}
const StringArray shelves{ko("작곡 입문"),ko("사용 가이드"),ko("악기와 믹싱")};
struct Section { String heading,body; };
struct Topic {
    String id,title,intro,image,caption,group;
    std::string lookup,titleKey;
    int shelf{},after{},number{};
    std::vector<Section> sections;
};
std::string normalized(const String& text){
    // Compare the entire UTF-8 token, including all syllables of short Hangul queries.
    const auto source=displayText(text);
    auto result=replaceText(replaceText((source.isEmpty()?text:source).toLowerCase(),ko("Ⅱ"),"ii"),ko("ⅱ"),"ii").toStdString();
    std::erase_if(result,[](char c){return c==' '||c=='\t'||c=='\n'||c=='\r'||c=='-'||c=='_'||c=='.';});
    return result;
}
// A query may use the Korean name while the toolbar uses English.
String searchKey(String key){
    static const std::pair<const char*,const char*> aliases[]{
        {"미디","MIDI"},{"믹서","Mixer"},{"믹서창","Mixer"},{"오토메이션","Automation"},
        {"오토메이션편집","Automation"},{"레이어","Layer"},{"벨로시티","Velocity"},
        {"리버브","Reverb"},{"딜레이","Delay"},{"플레이리스트","Playlist"},
        {"템포","BPM"},{"파미신스","FAMISYNTH"},{"사나","SANA"},{"바이얼","Vial"},
        {"몽인스트","Monginst"},{"히카리","Hikari Grand"},{"히카리그랜드","Hikari Grand"},{"노조미","Nozomi Jazz"},{"노조미재즈","Nozomi Jazz"},
        {"팝컷","Hikari Grand"},{"팝컷그랜드","Hikari Grand"},{"popcut","Hikari Grand"},{"popcutgrand","Hikari Grand"},
        {"익스포트","내보내기"},{"피아노롤","Piano Roll"},{"피아노롤편집","Piano Roll"},
        {"스텝그리드","Step Grid"},{"스텝시퀀서","Step Grid"},{"채널랙","Step Grid"},{"드럼샘플러","Drum Sampler"},
        {"솔로","Solo"},{"뮤트","Mute"},{"플러그인검사","플러그인 점검"}
    };
    const auto term=normalized(key);
    for(auto [name,alt]:aliases)if(term==normalized(ko(name)))return ko(alt);
    return key;
}
bool includesTerm(const std::string& text,const String& key){
    const auto a=normalized(key),b=normalized(searchKey(key));
    return !a.empty()&&(text.find(a)!=std::string::npos || text.find(b)!=std::string::npos);
}
const std::vector<Topic>& topics(){
    using namespace HwaddoruGuide;
    static const auto catalog=[]{
        std::vector<Topic> book;
        const auto figures=JSON::parse(String::fromUTF8(figures_json,figures_jsonSize));
        auto read=[&](const char* bytes,int size,int shelf,String prefix,String group){
            const auto source=JSON::parse(String::fromUTF8(bytes,size));
            int n=0,glossary=0;
            if(auto* list=source.getArray())for(const auto& item:*list){
                auto& t=book.emplace_back();
                t.id=prefix+"-"+String(++n);t.shelf=shelf;t.number=n;t.group=group;
                t.title=item["title"].toString();t.intro=item["intro"].toString();
                if(t.intro=="@HWADDORU_VERSION@")t.intro="Hwaddoru "+String(JUCE_APPLICATION_VERSION_STRING);
                if(prefix=="manual"&&startsWithText(t.title,ko("용어집"))){
                    t.group=ko("용어집");t.number=++glossary;
                }
                auto fig=figures.getProperty(Identifier(t.id),var());
                t.image=fig["file"].toString();t.caption=fig["caption"].toString();t.after=(int)fig["after"];
                String text=t.title+" "+t.intro+" "+t.caption;
                if(auto* entries=item["sections"].getArray())for(const auto& entry:*entries){
                    auto& s=t.sections.emplace_back(Section{entry["heading"].toString(),entry["body"].toString()});
                    text+=" "+s.heading+" "+s.body;
                }
                t.lookup=normalized(text);t.titleKey=normalized(t.title);
                // Keep searches for the old piano name working even when split into words.
                if(t.lookup.find("hikarigrand")!=std::string::npos)
                    t.lookup+=normalized(ko("히카리그랜드 팝컷그랜드 PopCutGrand"));
                if(t.lookup.find("nozomijazz")!=std::string::npos)t.lookup+=normalized(ko("노조미재즈"));
            }
        };
        read(learn_json,learn_jsonSize,0,"learn",ko("기초 수업"));
        read(lab_json,lab_jsonSize,0,"lab",ko("악보 실습"));
        read(manual_json,manual_jsonSize,1,"manual",ko("따라 하기"));
        read(reference_json,reference_jsonSize,1,"reference",ko("기능별 참고서"));
        read(sound_json,sound_jsonSize,2,"sound",ko("음색 실습"));
        return book;
    }();
    return catalog;
}
Image screenshot(const String& name){
    for(int i=0;i<HwaddoruGuide::namedResourceListSize;++i){
        if(name!=HwaddoruGuide::originalFilenames[i])continue;
        int size=0;
        const auto* bytes=HwaddoruGuide::getNamedResource(HwaddoruGuide::namedResourceList[i],size);
        if(bytes&&size>0)return ImageCache::getFromMemory(bytes,size);
    }
    return {};
}
void style(TextButton& b,const String& text,const char* id){
    b.setComponentID(id);
    b.setButtonText(text);
    b.getProperties().set("hwTool","nav");
}
class Paragraph final : public Label {
    float base;
    bool bold;
    Colour colour;
    TextLayout layout;
public:
    Paragraph(const String& text,float height,bool strong,Colour tint):base(height),bold(strong),colour(tint){
        setText(text,dontSendNotification);setTitle(text);
    }
    int wrap(int w,int extra,const StringArray& terms){
        auto text=getText();
        Font face(FontOptions(base+extra,bold?Font::bold:Font::plain));
        AttributedString content;
        content.setWordWrap(AttributedString::byWord);
        content.setLineSpacing(6.f);
        content.append(text,face,colour);
        for(const auto& query:terms){
            if(query.isEmpty())continue;
            for(int start=0;start<text.length();){
                int i=text.indexOfIgnoreCase(start,query);
                if(i<0)break;
                start=i+query.length();
                content.setColour({i,start},warning);
            }
        }
        layout.createLayout(content,(float)w);
        return (int)std::ceil(layout.getHeight())+3;
    }
    void paint(Graphics& g)override{layout.draw(g,getLocalBounds().toFloat());}
};

class Picture final:public Button {
public:
    Image pixels;
    Picture():Button("Guide image"){
        setComponentID("guideFigure");
        setMouseCursor(MouseCursor::PointingHandCursor);
        setTooltip(ko("화면을 클릭하면 크게 볼 수 있습니다."));
    }
    void paintButton(Graphics& g,bool over,bool down)override{
        auto area=getLocalBounds().toFloat().reduced(2);
        g.setImageResamplingQuality(Graphics::highResamplingQuality);
        g.drawImage(pixels,area,RectanglePlacement::centred);
        g.setColour(over||hasKeyboardFocus(true)?accent:line);
        g.drawRect(getLocalBounds(),over||down?2:1);
    }
};

class Zoom final : public Component{
    Image image;
    TextButton done;
public:
    Zoom(){
        setName(ko("큰 화면"));setComponentID("guideZoom");setWantsKeyboardFocus(true);
        style(done,ko("닫기  Esc"),"guideZoomClose");addAndMakeVisible(done);
        done.onClick=[this]{dismiss();};
    }
    void open(Image img){
        image=std::move(img);setVisible(true);toFront(true);
        if(isShowing())grabKeyboardFocus();
    }
    void dismiss(){image={};setVisible(false);if(auto* p=getParentComponent();p&&p->isShowing())p->grabKeyboardFocus();}
    bool keyPressed(const KeyPress& k)override{
        if(k==KeyPress::escapeKey||k==KeyPress::returnKey){dismiss();return true;}
        return false;
    }
    void mouseDown(const MouseEvent&)override{dismiss();}
    void paint(Graphics& g)override{
        g.fillAll(bg.darker(.7f));g.setColour(ink);g.setFont(FontOptions(15));
        g.drawText(ko("실제 작업 화면"),18,8,getWidth()-140,30,Justification::centredLeft);
        g.setImageResamplingQuality(Graphics::highResamplingQuality);
        g.drawImage(image,getLocalBounds().withTrimmedTop(44).reduced(12).toFloat(),RectanglePlacement::centred);
    }
    void resized()override{done.setBounds(getWidth()-116,8,100,30);}
};

class Article final:public Component {
    struct Block {std::unique_ptr<Paragraph> label;int margin;};
    std::vector<Block> paragraphs;
    int imageAt=-1,actionsAt=-1,firstMatch=-1;
    TextButton empty,filled;
    StringArray terms;
    int widthCache=-1,scaleCache=-1;
public:
    Picture figure;
    std::function<void(bool)> practice;
    std::function<void(Image)> zoom;
    Article(){
        style(empty,ko("빈 실습 열기"),"guideBlank");
        style(filled,ko("완성 예시 열기"),"guideSolved");
        filled.getProperties().set("hwTool","field");
        addChildComponent(empty);addChildComponent(filled);addChildComponent(figure);
        empty.onClick=[this]{if(practice)practice(false);};
        filled.onClick=[this]{if(practice)practice(true);};
        figure.onClick=[this]{if(zoom)zoom(figure.pixels);};
    }
    void show(int index,const StringArray& query){
        widthCache=-1;paragraphs.clear();imageAt=actionsAt=firstMatch=-1;terms=query;
        for(const auto& term:query)terms.addIfNotAlreadyThere(searchKey(term),true);
        figure.setVisible(false);figure.pixels={};empty.setVisible(false);filled.setVisible(false);
        auto add=[&](const String& value,float size,bool bold,Colour tint,int space){
            if(firstMatch<0&&!query.isEmpty()&&includesTerm(normalized(value),query[0]))firstMatch=(int)paragraphs.size();
            auto p=std::make_unique<Paragraph>(value,size,bold,tint);addAndMakeVisible(*p);
            paragraphs.push_back({std::move(p),space});
        };
        if(index<0){
            add(ko("검색 결과가 없습니다"),23,true,ink,16);
            add(ko("검색어를 짧게 바꾸거나 ‘지우기’를 눌러 목차로 돌아가세요."),16,false,muted,18);
            return;
        }
        const auto& t=topics()[(size_t)index];
        add(shelves[t.shelf]+"   /   "+t.group+"   "+String(t.number).paddedLeft('0',2),13,true,accent,10);
        add(t.title,24,true,ink,15);
        add(t.intro,16,false,Colour(0xffd8d5e4),19);
        if(t.id=="lab-1"&&practice){
            add(ko("실습을 열면 새 프로젝트로 전환합니다. 현재 작업을 먼저 저장하세요."),14,false,warning,10);
            actionsAt=(int)paragraphs.size();empty.setVisible(true);filled.setVisible(true);
        }
        if(t.id=="lab-1"&&!practice)
            add(ko("여기서는 설명만 볼 수 있습니다. 추천 설정을 닫고 작업 화면에서 F1 → 작곡 입문 → 실습 바로가기를 여세요."),15,false,warning,18);
        auto imageHere=[&](int n){
            if(t.image.isEmpty()||n!=t.after)return;
            figure.pixels=screenshot(t.image);
            if(!figure.pixels.isValid())return;
            imageAt=(int)paragraphs.size();figure.setTitle(t.caption);figure.setVisible(true);
            add(ko("클릭해서 확대   ·   ")+t.caption,14,false,muted,24);
        };
        imageHere(0);
        int n=0;
        for(const auto& s:t.sections){
            add(s.heading,18,true,accent,8);
            for(auto line:StringArray::fromTokens(s.body.replace("\n\n",String::charToString(0x1e)),String::charToString(0x1e),""))
                if(line.isNotEmpty())add(line,16,false,ink,15);
            paragraphs.back().margin=26;
            imageHere(++n);
        }
    }
    int matchY()const{
        return firstMatch<3?0:jmax(0,paragraphs[(size_t)firstMatch].label->getY()-58);
    }
    void reflow(int w,int extra){
        if(w==widthCache&&extra==scaleCache)return;
        widthCache=w;scaleCache=extra;
        const int width=jlimit(180,764,w-(w<600?42:66));
        const int x=(w-width)/2;
        int y=25;
        for(int i=0;i<(int)paragraphs.size();++i){
            if(i==actionsAt){
                empty.setBounds(x,y,146,34);filled.setBounds(x+154,y,158,34);y+=58;
            }
            if(i==imageAt){
                int picWidth=jmin(width,figure.pixels.getWidth()+4);
                int h=roundToInt((picWidth-4.)*figure.pixels.getHeight()/figure.pixels.getWidth())+4;
                figure.setBounds(x,y,picWidth,h);y+=h+10;
            }
            auto& block=paragraphs[(size_t)i];
            const int h=block.label->wrap(width,extra,terms);
            block.label->setBounds(x,y,width,h);y+=h+block.margin;
        }
        setSize(w,y+12);
    }
};

class TopicButton final:public TextButton{
    String number;
public:
    explicit TopicButton(const Topic& t):TextButton(t.title),number(String(t.number).paddedLeft('0',2)){
        setComponentID(t.id);setMouseCursor(MouseCursor::PointingHandCursor);setTitle(t.title);
        setTooltip(t.title);
    }
    void paintButton(Graphics& g,bool over,bool down)override{
        const bool chosen=getToggleState();
        if(chosen||over||down||hasKeyboardFocus(true)){
            g.setColour(chosen?selection:control);g.fillRoundedRectangle(getLocalBounds().toFloat(),3.f);
        }
        if(chosen){g.setColour(accent);g.fillRect(0,7,3,getHeight()-14);}
        if(hasKeyboardFocus(true)){g.setColour(accent);g.drawRect(getLocalBounds());}
        g.setColour(chosen?accent:Colour(0xffb0a7c5));g.setFont(FontOptions(13));
        g.drawText(number,10,0,24,getHeight(),Justification::centredLeft);
        g.setColour(chosen?accent:ink);g.setFont(FontOptions(15,chosen?Font::bold:Font::plain));
        const auto title=replaceText(getButtonText(),ko("용어집 · "),"");
        g.drawFittedText(title,36,2,getWidth()-40,getHeight()-4,Justification::centredLeft,2,.94f);
    }
};

class HelpPage final:public Component{
    struct Group {int first;std::unique_ptr<Label> label;};
    std::function<void()> close;
    int sidebar=268,selected=-1,active=0,scale=0;
    bool setupMode=false,searching=false;
    std::array<int,3> last{{0,17,98}};
    std::vector<int> scroll;
    std::array<TextButton,3> tabs;
    TextButton clear,previous,next,done,smaller,bigger,shortcut;
    TextEditor search;
    Label count,position;
    Component navigation;
    Article article;
    Viewport navView,articleView;
    Zoom zoom;
    std::vector<std::unique_ptr<TopicButton>> buttons;
    std::vector<Group> groups;
    std::vector<int> matches;
    StringArray words;
    static int find(const String& id){
        const auto& list=topics();
        for(int i=0;i<(int)list.size();++i)if(list[(size_t)i].id==id)return i;
        return -1;
    }
    static int firstOf(const String& group){
        const auto& list=topics();
        const auto it=std::find_if(list.begin(),list.end(),[&](const Topic& t){return t.group==group;});
        return it==list.end()?-1:(int)(it-list.begin());
    }
    static int named(const String& title){
        const auto& list=topics();
        const auto it=std::find_if(list.begin(),list.end(),[&](const Topic& t){return t.title==title;});
        return it==list.end()?-1:(int)(it-list.begin());
    }
    void remember(){
        if(!searching&&selected>=0)scroll[(size_t)selected]=articleView.getViewPositionY();
    }
    void openShelf(int index,int target=-1){
        remember();
        active=index;
        search.setText({},false);
        words.clear();
        searching=false;
        selected=target>=0?target:last[(size_t)active];
        filter();
    }
    void resetSearch(){
        remember();search.setText({},false);
        if(selected>=0){
            active=topics()[(size_t)selected].shelf;
            last[(size_t)active]=selected;
        }
        searching=false;filter();
    }
    void filter(){
        words=StringArray::fromTokens(search.getText().trim()," \t\n\r","");
        words.removeEmptyStrings();
        if(words.isEmpty()&&searching){
            if(selected>=0){active=topics()[(size_t)selected].shelf;last[(size_t)active]=selected;}
            else selected=last[(size_t)active];
        }
        searching=!words.isEmpty();
        for(int i=0;i<3;++i)tabs[(size_t)i].setToggleState(!searching&&active==i,dontSendNotification);
        std::vector<std::pair<std::string,std::string>> keys;
        for(const auto& word:words){
            auto key=normalized(word);
            if(!key.empty())keys.emplace_back(std::move(key),normalized(searchKey(word)));
        }
        const auto needle=normalized(search.getText());
        const auto alias=normalized(searchKey(search.getText()));
        matches.clear();
        for(auto& b:buttons)b->setVisible(false);
        for(const auto& group:groups)group.label->setVisible(false);
        String groupName;
        int g=0;
        for(int i=0;i<(int)topics().size();++i){
            const auto& t=topics()[(size_t)i];
            if(!searching&&t.shelf!=active)continue;
            bool ok=!searching||!keys.empty();
            for(const auto& [w,alt]:keys)if(t.lookup.find(w)==std::string::npos&&t.lookup.find(alt)==std::string::npos){ok=false;break;}
            if(!ok)continue;
            if(t.group!=groupName){
                groupName=t.group;
                auto& section=groups[(size_t)g++];
                section.first=i;
                section.label->setText(searching?shelves[t.shelf]+"  ·  "+t.group:t.group,dontSendNotification);
                section.label->setVisible(true);
            }
            buttons[(size_t)i]->setVisible(true);matches.push_back(i);
        }
        clear.setEnabled(search.getText().isNotEmpty());
        shortcut.setButtonText(searching?ko("목차로"):active==0?ko("실습 바로가기"):active==1?ko("용어집"):ko("Layer 실습"));
        count.setText((searching?ko("전체 검색  "):ko("목차  "))+String(matches.size())+ko("개"),dontSendNotification);
        if(std::find(matches.begin(),matches.end(),selected)==matches.end())selected=matches.empty()?-1:matches.front();
        if(searching&&!matches.empty()){
            int best=-1;
            for(int index:matches){
                const auto& t=topics()[(size_t)index];
                const auto& name=t.titleKey;
                auto rank=[&](const std::string& q){return name==q?3:name.starts_with(q)?2:name.find(q)!=std::string::npos?1:0;};
                const int score=jmax(rank(needle),rank(alias));
                if(score>best){best=score;selected=index;}
            }
        }
        navView.setViewPosition(0,0);
        select(selected,false);
    }
    void reveal(){
        if(selected<0)return;
        auto& b=*buttons[(size_t)selected];
        const int y=navView.getViewPositionY(),h=navView.getHeight();
        if(b.getY()<y||b.getBottom()>y+h)navView.setViewPosition(0,jmax(0,b.getY()-h/3));
    }
    void select(int index,bool save=true){
        if(save)remember();
        selected=index;
        if(!searching&&index>=0)last[(size_t)active]=index;
        for(int i=0;i<(int)buttons.size();++i)
            buttons[(size_t)i]->setToggleState(i==index,dontSendNotification);
        article.show(index,words);
        auto it=std::find(matches.begin(),matches.end(),index);
        previous.setEnabled(it!=matches.end()&&it!=matches.begin());
        next.setEnabled(it!=matches.end()&&std::next(it)!=matches.end());
        position.setText(it==matches.end()?String():String((int)(it-matches.begin())+1)+" / "+String(matches.size()),dontSendNotification);
        resized();
        articleView.setViewPosition(0,index<0?0:searching?article.matchY():scroll[(size_t)index]);
        reveal();
    }
    void step(int delta){
        auto it=std::find(matches.begin(),matches.end(),selected);
        const int pos=(int)(it-matches.begin())+delta;
        if(it!=matches.end()&&isPositiveAndBelow(pos,(int)matches.size()))select(matches[(size_t)pos]);
    }
    void changeSize(int direction){
        auto old=articleView.getViewPositionY();
        auto range=jmax(1,article.getHeight()-articleView.getHeight());
        scale=jlimit(-2,6,scale+direction*2);
        smaller.setEnabled(scale>-2);bigger.setEnabled(scale<6);
        resized();
        articleView.setViewPosition(0,roundToInt((double)old/range*jmax(0,article.getHeight()-articleView.getHeight())));
    }
public:
    HelpPage(std::function<void()> closeFn,std::function<void(bool)> practice,bool setup)
        :close(std::move(closeFn)),setupMode(setup),scroll(topics().size()){
        setName(ko("화또루 도움말"));setWantsKeyboardFocus(true);
        last={{find("learn-1"),find(setup?"reference-1":"manual-1"),find("sound-1")}};
        for(Component* c:std::initializer_list<Component*>{&search,&clear,&previous,&next,&done,&smaller,&bigger,&count,&shortcut,&position,&navView,&articleView})addAndMakeVisible(c);
        for(int i=0;i<3;++i){
            auto& b=tabs[(size_t)i];addAndMakeVisible(b);
            style(b,shelves[i],i==0?"learnTab":i==1?"manualTab":"soundTab");
            b.onClick=[this,i]{openShelf(i);};
        }
        style(smaller,ko("가 −"),"guideSmaller");style(bigger,ko("가 +"),"guideBigger");
        smaller.setTooltip(ko("본문 글자 작게"));bigger.setTooltip(ko("본문 글자 크게"));
        smaller.onClick=[this]{changeSize(-1);};bigger.onClick=[this]{changeSize(1);};
        article.practice=std::move(practice);
        addChildComponent(zoom);
        article.zoom=[this](Image img){zoom.open(std::move(img));};
        navView.setViewedComponent(&navigation,false);navView.setScrollBarsShown(true,false);
        articleView.setViewedComponent(&article,false);articleView.setScrollBarsShown(true,false);
        articleView.setWantsKeyboardFocus(true);articleView.setTitle(ko("도움말 본문"));
        articleView.setComponentID("guideText");navView.setComponentID("guideTOC");
        search.setComponentID("guideSearch");search.setFont(FontOptions(16));search.setJustification(Justification::centredLeft);search.setIndents(4,0);
        search.setTextToShowWhenEmpty(ko("전체 검색"),Colour(0xffc1bcce));
        search.setTitle(ko("제목과 본문 전체 검색"));
        search.onTextChange=[this]{remember();filter();};
        search.onReturnKey=[this]{if(articleView.isShowing())articleView.grabKeyboardFocus();};
        search.onEscapeKey=[this]{if(searching)resetSearch();else if(close)close();};
        style(clear,ko("지우기"),"guideClear");clear.onClick=[this]{resetSearch();};
        style(previous,ko("이전"),"guidePrev");style(next,ko("다음"),"guideNext");
        style(done,setup?ko("돌아가기"):ko("닫기"),"guideClose");style(shortcut,{},"guideJump");
        previous.onClick=[this]{step(-1);};next.onClick=[this]{step(1);};
        done.onClick=[this]{if(close)close();};
        shortcut.onClick=[this]{
            if(searching){resetSearch();return;}
            const int target=active==0?find("lab-1"):active==1?firstOf(ko("용어집")):named(ko("Piano와 8BIT 겹치기"));
            if(target>=0)openShelf(active,target);
        };
        for(auto* label:{&count,&position}){
            label->setFont(FontOptions(14));label->setColour(Label::textColourId,Colour(0xffc6bfd6));
        }
        position.setJustificationType(Justification::centred);
        for(int i=0;i<6;++i){
            auto label=std::make_unique<Label>();label->setFont(FontOptions(14,Font::bold));
            label->setColour(Label::textColourId,accent);
            navigation.addChildComponent(*label);groups.push_back({-1,std::move(label)});
        }
        for(int i=0;i<(int)topics().size();++i){
            auto item=std::make_unique<TopicButton>(topics()[(size_t)i]);navigation.addChildComponent(*item);
            item->onClick=[this,i]{select(i);};
            buttons.push_back(std::move(item));
        }
        setSize(1070,750);openShelf(setupMode?1:0);
    }
    ~HelpPage()override{articleView.setViewedComponent(nullptr);navView.setViewedComponent(nullptr);}
    void paint(Graphics& g)override{
        g.fillAll(bg);g.setColour(panel);g.fillRect(0,62,sidebar,getHeight()-62);
        g.setColour(line);g.drawHorizontalLine(61,0,(float)getWidth());
        g.drawVerticalLine(sidebar,62,(float)getHeight());g.drawHorizontalLine(getHeight()-54,(float)sidebar,(float)getWidth());
        g.setFont(FontOptions(20,Font::bold));g.setColour(ink);
        g.drawText(ko("화또루 도움말"),21,12,sidebar-28,36,Justification::centredLeft);
        g.setColour(Colour(0xffbdb4cf));g.setFont(FontOptions(13));
        if(getWidth()>920)g.drawText("HWADDORU  "+String(JUCE_APPLICATION_VERSION_STRING),getWidth()-196,getHeight()-41,172,28,Justification::centredRight);
    }
    void resized()override{
        int w=getWidth(),h=getHeight();if(w<500||h<240)return;
        sidebar=jlimit(244,304,w/4+8);
        auto size=jmin(128,(w-sidebar-147)/3);
        for(int i=0;i<3;++i)tabs[(size_t)i].setBounds(sidebar+14+i*(size+4),14,size,34);
        smaller.setBounds(w-115,15,45,32);bigger.setBounds(w-63,15,45,32);
        search.setBounds(14,77,sidebar-92,34);clear.setBounds(sidebar-72,78,60,32);
        count.setBounds(12,119,sidebar-132,30);shortcut.setBounds(sidebar-133,119,121,30);
        navView.setBounds(8,155,sidebar-12,h-165);
        int nw=navView.getWidth()-navView.getScrollBarThickness()-4,y=0;
        for(int i:matches){
            for(const auto& group:groups)if(group.first==i&&group.label->isVisible()){
                group.label->setBounds(6,y+3,nw-8,28);y+=36;
            }
            auto& b=*buttons[(size_t)i];
            const int row=GlyphArrangement::getStringWidth(Font(FontOptions(15,Font::bold)),b.getButtonText())>nw-42?54:38;
            b.setBounds(0,y,nw,row);y+=row+3;
        }
        navigation.setSize(nw,y+12);
        articleView.setBounds(sidebar+1,62,w-sidebar-1,h-116);
        article.reflow(articleView.getWidth()-articleView.getScrollBarThickness(),scale);
        previous.setBounds(sidebar+19,h-42,72,31);
        position.setBounds(sidebar+94,h-42,90,31);
        next.setBounds(sidebar+187,h-42,72,31);
        done.setBounds(w-(w>920?282:116),h-42,98,31);
        zoom.setBounds(getLocalBounds());
    }
    bool keyPressed(const KeyPress& key)override{
        auto k=key.getKeyCode();
        if(zoom.isVisible()){if(k==KeyPress::escapeKey)zoom.dismiss();return true;}
        if(k==KeyPress::escapeKey){if(searching)resetSearch();else if(close)close();return true;}
        if(key.getModifiers().isCommandDown()&&k=='F'){if(search.isShowing()){search.grabKeyboardFocus();search.selectAll();}return true;}
        if(search.hasKeyboardFocus(true))return false;
        if(k==KeyPress::leftKey||k==KeyPress::rightKey){step(k==KeyPress::rightKey?1:-1);return true;}
        int y=articleView.getViewPositionY();
        if(k==KeyPress::downKey)y+=42;
        else if(k==KeyPress::upKey)y-=42;
        else if(k==KeyPress::pageDownKey)y+=articleView.getHeight()-40;
        else if(k==KeyPress::pageUpKey)y-=articleView.getHeight()-40;
        else if(k==KeyPress::homeKey)y=0;
        else if(k==KeyPress::endKey)y=article.getHeight();
        else return false;
        articleView.setViewPosition(0,jmax(0,y));return true;
    }
};
}
juce::Component* makeHelp(std::function<void()> close,std::function<void(bool)> practice,bool setup){
    return new HelpPage(std::move(close),std::move(practice),setup);
}
}
