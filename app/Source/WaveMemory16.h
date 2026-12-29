#pragma once
#include "Appearance.h"
#include "Language.h"
#include <array>
#include <filesystem>
#include <optional>

namespace hw::chip13 {
using Cells=std::array<int,32>;

namespace waves {
using namespace juce;
inline String ko(const char* s){return String::fromUTF8(s);}
inline bool valid(const Cells& shape){
    const auto [lo,hi]=std::minmax_element(shape.begin(),shape.end());
    return *lo>=0&&*hi<=15&&*hi>*lo;
}

// Interpolate the original two tables each time. Rounding a previous preview
// repeatedly would make the result depend on the path of the slider.
inline Cells blend(const Cells& current,const Cells& saved,int savedPercent){
    const int weight=jlimit(0,100,savedPercent);
    Cells out{};
    for(size_t i=0;i<out.size();++i)
        out[i]=((100-weight)*current[i]+weight*saved[i]+50)/100;
    return out;
}

// One uppercase hex digit per nibble. Reject unrelated clipboard contents,
// partial shapes, trailing data and constant (silent) tables.
inline String encode(const Cells& shape){
    if(!valid(shape))return {};
    String text("HW-SANA-1:");
    for(int value:shape)text+=String::charToString("0123456789ABCDEF"[value]);
    return text;
}
inline std::optional<Cells> decode(const String& text){
    if(text.length()!=42||!text.startsWith("HW-SANA-1:"))return {};
    Cells shape{};
    const String digits("0123456789ABCDEF");
    for(int i=0;i<32;++i)shape[(size_t)i]=digits.indexOfChar(text[i+10]);
    if(!valid(shape))return {};
    return shape;
}

struct Entry {
    File file;
    String title;
    Cells shape{};
    bool operator==(const Entry&)const=default;
};

inline String cleanTitle(const String& text){
    auto title=displayText(text.trim());
    if(title.isEmpty()||title.length()>32||title=="."||title==".."||title.containsAnyOf("/\\"))
        return {};
    for(auto ch:title)if(ch<32||(ch>=127&&ch<160)||ch==0x2028||ch==0x2029||
                          (ch>=0x202a&&ch<=0x202e)||(ch>=0x2066&&ch<=0x2069))return {};
    return title;
}

struct Library {
    File root;
    std::vector<Entry> entries;
    static constexpr size_t maxItems=256;
    bool limited=false;
    int ignored=0;

