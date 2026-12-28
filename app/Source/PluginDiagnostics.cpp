#include "PluginDiagnostics.h"
#include "Isolated22.h"
#include "PluginCheck.h"
#include "SetupScan.h"
#include "Studio.h"
#include <cmath>

namespace hw::diagnostics {
using namespace juce;
namespace {
String ko(const char* s){return String::fromUTF8(s);}
const char* const inspectArg="--hw-inspect-vst3";
const char* const scanArg="--hw-scan-vst3";
const char* const testArg="--hw-test-vst3";
const char* const batchArg="--check-plugins";
constexpr int timeoutSeconds=20;
File bundled(){return setup::bundledFolder().getChildFile("Vial.vst3");}
String clean(const String& value){
    const auto line=displayText(value.replaceCharacters("\r\n\t","   ")).trim();
    return line.containsAnyOf("/\\")?String():line.substring(0,125);
}
String statusName(Status status){
    switch(status){
        case Status::running:return ko("점검 중");
        case Status::passed:return ko("통과");
        case Status::silent:return ko("무음");
        case Status::failed:return ko("실패");
        case Status::timeout:return ko("시간 초과");
        case Status::stopped:return ko("중지됨");
        default:return ko("대기");
    }
}
Result parseReport(const var& json,uint32 exitCode){
    Result r;
    r.status=Status::failed;
    r.detail=ko("점검 결과를 읽을 수 없음");
    if(!json.isObject() || !json["ok"].isBool())return r;
    r.data=json;
    r.version=clean(json["version"].toString());
    if(exitCode!=0 || !(bool)json["ok"]){
        const auto why=clean(json["reason"].toString());
        r.detail=why.isEmpty()?ko("플러그인 실행 실패"):why;
        return r;
    }
    const double peak=(double)json["peak"];
    if(!(bool)json["stateRestored"] || (int)json["stateBytes"]<=0 ||
       (!json["peak"].isDouble() && !json["peak"].isInt()) ||
       !std::isfinite(peak) || peak<0 || (int)json["sampleRate"]!=48000 ||
       (int)json["blockSize"]!=512 || (int)json["frames"]!=36864)return r;
    r.status=peak>1.e-6?Status::passed:Status::silent;
    const int parameters=(int)json["parameters"],changed=(int)json["mismatches"];
    const auto state=changed>0?ko("차이 ")+String(changed)+ko("개"):
        (bool)json["stateIdentical"]?ko("설정 일치"):
        parameters>0?ko("노브 일치"):ko("다시 읽음");
    r.detail=(r.status==Status::silent?ko("출력 없음"):String(Decibels::gainToDecibels(peak),1)+" dBFS")+"  ·  "+state;
    return r;
}

int writeMetadata(const File& out,const File& source){
    if(out.exists()||out.isSymbolicLink()||!out.hasFileExtension("xml")||!out.getParentDirectory().isDirectory()||out.isAChildOf(source))return 2;
    AudioPluginFormatManager formats;
    addDefaultFormatsToManager(formats);
    KnownPluginList found;
    if(!setup::scanOne(formats,source,found,false))return 1;
    const auto types=found.getTypes();
    return types.size()==1&&types.getFirst().createXml()->writeTo(out)?0:2;
}
int checkVial(const File& folder){
    // The packaged test never runs an externally installed effect.
    if(folder.isSymbolicLink()||folder.createDirectory().failed())return 2;
    const auto text=folder.getChildFile("summary.txt"), json=folder.getChildFile("Vial.json");
    if(text.exists()||text.isSymbolicLink()||json.exists()||json.isSymbolicLink())return 2;
    Worker test;
    test.start(Task::process,bundled());
    while(!test.poll()) Thread::sleep(20);
    const auto& r=test.result;
    const auto& data=r.data;
    const bool pass=r.status==Status::passed && data["name"].toString()=="Vial"
        && data["manufacturer"].toString().equalsIgnoreCase("Vial Audio") && (bool)data["instrument"] && (bool)data["volumeRestored"]
        && (int)data["parameters"]>0 && (int)data["mismatches"]==0;
    StringArray lines;
    lines.add("Hwaddoru "+String(JUCE_APPLICATION_VERSION_STRING)+"  |  Vial VST3");
    lines.add(pass?"PASS  Stereo render and state round trip":"FAIL  Bundled Vial check");
    if(data.isObject()){
        lines.add("48 kHz, 512 samples per block, "+String((int)data["frames"])+" frames");
        lines.add("Peak "+String((double)data["peak"],7)+"   State "+String((int)data["stateBytes"])+" bytes");
        lines.add("Compared parameters "+String((int)data["parameters"])+"   Differences "+String((int)data["mismatches"]));
        lines.add((bool)data["volumeRestored"]?"Edited Volume restored":"Edited Volume unavailable");
        if((bool)data["stateIdentical"])lines.add("State bytes match");
        else if(pass)lines.add("All compared controls match. Internal state bytes differ.");
        if(!json.replaceWithText(JSON::toString(data,false)))return 2;
    }else lines.add(r.status==Status::timeout?"Worker timeout":"Missing Vial or no worker report");
    if(!text.replaceWithText(lines.joinIntoString("\r\n")+"\r\n"))return 2;
    return pass?0:1;
}
}
bool isCommand(const StringArray& args){
    return args.size()>0 && (args[0]==isolate22::command||args[0]==inspectArg||args[0]==testArg||args[0]==scanArg||args[0]==batchArg);
}
int execute(const StringArray& args){
    if(!isCommand(args))return 2;
    if(args[0]==isolate22::command)return isolate22::run(args);
    if(args[0]==batchArg){
        if(args.size()!=2||args[1].isEmpty())return 2;
        return checkVial(File::getCurrentWorkingDirectory().getChildFile(args[1]));
    }
    if(args.size()!=3||!File::isAbsolutePath(args[1])||!File::isAbsolutePath(args[2]))return 2;
    const File out(args[1]),source(args[2]);
    if(!source.hasFileExtension("vst3"))return 2;
    if(args[0]==inspectArg){
        if(out.exists()||out.isSymbolicLink()||!out.hasFileExtension("xml")||!out.getParentDirectory().isDirectory()
           ||out.isAChildOf(source)||!source.exists())return 2;
        AudioPluginFormatManager formats;
        addDefaultFormatsToManager(formats);
        XmlElement entries("TYPES");
        for(auto* fmt:formats.getFormats())if(fmt->getName()=="VST3"){
            OwnedArray<PluginDescription> types;
            fmt->findAllTypesForFile(types,source.getFullPathName());
            for(auto* type:types)entries.addChildElement(type->createXml().release());
        }
        return entries.getNumChildElements()>0&&entries.writeTo(out)?0:1;
    }
    if(args[0]==scanArg)return writeMetadata(out,source);
    return runPluginCheck(out,source);
}
std::unique_ptr<KnownPluginList::CustomScanner> isolatedScanner(){
    struct Scanner final:KnownPluginList::CustomScanner{
        bool findPluginTypesFor(AudioPluginFormat& format,OwnedArray<PluginDescription>& out,const String& file)override{
            if(format.getName()!="VST3"){format.findAllTypesForFile(out,file);return true;}
            if(!File::isAbsolutePath(file))return false;
            Worker worker;
            worker.start(Task::inspect,File(file));
            while(!worker.poll()){
                if(shouldExit()){worker.stop();return false;}
                Thread::sleep(12);
            }
            for(auto& d:worker.result.types)out.add(new PluginDescription(d));
            return worker.result.completed();
        }
    };
    return std::make_unique<Scanner>();
}
Worker::~Worker(){stop();}
void Worker::finish(Status status,String message){
    result.status=status;
    result.detail=std::move(message);
    if(report!=File()){
        report.deleteFile();
        folder.deleteFile();
        report=File();folder=File();
    }
}
void Worker::terminate(){
    if(child.isRunning()){child.kill();child.waitForProcessToFinish(250);}
}
void Worker::stop(){
    if(result.status!=Status::running)return;
    terminate();
    finish(Status::stopped,ko("사용자가 점검을 중지함"));
}
int Worker::remaining() const {
    return jmax(0,(int)std::ceil((deadline-Time::getMillisecondCounterHiRes())*.001));
}
void Worker::start(Task mode,const File& source){
    stop();task=mode;result={};inspected=source;
   #if JUCE_WINDOWS
    if(mode==Task::inspect&&source.isDirectory()){
       #if JUCE_ARM
        inspected=source.getChildFile("Contents/arm64-win").getChildFile(source.getFileName());
       #else
        inspected=source.getChildFile("Contents/x86_64-win").getChildFile(source.getFileName());
       #endif
    }
   #endif
    if(!source.hasFileExtension("vst3")||!source.exists()){
        finish(Status::failed,ko("VST3 파일을 찾을 수 없음"));return;
    }
    folder=File::getSpecialLocation(File::tempDirectory).getChildFile("hw-check-"+Uuid().toString());
    if(folder.exists()||folder.isSymbolicLink()||folder.createDirectory().failed()){
        finish(Status::failed,ko("임시 폴더를 만들 수 없음"));return;
    }
    report=folder.getChildFile(task==Task::process?"result.json":"scan.xml");
    const auto exe=File::getSpecialLocation(File::currentExecutableFile);
    const StringArray args{exe.getFullPathName(),task==Task::process?testArg:(task==Task::inspect?inspectArg:scanArg),
                           report.getFullPathName(),inspected.getFullPathName()};
    if(!child.start(args,0)){finish(Status::failed,ko("점검 과정을 시작할 수 없음"));return;}
    deadline=Time::getMillisecondCounterHiRes()+timeoutSeconds*1000.;
    result.status=Status::running;
}
bool Worker::poll(){
    if(result.status!=Status::running)return true;
    if(child.isRunning()){
        if(remaining()>0)return false;
        terminate();
        finish(Status::timeout,ko("20초 동안 응답이 없음"));
        return true;
    }
    auto code=child.getExitCode();
    if(!report.existsAsFile()||report.isSymbolicLink()||report.getSize()>(task==Task::inspect?2097152:65536)){
        finish(Status::failed,ko("플러그인을 여는 중 점검이 종료됨"));return true;
    }
    if(task==Task::inspect){
        auto xml=parseXML(report);
        if(code==0&&xml&&xml->hasTagName("TYPES")){
            for(auto* node:xml->getChildIterator()){
                PluginDescription d;
                if(d.loadFromXml(*node)&&d.pluginFormatName=="VST3"&&d.name.isNotEmpty()
                   &&d.fileOrIdentifier==inspected.getFullPathName())result.types.add(d);
            }
        }
        const bool ok=!result.types.isEmpty();
        finish(ok?Status::passed:Status::failed,ok?String():ko("VST3 정보 확인 실패"));
    }else if(task==Task::discover){
        const auto xml=parseXML(report);
        const bool ok=code==0 && xml && result.description.loadFromXml(*xml);
        finish(ok?Status::passed:Status::failed,ok?String():ko("VST3 정보 확인 실패"));
    }else{
        result=parseReport(JSON::parse(report),code);
        finish(result.status,result.detail);
    }
    return true;
}

bool verify(){
    const auto file=File::getSpecialLocation(File::tempDirectory).getChildFile(Uuid().toString()+".vst3");
    Worker w;
    w.start(Task::process,file);
    if(!w.poll()||w.result.status!=Status::failed||w.result.detail.contains(file.getFullPathName()))return false;
    auto input=JSON::parse(R"({"ok":true,"version":"1","sampleRate":48000,"blockSize":512,"frames":36864,"peak":0.5,"stateRestored":true,"stateIdentical":true,"stateBytes":312})");
    if(parseReport(input,0).status!=Status::passed||parseReport(input,1).completed()||parseReport(var(),0).completed())return false;
    input.getDynamicObject()->setProperty("peak",0.);
    if(parseReport(input,0).status!=Status::silent)return false;
    input.getDynamicObject()->setProperty("stateRestored",false);
    return !parseReport(input,0).completed() && clean("/private/tmp/name").isEmpty() &&
        clean("C:\\Folder\\name").isEmpty() && !isCommand({"--self-test"}) && isCommand({"--check-plugins"});
}
}

