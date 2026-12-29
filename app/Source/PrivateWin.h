#pragma once
#include <JuceHeader.h>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <functional>
 #undef min
 #undef max
 #undef near
 #undef far
 #undef small

// Places the vendor's own VST3 in Hwaddoru's private folder. The caller owns a new
// temporary directory and requests consent before downloading. Vendor installers are
// read as data and never executed. Only the pinned extractors run.
// 0 ready, 1 local error, 3 unexpected file, 6 another file is in the way.
namespace hw::setup::win {
using juce::File;
using juce::String;
using Stop = std::function<bool()>;

struct Pinned {const char* name;juce::int64 size;const char* sha256;};

inline DWORD attributes(const File& file){return GetFileAttributesW(file.getFullPathName().toWideCharPointer());}
inline bool missing(const File& file){return attributes(file)==INVALID_FILE_ATTRIBUTES;}
inline bool plain(const File& file){
    const auto a=attributes(file);
    return a!=INVALID_FILE_ATTRIBUTES && !(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
}
inline bool matches(const File& file,const Pinned& p){
    return plain(file) && file.getSize()==p.size && juce::SHA256(file).toHexString()==p.sha256;
}
// Nobody can replace a file or folder between the check and its use.
struct Lock {
    HANDLE handle;
    explicit Lock(const File& path,bool folder=false)
        :handle(CreateFileW(path.getFullPathName().toWideCharPointer(),
                           folder?FILE_READ_ATTRIBUTES:GENERIC_READ,
                           folder?FILE_SHARE_READ|FILE_SHARE_WRITE:FILE_SHARE_READ,nullptr,
                           OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|(folder?FILE_FLAG_BACKUP_SEMANTICS:0),nullptr)){}
    ~Lock(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
    Lock(const Lock&)=delete;
    Lock& operator=(const Lock&)=delete;
    bool valid()const{
        BY_HANDLE_FILE_INFORMATION info{};
        return handle!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(handle,&info)
                && !(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT);
    }
};
inline bool writeNew(const File& path,const juce::MemoryBlock& bytes){
    HANDLE h=CreateFileW(path.getFullPathName().toWideCharPointer(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
                         FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    DWORD written=0;
    const auto ok=WriteFile(h,bytes.getData(),(DWORD)bytes.getSize(),&written,nullptr)
               && written==bytes.getSize() && FlushFileBuffers(h);
    CloseHandle(h);
    if(!ok)path.deleteFile();
    return ok;
}
inline bool runTool(const juce::StringArray& args,const Stop& cancelled){
    juce::ChildProcess tool;
    if(!tool.start(args,0))return false;
    const auto deadline=juce::Time::getMillisecondCounterHiRes()+60000.;
    while(tool.isRunning()){
        if(cancelled() || juce::Time::getMillisecondCounterHiRes()>=deadline){
            tool.kill();
            tool.waitForProcessToFinish(1500);
            return false;
        }
        juce::Thread::sleep(50);
    }
    return !cancelled() && tool.getExitCode()==0;
}
// Decode a single member from a verified in-memory ZIP. Archive names never become
// filesystem paths.
inline int unpackOne(const File& archive,const Pinned& zipFile,const Pinned& entry,const File& out,const Stop& cancelled){
    if(cancelled())return 1;
    if(!plain(archive) || archive.getSize()!=zipFile.size)return 3;
    juce::MemoryBlock bytes;
    juce::FileInputStream input(archive);
    if(input.readIntoMemoryBlock(bytes,(juce::ssize_t)zipFile.size+1)!=(size_t)zipFile.size ||
       juce::SHA256(bytes).toHexString()!=zipFile.sha256)return 3;
    juce::MemoryInputStream stream(bytes,false);
    juce::ZipFile zip(stream);
    const auto* member=zip.getEntry(entry.name);
    if(!member || member->isSymbolicLink || member->uncompressedSize!=entry.size)return 3;
    std::unique_ptr<juce::InputStream> data(zip.createStreamForEntry(*member));
    juce::MemoryBlock result;
    if(!data || data->readIntoMemoryBlock(result,(juce::ssize_t)entry.size+1)!=(size_t)entry.size)return 3;
    return writeNew(out,result)?0:1;
}
// 0 already there, 6 occupied by something else, -1 free.
inline int existing(const File& destination,const Pinned& plugin){
    const auto folder=attributes(destination);
    if(folder==INVALID_FILE_ATTRIBUTES)return -1;
    if(!(folder&FILE_ATTRIBUTE_DIRECTORY) || (folder&FILE_ATTRIBUTE_REPARSE_POINT))return 6;
    const auto target=destination.getChildFile(plugin.name);
    return missing(target)?-1:matches(target,plugin)?0:6;
}
inline int place(const File& source,const File& destination,const Pinned& plugin,const Stop& cancelled){
    if(const int state=existing(destination,plugin);state>=0)return state;
    Lock parent(source.getParentDirectory(),true),original(source);
    if(!parent.valid() || !original.valid() || !matches(source,plugin))return 3;
    juce::MemoryBlock bytes;
    if(cancelled() || !source.loadFileAsData(bytes) || destination.createDirectory().failed())return 1;
    Lock folder(destination,true);
    if(!folder.valid())return 6;
    // Atomic rename within the target folder. MoveFileW refuses an existing file.
    const auto stage=destination.getChildFile(juce::Uuid().toString()+".tmp"),target=destination.getChildFile(plugin.name);
    if(!writeNew(stage,bytes))return 1;
    const juce::ScopeGuard cleanup([&]{stage.deleteFile();});
    if(!matches(stage,plugin))return 3;
    if(cancelled())return 1;
    if(MoveFileW(stage.getFullPathName().toWideCharPointer(),target.getFullPathName().toWideCharPointer()))return 0;
    return missing(target)?1:matches(target,plugin)?0:6;
}

constexpr Pinned supermassivePlugin{"ValhallaSupermassive.vst3",4206080,"65385106a3a2c78857c45ed9cf560dfd3b3e5aff83efa42a73131af3100c523d"};
constexpr Pinned supermassiveZip{"supermassive.zip",3159342,"60e39b3628c7f6e0fe5f0e5e5a34e96badcfa5a314b2e0621f5712c31d32c1a6"};
constexpr Pinned supermassiveSetup{"ValhallaSupermassiveWin_V6_0_1.exe",3673048,"85657919978a18a88dc29b64ba4b7d8af3cf29025957889cf5436146181f4259"};
constexpr Pinned innoZip{"innowin.zip",520705,"6989342c9b026a00a72a38f23b62a8e6a22cc5de69805cf47d68ac2fec993065"};
constexpr Pinned innoTool{"innoextract.exe",1218560,"946bd06d8b3722a791fea4d84f496139eef6faef61640924cb72f5f1998a68e1"};

inline int installSupermassive(const File& dir,const File& destination,const Stop& cancelled){
    if(cancelled())return 1;
    Lock scratch(dir,true);
    if(!scratch.valid())return 1;
    if(const int state=existing(destination,supermassivePlugin);state>=0)return state;
    const auto setup=dir.getChildFile("supermassive.exe"),tool=dir.getChildFile(innoTool.name);
    if(auto error=unpackOne(dir.getChildFile(supermassiveZip.name),supermassiveZip,supermassiveSetup,setup,cancelled))return error;
    if(auto error=unpackOne(dir.getChildFile(innoZip.name),innoZip,innoTool,tool,cancelled))return error;
    Lock setupLock(setup),toolLock(tool);
    if(!setupLock.valid() || !toolLock.valid())return 1;
    if(!matches(setup,supermassiveSetup) || !matches(tool,innoTool))return 3;
    const auto output=dir.getChildFile("extracted");
    constexpr auto entry="code$GetVST3Dir/ValhallaSupermassive.vst3";
    if(!missing(output) || output.createDirectory().failed())return 1;
    Lock outputLock(output,true);
    if(!outputLock.valid())return 1;
    if(!runTool({tool.getFullPathName(),"--extract","--include",entry,"--output-dir",
                 output.getFullPathName(),setup.getFullPathName()},cancelled))return 1;
    return place(output.getChildFile(entry),destination,supermassivePlugin,cancelled);
}

constexpr Pinned ottPlugin{"OTT.vst3",3244032,"8965c7114506d7a74361233c418b0988ebbd0f7a59d602b9a469c83e31f6fd5a"};
constexpr Pinned ottSetup{"ott.exe",8397928,"d4e1d3f62a1db904d3ab5c776ddcbb39ac74469e5ca3ed723e3dcef89ebcefeb"};
constexpr Pinned sevenSmall{"7zr.exe",600064,"e80db2dad715a6c5adabe292d31ed54e11f4e9b99ca349827b50573b175891bc"};
constexpr Pinned sevenSetup{"7zip.exe",1659704,"9b697f65ecc2d9b0152f5ee96d72dde522a7827690349d9307935dacf40f42ec"};
constexpr Pinned sevenTool{"7z.exe",574464,"dc0493429fe28136fcb177a0e77c9875cbb3b0bff5f2f8eeba4df302e98cef76"};
constexpr Pinned sevenLibrary{"7z.dll",1897984,"500db9eb17f3c21b729ba41dd02ecfe1823da05028c7e4ba129084cc74cc364e"};

inline int installOtt(const File& dir,const File& destination,const Stop& cancelled){
    if(cancelled())return 1;
    Lock scratch(dir,true);
    if(!scratch.valid())return 1;
    if(const int state=existing(destination,ottPlugin);state>=0)return state;
    const auto setup=dir.getChildFile(ottSetup.name),small=dir.getChildFile(sevenSmall.name),full=dir.getChildFile(sevenSetup.name);
    Lock setupLock(setup),smallLock(small),fullLock(full);
    if(!setupLock.valid() || !smallLock.valid() || !fullLock.valid())return 1;
    if(!matches(setup,ottSetup) || !matches(small,sevenSmall) || !matches(full,sevenSetup))return 3;
    const auto engine=dir.getChildFile("engine"),output=dir.getChildFile("extracted");
    if(!missing(engine) || !missing(output) || engine.createDirectory().failed() || output.createDirectory().failed())return 1;
    Lock engineLock(engine,true),outputLock(output,true);
    if(!engineLock.valid() || !outputLock.valid())return 1;
    // Only the full console tool supports the NSIS format used by OTT.
    if(!runTool({small.getFullPathName(),"e","-t7z","-y","-o"+engine.getFullPathName(),full.getFullPathName(),
                 sevenTool.name,sevenLibrary.name},cancelled))return 1;
    const auto tool=engine.getChildFile(sevenTool.name),library=engine.getChildFile(sevenLibrary.name);
    Lock toolLock(tool),libraryLock(library);
    if(!toolLock.valid() || !libraryLock.valid() || !matches(tool,sevenTool) || !matches(library,sevenLibrary))return 3;
    if(!runTool({tool.getFullPathName(),"e","-r","-y","-o"+output.getFullPathName(),setup.getFullPathName(),ottPlugin.name},cancelled))return 1;
    return place(output.getChildFile(ottPlugin.name),destination,ottPlugin,cancelled);
}
}
#endif
