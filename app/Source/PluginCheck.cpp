#include "PluginCheck.h"
#include <cmath>
#include <cstdio>
#include <map>
#if JUCE_WINDOWS
 #include <fcntl.h>
 #include <io.h>
 #include <share.h>
 #include <sys/stat.h>
#endif

namespace hw {
namespace {
using namespace juce;

constexpr int rate = 48000, blockSize = 512;
// Give both instances the same valid transport. Vial and some FX follow
// host tempo even when transport is stopped.
struct CheckPosition final : AudioPlayHead {
    Optional<PositionInfo> getPosition() const override {
        PositionInfo info;
        info.setBpm(120.0);
        info.setTimeSignature(TimeSignature{4,4});
        info.setTimeInSamples(0);info.setTimeInSeconds(0.);
        info.setPpqPosition(0.);info.setPpqPositionOfLastBarStart(0.);
        info.setIsPlaying(false);
        return info;
    }
};
// Model.cpp limits a single base64-encoded state to 32 MiB. Reserve
// headroom for JUCE's size prefix and align to whole 3-byte groups.
constexpr size_t maxState = (32u * 1024 * 1024 - 16) / 4 * 3;

String label(const String& value) {
    if (File::isAbsolutePath(value) || value.containsChar((juce_wchar) 92)) return {};
    return value.substring(0, 120).replaceCharacters("\r\n\t", "   ").trim();
}

struct Check {
    String name, manufacturer, version, reason, firstDifference;
    bool instrument = false, stateRestored = false, stateIdentical = false;
    int frames = 0, stateBytes = 0, parameters = 0, mismatches = 0;
    bool changedVolume = false, volumeRestored = false;
    float peak = 0;

