#include "SetupScan.h"
#include "RequiredSetup.h"
#include "PluginDiagnostics.h"
#include <array>
#include <set>

namespace hw::setup {
using namespace juce;

File privateFolder() {
#if JUCE_MAC
    return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Hwaddoru/PrivatePlugins");
#else
    return File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("PrivatePlugins");
#endif
}

File bundledFolder() {
    const auto exe = File::getSpecialLocation(File::currentExecutableFile);
#if JUCE_MAC
    return exe.getParentDirectory().getParentDirectory().getChildFile("PlugIns");
#else
    return exe.getSiblingFile("Instruments/PlugIns");
#endif
}

File manifest() {
    return File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("Hwaddoru/setup-v1.xml");
}

namespace {
// Essentials bundle contents: https://kilohearts.com/products/kilohearts_essentials
constexpr const char* essentials[] = {
    "3-Band EQ", "Bitcrush", "Channel Mixer", "Chorus", "Comb Filter", "Compactor",
    "Compressor", "Delay", "Distortion", "Dual Delay", "Dynamics", "Ensemble", "Filter",
    "Flanger", "Formant Filter", "Frequency Shifter", "Gain", "Gate", "Haas",
    "Ladder Filter", "Limiter", "Nonlinear Filter", "Phase Distortion", "Phaser",
    "Pitch Shifter", "Resonator", "Reverb", "Reverser", "Ring Mod", "Shaper", "Stereo",
    "Tape Stop", "Trance Gate", "Transient Shaper"
};
constexpr int count = (int) std::size(essentials);
static_assert(count == 34);
enum Product { unknown = -1, supermassiveId = count, ottId, vialId, monginstId, total };
using Present = std::array<bool, total>;

String key(const String& text) {
    return text.toLowerCase().removeCharacters(" ._-\t,");
}

// Bare effect names are accepted in metadata after checking the vendor, but
// filenames like "Delay.vst3" only qualify inside the vendor's own folder.
int product(String name, bool allowBare) {
    name = key(name);
    if (name == "valhallasupermassive" || name == "valhalladspsupermassive" ||
        (name == "supermassive" && allowBare)) return supermassiveId;
    if (name == "ott" || name == "xferott" || name == "xferrecordsott") return ottId;
    if (name == "monginst") return monginstId;
    if (name == "vial" || name == "vialaudiovial") return vialId;
    if (name.startsWith("khs")) name = name.substring(3);
    else if (name.startsWith("kilohearts")) name = name.substring(10);
    else if (!allowBare) return unknown;

    if (name == "ringmodulator") name = "ringmod";
    if (name == "3bandequalizer" || name == "threebandeq") name = "3bandeq";
    if (name == "bitcrusher") name = "bitcrush";
    static const auto names = [] {
        StringArray result;
        for (auto* effect : essentials) result.add(key(effect));
        return result;
    }();
    return names.indexOf(name);
}

int fileProduct(const File& f) {
    if (!f.hasFileExtension("vst3")) return unknown;
    auto parent = f.getParentDirectory();
    // Some Windows VST3 bundles are exposed to JUCE as their architecture-specific DLL.
    if (parent.getParentDirectory().getFileName() == "Contents")
        parent = parent.getParentDirectory().getParentDirectory().getParentDirectory();
    const auto dir = key(parent.getFileName());
    const auto stem = f.getFileNameWithoutExtension();
    if (key(stem) == "supermassive")
        return dir == "valhalladsp" || dir == "valhalla" ? supermassiveId : unknown;
    return product(stem, dir == "kilohearts" || dir == "kiloheartsab" || dir == "khs");
}

int identity(const PluginDescription& d) {
    if (d.pluginFormatName != "VST3" || !File::isAbsolutePath(d.fileOrIdentifier) ||
        (d.uniqueId == 0 && d.deprecatedUid == 0)) return unknown;
    const int id = product(d.name, true);
    if (id == unknown || d.isInstrument != (id == vialId || id == monginstId) ||
        fileProduct(File(d.fileOrIdentifier)) != id) return unknown;
    const auto vendor = key(d.manufacturerName);
    bool matched = false;
    switch (id) {
        case supermassiveId: matched = vendor == "valhalladsp" || vendor == "valhalladspllc"; break;
        case ottId: matched = vendor == "xferrecords" || vendor == "xferrecordsinc" || vendor == "xferrecordsllc"; break;
        case monginstId: matched = bundledMonginst(d); break;
        case vialId: matched = vendor == "vialaudio"; break;
        default: matched = vendor == "kilohearts" || vendor == "kiloheartsab"; break;
    }
    return matched ? id : unknown;
}

File binary(const File& f) {
#if JUCE_MAC
    const auto folder = f.getChildFile("Contents/MacOS");
    auto exe = folder.getChildFile(f.getFileNameWithoutExtension());
    if (exe.existsAsFile()) return exe;
    const auto files = folder.findChildFiles(File::findFiles | File::ignoreHiddenFiles, false);
    return files.size() == 1 ? files[0] : File();
#else
    if (!f.isDirectory()) return f;
   #if JUCE_ARM
    return f.getChildFile("Contents/arm64-win").getChildFile(f.getFileName());
   #else
    return f.getChildFile("Contents/x86_64-win").getChildFile(f.getFileName());
   #endif
#endif
}

// JUCE may obtain the class list from moduleinfo.json without ever opening the
// binary. Check its target as well, so an Intel-only bundle on arm64 (or vice
// versa) cannot satisfy setup. This is a compatibility check, not authentication.
bool hostBinary(const File& exe) {
    FileInputStream stream(exe);
    if (!stream.openedOk() || stream.getTotalLength() < 64) return false;
#if JUCE_MAC
    constexpr int cpu =
   #if JUCE_ARM
        0x0100000c; // CPU_TYPE_ARM64
   #else
        0x01000007; // CPU_TYPE_X86_64
   #endif
    const auto compatible = [&](int64 offset) {
        if (offset < 0 || offset > stream.getTotalLength() - 32 || !stream.setPosition(offset) ||
            (uint32) stream.readInt() != 0xfeedfacfu || stream.readInt() != cpu) return false;
        stream.readInt(); // subtype
        const int kind = stream.readInt();
        return kind == 8 || kind == 6; // MH_BUNDLE, MH_DYLIB
    };
    const auto magic = (uint32) stream.readIntBigEndian();
    if (magic != 0xcafebabeu && magic != 0xcafebabfu) return compatible(0);
    const bool wide = magic == 0xcafebabfu;
    const int n = stream.readIntBigEndian();
    if (n < 1 || n > 64) return false;
    for (int i = 0; i < n; ++i) {
        if (!stream.setPosition(8 + i * (wide ? 32 : 20)) || stream.readIntBigEndian() != cpu) continue;
        stream.readIntBigEndian(); // subtype
        const int64 start = wide ? stream.readInt64BigEndian() : (uint32) stream.readIntBigEndian();
        if (compatible(start)) return true;
    }
    return false;
#elif JUCE_WINDOWS
    if (stream.readShort() != 0x5a4d || !stream.setPosition(60)) return false;
    const auto pe = stream.readInt();
    if (pe < 64 || pe > stream.getTotalLength() - 26 || !stream.setPosition(pe) ||
        stream.readInt() != 0x4550) return false;
   #if JUCE_ARM
    constexpr unsigned machine = 0xaa64;
   #else
    constexpr unsigned machine = 0x8664;
   #endif
    return (uint16) stream.readShort() == machine && stream.setPosition((int64) pe + 22) &&
           (stream.readShort() & 0x2000) != 0 && stream.readShort() == 0x20b;
#else
    return false;
#endif
}

// A valid cache must refer to both the original plug-in and its actual binary.
// A directory timestamp alone misses replacements inside a VST3 bundle.
String stamp(const File& file) {
    const auto exe = binary(file);
    if (!exe.existsAsFile() || exe.getSize() <= 0) return {};
    return String(file.getLastModificationTime().toMilliseconds()) + "/" +
           String(exe.getLastModificationTime().toMilliseconds()) + "/" + String(exe.getSize());
}

std::unique_ptr<XmlElement> readCache(const File& path=manifest()) {
    if (!path.existsAsFile() || path.getSize() > 1024 * 1024) return {};
    auto xml = parseXML(path);
    if (!xml || !xml->hasTagName("HWADDORU_SETUP") || xml->getIntAttribute("version") != 1 ||
        xml->getNumChildElements() > total) return {};
    return xml;
}

bool registerUnique(KnownPluginList& list, const PluginDescription& entry, int id) {
    for (const auto& old : list.getTypes()) {
        const int other = identity(old);
        if (other == unknown) continue;
        if (other == id) return false;
        if (entry.uniqueId != 0 && entry.uniqueId == old.uniqueId) return false;
    }
    return list.addType(entry);
}

struct Search {
    std::vector<File> results;
    std::set<String> seen;
    int remaining = 1024;

