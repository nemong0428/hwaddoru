#pragma once
// Included in CustomKeys18.h after the binding table. JUCE asks a listener
// before calling the attached component's keyPressed(). Install at the editor
// boundary, plus the Piano Roll canvas which handles unrecognised keys itself.
namespace hw::keybindings {
class EditorListener final : public KeyListener, private ComponentListener {
    Studio& studio;
    void componentChildrenChanged(Component& parent) override {
        if(auto* chip=parent.findChildWithID("chipPanel13"))attach(*chip,Area::chip);
    }
public:
    explicit EditorListener(Studio& owner):studio(owner){}
    ~EditorListener() override {studio.piano.removeKeyListener(this);}
    void attach(Component& view,Area area){
        view.getProperties().set("hwShortcutArea",label(editors[(int)area].name));
        view.addKeyListener(this);
        if(area==Area::piano)studio.piano.addKeyListener(this);
        if(area==Area::layer){
            view.addComponentListener(this);
            componentChildrenChanged(view);
        }
    }
    bool keyPressed(const KeyPress& key,Component* target) override {
        if(!target||studio.customKeys.empty()||studio.busy()||Component::getCurrentlyModalComponent())return false;
        auto* focus=Component::getCurrentlyFocusedComponent();
        if(focus&&target!=focus&&!target->isParentOf(focus))return false;
        if(auto* win=dynamic_cast<DocumentWindow*>(target))target=win->getContentComponent();
        if(target==&studio.piano){
            while(target&&!target->getProperties().contains("hwShortcutArea"))target=target->getParentComponent();
        }
        if(!target)return false;
        return studio.dispatchEditorShortcut(target->getProperties()["hwShortcutArea"].toString(),*target,key);
    }
};
Button* editorButton(Component& root,const String& id,bool nested=false){
    const bool caption=id.startsWithChar('=');
    for(auto* child:root.getChildren()){
        if(auto* button=dynamic_cast<Button*>(child)){
            if(caption?button->getButtonText()==id.substring(1):button->getComponentID()==id)return button;
        }
        if(nested&&child->isVisible())if(auto* button=editorButton(*child,id))return button;
    }
    return nullptr;
}
} // namespace hw::keybindings

namespace hw {
void Studio::connectEditorShortcuts(juce::DocumentWindow& window,bool builtInInstrument){
    using namespace keybindings;
    auto* view=window.getContentComponent();
    const auto area=forWindow(window.getName());
    if(!view||area==Area::count||area==Area::chip)return;
    if((area==Area::sana||area==Area::fami)!=builtInInstrument)return;
   #if !JUCE_MAC
    if(area==Area::fami)return;
   #endif
    if(!builtInInstrument&&dynamic_cast<juce::AudioProcessorEditor*>(view))return;
    if(!editorShortcuts21)editorShortcuts21=std::make_unique<EditorListener>(*this);
    static_cast<EditorListener*>(editorShortcuts21.get())->attach(*view,area);
    window.addKeyListener(editorShortcuts21.get());
}
bool Studio::dispatchEditorShortcut(const juce::String& name,juce::Component& view,const juce::KeyPress& key){
    using namespace keybindings;
    using namespace juce;
    auto* focus=Component::getCurrentlyFocusedComponent();
    if(busy()||customKeys.empty()||(focus&&(dynamic_cast<TextEditor*>(focus)||focus->findParentComponentOfClass<TextEditor>())))return false;
    const auto area=forWindow(name);
    if(area==Area::count)return false;
    const auto index=lookup(customKeys,key,false,(int)area);
    if(index<0)return false;
    auto visible=[&](const char* id){
        auto* child=view.findChildWithID(id);
        return child&&child->isVisible();
    };
    if((area==Area::piano&&(visible("noteFilter")||visible("noteTools")||visible("eventEditor22")))||
        (area==Area::mixer&&visible("mixSearch"))||
        (area==Area::chip&&visible("chipWaveShelf"))||
        (area==Area::layer&&visible("chipPanel13")))return false;

    const auto& a=actions()[index];
    // Keep conditional commands inside their own editor. A direct fallback
    // to Studio on e.g. M with no selected notes would mute the whole track.
    if(area==Area::piano&&a.id=="mute"&&!piano.selectionCount())return true;
    if(area==Area::rack&&a.id=="mute"&&!visible("rackMute"))return true;
    if(area==Area::audio&&(a.id=="prev"||a.id=="next")){
        auto* tab=editorButton(view,"audioWarp");
        if(!tab||!tab->getToggleState())return true;
    }
    if(area==Area::mixer&&(a.id=="a"||a.id=="b")){
        auto* recall=editorButton(view,a.id=="a"?"mixRecallA":"mixRecallB");
        if(!recall||!recall->isVisible()||!recall->isEnabled())return true;
    }
    if(a.code){
        view.keyPressed(a.primary());
        return true;
    }

    auto* button=editorButton(view,a.button,area==Area::sana);
    if(button&&!button->isVisible()&&area==Area::mixer&&
       (a.id=="tone"||a.id=="comp"||a.id=="inserts"||a.id=="routing")){
        auto* toggle=editorButton(view,"mixInspect");
        if(toggle&&toggle->isEnabled()&&!toggle->getToggleState()&&toggle->onClick)toggle->onClick();
    }
    if(button&&button->isVisible()&&button->isEnabled())button->triggerClick();
    return true;
}
} // namespace hw
