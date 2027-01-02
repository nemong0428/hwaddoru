#include "ProjectFile27.h"
#include "BusRouting.h"
#include "Studio.h"
#include "DrumOutputs.h"
#include "StemPick12.h"
#include "Appearance.h"
namespace hw {
using namespace juce;
namespace {
class RenderOverlay final : public Component {
    std::atomic<float>& progress;
    std::atomic<bool>& stop;
    TextButton cancel{String::fromUTF8("취소  Esc")};
public:
    RenderOverlay(std::atomic<float>& p,std::atomic<bool>& s):progress(p),stop(s){
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        setWantsKeyboardFocus(true);addAndMakeVisible(cancel);
        cancel.onClick=[this]{stop=true;cancel.setEnabled(false);};
    }
    bool keyPressed(const KeyPress& k)override{
        if(k.getKeyCode()==KeyPress::escapeKey){stop=true;cancel.setEnabled(false);}
        return true;
    }
    void resized()override{cancel.setBounds(getWidth()/2-55,getHeight()/2+25,110,30);}
    void paint(Graphics& g)override{
        g.fillAll(studio_ui::bg.withAlpha(.85f));
        auto box=getLocalBounds().withSizeKeepingCentre(400,154).toFloat();
        g.setColour(studio_ui::panel);g.fillRoundedRectangle(box,7);
        g.setColour(studio_ui::line);g.drawRoundedRectangle(box,7,1);
        auto bar=box.reduced(27,0).withSizeKeepingCentre(346,8);
        g.fillRoundedRectangle(bar,3);
        float value=jlimit(0.f,1.f,progress.load());
        g.setColour(studio_ui::accent);g.fillRoundedRectangle(bar.withWidth(value*bar.getWidth()),3);
        g.setFont(FontOptions(17));g.setColour(studio_ui::ink);
        g.drawText(stop?String::fromUTF8("취소 중…"):String::fromUTF8("내보내는 중    ")+String((int)(value*100))+"%",
                   box.translated(0,-35),Justification::centred);
    }
};
}
String bounceTitle(const Project& project,const String& source) {
    const auto base=source.substring(0,4000)+" Bounce";
    auto name=base;
    for(int i=2;std::any_of(project.tracks.begin(),project.tracks.end(),[&](const Track& t){return t.name==name;});++i)
        name=base+" "+String(i);
    return name;
}
void Studio::beginRender(String mode,Range<double> range) {
    if (busy() || audio.isRecording() || audio.midiRecording())
        return;
    // A file without them is easily mistaken for the finished song.
    const auto missing=unresolved12(mode=="freeze"||mode=="bounce");
    if(missing.isEmpty()){chooseRender12(mode,range);return;}
    auto list=missing;
    if(list.size()>12){list.removeRange(11,list.size());list.add(String::fromUTF8("외 ")+String(missing.size()-11)+String::fromUTF8("개"));}
    AlertWindow::showAsync(MessageBoxOptions().withIconType(MessageBoxIconType::WarningIcon)
        .withTitle(String::fromUTF8("소리가 빠지는 항목 ")+String(missing.size())+String::fromUTF8("개"))
        .withMessage(list.joinIntoString("\n")).withButton(String::fromUTF8("빼고 내보내기")).withButton(String::fromUTF8("취소"))
        .withAssociatedComponent(this),
        [safe=Component::SafePointer<Studio>(this),mode,range,rev=revision()](int r){
            if(!safe||r!=1)return;
            if(safe->revision()!=rev){safe->showStatus(String::fromUTF8("프로젝트나 출력 설정이 바뀌어 내보내기 취소됨"));return;}
            safe->chooseRender12(mode,range);
        });
}
void Studio::chooseRender12(String mode,Range<double> range) {
    if (busy() || audio.isRecording() || audio.midiRecording())
        return;
    if (mode == "freeze" || mode == "bounce") {
        if (!track())
            return;
        auto dest = studioData("Renders").getChildFile(Uuid().toString() + ".wav");
        dest.getParentDirectory().createDirectory();
        renderTo(dest, mode,{});
        return;
    }
    finishAutomation();
    pollEdits25();
    const auto stillCurrent=[safe=Component::SafePointer<Studio>(this),rev=revision(),rate=exportRate,bits=exportBits,
                             mp3=exportMp3,flac=exportFlac]{
        if(!safe)return false;
        safe->pollEdits25();
        if(safe->busy()||safe->revision()!=rev||safe->audio.isRecording()||safe->audio.midiRecording()||
           safe->exportRate!=rate||safe->exportBits!=bits||safe->exportMp3!=mp3||safe->exportFlac!=flac){
            safe->showStatus(String::fromUTF8("프로젝트나 출력 설정이 바뀌어 내보내기 취소됨"));return false;
        }
        return true;
    };
    if (mode == "stems" || mode == "buses" || mode == "drums" || mode == "pick") {
        chooser = std::make_unique<FileChooser>(String::fromUTF8("스템 저장 폴더"),
                                                File::getSpecialLocation(File::userDocumentsDirectory));
        chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                             [safe = Component::SafePointer<Studio>(this), mode, range, stillCurrent](const FileChooser &fc) {
                                 if (fc.getResult().isDirectory() && stillCurrent())
                                     safe->renderTo(fc.getResult().getNonexistentChildFile(
                                                        legalTitle(safe->project.title) + (mode=="buses"?" buses":mode=="drums"?" drums":" stems"), {}),
                                                    mode,range);
                             });
        return;
    }
    auto ext = exportMp3 ? String(".mp3") : exportFlac ? String(".flac") : String(".wav");
    chooser = std::make_unique<FileChooser>(
        String::fromUTF8("믹스 내보내기"),
        File::getSpecialLocation(File::userDocumentsDirectory).getChildFile(legalTitle(project.title) + ext),
        "*" + ext);
    chooser->launchAsync(FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles |
                             FileBrowserComponent::warnAboutOverwriting,
                         [safe = Component::SafePointer<Studio>(this), mode, ext, range, stillCurrent](const FileChooser &fc) {
                             if(fc.getResult()==File()||!stillCurrent())return;
                             const auto file=fc.getResult().withFileExtension(ext);
                             if(file!=fc.getResult()&&file.existsAsFile()){
                                 AlertWindow::showAsync(MessageBoxOptions().withTitle(String::fromUTF8("파일 덮어쓰기"))
                                     .withMessage(file.getFileName()+String::fromUTF8(" 파일을 교체할까요?"))
                                     .withButton(String::fromUTF8("교체")).withButton(String::fromUTF8("취소")),
                                     [safe,file,mode,range,stillCurrent](int r){if(r==1&&stillCurrent())safe->renderTo(file,mode,range);});
                             }else safe->renderTo(file,mode,range);
                         });
}
void Studio::renderTo(File destination, String mode,Range<double> range) {
    if (busy()||audio.isRecording()||audio.midiRecording())
        return;
    const bool multi=mode=="stems"||mode=="buses"||mode=="drums"||mode=="pick";
    if(multi&&project.tracks.empty())return;
    if(destination==File()||project25::linked(destination)||destination.isDirectory()||(multi&&destination.exists())){
        showStatus(String::fromUTF8("내보낼 위치를 확인하거나 다른 이름을 선택하세요"));return;
    }
    if(mode=="drums"&&drumOut::stems(project).empty()){showStatus(String::fromUTF8("드럼 개별 채널이 없습니다."));return;}
    if(mode=="freeze"&&track()&&!track()->channels.empty()){
        showStatus(String::fromUTF8("드럼 개별 채널 사용 중 · Freeze 대신 Bounce를 사용하세요."));return;
    }
    if(mode=="freeze"&&track()){
        // A single stereo Freeze file cannot replace the auxiliary outputs or
        // keep a live return in sync with subsequent edits to its parent.
        if(track()->outputPair||std::any_of(project.tracks.begin(),project.tracks.end(),
            [&](const auto& peer){return peer.outputSourceId==track()->id;})){
            showStatus(String::fromUTF8("멀티 출력 사용 중 · Freeze 대신 Bounce로 선택 출력을 저장하세요."));return;
        }
    }
    for(auto& t:project.tracks){
        if(project25::sameFile27(t.frozenFile,destination)||std::any_of(t.audioClips.begin(),t.audioClips.end(),[&](auto& c){return project25::sameFile27(c.file,destination);})){
            showError(String::fromUTF8("프로젝트에 사용 중인 오디오입니다. 다른 파일 이름을 선택해 주세요."));return;
        }
    }
    finishAutomation();
    withStates27(-2,String::fromUTF8("내보내기"),[this,destination,mode,range]{renderReady27(destination,mode,range);});
}
void Studio::renderReady27(File destination,String mode,Range<double> range){
    settleTempo28();
    renderedFile=mode=="freeze"?String::fromUTF8("트랙 Freeze 완료"):mode=="bounce"?String::fromUTF8("트랙 Bounce 완료 · 새 오디오 트랙에 추가됨"):
        String::fromUTF8("내보내기 완료 · ")+destination.getParentDirectory().getFileName()+"/"+destination.getFileName();
    const auto views = openViews();
    closeProjectWindows();
    const auto snapshot = project;
    const auto selected = selectedTrack;
    returnPosition = audio.position();
    audio.setPlaying(false);
    const double liveRate = audio.rate();
    auto *device = audio.devices.getCurrentAudioDevice();
    int liveBlock = device ? device->getCurrentBufferSizeSamples() : 512;
    const bool hadDevice = device != nullptr;
    audio.offline = true;
    if (hadDevice)
        audio.devices.removeAudioCallback(&audio);
    const auto sampleRate = exportRate;
    audio.preFader = mode == "freeze";
    audio.prepare(sampleRate, 512);
    exporting = true;
    exportDone = false;
    exportProgress = 0;
    exportError = {};
    audio.cancelRender=false;
    renderOverlay=std::make_unique<RenderOverlay>(exportProgress,audio.cancelRender);
    addAndMakeVisible(*renderOverlay);renderOverlay->setBounds(getLocalBounds());
    renderOverlay->toFront(true);renderOverlay->grabKeyboardFocus();
    renderCompletion = [this, snapshot, destination, mode, selected, hadDevice, liveRate, liveBlock, views] {
        audio.setStemOutput(-1);
        audio.preFader = false;
        auto err = audio.setProject(snapshot, true);
        audio.seek(returnPosition);
        audio.offline = false;
        if (hadDevice)
            audio.devices.addAudioCallback(&audio);
        else
            audio.prepare(liveRate, liveBlock);
        audio.cancelRender=false;
        if (exportError.isEmpty() && (mode == "freeze" || mode == "bounce") &&
            isPositiveAndBelow(selected, (int)project.tracks.size())) {
            if (mode == "freeze") {
                checkpoint();
                project.tracks[selected].frozenFile = destination.getFullPathName();
                project.tracks[selected].freezeStamp = freezeSignature(project, project.tracks[selected]);
                changed(true);
            } else if(!placeAudioFile(destination,-1,0.,bounceTitle(project,project.tracks[selected].name))){
                exportError=String::fromUTF8("Bounce 파일을 만들었지만 트랙을 추가하지 못했습니다.\n")+destination.getFullPathName();
            }
        }
        if (err.isNotEmpty() && exportError.isEmpty())
            exportError = err;
        refreshInspector();
        reopen(views);
    };
    if (exportThread.joinable())
        exportThread.join();
    const bool mp3 = exportMp3 && mode != "freeze" && mode != "bounce";
    const bool flac = exportFlac && mode != "freeze" && mode != "bounce";
    const int bits = mode == "freeze" ? 32 : exportBits;
    exportThread = std::thread([this, snapshot, destination, mode, selected, flac, mp3, bits, range, keys=picked12] {
        auto mix = snapshot;
        mix.listenReference=false;
        if (mode != "mix") {
            mix.masterEq.bypass = true;
            mix.master.gain = 1;
            mix.master.automationClips.clear();
            mix.protectOutput = false;
            for (auto &fx : mix.master.inserts)
                fx.bypass = true;
        }
        const bool groups=mode=="buses", drums=mode=="drums", pick=mode=="pick", multiple=groups||drums||pick||mode=="stems";
        // Every active output has one file. Direct excludes returns. Track
        // Mute/Solo and the complete compressor key graph still apply.
        std::vector<int> outputs;
        if(groups){
            mix.listenReference=false;
            outputs=stem12::finals(mix);
            if(outputs.empty()){
                exportError=String::fromUTF8("내보낼 일반 트랙이 없습니다.");
                exportDone=true;return;
            }
        }
        File staging;
        if (multiple) {
            staging = destination.getSiblingFile("." + Uuid().toString());
            auto ok = staging.createDirectory();
            if (ok.failed()) {
                exportError = ok.getErrorMessage();
                exportDone = true;
                return;
            }
        }
        std::vector<int> stems;
        if(mode=="stems"){
            for(int i=0;i<(int)mix.tracks.size();++i)if(!mix.tracks[i].reference)stems.push_back(i);
            if(stems.empty())exportError=String::fromUTF8("내보낼 일반 트랙이 없습니다.");
        }
        const auto parts=drums?drumOut::stems(mix):std::vector<drumOut::Stem>{};
        const double end=snapshot.endBeat(mode=="bounce"||mode=="freeze");
        std::vector<stem12::Item> chosen;
        if(pick){
            mix.listenReference=false;
            for(const auto& item:stem12::items(mix))if(keys.contains(item.key()))chosen.push_back(item);
            if(chosen.empty())exportError=String::fromUTF8("내보낼 파일을 선택하세요.");
        }
        const int count = pick ? (int)chosen.size() : drums ? (int)parts.size() : groups ? (int)outputs.size() : mode == "stems" ? (int)stems.size() : 1;
        for (int i = 0; i < count; ++i) {
            if(audio.cancelRender){exportError="Render cancelled";break;}
            File target = destination;
            if(groups){
                const int index=outputs[(size_t)i];
                audio.setStemOutput(index);
                const String label=index==0?String("Direct"):index==BusRouting::reverbStem?String("Reverb"):String("Bus ")+String::charToString('A'+index-1);
                target=staging.getChildFile(String(i+1).paddedLeft('0',2)+" "+label+
                                            (mp3?".mp3":flac?".flac":".wav"));
            }else if(drums){
                const auto& part=parts[(size_t)i];const auto& kit=mix.tracks[(size_t)part.track];
                const auto label=part.channel<0?String::fromUTF8("기본 출력"):kit.channels[(size_t)part.channel].name;
                target=staging.getChildFile(String(i+1).paddedLeft('0',2)+" "+legalTitle(kit.name+" - "+label)+
                                            (mp3?".mp3":flac?".flac":".wav"));
            }else if(pick){
                const auto& item=chosen[(size_t)i];
                audio.setStemOutput(item.kind==stem12::Item::pad?-1:item.output);
                target=staging.getChildFile(String(i+1).paddedLeft('0',2)+" "+legalTitle(item.name)+
                                            (mp3?".mp3":flac?".flac":".wav"));
            }else if (mode != "mix") {
                const int ti = mode == "stems" ? stems[(size_t)i] : selected;
                if (!isPositiveAndBelow(ti, (int)mix.tracks.size())) {
                    exportError = String::fromUTF8("선택 트랙 없음");
                    break;
                }
                mix.listenReference = mix.tracks[ti].reference;
                for (int j = 0; j < (int)mix.tracks.size(); ++j) {
                    // Solo keeps unmuted key sources running without summing
                    // them into the destination. Track stems include muted
                    // tracks as separate files as in previous versions.
                    mix.tracks[j].solo = j == ti;
                    mix.tracks[j].mute = j != ti && snapshot.tracks[j].mute;
                    // Solo inside a kit is for listening. It must not leak into other files.
                    for (auto& c : mix.tracks[j].channels) c.solo = false;
                }
                if (mode == "stems")
                    target = staging.getChildFile(String(i + 1).paddedLeft('0', 2) + " " +
                                                  legalTitle(mix.tracks[ti].name) +
                                                  (mp3    ? ".mp3"
                                                   : flac ? ".flac"
                                                          : ".wav"));
            }
            TemporaryFile intermediate(".wav");
            const bool pad=pick&&chosen[(size_t)i].kind==stem12::Item::pad;
            audio.updateMixer(drums ? drumOut::stemMix(mix,parts[(size_t)i]) : pad ? drumOut::stemMix(mix,chosen[(size_t)i].part) : mix);
            auto result = audio.exportMix(mp3 ? intermediate.getFile() : target, end, bits,
                                          flac, count == 1 ? &exportProgress : nullptr,range);
            if (mp3 && result.wasOk()) {
                const auto exe = File::getSpecialLocation(File::currentExecutableFile);
#if JUCE_MAC
                const auto lame = exe.getParentDirectory().getSiblingFile("Helpers").getChildFile("lame");
#else
                const auto lame = exe.getParentDirectory().getChildFile("Encoders/lame.exe");
#endif
                TemporaryFile temp(target);
                ChildProcess encoder;
                bool started=encoder.start(StringArray{lame.getFullPathName(), "--silent", "-V", "2",
                                               intermediate.getFile().getFullPathName(),
                                               temp.getFile().getFullPathName()},
                                   0);
                if(started)while(!encoder.waitForProcessToFinish(100)){
                    if(audio.cancelRender){encoder.kill();encoder.waitForProcessToFinish(1000);break;}
                }
                if(audio.cancelRender)result=Result::fail("Render cancelled");
                else if (!started||encoder.getExitCode()!=0||
                    temp.getFile().getSize() < 128 || !project25::publishDocument27(temp.getFile(),target))
                    result = Result::fail(String::fromUTF8("MP3로 변환하지 못했습니다."));
            }
            if (result.failed()) {
                exportError = result.getErrorMessage();
                break;
            }
            exportProgress = (i + 1.f) / count;
        }
        if (multiple) {
            if(audio.cancelRender)exportError="Render cancelled";
            if (exportError.isEmpty() && !project25::moveNew(staging,destination))
                exportError = String::fromUTF8("스템 폴더 저장 실패");
            if (staging.isDirectory())
                staging.deleteRecursively();
        }
        exportDone = true;
    });
}
} // namespace hw