    explicit Library(File dir):root(std::move(dir)){}
    bool safe()const{
        return root!=File()&&!root.isSymbolicLink()&&!root.getParentDirectory().isSymbolicLink();
    }
    std::optional<Entry> read(const File& file)const{
        const auto id=file.getFileNameWithoutExtension();
        if(!safe()||file.getParentDirectory()!=root||!id.startsWith("wave-")||id.length()!=37||
           !id.substring(5).containsOnly("0123456789abcdef")||file.getFileExtension()!=".hwwave"||
           file.isSymbolicLink())return {};
        std::error_code error;
       #if JUCE_WINDOWS
        const auto path=std::filesystem::path(file.getFullPathName().toWideCharPointer());
       #else
        const auto path=std::filesystem::path(file.getFullPathName().toRawUTF8());
       #endif
        if(!std::filesystem::is_regular_file(std::filesystem::symlink_status(path,error))||error)return {};
        const auto size=file.getSize();
        if(size<44||size>192)return {};
        FileInputStream in(file);
        char data[193]{};
        if(!in.openedOk()||in.read(data,sizeof(data))!=size||!CharPointer_UTF8::isValidString(data,(int)size))
            return {};
        auto body=String::fromUTF8(data,(int)size);
        if(body.getNumBytesAsUTF8()!=(size_t)size||body.length()<44||body[42]!='\n')return {};
        const auto shape=decode(body.substring(0,42));
        auto title=cleanTitle(body.substring(43));
        if(!shape||title.isEmpty()||title!=body.substring(43))return {};
        return Entry{file,title,*shape};
    }
    Result refresh(){
        entries.clear();ignored=0;limited=false;
        if(!safe()||(root.exists()&&!root.isDirectory()))return Result::fail(ko("파형 폴더를 확인하세요."));
        if(!root.isDirectory())return Result::ok();
        for(auto item:RangedDirectoryIterator(root,false,"wave-*.hwwave",File::findFiles,File::FollowSymlinks::no)){
            if(entries.size()>=maxItems||ignored>=256){limited=true;break;}
            if(auto row=read(item.getFile()))entries.push_back(*row);
            else ++ignored;
        }
        std::sort(entries.begin(),entries.end(),[](const Entry& a,const Entry& b){
            return a.title.compareNatural(b.title)<0;
        });
        return Result::ok();
    }
    Result add(String title,const Cells& shape,File& saved){
        title=cleanTitle(title);
        if(title.isEmpty())return Result::fail(ko("이름은 경로 기호 없이 1~32자로 입력하세요."));
        if(!valid(shape))return Result::fail(ko("먼저 Memory에서 파형을 그려 주세요."));
        if(auto result=refresh();result.failed())return result;
        if(limited||entries.size()>=maxItems)return Result::fail(ko("보관함에 빈자리가 없습니다."));
        for(const auto& entry:entries)
            if(entry.title.equalsIgnoreCase(title))return Result::fail(ko("같은 이름이 있습니다. 다른 이름을 입력하세요."));
        const auto error=Result::fail(ko("파형을 저장할 수 없습니다."));
        if(root.createDirectory().failed()||!safe())return error;
        // The user-supplied name is metadata only, never a path. Write a
        // unique, bounded record without truncating any existing file.
        const File file=root.getChildFile("wave-"+Uuid().toString()+".hwwave");
        if(file.exists()||file.isSymbolicLink())return error;
        const String text=encode(shape)+"\n"+title;
        {
            FileOutputStream out(file);
            if(!out.openedOk()||out.getPosition()!=0||!out.write(text.toRawUTF8(),text.getNumBytesAsUTF8()))
                return error;
            out.flush();
            if(out.getStatus().failed())return error;
        }
        if(read(file)!=Entry{file,title,shape})return error;
        saved=file;
        return Result::ok();
    }
    Result check(const Entry& entry)const{
        if(read(entry.file)!=entry)return Result::fail(ko("목록이 바뀌었습니다. 보관함을 다시 여세요."));
        return Result::ok();
    }
    Result remove(const Entry& entry){
        if(auto result=check(entry);result.failed())return result;
        return entry.file.deleteFile()?Result::ok():Result::fail(ko("파형을 삭제할 수 없습니다."));
    }
};

// This sheet occupies the existing SANA editor. It owns no audio processor
// and is only populated in direct response to opening the library.
class Shelf final : public Component,private ListBoxModel {
    Library lib;
    std::optional<Cells> current;
    TextEditor name;
    TextButton save{ko("저장")},copy{ko("파형 복사")},paste{ko("붙여넣기")},
        close{ko("닫기")},load{ko("불러오기")},remove{ko("삭제")},
        mix{ko("선택한 파형과 섞기")},back{ko("취소")},apply{ko("섞기 적용")};
    Slider amount;
    Cells preview{};
    bool mixing=false;
    Label empty;
    ListBox list{ko("저장한 파형")};
    String message;
    bool confirming=false,warningText=false;
    int slot=0;
    std::function<void(std::optional<Cells>)> finish;

