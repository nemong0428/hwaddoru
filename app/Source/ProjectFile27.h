#pragma once
#include <JuceHeader.h>
#include <cstdio>
#include <filesystem>
#if JUCE_MAC
 #include <stdio.h>
#elif JUCE_WINDOWS
 #define NOGDI 1
 #include <windows.h>
 #undef min
 #undef max
 #undef near
 #undef far
 #undef small
#endif

namespace hw::project25 {
using namespace juce;
namespace fs=std::filesystem;
inline fs::path native(const File& file) {
   #if JUCE_WINDOWS
    return fs::path(file.getFullPathName().toWideCharPointer());
   #else
    return fs::path(file.getFullPathName().toRawUTF8());
   #endif
}
inline File fromNative(const fs::path& path) {
   #if JUCE_WINDOWS
    return File(String(path.c_str()));
   #else
    return File(String::fromUTF8(path.c_str()));
   #endif
}
inline bool linked(const File& f){
   #if JUCE_WINDOWS
    const auto attrs=GetFileAttributesW(native(f).c_str());
    return attrs!=INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT)!=0;
   #else
    return f.isSymbolicLink();
   #endif
}
// File equality alone misses directory aliases and alternate spellings of
// an existing asset on a case-insensitive volume.
inline bool sameFile27(const String& path,const File& file){
    if(path.isEmpty()||!File::isAbsolutePath(path))return false;
    const File source(path);
    if(source==file)return true;
    std::error_code error;
    return fs::equivalent(native(source),native(file),error)&&!error;
}
// Both moves stay on one volume. Never use File::moveFileTo here: if a name
// was reused after inspection that API could remove the destination.
inline bool moveNew(const File& from,const File& to){
    if(linked(from)||linked(to)||to.exists())return false;
   #if JUCE_WINDOWS
    return MoveFileW(native(from).c_str(),native(to).c_str())!=0;
   #elif JUCE_MAC
    return renamex_np(native(from).c_str(),native(to).c_str(),RENAME_EXCL)==0;
   #else
    return false;
   #endif
}
// The draft lives beside the target. Never fall back to copy-and-delete on
// rename failure: a partial copy could destroy the last successful save.
inline bool publishDocument27(const File& from,const File& to){
    if(from.getParentDirectory()!=to.getParentDirectory()||linked(from)||linked(to)||to.isDirectory())return false;
   #if JUCE_WINDOWS
    // A virus scanner or a sync folder can hold the file for a moment after a save.
    for(int attempt=0;;++attempt){
        if(MoveFileExW(native(from).c_str(),native(to).c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0)return true;
        const auto error=GetLastError();
        if(attempt>=12||(error!=ERROR_SHARING_VIOLATION&&error!=ERROR_LOCK_VIOLATION&&error!=ERROR_ACCESS_DENIED))return false;
        Thread::sleep(80);
    }
   #else
    return std::rename(native(from).c_str(),native(to).c_str())==0;
   #endif
}
inline bool windowsDevice27(const String& stem){
    const auto base=stem.upToFirstOccurrenceOf(".",false,false).trim().toUpperCase();
    if(StringArray{"CON","PRN","AUX","NUL","CONIN$","CONOUT$","CLOCK$"}.contains(base))return true;
    return base.length()==4&&(base.startsWith("COM")||base.startsWith("LPT"))&&
        String::fromUTF8("123456789¹²³").containsChar(base[3]);
}
inline File folderFor(const File& f){return f.getParentDirectory().getChildFile("./"+f.getFileNameWithoutExtension()+".media");}
}
