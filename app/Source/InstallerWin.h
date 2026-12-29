#pragma once
#include <JuceHeader.h>
#include "KiloheartsWin.h"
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

// Opens the vendor's own installer for ValhallaSupermassive and OTT. The caller owns a new
// temporary directory and shows the terms before downloading. The installer runs
// unchanged, with its own licence page, format choice and elevation prompt.
// 0 opened, 1 local error, 3 unexpected file.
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
constexpr Pinned supermassiveZip{"supermassive.zip",3159342,"60e39b3628c7f6e0fe5f0e5e5a34e96badcfa5a314b2e0621f5712c31d32c1a6"};
constexpr Pinned supermassiveSetup{"ValhallaSupermassiveWin_V6_0_1.exe",3673048,"85657919978a18a88dc29b64ba4b7d8af3cf29025957889cf5436146181f4259"};
inline int openInstaller(const File& file,const Pinned& expected,const Stop& cancelled){
    Lock folder(file.getParentDirectory(),true),lock(file);
    if(!folder.valid() || !lock.valid())return 1;
    if(!matches(file,expected))return 3;
    if(cancelled())return 1;
    return launchInstaller(file);
}
inline int openSupermassive(const File& dir,const Stop& cancelled){
    const auto setup=dir.getChildFile(supermassiveSetup.name);
    if(auto error=unpackOne(dir.getChildFile(supermassiveZip.name),supermassiveZip,supermassiveSetup,setup,cancelled))return error;
    dir.getChildFile(supermassiveZip.name).deleteFile();
    return openInstaller(setup,supermassiveSetup,cancelled);
}

constexpr Pinned ottSetup{"Install_Xfer_OTT_137.exe",8397928,"d4e1d3f62a1db904d3ab5c776ddcbb39ac74469e5ca3ed723e3dcef89ebcefeb"};
inline int openOtt(const File& dir,const Stop& cancelled){
    return openInstaller(dir.getChildFile(ottSetup.name),ottSetup,cancelled);
}
}
#endif
