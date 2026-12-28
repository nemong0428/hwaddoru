#pragma once
#include <JuceHeader.h>

namespace hw::local21 {
using namespace juce;
#if JUCE_MAC
inline const String suffix="-macOS", relative="Hwaddoru.app/Contents/MacOS/Hwaddoru";
#else
inline const String suffix="-Windows-x64", relative="Hwaddoru.exe";
#endif
struct Build{
    String version;
    File folder, manifest;
    File binary()const{return folder.getChildFile(relative);}
    File launchTarget()const{
       #if JUCE_MAC
        return folder.getChildFile("Hwaddoru.app");
       #else
        return binary();
       #endif
    }
    // This is a local consistency check, not a publisher signature.
    bool verify()const{
        if(!manifest.existsAsFile()||manifest.getSize()>1024*1024||manifest.isSymbolicLink()||
           !binary().existsAsFile()||binary().getSize()<1024||folder.isSymbolicLink())return false;
        for(File f=binary();f!=folder;f=f.getParentDirectory())
            if(f.isSymbolicLink()||!f.isAChildOf(folder))return false;
        const auto key=folder.getFileName()+"/"+relative;
        for(auto line:StringArray::fromLines(manifest.loadFileAsString())){
            if(line.substring(64)=="  "+key)
                return SHA256(binary()).toHexString().equalsIgnoreCase(line.substring(0,64));
        }
        return false;
    }
};
inline std::vector<Build> available(const File& executable){
    std::vector<Build> list;
    auto base=executable.getParentDirectory();
   #if JUCE_MAC
    for(int i=0;i<3;++i)base=base.getParentDirectory();
   #endif
    if(!base.getFileName().startsWith("Hwaddoru-")||!base.getFileName().endsWith(suffix))return list;
    const auto parent=base.getParentDirectory();
    for(const auto& folder:parent.findChildFiles(File::findDirectories,false,"Hwaddoru-*"+suffix)){
        if(folder==base||folder.isSymbolicLink())continue;
        auto version=folder.getFileName().substring(9).dropLastCharacters(suffix.length());
        auto baseVersion=version.upToFirstOccurrenceOf("-rc.",false,false);
        if(baseVersion!=version){
            auto number=version.substring(baseVersion.length()+4);
            if(number.isEmpty()||number.length()>5||!number.containsOnly("0123456789")||number.startsWithChar('0'))continue;
        }
        auto digits=StringArray::fromTokens(baseVersion,".","");
        if(digits.size()!=3||!std::all_of(digits.begin(),digits.end(),[](auto n){
            return n.isNotEmpty()&&n.length()<6&&n.containsOnly("0123456789");}))continue;
        Build b{version,folder,parent.getChildFile("Hwaddoru-"+version+"-SHA256.txt")};
        if(b.binary().existsAsFile()&&b.manifest.existsAsFile())list.push_back(b);
    }
    std::sort(list.begin(),list.end(),[](const Build& a,const Build& b){
        auto av=a.version.upToFirstOccurrenceOf("-rc.",false,false);
        auto bv=b.version.upToFirstOccurrenceOf("-rc.",false,false);
        if(av!=bv)return av.compareNatural(bv)>0;
        if((av==a.version)!=(bv==b.version))return av==a.version;
        return a.version.compareNatural(b.version)>0;
    });
    return list;
}
// The JUCE single-instance lock is released after shutdown() and before
// the App destructor. Never launch a second copy while a project is open.
inline std::optional<Build> pending;
inline void handoff(){
    if(!pending||!pending->verify())return;
    if(!pending->launchTarget().startAsProcess())pending->launchTarget().revealToUser();
}
}