    String json() const {
        auto obj = std::make_unique<DynamicObject>();
        obj->setProperty("ok", reason.isEmpty());
        obj->setProperty("name", name);
        obj->setProperty("manufacturer", manufacturer);
        obj->setProperty("version", version);
        obj->setProperty("reason", reason);
        obj->setProperty("instrument", instrument);
        obj->setProperty("sampleRate", rate);
        obj->setProperty("blockSize", blockSize);
        obj->setProperty("peak", (double)peak);
        obj->setProperty("audible", peak > 1.e-6f);
        obj->setProperty("frames", frames);
        obj->setProperty("stateBytes", stateBytes);
        obj->setProperty("parameters", parameters);
        obj->setProperty("mismatches", mismatches);
        obj->setProperty("firstDifference", firstDifference);
        obj->setProperty("changedVolume", changedVolume);
        obj->setProperty("volumeRestored", volumeRestored);
        obj->setProperty("stateRestored", stateRestored);
        obj->setProperty("stateIdentical", stateIdentical);
        return JSON::toString(var(obj.release()), true) + "\n";
    }
};

// Only the current host's stereo processing path is under test. Disable
// auxiliary buses so that an optional sidechain cannot consume the probe.
bool stereo(AudioPluginInstance& processor, bool instrument) {
    auto buses = processor.getBusesLayout();
    if (buses.outputBuses.isEmpty() || (!instrument && buses.inputBuses.isEmpty())) return false;
    for (auto& bus : buses.outputBuses) bus = AudioChannelSet::disabled();
    for (auto& bus : buses.inputBuses) bus = AudioChannelSet::disabled();
    buses.outputBuses.set(0, AudioChannelSet::stereo());
    if (!instrument) buses.inputBuses.set(0, AudioChannelSet::stereo());
    return processor.setBusesLayout(buses) && processor.getBusesLayout() == buses;
}

bool process(AudioPluginInstance& processor, Check& result, bool stimulate) {
    ScopedNoDenormals guard;
    AudioBuffer<float> audio(2, blockSize);
    MidiBuffer midi;
    for (int i = 0; i < (stimulate ? 64 : 8); ++i) {
        if (processor.getTotalNumInputChannels() != (result.instrument ? 0 : 2) ||
            processor.getTotalNumOutputChannels() != 2) return false;
        audio.clear();
        midi.clear();
        if (stimulate && result.instrument) {
            if (i == 0) midi.addEvent(MidiMessage::noteOn(1, 60, .5f), 0);
            if (i == 24) midi.addEvent(MidiMessage::noteOff(1, 60), 0);
        } else if (stimulate && i == 0) {
            audio.setSample(0, 0, .2f);
            audio.setSample(1, 0, .2f);
        }
        processor.processBlock(audio, midi);
        if (audio.getNumChannels() != 2 || audio.getNumSamples() != blockSize) return false;
        for (int ch = 0; ch < 2; ++ch) {
            const auto* samples = audio.getReadPointer(ch);
            for (int n = 0; n < blockSize; ++n) {
                if (!std::isfinite(samples[n])) return false;
                result.peak = jmax(result.peak, std::abs(samples[n]));
            }
        }
        result.frames += blockSize;
    }
    return true;
}

// JUCE's VST3 host returns an XML envelope even when both VST3 state
// getters failed. A wrapper without either state stream is not a capture.
bool validState(const MemoryBlock& bytes) {
    if (!bytes.getSize() || bytes.getSize() > maxState) return false;
    auto xml = AudioProcessor::getXmlFromBinary(bytes.getData(), (int)bytes.getSize());
    if (!xml || !xml->hasTagName("VST3PluginState")) return false;
    for (const auto* key : {"IComponent", "IEditController"})
        if (auto* stream = xml->getChildByName(key))
            if (stream->getAllSubText().getIntValue() > 0) return true;
    return false;
}

const char* run(const File& plugin, Check& result) {
    if (!plugin.hasFileExtension("vst3") || !plugin.exists()) return "VST3 파일을 찾을 수 없습니다.";
    File target = plugin;
   #if JUCE_WINDOWS
    if (plugin.isDirectory()) {
       #if JUCE_ARM
        target = plugin.getChildFile("Contents/arm64-win").getChildFile(plugin.getFileName());
       #else
        target = plugin.getChildFile("Contents/x86_64-win").getChildFile(plugin.getFileName());
       #endif
    }
    if (!target.existsAsFile()) return "이 컴퓨터에 맞는 VST3 파일이 없습니다.";
   #endif
    VST3PluginFormat format;
    OwnedArray<PluginDescription> types;
    format.findAllTypesForFile(types, target.getFullPathName());
    if (types.isEmpty()) return "VST3 정보를 읽을 수 없습니다.";
    if (types.size() != 1) return "여러 플러그인이 든 VST3는 개별 검사할 수 없습니다.";
    const auto& d = *types[0];
    if (d.pluginFormatName != "VST3" || d.fileOrIdentifier != target.getFullPathName())
        return "선택한 파일과 VST3 정보가 일치하지 않습니다.";
    result.name = label(d.name);
    result.manufacturer = label(d.manufacturerName);
    result.version = label(d.version);
    result.instrument = d.isInstrument;
    // Test a real editable setting on the bundled synth, on a disposable
    // instance only. Do not change any user or third-party presets.
    const bool vial = d.name=="Vial" && d.manufacturerName.equalsIgnoreCase("Vial Audio")
                       && d.isInstrument && d.uniqueId==0x436dbb48;
    const bool monginst = d.name=="Monginst" && d.manufacturerName.equalsIgnoreCase("nemong")
                           && d.isInstrument && d.uniqueId==0x1b16f745;
    std::map<String,float> savedValues;
    auto values=[](AudioProcessor& p){
        std::map<String,float> v;
        for(auto* a:p.getParameters()){
            auto* hosted=dynamic_cast<HostedAudioProcessorParameter*>(a);
            if(!hosted||!a->isAutomatable()||a->isMetaParameter()||
                a->getCategory()!=AudioProcessorParameter::genericParameter)continue;
            auto id=hosted->getParameterID();
            if(id.isNotEmpty())v.emplace(id,a->getValue());
        }
        return v;
    };
    String volumeId;
    float reference=0.f;
    MemoryBlock captured;
    CheckPosition playhead;
    for (bool restore : {false, true}) {
        auto instance = format.createInstanceFromDescription(d, rate, blockSize);
        if (!instance) return restore ? "VST3를 다시 열 수 없습니다." : "VST3를 열 수 없습니다.";
        instance->releaseResources();
        instance->setPlayHead(&playhead);
        instance->setNonRealtime(true);
        instance->setRateAndBufferSizeDetails(rate, blockSize);
        if (restore) instance->setStateInformation(captured.getData(), (int)captured.getSize());
        if (!stereo(*instance, result.instrument)) return "Stereo 입출력을 구성할 수 없습니다.";
        instance->prepareToPlay(rate, blockSize);
        if((vial||monginst)&&!restore){
            for(auto* a:instance->getParameters()){
                auto* hosted=dynamic_cast<HostedAudioProcessorParameter*>(a);
                if(hosted && a->getName(128).equalsIgnoreCase(monginst?"Release":"Volume") && a->isAutomatable()){
                    volumeId=hosted->getParameterID();reference=a->getValue();
                    a->setValueNotifyingHost(reference>.55f?.45f:.6f);
                    break;
                }
            }
        }
        const bool processed = process(*instance, result, !restore);
        MemoryBlock state;
        if (processed) {
            instance->getStateInformation(state);
            if(!restore){
                savedValues=values(*instance);
                result.parameters=(int)savedValues.size();
                auto at=savedValues.find(volumeId);
                result.changedVolume=at!=savedValues.end()&&std::abs(at->second-reference)>.01f;
            }else{
                const auto current=values(*instance);
                for(const auto& [id,value]:savedValues){
                    auto at=current.find(id);
                    bool same=at!=current.end()&&std::abs(value-at->second)<=1.e-4f;
                    if(!same){
                        ++result.mismatches;
                        if(result.firstDifference.isEmpty()){
                            for(auto* a:instance->getParameters()){
                                auto* h=dynamic_cast<HostedAudioProcessorParameter*>(a);
                                if(h&&h->getParameterID()==id){
                                    result.firstDifference=label(a->getName(80))+"  "+String(value,5)+" -> "+String(a->getValue(),5);break;
                                }
                            }
                        }
                    }
                    if(result.changedVolume&&id==volumeId)result.volumeRestored=same;
                }
            }
        }
        instance->releaseResources();
        if (!processed) return "출력 신호나 채널 구성이 올바르지 않습니다.";
        if (state.getSize() > maxState) return "플러그인 설정이 프로젝트 저장 한도를 넘었습니다.";
        if (!validState(state)) return restore ? "복원한 설정을 다시 읽을 수 없습니다." : "플러그인 설정을 읽을 수 없습니다.";
        if (restore) {
            // The VST3 state setter has no result. Report the completed cycle
            // separately from byte equality; runtime state can legitimately vary.
            result.stateRestored = true;
            result.stateIdentical = captured == state;
        } else {
            result.stateBytes = (int)state.getSize();
            captured.swapWith(state);
        }
    }
    if(monginst&&(!result.changedVolume||!result.volumeRestored))
        return "Monginst의 Release 설정이 복원되지 않았습니다.";
    if(vial&&(!result.changedVolume||!result.volumeRestored))
        return "Vial의 Volume 설정이 복원되지 않았습니다.";
    return nullptr;
}

// Create the report only if nothing has that name yet, links included.
bool writeNewFile(const File& output, const String& text) {
   #if JUCE_WINDOWS
    // The Windows CRT treats fopen's "x" mode as an invalid parameter and ends
    // the process, so ask for exclusive creation when opening the descriptor.
    int descriptor = -1;
    if (_wsopen_s(&descriptor, output.getFullPathName().toWideCharPointer(),
                  _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY | _O_NOINHERIT,
                  _SH_DENYWR, _S_IREAD | _S_IWRITE) != 0) return false;
    auto* file = _wfdopen(descriptor, L"wb");
    if (!file) { _close(descriptor); return false; }
   #else
    auto* file = std::fopen(output.getFullPathName().toRawUTF8(), "wbx");
    if (!file) return false;
   #endif
    const auto size = text.getNumBytesAsUTF8();
    const auto written = std::fwrite(text.toRawUTF8(), 1, size, file);
    return std::fclose(file) == 0 && written == size;
}
}

bool verifyPluginReport() {
    const auto folder = File::getSpecialLocation(File::tempDirectory)
        .getChildFile(String::fromUTF8("화또루 점검 ") + Uuid().toString());
    if (folder.createDirectory().failed()) return false;
    const auto file = folder.getChildFile(String::fromUTF8("결과.json"));
    const auto text = String::fromUTF8("{\"name\": \"작은별\"}\n");
    const bool created = writeNewFile(file, text);
    const bool refused = !writeNewFile(file, "replaced");
    MemoryBlock bytes;
    const bool intact = file.loadFileAsData(bytes) && bytes.getSize() == text.getNumBytesAsUTF8()
        && bytes.matches(text.toRawUTF8(), bytes.getSize());
    const bool missing = !writeNewFile(folder.getChildFile("none").getChildFile("result.json"), text);
    file.deleteFile();
    return folder.deleteFile() && created && refused && intact && missing;
}

int runPluginCheck(const juce::File& output, const juce::File& plugin) {
    if (!output.hasFileExtension("json") || !output.getParentDirectory().isDirectory() ||
        output.exists() || output.isSymbolicLink() || output.isAChildOf(plugin)) return 2;
    Check result;
    try {
        if (const char* reason = run(plugin, result)) result.reason = juce::String::fromUTF8(reason);
    } catch (...) {
        result.reason = juce::String::fromUTF8("플러그인 검사 중 오류가 발생했습니다.");
    }
    if (!writeNewFile(output, result.json())) return 2;
    return result.reason.isEmpty() ? 0 : 1;
}
}
