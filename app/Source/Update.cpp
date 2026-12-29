#include "Update.h"
#include "Appearance.h"
#include "LibraryParts.h"
#include "SampleLibrary.h"
#include "EditorStyle21.h"
#include "Studio.h"
#if JUCE_MAC
 #include <unistd.h>
 #include <sys/clonefile.h>
 #include <CommonCrypto/CommonDigest.h>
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
String libraryDownloads(){return testSource.isEmpty()?String("https://github.com/nemong0428/hwaddoru-libraries/releases/download/"):downloads();}
File dataFolder(){return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Hwaddoru");}
File resultFile(){return dataFolder().getChildFile("update-result.txt");}
const String workPrefix=".hwaddoru-update-";
File receipt(){return dataFolder().getChildFile("completed-update.txt");}
File staged(){return dataFolder().getChildFile("staged-update.txt");}

// Only discard a backup after the version that created it launches successfully.
// A failed install may leave the only usable copy of a file in its staging folder.
bool recordWork(const File& work,const File& record,const String& version){
    const auto id=work.getFileName().substring(workPrefix.length());
    return record.replaceWithText(version+"\n"+work.getParentDirectory().getFullPathName()+"\n"+id);
}
File recordedWork(const File& parent,const File& record,const String& version){
    if(!record.existsAsFile()||record.isSymbolicLink()||record.getSize()>8192)return {};
    const auto path=StringArray::fromLines(record.loadFileAsString());
    if(path.size()!=3||(version.isNotEmpty()&&path[0]!=version)||path[1]!=parent.getFullPathName()||
       path[2].length()!=32||!path[2].containsOnly("0123456789abcdef"))return {};
    const auto work=parent.getChildFile(workPrefix+path[2]);
    return work.isSymbolicLink()?File():work;
}
void removeCompleted(const File& parent,const File& record){
    const auto work=recordedWork(parent,record,JUCE_APPLICATION_VERSION_STRING);
    if(work!=File()&&work.deleteRecursively(false))record.deleteFile();
}
// A download that never reached the swap holds nothing of the user's. Once "old" exists it may.
void removeAbandoned(const File& parent,const File& record){
    const auto work=recordedWork(parent,record,{});
    if(work==File())return;
    if(work.getChildFile("old").exists()||work.deleteRecursively(false))record.deleteFile();
}
// After a failed swap: true when every old file went back, so only the new version is left here.
bool discardFailed(const File& work){
    const auto old=work.getChildFile("old");
    if(old.isSymbolicLink()||old.getNumberOfChildFiles(File::findFilesAndDirectories)>0)return false;
    work.deleteRecursively(false);
    return true;
}
// Reads in large pieces and stops when asked. The sample packs are more than a gigabyte each.
String fileHash(const File& file,const std::function<bool()>& stop){
   #if JUCE_MAC
    // Hardware-accelerated on Apple Silicon. Check cancellation between chunks.
    FileInputStream stream(file);
    if(!stream.openedOk())return {};
    HeapBlock<char> bytes(1<<20);
    CC_SHA256_CTX ctx;
    CC_SHA256_Init(&ctx);
    while(!stream.isExhausted()){
        if(stop())return {};
        const auto n=stream.read(bytes.getData(),1<<20);
        if(n<=0)return {};
        CC_SHA256_Update(&ctx,bytes.getData(),(CC_LONG)n);
    }
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256_Final(digest,&ctx);
    return stop()||stream.getStatus().failed()?String():String::toHexString(digest,sizeof digest,0);
   #else
    struct Source final:InputStream {
        FileInputStream in;const std::function<bool()>& stop;
        Source(const File& f,const std::function<bool()>& s):in(f),stop(s){}
        int64 getTotalLength()override{return in.getTotalLength();}
        int64 getPosition()override{return in.getPosition();}
        bool setPosition(int64 p)override{return in.setPosition(p);}
        bool isExhausted()override{return in.isExhausted();}
        int read(void* out,int n)override{return stop()?0:in.read(out,n);}
    } source(file,stop);
    if(!source.in.openedOk())return {};
    BufferedInputStream buffered(&source,1<<20,false);
    const auto hash=SHA256(buffered).toHexString();
    return stop()?String():hash;
   #endif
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
Result unpack(const File& file,const File& folder,const std::function<bool()>& stop,
              const std::function<void(int64)>& report){
    int64 extracted=0;
    auto lastReport=Time::getMillisecondCounter();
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
            extracted+=n;
            if(report && Time::getMillisecondCounter()-lastReport>=120){
                report(extracted);
                lastReport=Time::getMillisecondCounter();
            }
        }
        out.flush();
        if(out.getStatus().failed()||written!=e->uncompressedSize)return Result::fail(ko("압축을 풀지 못했습니다. 남은 용량을 확인하세요."));
    }
    if(report)report(extracted);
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
    if(app.getFullPathName().contains("/AppTranslocation/"))return ko("Finder에서 Hwaddoru.app만 ‘응용 프로그램’ 폴더로 옮긴 뒤 다시 여세요. 폴더째로 옮기면 업데이트하지 못할 수 있습니다.");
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
bool samplesMissing(const String& id){return sampleInfo21(id).banks==0;}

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
bool Service::fetchSamples(const String& id){
    if(state().busy()||!isSampleLibrary(id))return false;
    set([&](State& s){
        s.library=id;s.samplesReady=false;
        if(s.problem){s.problem=false;s.line.clear();}
    });
    return begin(State::Task::samples);
}
void Service::cancel(){
    signalThreadShouldExit();
    notify();
    const ScopedLock guard(streamLock);
    if(stream)stream->cancel();
}
void Service::tidy(){
    // The previous version may still be closing.
    if(wait(4000))return;
    if(threadShouldExit())return;
    removeCompleted(installParent(),receipt());
    removeAbandoned(installParent(),staged());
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
Result Service::fetch(const Download& item,const File& target,int64 offset,int64 total){
    if(threadShouldExit())return Result::fail({});
    if(target.isSymbolicLink()||target.isDirectory()||!target.deleteFile())return Result::fail(ko("임시 파일을 만들지 못했습니다."));
    set([&](State& s){s.done=offset;s.total=total>0?total:item.size;s.unpacking=false;});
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
                    set([&](State& s){s.done=offset+jmin(done,item.size);});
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
    set([&](State& s){s.done=offset+jmin(done,item.size);s.unpacking=true;});
    if(done!=item.size)return Result::fail(ko("다운로드가 중간에 끊겼습니다. 다시 시도하세요."));
    const auto hash=fileHash(target,[this]{return threadShouldExit();});
    if(threadShouldExit())return Result::fail({});
    if(!hash.equalsIgnoreCase(item.sha256))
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
    // Lets the next start remove this folder if the app never gets to finish the job.
    recordWork(work,staged(),release->version);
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
            if(name!="SHA256.json"&&!fileHash(file,stop).equalsIgnoreCase(hashes->getProperty(name).toString()))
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
    if(result.failed()){if(work.deleteRecursively(false))staged().deleteFile();return result;}
    set([&](State& s){s.appReady=true;s.line=release->version+ko(" 준비 완료 · 종료할 때 적용됩니다.");});
    return result;
}
#include "LibraryInstall.inc"
String sampleSize(const String& id){return librarySize(id);}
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
        if(ok)recordWork(pending.work,receipt(),pending.version);
        resultFile().replaceWithText(ok?pending.version+ko(" 업데이트 완료"):
            discardFailed(pending.work)?ko("업데이트를 적용하지 못해 기존 버전을 유지했습니다. 다시 시도하세요."):
            ko("업데이트에 실패했습니다. 백업 위치 · ")+pending.work.getFullPathName());
        staged().deleteFile();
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

#include "LibraryPanel.inc"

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
    int64 unpackedBytes=0;
    ok=ok&&unpack(fine,dir.getChildFile("out"),[]{return false;},[&](int64 n){unpackedBytes=n;}).wasOk()&&unpackedBytes==8&&
        dir.getChildFile(ko("out/Root/안내/b.txt")).loadFileAsString()=="data"
        &&unpack(fine,dir.getChildFile("stopped"),[]{return true;}).failed();

    const auto record=dir.getChildFile("complete.txt"),old=dir.getChildFile(workPrefix+Uuid().toString());
    const auto rescue=dir.getChildFile(workPrefix+"keep/old");
    put(old.getChildFile("old"),"previous");put(rescue,"user");
    recordWork(old,record,"unexpected");
    removeCompleted(dir,record);
    ok=ok&&old.exists();
    recordWork(old,record,JUCE_APPLICATION_VERSION_STRING);
    removeCompleted(dir.getChildFile("different"),record);
    ok=ok&&old.exists();
    removeCompleted(dir,record);
    ok=ok&&!old.exists()&&!record.exists()&&rescue.loadFileAsString()=="user";
    // An interrupted download goes away. One that had started swapping files stays.
    const auto half=dir.getChildFile(workPrefix+Uuid().toString()),swapped=dir.getChildFile(workPrefix+Uuid().toString());
    put(half.getChildFile("new/app"),"new");put(swapped.getChildFile("old/0"),"user");
    recordWork(half,record,"9.1.0");
    removeAbandoned(dir.getChildFile("different"),record);
    ok=ok&&half.exists();
    removeAbandoned(dir,record);
    ok=ok&&!half.exists()&&!record.exists();
    recordWork(swapped,record,"9.1.0");
    removeAbandoned(dir,record);
    ok=ok&&!record.exists()&&swapped.getChildFile("old/0").loadFileAsString()=="user"&&!discardFailed(swapped)&&swapped.exists();
    put(half.getChildFile("new/app"),"new");half.getChildFile("old").createDirectory();
    ok=ok&&discardFailed(half)&&!half.exists();
    const auto sum=dir.getChildFile("sum.bin");
    MemoryBlock bytes((size_t)3000001);
    for(size_t i=0;i<bytes.getSize();++i)bytes[i]=(char)(i*31>>3);
    ok=ok&&sum.replaceWithData(bytes.getData(),bytes.getSize())&&fileHash(sum,[]{return false;})==SHA256(bytes).toHexString()
        &&fileHash(sum,[]{return true;}).isEmpty()&&fileHash(dir.getChildFile("none"),[]{return false;}).isEmpty();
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
