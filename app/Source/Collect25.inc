// Included by TransferCheck.cpp in hw::transfer.
namespace {
using namespace project25;
struct CopyResult {
    File folder;
    String error;
};
struct CopyProgress {
    std::atomic<int> verified{0},total{0};
};
// JUCE feeds the digest 64 bytes at a time. Buffer disk reads and reject
// incomplete input explicitly, including matching failures on both sides.
String digest(const File& f){
    FileInputStream input(f);
    if(input.failedToOpen())return {};
    BufferedInputStream buffered(input,256*1024);
    auto hash=SHA256(buffered).toHexString();
    if(input.getStatus().failed()||buffered.getPosition()!=f.getSize())return {};
    return hash;
}
std::vector<String> references(const Project& p){
    std::vector<String> files;
    for(const auto& t:p.tracks){
        for(const auto& c:t.audioClips)files.push_back(c.file);
        if(t.instrument=="drumsampler")for(auto& [key,pad]:t.drumPads)for(auto* path:pad.files())files.push_back(*path);
        if(t.frozenFile.isNotEmpty())files.push_back(t.frozenFile);
        if(t.instrument=="gm"&&t.pluginXml.isNotEmpty())files.push_back(t.pluginXml);
    }
    return files;
}
// Start from the on-disk document. No capture, active-path changes or state
// resets occur even if the user keeps editing during a long copy.
CopyResult collect(const File& source,const File& parent,const String& expected,CopyProgress& progress){
    auto fail=[](const String& s){return CopyResult{{},s};};
    if(!portable(source)||!source.existsAsFile()||!parent.isDirectory()||linked(parent)||linked(source)||
       linked(folderFor(source))||parent==folderFor(source)||parent.isAChildOf(folderFor(source)))
        return fail(ko("프로젝트 이름과 대상 폴더를 확인하세요. .media 폴더 밖을 선택하세요."));
    if(expected.isEmpty()||expected!=digest(source))return fail(ko("저장본이 변경됐습니다. 다시 확인하세요."));
    Project original;
    if(auto r=readProject(source,original);r.failed())return fail(r.getErrorMessage());
    const auto report=inspect(original,{source,false});
    if(report.missingCount)return fail(report.action());
    auto inputs=references(original);
    for(const auto& path:inputs){
        if(!File::isAbsolutePath(path)||linked(File(path)))return fail(ko("미디어 원본 경로를 확인하세요."));
    }
    auto dest=parent.getChildFile(source.getFileNameWithoutExtension()+" - Hwaddoru").getNonexistentSibling(false);
    if(dest.exists()||linked(dest))return fail(ko("새 폴더 이름을 만들 수 없습니다."));
    const auto temp=parent.getChildFile(".hwaddoru-"+Uuid().toString());
    std::error_code ec;
    if(!fs::create_directory(native(temp),ec)||ec)return fail(ko("선택한 위치에 새 폴더를 만들 수 없습니다."));
    struct Draft {
        File dir;
        bool published=false;
        ~Draft(){if(!published&&dir.isDirectory()&&!linked(dir))dir.deleteRecursively(false);}
    } draft{temp};
    const auto target=temp.getChildFile(source.getFileName());
    progress.verified=0;
    progress.total=report.mediaCount;
    Project reopened;
    // Collection explicitly requests the expanded project and its media folder.
    original.embedMedia=false;
    if(auto r=writeVerifiedProject27(target,original,reopened);r.failed())return fail(r.getErrorMessage());
    auto copies=references(reopened);
    if(copies.size()!=inputs.size()||reopened.tracks.size()!=original.tracks.size())return fail(ko("수집본의 미디어 목록이 일치하지 않습니다."));
    std::set<String> verified;
    StringArray hashes;
    auto header=digest(target);
    if(header.isEmpty())return fail(ko("수집본 문서를 확인하지 못했습니다."));
    hashes.add(header+"  "+target.getFileName());
    for(size_t i=0;i<inputs.size();++i){
        const auto src=File(inputs[i]),dst=File(copies[i]);
        if(dst.getParentDirectory()!=folderFor(target)||linked(dst)||!dst.existsAsFile()||!src.existsAsFile()||src.getSize()!=dst.getSize())
            return fail(ko("수집본에 누락된 파일이 있습니다.  ")+src.getFileName());
        if(!verified.insert(inputs[i]).second)continue;
        auto hash=digest(dst);
        if(hash.isEmpty()||hash!=digest(src))return fail(ko("원본과 복사본이 일치하지 않습니다.  ")+src.getFileName());
        hashes.add(hash+"  "+folderFor(target).getFileName()+"/"+dst.getFileName());
        ++progress.verified;
    }
    const auto check=inspect(reopened,{target,false});
    if(check.missingCount||check.needsSave||check.checkFilename||
       !temp.getChildFile("Hwaddoru.txt").replaceWithText(check.copyText(),false,false,"\n")||
       !temp.getChildFile("SHA256SUMS.txt").replaceWithText(hashes.joinIntoString("\n")+"\n",false,false,"\n"))
        return fail(ko("수집 결과와 파일 목록을 저장하지 못했습니다."));
    if(!source.existsAsFile()||digest(source)!=expected)
        return fail(ko("수집 중 저장본이 변경됐습니다. 다시 시도하세요."));
    if(!moveNew(temp,dest))return fail(ko("새 폴더를 완성하지 못했습니다. 다른 위치를 선택하세요."));
    draft.published=true;
    return {dest,{}};
}
bool testCollect(const File& dir){
    const auto root=dir.getChildFile("collect-"+Uuid().toString());
    const auto document=root.getChildFile("Transfer.hwaddoru");
    if(root.createDirectory().failed())return false;
    Project p;
    auto& t=p.tracks.emplace_back();t.instrument="audio";
    auto& c=t.audioClips.emplace_back();c.duration=.01;c.file=dir.getChildFile("audio-fixture.wav").getFullPathName();
    t.audioClips.push_back(c);
    auto& sample=p.tracks.emplace_back();sample.instrument="vcsl";sample.samplePatch="Probe";
    if(writeProject(document,p).failed())return false;
    const auto expected=SHA256(document).toHexString();
    const auto other=folderFor(document).getChildFile("other.wav");
    if(!other.replaceWithText("unused"))return false;
    CopyProgress progress;
    if(collect(document,root,"stale",progress).error.isEmpty()||collect(document,folderFor(document),expected,progress).error.isEmpty())return false;
    const auto a=collect(document,root,expected,progress);
    if(a.error.isNotEmpty()||progress.verified!=1||progress.total!=1||!a.folder.isDirectory())return false;
    const auto report=a.folder.getChildFile("Hwaddoru.txt").loadFileAsString();
    const auto copy=a.folder.getChildFile(document.getFileName());
    Project opened;
    if(!report.contains("VCSL")||report.contains(root.getFullPathName())||readProject(copy,opened).failed()||
       folderFor(copy).getNumberOfChildFiles(File::findFiles)!=1||!a.folder.getChildFile("SHA256SUMS.txt").existsAsFile())return false;
    const auto b=collect(document,root,expected,progress);
    return b.error.isEmpty()&&b.folder!=a.folder&&copy.existsAsFile()&&other.loadFileAsString()=="unused"&&SHA256(document).toHexString()==expected;
}
}