namespace hw::diagnostics {
namespace {
using namespace studio_ui;
struct Entry {
    File file;
    String name,version;
    Result result;
    bool builtIn=false;
};

class CheckPanel final : public Component, private ListBoxModel, private Timer {
    std::vector<Entry> rows;
    Worker worker;
    std::vector<int> queue;
    int next=0,active=-1;
    ListBox list;
    TextButton go{ko("선택 점검")},all{ko("전체 점검")},stopButton{ko("중지")},
        copy{ko("보고서 복사")},back{ko("셋업으로")};
    bool running() const {return active>=0;}
    bool valid(int index) const {return isPositiveAndBelow(index,(int)rows.size());}
    int getNumRows() override{return (int)rows.size();}
    void selectedRowsChanged(int) override{refresh();}
    void refresh(){
        go.setEnabled(!running()&&valid(list.getSelectedRow()));
        all.setEnabled(!running());
        stopButton.setEnabled(running());
        copy.setEnabled(!running() && std::any_of(rows.begin(),rows.end(),[](const Entry& r){return r.result.status!=Status::pending;}));
        list.repaint();repaint();
    }
    void repaintState(){
        auto& entry=rows[(size_t)active];
        entry.result=worker.result;
        if(entry.result.version.isNotEmpty())entry.version=entry.result.version;
        if(entry.result.completed()&&entry.builtIn){
            const bool piano=entry.name=="Monginst";
            if(entry.result.data["name"].toString()!=entry.name ||
               !entry.result.data["manufacturer"].toString().equalsIgnoreCase(piano?"nemong":"Vial Audio")||
               !(bool)entry.result.data["instrument"]){
                entry.result.status=Status::failed;
                entry.result.detail=entry.name+ko(" 정보 불일치");
            }else if(!(bool)entry.result.data["volumeRestored"] || (int)entry.result.data["mismatches"]>0){
                entry.result.status=Status::failed;
                entry.result.detail=entry.name+ko(" 설정 불일치");
            }
        }
        refresh();
    }
    void startNext(){
        if(next>=(int)queue.size()){
            active=-1;
            stopTimer();
        }else{
            active=queue[(size_t)next++];
            auto& entry=rows[(size_t)active];
            list.scrollToEnsureRowIsOnscreen(active);
            worker.start(Task::process,entry.file);
            repaintState();
            startTimer(80);
        }
        refresh();
    }
    void begin(bool every){
        if(running())return;
        const auto selected=list.getSelectedRow();
        if(!every&&!valid(selected))return;
        next=0;queue.clear();
        for(int i=0;i<getNumRows();++i){
            if(every||i==selected){
                rows[(size_t)i].result={};
                queue.push_back(i);
            }
        }
        copy.setButtonText(ko("보고서 복사"));
        startNext();
    }
    void stopNow(){
        stopTimer();
        if(running()){
            worker.stop();
            repaintState();
            active=-1;
            refresh();
        }
    }
    void timerCallback() override{
        if(!running())return;
        if(!worker.poll()){repaint();return;}
        repaintState();
        startNext();
    }
    String text() const {
        StringArray content;
        content.add(ko("화또루 ")+String(JUCE_APPLICATION_VERSION_STRING)+ko(" · VST3 점검"));
        content.add("48 kHz   512 smp   Stereo");
        for(const auto& row:rows){
            StringArray fields{statusName(row.result.status),row.name,row.version,row.result.detail};
            fields.removeEmptyStrings();
            content.add(fields.joinIntoString("   "));
            const auto& data=row.result.data;
            if(data.isObject()&&row.result.completed()){
                content.add(ko("  비교한 노브 ")+String((int)data["parameters"])+ko("개  ·  차이 ")
                    +String((int)data["mismatches"])+ko("개  ·  설정 ")+String((int)data["stateBytes"])+" B");
            }
        }
        return content.joinIntoString("\n");
    }
    void paintListBoxItem(int i, Graphics& g,int w,int h,bool selected)override{
        if(!valid(i))return;
        const auto& item=rows[(size_t)i];
        const auto status=item.result.status;
        g.fillAll(selected?selection:(i%2?panel:bg));
        if(selected){g.setColour(accent);g.fillRect(0,0,3,h);}
        g.setFont(FontOptions(14));
        g.setColour(ink);
        g.drawText(item.name,12,0,w-427,h,Justification::centredLeft,true);
        g.setColour(ink.withAlpha(.74f));
        g.drawText(item.version.isEmpty()?String("-"):item.version,w-411,0,85,h,Justification::centredLeft,true);
        const auto colour=status==Status::passed?trackColours[4]:
            status==Status::pending?keyWhite:status==Status::running?accent:warning;
        g.setColour(colour);g.drawText(statusName(status),w-319,0,76,h,Justification::centredLeft,true);
        g.setColour(ink.withAlpha(.9f));
        g.drawText(item.result.detail,w-242,0,231,h,Justification::centredRight,true);
    }
    String getTooltipForRow(int i)override{
        if(!valid(i))return {};
        const auto& item=rows[(size_t)i];
        return item.name+"  "+item.version+"\n"+item.result.detail;
    }
    void listBoxItemDoubleClicked(int i,const MouseEvent&)override{
        if(!running()&&valid(i)){list.selectRow(i);begin(false);}
    }
public:
    CheckPanel(const KnownPluginList& plugins,std::function<void()> leave){
        rows.push_back({bundled(),"Vial",{}, {},true});
        rows.push_back({File(setup::monginst().fileOrIdentifier),"Monginst",{}, {},true});
        for(const auto& d:plugins.getTypes()){
            if(!setup::recognised(d))continue;
            if(setup::bundledVial(d)||setup::bundledMonginst(d)){
                auto& row=rows[setup::bundledVial(d)?0:1];
                if(d.fileOrIdentifier==row.file.getFullPathName())row.version=clean(d.version);
                continue;
            }
            if(std::any_of(rows.begin(),rows.end(),[&](const Entry& row){return row.name==d.name;}))continue;
            rows.push_back({File(d.fileOrIdentifier),clean(d.name),clean(d.version)});
        }
        std::sort(rows.begin()+2,rows.end(),[](const Entry& a,const Entry& b){return a.name.compareNatural(b.name)<0;});
        addAndMakeVisible(list);list.setModel(this);
        list.setColour(ListBox::backgroundColourId,bg);
        list.setRowHeight(35);
        list.setMultipleSelectionEnabled(false);
        for(auto* b:{&go,&all,&stopButton,&copy})addAndMakeVisible(b);
        if(leave){
            addAndMakeVisible(back);
            back.onClick=[fn=std::move(leave),safe=SafePointer<CheckPanel>(this)]{
                MessageManager::callAsync([safe,fn]{if(safe)fn();});
            };
        }
        list.setComponentID("checkList");
        go.setComponentID("checkOne");all.setComponentID("checkAll");
        copy.setComponentID("checkCopy");stopButton.setComponentID("checkStop");
        go.onClick=[this]{begin(false);};
        all.onClick=[this]{begin(true);};
        stopButton.onClick=[this]{stopNow();};
        copy.onClick=[this]{
            SystemClipboard::copyTextToClipboard(text());
            copy.setButtonText(ko("복사됨"));
        };
        go.setColour(TextButton::buttonColourId,accent);
        go.setColour(TextButton::textColourOffId,bg);
        setSize(760,456);
        list.updateContent();list.selectRow(0);
        refresh();
    }
    ~CheckPanel()override{stopTimer();worker.stop();list.setModel(nullptr);}
    void resized()override{
        const int w=getWidth(),h=getHeight();
        list.setBounds(18,116,w-36,h-240);
        go.setBounds(w-140,h-52,122,34);
        all.setBounds(w-260,h-52,112,34);
        stopButton.setBounds(w-348,h-52,80,34);
        copy.setBounds(18,h-52,126,34);
        back.setBounds(152,h-52,104,34);
    }
    void paint(Graphics& g)override{
        const int w=getWidth(),h=getHeight();
        g.fillAll(bg);
        g.setColour(accent);g.setFont(FontOptions(17,Font::bold));
        g.drawText(ko("플러그인 점검"),20,16,205,26,Justification::centredLeft);
        g.setFont(FontOptions(14));
        g.drawText(ko("48 kHz   ·   512 smp   ·   Stereo"),w-301,16,281,26,Justification::centredRight);
        g.setColour(ink);
        g.drawText(ko("내장 악기와 설치한 VST3의 소리와 설정 복원을 확인합니다."),20,46,w-40,25,Justification::centredLeft);
        g.setColour(panel);g.fillRect(18,82,w-36,34);
        g.setColour(accent);
        g.drawText("VST3",30,82,122,34,Justification::centredLeft);
        const auto right=18+list.getVisibleRowWidth();
        g.drawText(ko("버전"),right-411,82,72,34,Justification::centredLeft);
        g.drawText(ko("상태"),right-319,82,72,34,Justification::centredLeft);
        g.drawText(ko("출력과 설정"),right-213,82,202,34,Justification::centredRight);
        g.setColour(line);g.drawHorizontalLine(h-122,18.f,(float)w-18);
        int passed=0,failed=0,silent=0;
        for(const auto& item:rows){
            auto s=item.result.status;
            if(s==Status::passed)++passed;
            else if(s==Status::silent)++silent;
            else if(s==Status::failed||s==Status::timeout)++failed;
        }
        g.setColour(failed?warning:ink);
        String message;
        if(running())message=String(next)+" / "+String((int)queue.size())+"    "+rows[(size_t)active].name+ko(" 점검 중   ·   제한 시간 ")+String(worker.remaining())+ko("초 남음");
        else message=ko("총 ")+String(getNumRows())+ko("개    ·    통과 ")+String(passed)+ko("    무음 ")+String(silent)+ko("    실패 ")+String(failed);
        g.drawText(message,20,h-116,w-40,24,Justification::centredLeft,true);
        g.setColour(muted);g.setFont(FontOptions(13));
        g.drawText(silent?ko("무음은 시험 신호가 출력되지 않은 경우입니다. Gate 등은 설정에 따라 무음일 수 있습니다."):
            ko("시험 신호는 스피커로 보내지 않습니다. 각 플러그인이 20초 안에 응답하지 않으면 건너뜁니다."),20,h-91,w-40,23,Justification::centredLeft,true);
    }
};
}
Component* makePluginPanel(const KnownPluginList& list,std::function<void()> leave){
    return new CheckPanel(list,std::move(leave));
}
}
namespace hw {
void Studio::openPluginDiagnostics(){
    if(busy())return;
    openUtility(juce::String::fromUTF8("플러그인 점검"),diagnostics::makePluginPanel(audio.plugins,{}));
    settingsWindow->setResizeLimits(660,360,1740,1140);
}
}
