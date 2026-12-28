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

namespace hw::setup {
// The caller owns a new temporary directory and requests consent before downloading.
// Match the exact Windows x64 payloads pinned in app/windows/PrivatePlugins.ps1.
inline int installSupermassive(const juce::File& dir,const juce::File& destination,
                              const std::function<bool()>& cancelled) {
    using juce::File;
    constexpr auto pluginHash="65385106a3a2c78857c45ed9cf560dfd3b3e5aff83efa42a73131af3100c523d";
    constexpr auto pluginName="ValhallaSupermassive.vst3";
    const auto target=destination.getChildFile(pluginName);
    auto attributes=[](const File& file){return GetFileAttributesW(file.getFullPathName().toWideCharPointer());};
    auto plain=[&](const File& file){
        const auto a=attributes(file);
        return a!=INVALID_FILE_ATTRIBUTES && !(a&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT));
    };
    auto matches=[&](const File& file){
        return plain(file) && file.getSize()==4206080 && juce::SHA256(file).toHexString()==pluginHash;
    };
    struct Lock {
        HANDLE handle;
        explicit Lock(const File& path,bool folder=false)
            :handle(CreateFileW(path.getFullPathName().toWideCharPointer(),
                               folder?FILE_READ_ATTRIBUTES:GENERIC_READ,
                               folder?FILE_SHARE_READ|FILE_SHARE_WRITE:FILE_SHARE_READ,nullptr,
                               OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|(folder?FILE_FLAG_BACKUP_SEMANTICS:0),nullptr)){}
        ~Lock(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
        bool valid()const{
            BY_HANDLE_FILE_INFORMATION info{};
            return handle!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(handle,&info)
                    && !(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT);
        }
    };
    auto writeNew=[](const File& path,const juce::MemoryBlock& bytes){
        HANDLE h=CreateFileW(path.getFullPathName().toWideCharPointer(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
                             FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE)return false;
        DWORD written=0;
        const auto ok=WriteFile(h,bytes.getData(),(DWORD)bytes.getSize(),&written,nullptr)
                   && written==bytes.getSize() && FlushFileBuffers(h);
        CloseHandle(h);
        if(!ok)path.deleteFile();
        return ok;
    };
    if(cancelled())return 1;
    Lock scratch(dir,true);
    if(!scratch.valid())return 1;
    const auto destAttr=attributes(destination);
    if(destAttr!=INVALID_FILE_ATTRIBUTES){
        if(!(destAttr&FILE_ATTRIBUTE_DIRECTORY) || (destAttr&FILE_ATTRIBUTE_REPARSE_POINT))return 6;
        if(attributes(target)!=INVALID_FILE_ATTRIBUTES)return matches(target)?0:6;
    }
    // Decode a single member from a verified in-memory ZIP. Archive names never
    // become filesystem paths, and the vendor installer itself is never executed.
    auto unpack=[&](const char* archiveName,int length,const char* archiveHash,const char* entryName,
                    int expectedBytes,const File& out){
        if(cancelled())return 1;
        const auto path=dir.getChildFile(archiveName);
        if(!plain(path) || path.getSize()!=length)return 3;
        juce::MemoryBlock bytes;
        juce::FileInputStream input(path);
        if(input.readIntoMemoryBlock(bytes,length+1)!=(size_t)length || juce::SHA256(bytes).toHexString()!=archiveHash)return 3;
        juce::MemoryInputStream stream(bytes,false);
        juce::ZipFile zip(stream);
        const auto* member=zip.getEntry(entryName);
        if(!member || member->isSymbolicLink || member->uncompressedSize!=expectedBytes)return 3;
        std::unique_ptr<juce::InputStream> data(zip.createStreamForEntry(*member));
        juce::MemoryBlock result;
        if(!data || data->readIntoMemoryBlock(result,expectedBytes+1)!=(size_t)expectedBytes)return 3;
        return writeNew(out,result)?0:1;
    };
    const auto setup=dir.getChildFile("supermassive.exe"),tool=dir.getChildFile("innoextract.exe");
    if(auto error=unpack("supermassive.zip",3159342,
        "60e39b3628c7f6e0fe5f0e5e5a34e96badcfa5a314b2e0621f5712c31d32c1a6",
        "ValhallaSupermassiveWin_V6_0_1.exe",3673048,setup))return error;
    if(auto error=unpack("innowin.zip",520705,
        "6989342c9b026a00a72a38f23b62a8e6a22cc5de69805cf47d68ac2fec993065",
        "innoextract.exe",1218560,tool))return error;
    Lock setupLock(setup),toolLock(tool);
    if(!setupLock.valid() || !toolLock.valid())return 1;
    if(juce::SHA256(setup).toHexString()!="85657919978a18a88dc29b64ba4b7d8af3cf29025957889cf5436146181f4259" ||
       juce::SHA256(tool).toHexString()!="946bd06d8b3722a791fea4d84f496139eef6faef61640924cb72f5f1998a68e1")return 3;
    const auto output=dir.getChildFile("extracted");
    constexpr auto entry="code$GetVST3Dir/ValhallaSupermassive.vst3";
    if(cancelled() || attributes(output)!=INVALID_FILE_ATTRIBUTES || output.createDirectory().failed())return 1;
    Lock outputLock(output,true);
    if(!outputLock.valid())return 1;
    juce::ChildProcess extractor;
    const juce::StringArray args{tool.getFullPathName(),"--extract","--include",entry,"--output-dir",
                                 output.getFullPathName(),setup.getFullPathName()};
    if(!extractor.start(args,0))return 1;
    const auto deadline=juce::Time::getMillisecondCounterHiRes()+60000.;
    while(extractor.isRunning()){
        if(cancelled() || juce::Time::getMillisecondCounterHiRes()>=deadline){
            extractor.kill();
            extractor.waitForProcessToFinish(1500);
            return 1;
        }
        juce::Thread::sleep(50);
    }
    if(cancelled() || extractor.getExitCode()!=0)return 1;
    const auto source=output.getChildFile(entry);
    Lock extracted(source.getParentDirectory(),true),original(source);
    if(!extracted.valid() || !original.valid() || !matches(source))return 3;
    juce::MemoryBlock plugin;
    if(cancelled() || !source.loadFileAsData(plugin) || destination.createDirectory().failed())return 1;
    Lock privateFolder(destination,true);
    if(!privateFolder.valid())return 6;
    // Atomic rename within the target folder. MoveFileW refuses an existing file.
    const auto stage=destination.getChildFile(juce::Uuid().toString()+".tmp");
    if(!writeNew(stage,plugin))return 1;
    const juce::ScopeGuard cleanup([&]{stage.deleteFile();});
    if(!matches(stage))return 3;
    if(cancelled())return 1;
    if(MoveFileW(stage.getFullPathName().toWideCharPointer(),target.getFullPathName().toWideCharPointer()))return 0;
    if(attributes(target)!=INVALID_FILE_ATTRIBUTES)return matches(target)?0:6;
    return 1;
}
}
#endif