    void add(const File& path, int depth = 0) {
        if (path == File() || results.size() >= 512) return;
        if (path.hasFileExtension("vst3")) {
            if (fileProduct(path) == unknown || !path.exists()) return;
           #if JUCE_WINDOWS
            const auto file = binary(path);
           #else
            const auto& file = path;
           #endif
            if (file.exists() && seen.insert(file.getFullPathName()).second) results.push_back(file);
            return;
        }
        if (depth > 5 || remaining <= 0 || !path.isDirectory() ||
            path.hasFileExtension("app;component;vst;bundle;aaxplugin;framework") ||
            (depth > 0 && path.isSymbolicLink())) return;
        if (!seen.insert(path.getFullPathName()).second) return;
        --remaining;
        const auto children = path.findChildFiles(File::findFilesAndDirectories | File::ignoreHiddenFiles,
                                                   false, "*", File::FollowSymlinks::no);
        for (const auto& child : children)
            if (child.hasFileExtension("vst3")) add(child, depth + 1);
        for (const auto& child : children)
            if (!child.hasFileExtension("vst3") && child.isDirectory()) add(child, depth + 1);
    }
};
}

std::vector<File> candidates(const File& extra) {
    Search search;
    search.add(privateFolder());
    search.add(bundledFolder());
    search.add(extra);
    if (const auto cache = readCache())
        for (auto* child : cache->getChildIterator()) {
            PluginDescription d;
            if (d.loadFromXml(*child) && identity(d) != unknown) search.add(File(d.fileOrIdentifier));
        }
    search.remaining = 1024;
#if JUCE_MAC
    search.add(File::getSpecialLocation(File::userHomeDirectory).getChildFile("Library/Audio/Plug-Ins/VST3"));
    search.add(File("/Library/Audio/Plug-Ins/VST3"));
#elif JUCE_WINDOWS
    search.add(File::getSpecialLocation(File::windowsLocalAppData).getChildFile("Programs/Common/VST3"));
    search.add(File::getSpecialLocation(File::windowsProgramFilesCommon).getChildFile("VST3"));
#endif
    return std::move(search.results);
}

String effectsStamp() {
    StringArray entries;
    for(const auto& file:candidates({})){
        const auto id=fileProduct(file);
        if(id<0||(id>=count&&id!=supermassiveId&&id!=ottId))continue;
        const auto value=stamp(file);
        if(value.isNotEmpty())entries.add(file.getFullPathName()+"="+value);
    }
    entries.sort(false);
    return entries.joinIntoString("\n");
}

bool scanOne(AudioPluginFormatManager& formats, const File& f, KnownPluginList& list,bool scanInWorker) {
    const int expected = fileProduct(f);
    if (expected == unknown || !f.exists()) return false;
   #if JUCE_WINDOWS
    const auto file = binary(f);
   #else
    const auto& file = f;
   #endif
    for (const auto& known : list.getTypes())
        if (identity(known) == expected) return false;
    if (!hostBinary(binary(file))) return false;
    const auto path = file.getFullPathName();
    for (auto* format : formats.getFormats()) {
        if (format->getName() != "VST3" || !format->fileMightContainThisPluginType(path)) continue;
        OwnedArray<PluginDescription> types;
        try {
            if(scanInWorker){
                auto scanner=diagnostics::isolatedScanner();
                if(!scanner->findPluginTypesFor(*format,types,path))return false;
            }else format->findAllTypesForFile(types,path);
        } catch (...) {
            return false;
        }
        if (types.size() != 1 || types[0]->fileOrIdentifier != path || identity(*types[0]) != expected)
            return false;
        return registerUnique(list, *types[0], expected);
    }
    return false;
}

bool recognised(const PluginDescription& d){return identity(d)!=unknown;}

// A project saved on the other OS may have a foreign path. Only match the
// product and vendor for display. Never register or execute a project path.
std::optional<AddOn> suggestion(const PluginDescription& d) {
    if(d.pluginFormatName!="VST3"||d.isInstrument)return {};
    const auto vendor=key(d.manufacturerName);
    const int id=product(d.name,true);
    if(id>=0&&id<count&&(vendor=="kilohearts"||vendor=="kiloheartsab"))return AddOn::essentials;
    if(id==supermassiveId&&(vendor=="valhalladsp"||vendor=="valhalladspllc"))return AddOn::supermassive;
    if(id==ottId&&(vendor=="xferrecords"||vendor=="xferrecordsinc"||vendor=="xferrecordsllc"))return AddOn::ott;
    return {};
}

bool acceptScan(KnownPluginList& list,const File& target,const PluginDescription& d){
    const int id=identity(d);
    if(id==unknown||fileProduct(target)!=id||target.getFullPathName()!=d.fileOrIdentifier
        || !target.exists() || target.getLastModificationTime()!=d.lastFileModTime || !hostBinary(binary(target)))return false;
    return registerUnique(list,d,id);
}

bool bundledVial(const PluginDescription& d) {
    // Vial 1.0.6, component ABCDEF01-9182-FAEB-4F70-656E5669616C.
    return d.pluginFormatName=="VST3" && d.isInstrument && d.name=="Vial" &&
           d.manufacturerName.equalsIgnoreCase("Vial Audio") && d.uniqueId==0x436dbb48;
}

bool bundledMonginst(const PluginDescription& d) {
    return d.pluginFormatName=="VST3" && d.isInstrument && d.name=="Monginst" &&
           d.manufacturerName.equalsIgnoreCase("nemong") && d.uniqueId==0x1b16f745;
}
PluginDescription monginst() {
    PluginDescription d;
    d.name=d.descriptiveName="Monginst";
    d.pluginFormatName="VST3";
    d.manufacturerName="nemong";
    d.category="Instrument|Piano";
    d.uniqueId=0x1b16f745;
    d.deprecatedUid=static_cast<int>(0x90f6f357u);
    d.isInstrument=true;
    d.numOutputChannels=2;
    auto path=bundledFolder().getChildFile("Monginst.vst3");
   #if JUCE_WINDOWS
    path=binary(path);
   #endif
    d.fileOrIdentifier=path.getFullPathName();
    return d;
}

static void preferOne(AudioPluginFormatManager& formats, KnownPluginList& list,
                      const String& name, bool (*matches)(const PluginDescription&)) {
    const auto path=name=="Monginst"?File(monginst().fileOrIdentifier):bundledFolder().getChildFile(name+".vst3");
    if(!path.exists())return;
    PluginDescription local;
    const auto types=list.getTypes();
    for(const auto& d:types)
        if(matches(d) && d.fileOrIdentifier==path.getFullPathName() &&
           d.lastFileModTime==path.getLastModificationTime()){local=d;break;}
    if(!matches(local)){
        KnownPluginList fresh;
        if(!scanOne(formats,path,fresh))return;
        local=fresh.getTypes().getFirst();
        if(!matches(local))return;
    }
    for(const auto& d:types)
        if(matches(d) && d.fileOrIdentifier!=local.fileOrIdentifier)list.removeType(d);
    list.addType(local);
}

void preferBundledInstruments(AudioPluginFormatManager& formats, KnownPluginList& list) {
    preferOne(formats,list,"Vial",bundledVial);
    preferOne(formats,list,"Monginst",bundledMonginst);
}

bool Summary::complete() const {
    return supermassive && found.size() == count && missing.isEmpty();
}

Summary status(const KnownPluginList& list) {
    Present present{};
    std::set<int> ids;
    for (const auto& d : list.getTypes()) {
        const int id = identity(d);
        if (id != unknown && (d.uniqueId == 0 || ids.insert(d.uniqueId).second)) present[(size_t) id] = true;
    }
    Summary summary;
    for (int i = 0; i < count; ++i)
        (present[(size_t) i] ? summary.found : summary.missing).add(essentials[i]);
    summary.supermassive = present[supermassiveId];
    summary.ott = present[ottId];
    summary.vial = present[vialId];
    summary.monginst = present[monginstId];
    return summary;
}

static bool readManifest(KnownPluginList& list,const File& path) {
    const auto xml = readCache(path);
    if (!xml) return false;
    KnownPluginList valid;
    for (auto* child : xml->getChildIterator()) {
        PluginDescription d;
        if (!d.loadFromXml(*child)) continue;
        const int id = identity(d);
        if (id == unknown) continue;
        const auto current = stamp(File(d.fileOrIdentifier));
        if (current.isEmpty() || current != child->getStringAttribute("stamp")) continue;
        registerUnique(valid, d, id);
    }
    for (const auto& d : valid.getTypes()) registerUnique(list, d, identity(d));
    return true;
}

static bool writeManifest(const KnownPluginList& list,const File& path) {
    // An interrupted re-scan must not erase validated entries from a custom
    // folder. A fresh result wins and only unchanged cache entries can follow.
    KnownPluginList previous;
    readManifest(previous,path);
    XmlElement root("HWADDORU_SETUP");
    root.setAttribute("version", 1);
    KnownPluginList saved;
    auto entries=list.getTypes();
    entries.addArray(previous.getTypes());
    for (const auto& d : entries) {
        const int id = identity(d);
        if (id == unknown) continue;
        const File path(d.fileOrIdentifier);
        const auto current = stamp(path);
        if (current.isEmpty() || path.getLastModificationTime() != d.lastFileModTime ||
            !registerUnique(saved, d, id)) continue;
        auto item = d.createXml();
        item->setAttribute("stamp", current);
        root.addChildElement(item.release());
    }
    if (path.isSymbolicLink()) return false;
    if (path.getParentDirectory().createDirectory().failed()) return false;
    TemporaryFile temp(path);
    return root.writeTo(temp.getFile()) && temp.overwriteTargetFileWithTemporary();
}

bool load(KnownPluginList& list){return readManifest(list,manifest());}
bool save(const KnownPluginList& list){return writeManifest(list,manifest());}

bool verifySetupScan() {
    if(!verifyRequiredSetup())return false;
    // Metadata fixtures only. Do not load binaries or change the user's cache.
    KnownPluginList list;
    const auto root = File::getSpecialLocation(File::tempDirectory).getChildFile("hw-setup-test-"+Uuid().toString());
    struct Cleanup {File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{root};
    PluginDescription d;
    d.pluginFormatName = "VST3";
    d.manufacturerName = "Kilohearts AB";
    auto set = [&](String name, int uid) {
        d.name = name;
        d.uniqueId = uid;
        d.fileOrIdentifier = root.getChildFile(name + ".vst3").getFullPathName();
    };
    for (int i = 0; i < count; ++i) {
        set(String("kHs ") + essentials[i], i + 1);
        if (identity(d) != i || suggestion(d)!=AddOn::essentials || !registerUnique(list, d, i)) return false;
    }
    if (!status(list).missing.isEmpty() || status(list).complete()) return false;
    set("kHs Clipper", 41);
    if (identity(d) != unknown || fileProduct(root.getChildFile("Delay.vst3")) != unknown ||
        product("kiloHearts Ring Modulator", false) != product("kHs Ring Mod", false)) return false;
    set("ValhallaSupermassive", 42);
    if (identity(d) != unknown || suggestion(d)) return false;
    d.manufacturerName = "Valhalla DSP, LLC";
    if(suggestion(d)!=AddOn::supermassive)return false;
    if (identity(d) != supermassiveId || !registerUnique(list, d, supermassiveId) ||
        registerUnique(list, d, supermassiveId) || !status(list).complete()) return false;
    set("OTT", 43);
    d.manufacturerName = "Xfer Records";
    if (identity(d) != ottId || suggestion(d)!=AddOn::ott || !registerUnique(list, d, ottId)) return false;
    set("Vial", 44);
    d.manufacturerName = "Vial Audio";
    if (identity(d) != unknown) return false;
    d.isInstrument = true;
    if (identity(d) != vialId || !registerUnique(list, d, vialId)) return false;
    d.fileOrIdentifier = root.getChildFile("OTT.vst3").getFullPathName();
    auto piano=monginst();
    piano.fileOrIdentifier=root.getChildFile("Monginst.vst3").getFullPathName();
    if(!bundledMonginst(piano)||identity(piano)!=monginstId||!registerUnique(list,piano,monginstId))return false;
    ++piano.uniqueId;
    if(bundledMonginst(piano)||identity(piano)!=unknown)return false;
    const auto all = status(list);
    if(identity(d)!=unknown || !all.complete() || !all.ott || !all.vial || !all.monginst ||
       !all.found.contains("3-Band EQ") || !all.found.contains("Ring Mod") || !all.found.contains("Compactor"))return false;
    // Unloadable placeholders for cache I/O tests only. Never call a format
    // scanner with these files or write to the live setup directory.
    KnownPluginList source, restored, changed;
    const auto testFile=root.getChildFile("setup-test.xml");
    KnownPluginList empty,partial;
    if(root.createDirectory().failed() || !writeManifest(source,testFile) || !readManifest(empty,testFile) ||
       !empty.getTypes().isEmpty() || status(empty).complete() || status(empty).missing.size()!=count)return false;
    for(auto entry:list.getTypes()){
        File path(entry.fileOrIdentifier);
       #if JUCE_MAC
        auto fixture=path.getChildFile("Contents/MacOS").getChildFile(path.getFileNameWithoutExtension());
       #else
        auto fixture=path;
       #endif
        if(fixture.getParentDirectory().createDirectory().failed()||!fixture.replaceWithText("cache-fixture"))return false;
        entry.lastFileModTime=path.getLastModificationTime();
        source.addType(entry);
        if(identity(entry)==ottId)partial.addType(entry);
    }
    KnownPluginList one;
    if(!writeManifest(partial,testFile)||!writeManifest(empty,testFile)||!readManifest(one,testFile)||
       one.getTypes().size()!=1||!status(one).ott||status(one).complete())return false;
    if(!writeManifest(source,testFile)||!readManifest(restored,testFile)||!status(restored).complete()||
       !status(restored).monginst||!status(restored).vial||!status(restored).ott)return false;
    if(!binary(root.getChildFile("kHs Delay.vst3")).appendText("size changed"))return false;
    if(!readManifest(changed,testFile)||status(changed).complete()||!status(changed).ott||
       status(changed).missing.size()!=1||status(changed).missing[0]!="Delay")return false;
    KnownPluginList reloaded;
    return writeManifest(partial,testFile)&&readManifest(reloaded,testFile)&&status(reloaded).missing==status(changed).missing&&
           status(reloaded).supermassive&&status(reloaded).ott&&status(reloaded).vial&&status(reloaded).monginst;
}
}