    int getNumRows()override{return (int)lib.entries.size();}
    const Entry* row(int i)const{
        return isPositiveAndBelow(i,(int)lib.entries.size())?&lib.entries[(size_t)i]:nullptr;
    }
    const Entry* selected()const{return row(list.getSelectedRow());}
    void status(String s,bool error=false){message=s;warningText=error;repaint();}
    void cancelDelete(){
        confirming=false;remove.setButtonText(ko("삭제"));
        remove.setColour(TextButton::textColourOffId,studio_ui::ink);
    }
    void updatePreview(){
        if(!mixing)return;
        const auto* entry=selected();
        preview=entry&&current?blend(*current,entry->shape,(int)amount.getValue()):Cells{};
        const bool flat=!valid(preview);
        apply.setEnabled(current&&entry&&!flat&&preview!=*current);
        if(!entry)status(ko("목록에서 섞을 파형을 선택하세요."));
        else if(flat)status(ko("파형이 평평해졌습니다. 섞는 비율을 바꿔 보세요."),true);
        else if(preview==*current)status(ko("현재 파형과 같습니다. 파형이나 비율을 바꿔 보세요."));
        else status(ko("← →  비율 조절     Enter  적용     Esc  취소"));
    }
    void updateSelection(){
        cancelDelete();
        load.setEnabled(selected()!=nullptr);remove.setEnabled(selected()!=nullptr);
        mix.setEnabled(current&&selected());
        if(mixing){updatePreview();return;}
        if(lib.limited)status(ko("일부 파형만 표시됩니다."),true);
        else if(lib.ignored)status(ko("손상된 파형 ")+String(lib.ignored)+ko("개 제외"),true);
        else status({});
    }
    void setMixing(bool active){
        if(active&&(!current||!selected()))return;
        mixing=active;
        for(auto* item:{&save,&copy,&paste,&mix,&load,&remove})item->setVisible(!active);
        name.setVisible(!active);
        back.setVisible(active);apply.setVisible(active);amount.setVisible(active);
        if(active)amount.setValue(50,dontSendNotification);
        updateSelection();
        if(isShowing())list.grabKeyboardFocus();
    }
    void reload(const File& focus={}){
        list.deselectAllRows();
        auto result=lib.refresh();
        list.updateContent();
        empty.setVisible(lib.entries.empty());
        if(!lib.entries.empty()){
            int index=0;
            for(int i=0;i<getNumRows();++i)if(row(i)->file==focus)index=i;
            list.selectRow(index);
        }
        updateSelection();
        if(result.failed())status(result.getErrorMessage(),true);
        repaint();
    }
    void store(){
        cancelDelete();
        if(!current||mixing)return;
        File dest;
        auto r=lib.add(name.getText(),*current,dest);
        if(r.failed()){
            // add() rechecks the directory before writing, so refresh the
            // list model even when another window took the name meanwhile.
            reload();
            status(r.getErrorMessage(),true);return;
        }
        name.clear();
        reload(dest);status(ko("현재 파형 저장됨"));
    }
    void openRow(int i){
        if(confirming)return;
        if(auto* entry=row(i)){
            if(mixing){
                if(selected()!=entry)list.selectRow(i);
                updatePreview();
                if(!apply.isEnabled())return;
            }
            if(auto r=lib.check(*entry);r.failed()){status(r.getErrorMessage(),true);return;}
            finish(mixing?preview:entry->shape);
        }
    }
    void requestDelete(){
        if(mixing||!selected())return;
        confirming=true;remove.setButtonText(ko("삭제 확인"));
        remove.setColour(TextButton::textColourOffId,studio_ui::warning);
        status(ko("선택한 파형을 삭제할까요?  Esc로 취소"),true);
    }
    void deleteSelection(){
        if(!confirming){requestDelete();return;}
        if(!selected())return;
        auto r=lib.remove(*selected());
        reload();
        status(r.wasOk()?ko("파형 삭제됨"):r.getErrorMessage(),r.failed());
    }
    void copyShape(){
        if(!current)return;
        cancelDelete();
        SystemClipboard::copyTextToClipboard(encode(*current));status(ko("현재 파형 코드 복사됨"));
    }
    void pasteShape(){
        cancelDelete();
        if(auto shape=decode(SystemClipboard::getTextFromClipboard()))finish(*shape);
        else status(ko("화또루에서 복사한 파형 코드를 확인하세요."),true);
    }
    static void drawShape(Graphics& g,Rectangle<float> r,const Cells& shape,Colour c){
        const auto w=r.getWidth()/32.f,h=r.getHeight()/16.f;
        for(int i=0;i<32;++i){
            const auto x=r.getX()+w*i,y=r.getY()+h*(15-shape[(size_t)i]);
            auto bar=Rectangle<float>(x,y,w-.5f,r.getBottom()-y);
            g.setColour(c.withAlpha(.25f));g.fillRect(bar);
            g.setColour(c);g.fillRect(bar.withHeight(jmin(h,2.f)));
        }
    }
    void paintListBoxItem(int i,Graphics& g,int w,int h,bool active)override{
        using namespace studio_ui;
        if(auto* entry=row(i)){
            if(active)g.fillAll(selection);
            g.setColour(active?ink:keyWhite);
            g.setFont(FontOptions(14));
            g.drawText(entry->title,12,0,w-121,h,Justification::centredLeft,true);
            drawShape(g,{float(w-101),5.f,90.f,float(h-10)},entry->shape,active?accent:keyWhite);
            g.setColour(line.withAlpha(.6f));g.drawHorizontalLine(h-1,0,float(w));
        }
    }
    String getTooltipForRow(int i)override{if(auto* e=row(i))return e->title;return {};}
    void listBoxItemDoubleClicked(int i,const MouseEvent&)override{openRow(i);}
    void selectedRowsChanged(int)override{updateSelection();}
    void returnKeyPressed(int i)override{openRow(i);}
    void deleteKeyPressed(int)override{requestDelete();}
public:
    explicit Shelf(File root,std::function<void(std::optional<Cells>)> onFinish)
        :lib(std::move(root)),finish(std::move(onFinish)){
        using namespace studio_ui;
        setComponentID("chipWaveShelf");setWantsKeyboardFocus(true);
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        setOpaque(true);
        auto add=[this](Component& item,const char* id,int x,int y,int w,int h){
            addAndMakeVisible(item);item.setComponentID(id);item.setBounds(x,y,w,h);
            if(auto* b=dynamic_cast<Button*>(&item))b->setWantsKeyboardFocus(false);
        };
        add(close,"chipWaveClose",540,8,84,28);
        add(name,"chipWaveName",16,222,203,30);
        add(save,"chipWaveSave",226,222,72,30);
        add(copy,"chipWaveCopy",16,267,137,30);
        add(paste,"chipWavePaste",161,267,137,30);
        add(mix,"chipWaveBlend",16,312,282,30);
        add(amount,"chipWaveBlendAmount",16,260,282,30);
        add(back,"chipWaveBlendCancel",391,372,108,32);
        add(apply,"chipWaveBlendApply",512,372,112,32);
        add(list,"chipWaveList",322,83,302,261);
        add(load,"chipWaveOpen",512,372,112,32);
        add(remove,"chipWaveDelete",391,372,108,32);
        add(empty,"chipWaveEmpty",328,163,290,80);
        name.setTextToShowWhenEmpty(ko("파형 이름"),keyWhite);
        name.setTitle(ko("파형 이름"));name.setInputRestrictions(32);name.setFont(FontOptions(14));name.setJustification(Justification::centredLeft);name.setIndents(4,0);
        name.onReturnKey=[this]{store();};
        name.onEscapeKey=[this]{escape();};
        name.onTextChange=[this]{if(confirming)updateSelection();};
        empty.setInterceptsMouseClicks(false,false);
        empty.setColour(Label::textColourId,keyWhite);empty.setFont(FontOptions(14));
        empty.setText(ko("저장한 파형이 없습니다."),dontSendNotification);
        empty.setJustificationType(Justification::centred);
        list.setModel(this);list.setRowHeight(37);list.setOutlineThickness(1);
        list.setColour(ListBox::backgroundColourId,keyBlack);list.setColour(ListBox::outlineColourId,line);
        for(auto* item:{&load,&apply}){
            item->setColour(TextButton::buttonColourId,accent);
            item->setColour(TextButton::textColourOffId,bg);
        }
        amount.setTitle(ko("저장한 파형의 비율"));
        amount.setSliderStyle(Slider::LinearHorizontal);
        amount.setTextBoxStyle(Slider::NoTextBox,true,0,0);
        amount.setRange(0,100,1);amount.setTextValueSuffix("%");
        amount.setDoubleClickReturnValue(true,50);amount.setScrollWheelEnabled(false);
        amount.setWantsKeyboardFocus(false);
        amount.setTooltip(ko("오른쪽으로 끌수록 선택한 파형의 비율이 커집니다.\n더블클릭하면 두 파형을 반씩 섞습니다."));
        mix.setTooltip(ko("현재 Memory 파형과 목록에서 선택한 파형을 섞습니다."));
        apply.setTooltip(ko("현재 칸에만 적용합니다.   Enter\n보관함의 원본은 유지됩니다."));
        back.setTooltip(ko("섞기를 취소하고 보관함으로 돌아갑니다.   Esc"));
        mix.onClick=[this]{setMixing(true);};
        back.onClick=[this]{setMixing(false);};
        apply.onClick=[this]{openRow(list.getSelectedRow());};
        amount.onValueChange=[this]{updatePreview();};
        load.setTooltip(ko("현재 칸의 파형만 변경합니다.\nEnvelope와 Level은 유지됩니다."));
        save.setTooltip(ko("현재 파형을 이 컴퓨터의 보관함에 저장합니다."));
        remove.setTooltip(ko("보관함에서 지웁니다. 프로젝트에 적용한 파형은 유지됩니다."));
        copy.setTooltip(ko("현재 파형을 텍스트로 복사합니다.   Cmd/Ctrl+C"));
        paste.setTooltip(ko("파형 코드를 현재 칸에 불러옵니다.   Cmd/Ctrl+V"));
        save.onClick=[this]{store();};
        copy.onClick=[this]{copyShape();};paste.onClick=[this]{pasteShape();};
        close.onClick=[this]{finish({});};load.onClick=[this]{openRow(list.getSelectedRow());};
        remove.onClick=[this]{deleteSelection();};
    }
    ~Shelf()override{list.setModel(nullptr);}
    bool isBlending()const{return mixing;}
    void open(int active,std::optional<Cells> shape){
        current=shape;slot=active;
        name.setText({},false);
        name.setEnabled(bool(current));save.setEnabled(bool(current));copy.setEnabled(bool(current));
        setMixing(false);setVisible(true);toFront(false);reload();
        if(isShowing())grabKeyboardFocus();
    }
    void escape(){
        if(mixing)setMixing(false);
        else if(confirming)updateSelection();
        else finish({});
    }
    bool keyPressed(const KeyPress& key)override{
        if(key==KeyPress::escapeKey){escape();return true;}
        if(key==KeyPress::returnKey){openRow(list.getSelectedRow());return true;}
        const auto mods=key.getModifiers();
        if(mixing){
            if(key==KeyPress::leftKey||key==KeyPress::rightKey)
                amount.setValue(amount.getValue()+(key==KeyPress::leftKey?-1:1),sendNotificationSync);
            else if(key==KeyPress::upKey||key==KeyPress::downKey)
                list.keyPressed(key);
            return true;
        }
        if(mods.isCommandDown()&&!mods.isShiftDown()&&!mods.isAltDown()&&!name.hasKeyboardFocus(false)){
            if(key.getKeyCode()=='C'){copyShape();return true;}
            if(key.getKeyCode()=='V'){pasteShape();return true;}
        }
        return false;
    }
    void paint(Graphics& g)override{
        using namespace studio_ui;
        g.fillAll(panel);g.setColour(line);g.drawRect(getLocalBounds());
        g.drawHorizontalLine(44,0,640);g.drawHorizontalLine(357,0,640);g.drawVerticalLine(310,60,340);
        auto text=[&](String t,Colour c,int x,int y,int w,float size=14.f,bool bold=false){
            g.setColour(c);g.setFont(FontOptions(size,bold?Font::bold:Font::plain));
            g.drawText(t,x,y,w,28,Justification::centredLeft,true);
        };
        text(ko("파형 보관함"),ink,16,8,170,18,true);
        text("SANA 8BIT",accent,187,8,170);
        text((mixing?ko("섞기 미리 보기  "):ko("현재 파형  "))+(slot?"B":"A"),muted,16,51,250);
        text(ko("저장한 파형  ")+String(getNumRows()),muted,322,51,280);
        Rectangle<float> r{16.f,83.f,282.f,121.f};
        g.setColour(keyBlack);g.fillRect(r);
        g.setColour(line);
        for(int i=1;i<8;++i)g.drawVerticalLine(roundToInt(16+282*i/8.f),83,204);
        g.drawHorizontalLine(143,16,298);
        if(mixing&&current){
            const auto* entry=selected();
            if(entry)drawShape(g,r.reduced(1),preview,accent);
            const auto percent=(int)amount.getValue();
            const auto leftTint=trackColour(2),rightTint=trackColour(4);
            text(ko("현재 파형  ")+String(100-percent)+"%",ink,16,290,137);
            g.setColour(ink);g.setFont(FontOptions(14));
            g.drawText(ko("선택한 파형  ")+String(percent)+"%",161,290,137,28,Justification::centredRight);
            auto source=[&](float x,const Cells& cells,Colour c){
                Rectangle<float> box{x,218.f,137.f,37.f};
                g.setColour(keyBlack);g.fillRect(box);
                drawShape(g,box.reduced(2),cells,c);
            };
            source(16,*current,leftTint);
            if(entry)source(161,entry->shape,rightTint);
        }else if(current)drawShape(g,r.reduced(1),*current,accent);
        else{
            g.setColour(keyWhite);g.setFont(FontOptions(13));
            g.drawText(ko("먼저 Memory에서 파형을 그려 주세요."),r,Justification::centred,true);
        }
        g.setColour(line);g.drawRect(r);
        text(message,warningText?warning:accent,16,374,367,13.f);
    }
};
inline bool verifyStorage(const Cells& shape,const Cells& alternate){
    auto code=encode(shape);
    Cells flat{};auto bad=shape;bad[0]=16;
    auto inverse=shape;
    for(auto& level:inverse)level=15-level;
    // Opposite waveforms can cancel to a constant table. Show that preview,
    // but never load it into Memory.
    if(valid(blend(shape,inverse,50))||blend(shape,inverse,50)[0]!=8||
       !valid(blend(shape,inverse,30))||blend(shape,alternate,0)!=shape||
       blend(shape,alternate,100)!=alternate)return false;
    for(int p=0;p<=100;++p){
        const auto result=blend(shape,alternate,p);
        if(blend(alternate,shape,100-p)!=result||blend(shape,shape,p)!=shape)return false;
        for(size_t i=0;i<result.size();++i){
            const int error=result[i]*100-((100-p)*shape[i]+p*alternate[i]);
            if(error>50||error<=-50||result[i]<0||result[i]>15)return false;
        }
    }
    if(code.length()!=42||decode(code)!=shape||encode(flat).isNotEmpty()||encode(bad).isNotEmpty()||
       decode("HW-SANA-1:"+String::repeatedString("0",32))||decode(code.substring(1))||
       decode(code.substring(0,41)+"G")||decode(code+"1")||decode("xx"+code.substring(2)))return false;
    const auto dir=File::getSpecialLocation(File::tempDirectory).getChildFile("hw-wave-qa-"+Uuid().toString());
    if(dir.exists()||dir.isSymbolicLink()||dir.createDirectory().failed())return false;
    struct Cleanup{File path;~Cleanup(){if(!path.isSymbolicLink())path.deleteRecursively();}} cleanup{dir};
    auto root=dir.getChildFile("Waveforms");
    Library store(root);File file;
    const auto title=ko("테스트 Wave 01");
    if(store.add("",shape,file).wasOk()||store.add("../outside",shape,file).wasOk()||
       store.add("a\\b",shape,file).wasOk()||store.add("a\nb",shape,file).wasOk()||
       store.add("test",flat,file).wasOk()||root.exists())return false;
    if(store.add(title,shape,file).failed()||file.getParentDirectory()!=root||
       store.add(title.toLowerCase(),alternate,file).wasOk())return false;
    Library reopened(root);
    if(reopened.refresh().failed()||reopened.entries.size()!=1||
       reopened.entries[0]!=Entry{file,title,shape})return false;
    auto saved=reopened.entries.front();
    auto modified=saved;modified.shape=alternate;
    if(store.remove(modified).wasOk()||!file.exists())return false;
    auto outside=dir.getChildFile(file.getFileName());
    if(!file.copyFileTo(outside)||store.read(outside))return false;
    auto malformed=root.getChildFile("wave-"+Uuid().toString()+".hwwave");
    if(!malformed.replaceWithText(code+"!"+title)||store.read(malformed)||
       store.refresh().failed()||store.ignored!=1||store.entries.size()!=1)return false;
    return store.remove(saved).wasOk()&&!file.exists()&&store.remove(saved).failed()&&
           outside.exists()&&malformed.exists();
}
} // namespace waves
} // namespace hw::chip13
