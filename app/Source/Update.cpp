#include "Update.h"
#include "SamplePacks.h"
#include "SampleLibrary.h"
#include "EditorStyle21.h"
#include "Studio.h"
#if JUCE_MAC
 #include <unistd.h>
#endif

namespace hw::update {
using namespace juce;
namespace {
String ko(const char* s){return String::fromUTF8(s);}
#if JUCE_MAC
const String platform="-macOS.zip";
#else
const String platform="-Windows-x64.zip";
#endif
const String repository="https://github.com/nemong0428/hwaddoru/";
const String userAgent="User-Agent: Hwaddoru/" JUCE_APPLICATION_VERSION_STRING "\r\n";
#if defined(HWADDORU_UPDATE_TESTS) && HWADDORU_UPDATE_TESTS
String testSource;
#else
const String testSource;
#endif
String latestAddress(){return testSource.isEmpty()?String("https://api.github.com/repos/nemong0428/hwaddoru/releases/latest"):testSource+"latest.json";}
String downloads(){return testSource.isEmpty()?repository+"releases/download/":testSource+"download/";}
File dataFolder(){return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Hwaddoru");}
File resultFile(){return dataFolder().getChildFile("update-result.txt");}
const String workPrefix=".hwaddoru-update-";
File receipt(){return dataFolder().getChildFile("completed-update.txt");}

// Only discard a backup after the version that created it launches successfully.
// A failed install may leave the only usable copy of a file in its staging folder.
void markCompleted(const File& work,const File& record,const String& version){
    const auto id=work.getFileName().substring(workPrefix.length());
    record.replaceWithText(version+"\n"+work.getParentDirectory().getFullPathName()+"\n"+id);
}
void removeCompleted(const File& parent,const File& record){
    if(!record.existsAsFile()||record.isSymbolicLink()||record.getSize()>8192)return;
    const auto path=StringArray::fromLines(record.loadFileAsString());
    if(path.size()!=3||path[0]!=JUCE_APPLICATION_VERSION_STRING||path[1]!=parent.getFullPathName()||
       path[2].length()!=32||!path[2].containsOnly("0123456789abcdef"))return;
    const auto work=parent.getChildFile(workPrefix+path[2]);
    if(!work.isSymbolicLink()&&work.deleteRecursively(false))record.deleteFile();
}

File executable(){return File::getSpecialLocation(File::currentExecutableFile);}
#if JUCE_MAC
File bundle(){return executable().getParentDirectory().getParentDirectory().getParentDirectory();}
#endif
File installParent(){
   #if JUCE_MAC
    return bundle().getParentDirectory();
   #else
    return executable().getParentDirectory();
   #endif
}
File sampleTarget(){
   #if JUCE_MAC
    return dataFolder().getChildFile("SampleLibraries");
   #else
    return installParent().getChildFile("Instruments/SampleLibraries");
   #endif
}
bool writable(const File& folder){
    const auto probe=folder.getNonexistentChildFile(workPrefix+"check","",false);
    return folder.isDirectory()&&probe.createDirectory().wasOk()&&probe.deleteFile();
}
struct Pending {
    std::vector<Swap> items;
    File work;
    String version;
    bool restart=false;
};
Pending pending;
CriticalSection pendingLock;

#if JUCE_MAC
bool matchesBundle(const File& app,const String& version){
    const auto info=parseXML(app.getChildFile("Contents/Info.plist"));
    const auto* dict=info?info->getChildByName("dict"):nullptr;
    if(!dict||!app.getChildFile("Contents/MacOS/Hwaddoru").existsAsFile())return false;
    auto value=[&](const String& name){
        for(const auto* key:dict->getChildWithTagNameIterator("key")){
            const auto* next=key->getNextElement();
            if(key->getAllSubText()==name&&next&&next->hasTagName("string"))return next->getAllSubText();
        }
        return String();
    };
    return value("CFBundleIdentifier")=="studio.nemong.hwaddoru"&&value("CFBundleExecutable")=="Hwaddoru"
        &&value("CFBundleShortVersionString")==version;
}
Result runTool(const StringArray& command,const std::function<bool()>& stop){
    ChildProcess child;
    if(!child.start(command,0))return Result::fail(ko("업데이트 파일을 확인하지 못했습니다."));
    while(child.isRunning()){
        if(stop()){child.kill();return Result::fail({});}
        Thread::sleep(40);
    }
    return child.getExitCode()==0?Result::ok():Result::fail(ko("업데이트 파일을 확인하지 못했습니다."));
}
#endif
bool safeName(const String& name){
    if(name.isEmpty()||name.startsWithChar('/')||name.containsAnyOf("\\:\r\n\t\"?*<>|"))return false;
    for(const auto& part:StringArray::fromTokens(name.endsWithChar('/')?name.dropLastCharacters(1):name,"/",""))
        if(part.isEmpty()||part.endsWithChar('.')||part.endsWithChar(' '))return false;
    return true;
}
}

std::optional<Version> Version::parse(String text){
    text=text.trim();
    if(text.startsWithIgnoreCase("v"))text=text.substring(1);
    Version v;
    const auto base=text.upToFirstOccurrenceOf("-rc.",false,false);
    auto whole=[](const String& s){return s.isNotEmpty()&&s.length()<6&&(s.length()==1||!s.startsWithChar('0'))&&s.containsOnly("0123456789");};
    if(base!=text){
        const auto rc=text.substring(base.length()+4);
        if(!whole(rc)||rc.getIntValue()<1)return {};
        v.rc=rc.getIntValue();
    }
    const auto parts=StringArray::fromTokens(base,".","");
    if(parts.size()!=3)return {};
    for(int i=0;i<3;++i){
        if(!whole(parts[i]))return {};
        v.number[(size_t)i]=parts[i].getIntValue();
    }
    return v;
}
bool Version::newerThan(const Version& other)const{
    if(number!=other.number)return number>other.number;
    if((rc==0)!=(other.rc==0))return rc==0;
    return rc>other.rc;
}
bool Release::newer()const{
    const auto mine=Version::parse(JUCE_APPLICATION_VERSION_STRING),theirs=Version::parse(version);
    return mine&&theirs&&theirs->newerThan(*mine);
}
std::optional<Release> readRelease(const String& json,const String& source,const String& suffix){
    const auto root=JSON::parse(json);
    if(!root.isObject()||!root["tag_name"].isString()||!root["draft"].isBool()||!root["prerelease"].isBool()
       ||(bool)root["draft"]||(bool)root["prerelease"])return {};
    const auto tag=root["tag_name"].toString();
    const auto version=Version::parse(tag);
    if(!version||version->rc!=0||tag!=tag.trim())return {};
    Release release;
    release.version=tag.startsWithIgnoreCase("v")?tag.substring(1):tag;
    release.page=repository+"releases/tag/"+URL::addEscapeChars(tag,false);
    const auto wanted="Hwaddoru-"+release.version+suffix;
    if(const auto* assets=root["assets"].getArray())for(const auto& asset:*assets){
        if(!asset.isObject()||asset["name"].toString()!=wanted||!asset["browser_download_url"].isString()||
           !asset["digest"].isString()||!(asset["size"].isInt()||asset["size"].isInt64()))continue;
        Download d{wanted,asset["browser_download_url"].toString(),asset["digest"].toString(),(int64)asset["size"]};
        if(!d.sha256.startsWith("sha256:"))continue;
        d.sha256=d.sha256.substring(7).toLowerCase();
        if(d.url!=source+tag+"/"+d.name||d.sha256.length()!=64||!d.sha256.containsOnly("0123456789abcdef")||
           d.size<1024||d.size>int64(1)<<30)continue;
        release.app=d;
        break;
    }
    return release;
}

bool setTestSource(const String& address){
   #if defined(HWADDORU_UPDATE_TESTS) && HWADDORU_UPDATE_TESTS
    const String prefix="http://127.0.0.1:";
    if(!address.startsWith(prefix)||!address.endsWithChar('/'))return false;
    const auto port=address.substring(prefix.length()).dropLastCharacters(1);
    if(port.length()>5||!port.containsOnly("0123456789")||port.getIntValue()<1||port.getIntValue()>65535)return false;
    testSource=address;
    return true;
   #else
    ignoreUnused(address);
    return false;
   #endif
}

Result inspectArchive(const File& file,const String& root,int64 limit){
    const auto damaged=Result::fail(ko("받은 파일의 구성이 올바르지 않습니다."));
    ZipFile zip(file);
    int64 bytes=0;
    std::set<String> names;
    if(zip.getNumEntries()<1||zip.getNumEntries()>20000)return damaged;
    for(int i=0;i<zip.getNumEntries();++i){
        const auto* e=zip.getEntry(i);
        if(e->isSymbolicLink||!safeName(e->filename)||!e->filename.startsWith(root+"/")||e->uncompressedSize<0||
           !names.insert(e->filename.toLowerCase()).second)return damaged;
        bytes+=e->uncompressedSize;
        if(bytes>limit)return damaged;
    }
    return Result::ok();
}
Result unpack(const File& file,const File& folder,const std::function<bool()>& stop){
    ZipFile zip(file);
    HeapBlock<char> buffer(1<<18);
    for(int i=0;i<zip.getNumEntries();++i){
        const auto* e=zip.getEntry(i);
        const auto target=folder.getChildFile(e->filename);
        const auto damaged=Result::fail(ko("받은 파일의 구성이 올바르지 않습니다."));
        if(e->isSymbolicLink||!safeName(e->filename)||!target.isAChildOf(folder)||folder.isSymbolicLink())return damaged;
        for(auto path=target;path!=folder;path=path.getParentDirectory())
            if(path.isSymbolicLink())return damaged;
        if(e->filename.endsWithChar('/')){if(target.createDirectory().failed())return Result::fail(ko("압축을 풀지 못했습니다."));continue;}
        std::unique_ptr<InputStream> in(zip.createStreamForEntry(i));
        if(!in||target.getParentDirectory().createDirectory().failed()||!target.deleteFile())return Result::fail(ko("압축을 풀지 못했습니다."));
        FileOutputStream out(target);
        if(out.failedToOpen())return Result::fail(ko("압축을 풀지 못했습니다."));
        int64 written=0;
        for(;;){
            if(stop())return Result::fail({});
            const int n=in->read(buffer,1<<18);
            if(n<=0)break;
            written+=n;
            if(written>e->uncompressedSize||!out.write(buffer,(size_t)n))return Result::fail(ko("압축을 풀지 못했습니다. 남은 용량을 확인하세요."));
        }
        out.flush();
        if(out.getStatus().failed()||written!=e->uncompressedSize)return Result::fail(ko("압축을 풀지 못했습니다. 남은 용량을 확인하세요."));
    }
    return Result::ok();
}

// Every old item is kept in the backup folder until the new version has started, and
// a failure part-way puts all of them back.
bool replaceItems(const std::vector<Swap>& items,const File& backup){
    auto move=[](const File& a,const File& b){
        // A virus scanner may hold a new file for a moment on Windows.
        for(int attempt=0;attempt<25;++attempt){
            if(a.isSymbolicLink()||b.exists()||b.isSymbolicLink())return false;
            if(a.moveFileTo(b))return true;
            Thread::sleep(80);
        }
        return false;
    };
    struct Done {File old,kept,from;};
    std::vector<Done> done;
    bool ok=!backup.exists()&&backup.createDirectory().wasOk();
    for(size_t i=0;ok&&i<items.size();++i){
        const auto& item=items[i];
        Done step{item.to,backup.getChildFile(String((int)i)),item.from};
        if(!item.from.exists()||item.from.isSymbolicLink()||item.to.isSymbolicLink()||
           (item.to.exists()&&item.from.isDirectory()!=item.to.isDirectory())||
           item.to.getParentDirectory().createDirectory().failed()){ok=false;break;}
        if(item.to.exists()&&!move(item.to,step.kept)){ok=false;break;}
        done.push_back(step);
        ok=move(item.from,item.to);
    }
    if(ok)return true;
    for(auto it=done.rbegin();it!=done.rend();++it){
        if(it->old.exists())move(it->old,it->from);
        if(it->kept.exists())move(it->kept,it->old);
    }
    return false;
}

String cannotInstall(){
   #if JUCE_MAC
    const auto app=bundle();
    if(!app.hasFileExtension("app"))return ko("이 실행 파일은 자동으로 바꿀 수 없습니다.");
    if(app.getFullPathName().contains("/AppTranslocation/"))return ko("화또루를 ‘응용 프로그램’ 폴더로 옮긴 뒤 다시 여세요.");
    const auto resources=app.getChildFile("Contents/Resources");
    if(resources.getChildFile("SampleLibraries").exists()||resources.getChildFile("SharedSamples.local").exists())
        return ko("샘플이 앱 안에 있는 개발용 앱은 자동으로 바꾸지 않습니다.");
   #else
    if(!executable().getFileName().equalsIgnoreCase("Hwaddoru.exe"))return ko("실행 파일 이름을 Hwaddoru.exe로 되돌린 뒤 다시 여세요.");
   #endif
    if(!writable(installParent()))return ko("화또루가 있는 폴더에 쓸 수 없습니다. 파일을 직접 받아 교체하세요.");
    return {};
}
String takeResult(){
    const auto file=resultFile();
    if(!file.existsAsFile()||file.getSize()>4096)return {};
    const auto text=file.loadFileAsString().trim();
    file.deleteFile();
    return text;
}
bool samplesMissing(){return inspectBanks21(activeSamples21()).banks==0;}

Service::Service():Thread("Hwaddoru update"){}
Service::~Service(){cancel();stopThread(20000);}
State Service::state()const{const ScopedLock guard(lock);return current;}
void Service::set(std::function<void(State&)> change){{const ScopedLock guard(lock);change(current);}sendChangeMessage();}
bool Service::automatic()const{return !dataFolder().getChildFile("skip-update-check.flag").exists();}
bool Service::setAutomatic(bool on){
    const auto flag=dataFolder().getChildFile("skip-update-check.flag");
    if(on)return flag.deleteFile();
    if(!flag.replaceWithText("1"))return false;
    if(isThreadRunning()&&!state().busy())cancel();
    return true;
}
bool Service::begin(State::Task task){
    auto failed=[&]{
        set([task](State& s){
            s.task=State::Task::none;
            const auto text=ko("작업을 시작하지 못했습니다. 잠시 후 다시 시도하세요.");
            if(task==State::Task::samples){s.sampleProblem=true;s.sampleLine=text;}
            else{s.problem=true;s.line=text;}
        });
        return false;
    };
    if(isThreadRunning()){
        if(state().busy())return false;
        // Give the silent check a chance to exit without killing a worker holding a lock.
        cancel();
        if(!waitForThreadToExit(500))return failed();
    }
    first=false;
    set([task](State& s){
        s.task=task;s.done=s.total=0;s.unpacking=false;
        if(task==State::Task::samples){s.sampleProblem=false;s.sampleLine={};}
        else{
            if(task==State::Task::check)s.release.reset();
            s.problem=false;
            s.line=task==State::Task::check?ko("확인 중…"):ko("업데이트 준비 중…");
        }
    });
    return startThread()||failed();
}
void Service::startup(){
    if(isThreadRunning())return;
    first=true;
    startThread(Priority::low);
}
void Service::check(){if(!state().appReady)begin(State::Task::check);}
void Service::fetchApp(){if(state().newer()&&!state().appReady)begin(State::Task::app);}
void Service::fetchSamples(){if(!state().samplesReady)begin(State::Task::samples);}
void Service::cancel(){
    signalThreadShouldExit();
    notify();
    const ScopedLock guard(streamLock);
    if(stream)stream->cancel();
}
void Service::tidy(){
    // The previous version may still be closing.
    if(wait(4000))return;
    if(!threadShouldExit())removeCompleted(installParent(),receipt());
}
void Service::run(){
    if(first){
        first=false;
        tidy();
        const auto stamp=dataFolder().getChildFile("last-update-check.txt");
        const auto age=Time::currentTimeMillis()-stamp.loadFileAsString().getLargeIntValue();
        if(threadShouldExit()||!automatic()||(testSource.isEmpty()&&age>=0&&age<24*60*60*1000))return;
        // Nobody asked for this one, so it stays silent unless there is something to install.
        if(checkNow().wasOk())stamp.replaceWithText(String(Time::currentTimeMillis()));
        sendChangeMessage();
        return;
    }
    const auto task=state().task;
    const auto result=task==State::Task::check?checkNow():task==State::Task::app?appNow():samplesNow();
    set([&](State& s){
        const auto text=result.wasOk()?String():result.getErrorMessage().isEmpty()||threadShouldExit()?ko("취소했습니다."):result.getErrorMessage();
        if(result.failed()){
            if(task==State::Task::samples){s.sampleLine=text;s.sampleProblem=true;}
            else{s.line=text;s.problem=true;}
        }
        s.task=State::Task::none;s.unpacking=false;
    });
}
Result Service::checkNow(){
    int status=0;
    String text;
    {
        WebInputStream web(URL(latestAddress()),false);
        web.withConnectionTimeout(15000).withExtraHeaders(userAgent+"Accept: application/vnd.github+json\r\n");
        {const ScopedLock guard(streamLock);stream=&web;}
        const bool connected=!threadShouldExit()&&web.connect(nullptr);
        if(connected){
            status=web.getStatusCode();
            MemoryOutputStream body;
            body.writeFromInputStream(web,4*1024*1024);
            text=body.toUTF8();
        }
        const ScopedLock guard(streamLock);stream=nullptr;
    }
    if(threadShouldExit())return Result::fail({});
    if(status==404)return Result::fail(ko("공개된 정식 버전을 찾을 수 없습니다."));
    if(status==403||status==429)return Result::fail(ko("GitHub 요청 한도를 넘었습니다. 잠시 뒤 다시 확인하세요."));
    if(status==0)return Result::fail(ko("GitHub에 연결하지 못했습니다. 인터넷 연결을 확인하세요."));
    const auto release=status==200?readRelease(text,downloads(),platform):std::nullopt;
    if(!release)return Result::fail(ko("새 버전 정보를 읽지 못했습니다."));
    set([&](State& s){
        if(!s.appReady)s.release=release;
        s.problem=false;
        s.line=s.appReady?s.line:release->newer()?ko("새 버전 ")+release->version+ko("이 나왔습니다."):ko("최신 버전입니다.");
    });
    return Result::ok();
}
Result Service::fetch(const Download& item,const File& target){
    if(threadShouldExit())return Result::fail({});
    if(target.isSymbolicLink()||target.isDirectory()||!target.deleteFile())return Result::fail(ko("임시 파일을 만들지 못했습니다."));
    set([&](State& s){s.done=0;s.total=item.size;s.unpacking=false;});
    int status=0;
    int64 done=0;
    bool written=true;
    {
        FileOutputStream out(target);
        if(out.failedToOpen())return Result::fail(ko("임시 파일을 만들지 못했습니다."));
        WebInputStream web(URL(item.url),false);
        web.withConnectionTimeout(20000).withExtraHeaders(userAgent);
        {const ScopedLock guard(streamLock);stream=&web;}
        if(!threadShouldExit()&&web.connect(nullptr)){
            status=web.getStatusCode();
            HeapBlock<char> buffer(1<<17);
            auto shown=Time::getMillisecondCounter();
            while(status==200&&written&&done<=item.size&&!threadShouldExit()){
                const int n=web.read(buffer,1<<17);
                if(n<=0)break;
                written=out.write(buffer,(size_t)n);
                done+=n;
                if(Time::getMillisecondCounter()-shown>120){
                    shown=Time::getMillisecondCounter();
                    set([&](State& s){s.done=done;});
                }
            }
        }
        {const ScopedLock guard(streamLock);stream=nullptr;}
        out.flush();
        written=written&&out.getStatus().wasOk();
    }
    if(threadShouldExit())return Result::fail({});
    if(!written)return Result::fail(ko("파일을 저장하지 못했습니다. 남은 용량을 확인하세요."));
    if(status!=200)return Result::fail(status==404?ko("받을 파일이 아직 공개되지 않았습니다."):ko("파일을 받지 못했습니다. 인터넷 연결을 확인하세요."));
    set([&](State& s){s.done=done;s.unpacking=true;});
    if(done!=item.size)return Result::fail(ko("다운로드가 중간에 끊겼습니다. 다시 시도하세요."));
    if(!SHA256(target).toHexString().equalsIgnoreCase(item.sha256))
        return Result::fail(ko("받은 파일의 SHA-256이 일치하지 않아 사용하지 않았습니다."));
    return Result::ok();
}
Result Service::appNow(){
    const auto release=state().release;
    if(!release||!release->newer()||!release->app)return Result::fail(ko("자동으로 설치할 수 있는 파일이 없습니다. 배포 페이지에서 확인하세요."));
    if(const auto reason=cannotInstall();reason.isNotEmpty())return Result::fail(reason);
    const auto parent=installParent();
    const auto free=parent.getBytesFreeOnVolume();
    if(free>0&&free<release->app->size*5)return Result::fail(ko("저장 공간이 부족합니다. ")+File::descriptionOfSizeInBytes(release->app->size*5)+ko(" 이상 비워 주세요."));
    const auto work=parent.getChildFile(workPrefix+Uuid().toString());
    if(work.exists()||work.isSymbolicLink()||work.createDirectory().failed())return Result::fail(ko("화또루가 있는 폴더에 쓸 수 없습니다. 파일을 직접 받아 교체하세요."));
    auto stop=[this]{return threadShouldExit();};
    auto result=[&]()->Result{
        const auto zip=work.getChildFile("download.zip"),fresh=work.getChildFile("new");
        if(auto r=fetch(*release->app,zip);r.failed())return r;
        const auto root="Hwaddoru-"+release->version+platform.dropLastCharacters(4);
        if(auto r=inspectArchive(zip,root,int64(4)<<30);r.failed())return r;
        Pending next;
        next.work=work;next.version=release->version;
       #if JUCE_MAC
        // ditto keeps the executable permissions recorded in the archive.
        if(auto r=runTool({"/usr/bin/ditto","-x","-k",zip.getFullPathName(),fresh.getFullPathName()},stop);r.failed())return r;
        const auto app=fresh.getChildFile(root+"/Hwaddoru.app");
        if(!matchesBundle(app,release->version))
            return Result::fail(ko("받은 파일의 구성이 올바르지 않습니다."));
        if(auto r=runTool({"/usr/bin/codesign","--verify","--deep","--strict",app.getFullPathName()},stop);r.failed())return r;
        next.items.push_back({app,bundle()});
       #else
        if(auto r=unpack(zip,fresh,stop);r.failed())return r;
        const auto base=fresh.getChildFile(root);
        const auto listed=JSON::parse(base.getChildFile("SHA256.json"));
        const auto* hashes=listed.getDynamicObject();
        const auto files=base.findChildFiles(File::findFiles,true);
        if(!hashes||!base.getChildFile("Hwaddoru.exe").existsAsFile()||files.size()!=hashes->getProperties().size()+1)
            return Result::fail(ko("받은 파일의 구성이 올바르지 않습니다."));
        for(const auto& file:files){
            if(threadShouldExit())return Result::fail({});
            const auto name=file.getRelativePathFrom(base).replaceCharacter('\\','/');
            if(name!="SHA256.json"&&!SHA256(file).toHexString().equalsIgnoreCase(hashes->getProperty(name).toString()))
                return Result::fail(ko("받은 파일의 SHA-256이 일치하지 않아 사용하지 않았습니다."));
            const auto target=parent.getChildFile(name);
            for(auto dir=target.getParentDirectory();dir!=parent;dir=dir.getParentDirectory())
                if(dir.isSymbolicLink())return Result::fail(ko("설치 폴더에 연결된 폴더가 있어 직접 업데이트해야 합니다."));
            next.items.push_back({file,target});
        }
       #endif
        zip.deleteFile();
        const ScopedLock guard(pendingLock);
        if(stop())return Result::fail({});
        next.restart=pending.restart;
        pending=next;
        return Result::ok();
    }();
    if(result.failed()){work.deleteRecursively(false);return result;}
    set([&](State& s){s.appReady=true;s.line=release->version+ko(" 준비 완료 · 종료할 때 적용됩니다.");});
    return result;
}
Result Service::samplesNow(){
    const auto target=sampleTarget(),folder=target.getSiblingFile("SampleLibraries.part");
    if(inspectBanks21(target).banks){set([](State& s){s.samplesReady=true;s.sampleLine=ko("준비 완료 · 다시 시작하면 사용할 수 있습니다.");});return Result::ok();}
    if(folder.isSymbolicLink()||folder.createDirectory().failed()||!writable(folder))return Result::fail(ko("샘플 폴더에 쓸 수 없습니다. ")+target.getParentDirectory().getFullPathName());
    auto mark=[&](const SamplePack& p){return folder.getChildFile(String(p.name)+".done");};
    auto finished=[&](const SamplePack& p){return mark(p).loadFileAsString()==p.sha256;};
    int64 need=0,largest=0;
    for(const auto& p:samplePacks)if(!finished(p)){need+=p.unpacked;largest=jmax(largest,(int64)p.size);}
    const auto free=folder.getBytesFreeOnVolume();
    if(free>0&&free<need+largest+(int64(512)<<20))
        return Result::fail(ko("저장 공간이 부족합니다. ")+File::descriptionOfSizeInBytes(need+largest+(int64(512)<<20))+ko(" 이상 비워 주세요."));
    int index=0;
    for(const auto& p:samplePacks){
        ++index;
        if(finished(p))continue;
        set([&](State& s){s.sampleLine=String(index)+" / "+String((int)std::size(samplePacks));});
        const auto zip=folder.getChildFile("download.zip");
        auto result=fetch({p.name,downloads()+samplePackTag+"/"+p.name,p.sha256,p.size},zip);
        if(result.wasOk())result=inspectArchive(zip,"SampleLibraries",p.unpacked);
        if(result.wasOk())result=unpack(zip,folder,[this]{return threadShouldExit();});
        zip.deleteFile();
        if(result.failed())return result; // Finished parts stay, so the next attempt continues from here.
        if(!mark(p).replaceWithText(p.sha256))return Result::fail(ko("파일을 저장하지 못했습니다. 남은 용량을 확인하세요."));
    }
    const auto ready=folder.getChildFile("SampleLibraries");
    if(!inspectBanks21(ready).banks){
        for(const auto& p:samplePacks)mark(p).deleteFile();
        return Result::fail(ko("받은 샘플을 확인하지 못했습니다. 다시 시도하세요."));
    }
    // Whatever was there did not work, but it may still be the user's. Keep it beside the new one.
    if(threadShouldExit())return Result::fail({});
    const bool hadTarget=target.exists();
    const auto previous=target.getNonexistentSibling(false);
    if(ready.isSymbolicLink()||target.isSymbolicLink()||(hadTarget&&!target.moveFileTo(previous)))
        return Result::fail(ko("기존 SampleLibraries 폴더를 옮기지 못했습니다."));
    if(!ready.moveFileTo(target)){
        if(hadTarget&&!target.exists())previous.moveFileTo(target);
        return Result::fail(ko("샘플 폴더에 쓸 수 없습니다. ")+target.getFullPathName());
    }
    for(const auto& p:samplePacks)mark(p).deleteFile();
    folder.deleteFile(); // Only remove the staging folder if no unrelated files remain.
    set([](State& s){s.samplesReady=true;s.sampleProblem=false;s.sampleLine=ko("준비 완료 · 다시 시작하면 사용할 수 있습니다.");});
    return Result::ok();
}

namespace {std::unique_ptr<Service> instance;}
Service& service(){if(!instance)instance=std::make_unique<Service>();return *instance;}
void shutdown(){instance.reset();}

void requestRestart(Studio& studio){
    if(studio.busy()||service().state().busy())return;
    studio.requestClose([]{
        {const ScopedLock guard(pendingLock);pending.restart=true;}
        JUCEApplicationBase::quit();
    });
}
void handoff(){
    const ScopedLock guard(pendingLock);
    if(!pending.items.empty()){
        const bool ok=replaceItems(pending.items,pending.work.getChildFile("old"));
        if(ok)markCompleted(pending.work,receipt(),pending.version);
        resultFile().replaceWithText(ok?pending.version+ko(" 업데이트 완료"):ko("업데이트에 실패했습니다. 백업 위치 · ")+pending.work.getFullPathName());
        pending.items.clear();
    }
    if(!pending.restart)return;
    pending.restart=false;
   #if JUCE_MAC
    // Launch Services would bring this closing copy forward instead of opening the new one.
    ChildProcess wait;
    wait.start(StringArray{"/bin/sh","-c","while /bin/kill -0 \"$1\" 2>/dev/null; do /bin/sleep 0.2; done; /usr/bin/open \"$2\"","sh",
        String((int)getpid()),bundle().getFullPathName()},0);
   #else
    executable().startAsProcess();
   #endif
}

namespace {
class Panel final:public Component,private ChangeListener {
    Studio& studio;
    TextButton look{ko("지금 확인")},notes{ko("변경 내용")},act{ko("업데이트")},get{ko("받기")},stop{ko("취소")};
    ToggleButton daily{ko("실행할 때 새 버전 확인")};
    State shown;
    bool missing=samplesMissing();
    void changeListenerCallback(ChangeBroadcaster*)override{reflect();}
    void reflect(){
        shown=service().state();
        const bool idle=!shown.busy(),newer=shown.newer();
        look.setVisible(!shown.appReady);look.setEnabled(idle);
        notes.setVisible(newer);
        act.setVisible(newer||shown.appReady);act.setEnabled(idle);
        act.setButtonText(shown.appReady?ko("다시 시작"):newer?shown.release->version+ko(" 업데이트"):String());
        get.setVisible(missing||shown.samplesReady);get.setEnabled(idle);
        get.setButtonText(shown.samplesReady?ko("다시 시작"):ko("받기"));
        stop.setVisible(shown.busy());
        resized();repaint();
    }
    static String size(int64 n){return File::descriptionOfSizeInBytes(n);}
    void bar(Graphics& g,int y,const String& prefix){
        const auto part=shown.total>0?jlimit(0.,1.,(double)shown.done/(double)shown.total):0.;
        auto area=Rectangle<int>(24,y,getWidth()-48,6);
        g.setColour(editor21::inset);g.fillRect(area);
        g.setColour(studio_ui::accent);g.fillRect(area.withWidth(roundToInt(area.getWidth()*part)));
        g.setColour(editor21::secondary);g.setFont(FontOptions(14));
        g.drawText(prefix+(shown.unpacking?ko("파일 확인 중…"):size(shown.done)+" / "+size(shown.total)),24,y+10,getWidth()-150,24,Justification::centredLeft);
    }
public:
    explicit Panel(Studio& owner):studio(owner){
        for(auto* b:{&look,&notes,&act,&get,&stop}){addChildComponent(b);editor21::style(*b,b==&notes||b==&stop?"text":"field");}
        addAndMakeVisible(daily);
        look.setComponentID("updateCheck");act.setComponentID("updateInstall");get.setComponentID("updateSamples");stop.setComponentID("updateCancel");
        daily.setToggleState(service().automatic(),dontSendNotification);
        daily.setTooltip(ko("하루에 한 번 GitHub에서 최신 버전 번호만 확인합니다."));
        daily.onClick=[this]{if(!service().setAutomatic(daily.getToggleState()))daily.setToggleState(service().automatic(),dontSendNotification);};
        look.onClick=[]{service().check();};
        notes.onClick=[this]{if(shown.release)URL(shown.release->page).launchInDefaultBrowser();};
        act.onClick=[this]{
            if(shown.appReady){requestRestart(studio);return;}
            // Without a file this copy can install, the release page is the next best place.
            if(!shown.release)return;
            const auto reason=cannotInstall();
            if(!shown.release->app||reason.isNotEmpty()){
                AlertWindow::showAsync(MessageBoxOptions().withTitle(ko("직접 업데이트"))
                    .withMessage(reason.isNotEmpty()?reason:ko("자동으로 설치할 수 있는 파일이 없습니다. 배포 페이지에서 확인하세요."))
                    .withButton(ko("배포 페이지 열기")).withButton(ko("닫기")).withAssociatedComponent(this),
                    [page=shown.release->page](int r){if(r==1)URL(page).launchInDefaultBrowser();});
                return;
            }
            service().fetchApp();
        };
        get.onClick=[this]{if(shown.samplesReady)requestRestart(studio);else service().fetchSamples();};
        stop.onClick=[]{service().cancel();};
        service().addChangeListener(this);
        setSize(620,372);reflect();
    }
    ~Panel()override{service().removeChangeListener(this);}
    void resized()override{
        const int w=getWidth();
        look.setBounds(w-138,shown.newer()?60:104,114,32);
        act.setBounds(w-184,104,160,32);notes.setBounds(w-280,104,92,32);
        get.setBounds(w-138,246,114,32);
        stop.setBounds(w-100,shown.task==State::Task::samples?292:150,76,28);
        daily.setBounds(20,getHeight()-38,240,28);
    }
    void paint(Graphics& g)override{
        using namespace editor21;
        const int w=getWidth();
        g.fillAll(base);g.setColour(surface);g.fillRect(0,0,w,48);g.fillRect(0,getHeight()-44,w,44);
        auto text=[&](const String& s,int y,int right,Colour colour,bool bold=false){
            g.setFont(FontOptions(bold?16.f:14.f,bold?Font::bold:Font::plain));g.setColour(colour);
            g.drawFittedText(s,24,y-8,w-24-right,40,Justification::centredLeft,2,0.9f);
        };
        const Colour warning(0xffffa9b5);
        text("HWADDORU    " JUCE_APPLICATION_VERSION_STRING,12,24,studio_ui::accent,true);
        text(ko("앱"),66,24,studio_ui::ink,true);
        text(shown.line.isEmpty()?ko("GitHub에 올라온 최신 버전을 확인합니다."):shown.line,108,shown.newer()?290:150,shown.problem?warning:secondary);
        if(shown.task==State::Task::app)bar(g,146,{});
        g.setColour(divider);g.fillRect(24,192,w-48,1);
        text(ko("소리 라이브러리"),208,24,studio_ui::ink,true);
        int64 packed=0;for(const auto& p:samplePacks)packed+=p.size;
        const bool loading=shown.task==State::Task::samples;
        text(shown.sampleProblem||shown.samplesReady?shown.sampleLine:
             missing?ko("피아노 · 오케스트라 · 타악기 음색   ")+size(packed):ko("Salamander · VCSL · VSCO 2 사용 중"),
             250,missing||shown.samplesReady?150:24,shown.sampleProblem?warning:secondary);
        if(loading)bar(g,288,shown.sampleLine+"    ");
    }
};
}
Component* makePanel(Studio& studio){return new Panel(studio);}

bool verify(){
    auto v=[](const char* s){return *Version::parse(s);};
    bool ok=v("1.0.1").newerThan(v("1.0.0"))&&v("v1.10.0").newerThan(v("1.9.9"))&&v("1.0.0").newerThan(v("1.0.0-rc.9"))
        &&v("1.0.0-rc.10").newerThan(v("1.0.0-rc.9"))&&!v("1.0.0").newerThan(v("v1.0.0"))&&!v("1.0.0-rc.1").newerThan(v("1.0.0"));
    for(auto* s:{"","1.0","1.0.0.0","1.0.x","1.0.0-beta","1.0.0-rc.","1.0.0-rc.0","../1.0.0","1.0.0-rc.1/2","999999.0.0","01.2.3","1.2.03","1.2.3-rc.01"})ok=ok&&!Version::parse(s);

    const String source="https://github.com/nemong0428/hwaddoru/releases/download/",hash=String::repeatedString("ab",32);
    auto answer=[&](String url,String digest,String size="2048",String extra="false"){
        return R"({"tag_name":"v9.1.0","draft":false,"prerelease":)"+extra+R"(,"assets":[{"name":"Hwaddoru-9.1.0-macOS.zip","size":)"+size+
            R"(,"digest":")"+digest+R"(","browser_download_url":")"+url+R"("}]})";
    };
    const auto good=source+"v9.1.0/Hwaddoru-9.1.0-macOS.zip";
    auto read=[&](const String& json){return readRelease(json,source,"-macOS.zip");};
    const auto valid=answer(good,"sha256:"+hash);
    const auto full=read(valid);
    const auto windows=readRelease(valid.replace("-macOS.zip","-Windows-x64.zip"),source,"-Windows-x64.zip");
    const auto wrongPlatform=readRelease(valid,source,"-Windows-x64.zip");
    ok=ok&&windows&&windows->app&&windows->app->name=="Hwaddoru-9.1.0-Windows-x64.zip"&&wrongPlatform&&!wrongPlatform->app;
    for(const auto& json:{valid.replace("v9.1.0","v9.1.0-rc.1"),valid.replace("v9.1.0"," v9.1.0"),
                          valid.replace("draft","unknown"),valid.replace("false","true"),valid.replace("false","null")})
        ok=ok&&!read(json);
    ok=ok&&full&&full->newer()&&full->app&&full->app->size==2048&&full->app->sha256==hash&&full->page.endsWith("/tag/v9.1.0");
    // Without a digest, from another place or with a strange size there is nothing to install.
    for(const auto& json:{answer(good,""),answer(good,"sha256:12"),answer("https://example.com/Hwaddoru-9.1.0-macOS.zip","sha256:"+hash),
                          answer(good.replace("https:","http:"),"sha256:"+hash),answer(good,"sha256:"+hash,"12"),
                          answer(good,"sha256:"+hash,"\"2048\""),answer(good,"sha256:"+hash,"1073741825")}){
        const auto r=read(json);ok=ok&&r&&!r->app;
    }
    ok=ok&&!read(answer(good,"sha256:"+hash,"2048","true"))&&!read("")&&!read("{}")&&!read("<html>")&&!readRelease("[1]",source,"-macOS.zip");
    ok=ok&&!setTestSource("https://example.com/")&&!setTestSource("http://127.0.0.1:80@example.com/")&&!setTestSource("http://127.0.0.1.example.com:80/");

    for(auto* tail:{"65536/","0/","/","80/path/","80.evil/","80?tag=1/"})ok=ok&&!setTestSource(String("http://127.0.0.1:")+tail);
   #if !defined(HWADDORU_UPDATE_TESTS) || !HWADDORU_UPDATE_TESTS
    ok=ok&&!setTestSource("http://127.0.0.1:8080/");
   #endif

    TemporaryFile temporary("folder");
    const auto dir=temporary.getFile();
    struct Clean {File f;~Clean(){f.deleteRecursively(false);}} clean{dir};
    auto put=[](const File& f,const String& s){return f.getParentDirectory().createDirectory().wasOk()&&f.replaceWithText(s);};
    auto archive=[&](const char* name,const StringArray& entries){
        ZipFile::Builder zip;
        for(const auto& e:entries)zip.addEntry(std::make_unique<MemoryInputStream>("data",4,true),6,e,Time());
        const auto file=dir.getChildFile(name);
        FileOutputStream out(file);
        zip.writeToStream(out,nullptr);out.flush();
        return file;
    };
    dir.createDirectory();
    const auto fine=archive("good.zip",{"Root/a.txt",ko("Root/안내/b.txt")});
    ok=ok&&inspectArchive(fine,"Root",8).wasOk()&&inspectArchive(fine,"Root",7).failed()&&inspectArchive(fine,"Other",8).failed();
    int bad=0;
    for(const auto& e:{"Root/../x","/Root/x","Root\\x","Root//x","Root/C:x","Root/./x","Root/a./x","Root/a /x","Root/b?c","x"})
        ok=ok&&inspectArchive(archive(("bad"+String(++bad)+".zip").toRawUTF8(),{e}),"Root",99).failed();
    ok=ok&&inspectArchive(archive("twice.zip",{"Root/a","Root/A"}),"Root",99).failed();
    ok=ok&&unpack(fine,dir.getChildFile("out"),[]{return false;}).wasOk()&&dir.getChildFile(ko("out/Root/안내/b.txt")).loadFileAsString()=="data"
        &&unpack(fine,dir.getChildFile("stopped"),[]{return true;}).failed();

    const auto record=dir.getChildFile("complete.txt"),old=dir.getChildFile(workPrefix+Uuid().toString());
    const auto rescue=dir.getChildFile(workPrefix+"keep/old");
    put(old.getChildFile("old"),"previous");put(rescue,"user");
    markCompleted(old,record,"unexpected");
    removeCompleted(dir,record);
    ok=ok&&old.exists();
    markCompleted(old,record,JUCE_APPLICATION_VERSION_STRING);
    removeCompleted(dir.getChildFile("different"),record);
    ok=ok&&old.exists();
    removeCompleted(dir,record);
    ok=ok&&!old.exists()&&!record.exists()&&rescue.loadFileAsString()=="user";
   #if JUCE_MAC
    const auto testApp=dir.getChildFile("stub.app");
    const auto plist=testApp.getChildFile("Contents/Info.plist");
    const String metadata="<plist><dict><key>CFBundleIdentifier</key><string>studio.nemong.hwaddoru</string>"
        "<key>CFBundleExecutable</key><string>Hwaddoru</string><key>CFBundleShortVersionString</key><string>9.1.0</string></dict></plist>";
    put(plist,metadata);put(testApp.getChildFile("Contents/MacOS/Hwaddoru"),"stub");
    ok=ok&&matchesBundle(testApp,"9.1.0")&&!matchesBundle(testApp,"9.1.1");
    put(plist,metadata.replace("studio.nemong.hwaddoru","studio.nemong.hwaddoru.other"));
    ok=ok&&!matchesBundle(testApp,"9.1.0");
   #endif

    const auto app=dir.getChildFile("app"),fresh=dir.getChildFile("fresh");
    put(app.getChildFile("run"),"old");put(app.getChildFile("deep/data"),"old");put(app.getChildFile("mine"),"user");
    put(fresh.getChildFile("run"),"new");put(fresh.getChildFile("deep/data"),"new");put(fresh.getChildFile("deep/extra"),"new");
    std::vector<Swap> items;
    for(auto* name:{"run","deep/data","deep/extra"})items.push_back({fresh.getChildFile(name),app.getChildFile(name)});
    auto broken=items;broken.push_back({fresh.getChildFile("absent"),app.getChildFile("absent")});
    // One missing file must leave every old file as it was.
    ok=ok&&!replaceItems(broken,dir.getChildFile("back1"))&&app.getChildFile("run").loadFileAsString()=="old"
        &&app.getChildFile("deep/data").loadFileAsString()=="old"&&!app.getChildFile("deep/extra").exists()&&fresh.getChildFile("run").loadFileAsString()=="new";
    ok=ok&&!replaceItems({{fresh.getChildFile("run"),app.getChildFile("deep")}},dir.getChildFile("back3"))
        &&app.getChildFile("deep/data").loadFileAsString()=="old";
    ok=ok&&replaceItems(items,dir.getChildFile("back2"))&&app.getChildFile("run").loadFileAsString()=="new"
        &&app.getChildFile("deep/extra").loadFileAsString()=="new"&&app.getChildFile("mine").loadFileAsString()=="user"
        &&dir.getChildFile("back2/0").loadFileAsString()=="old";
    return ok;
}
}
