#pragma once
#include <JuceHeader.h>
#include <map>
#include "Display22.h"
#include "WorkspacePresets23.h"

namespace hw {
// JUCE lets the window frame itself take the keyboard, for example when a window opens
// or its title bar is clicked. The frame has no shortcuts, so pass the focus to the view.
struct ViewWindow : juce::DocumentWindow {
    using DocumentWindow::DocumentWindow;
    void focusGained(FocusChangeType cause) override {
        DocumentWindow::focusGained(cause);
        if(auto* view=getContentComponent();view&&view->getWantsKeyboardFocus()&&view->isShowing())view->grabKeyboardFocus();
    }
   #if JUCE_WINDOWS
    // JUCE waits for a click inside the window before it restores the focus.
    // A click on the title bar never provides one, and the window ignores its shortcuts.
    // Not on macOS, where this would take the keyboard from an Audio Unit's own view.
    void broughtToFront() override {
        DocumentWindow::broughtToFront();
        juce::MessageManager::callAsync([safe=SafePointer<ViewWindow>(this)]{if(safe)safe->restoreFocus();});
    }
    bool keyPressed(const juce::KeyPress& key) override {
        if(restoreFocus())if(auto* peer=getPeer())return peer->handleKeyPress(key);
        return DocumentWindow::keyPressed(key);
    }
private:
    bool restoreFocus(){
        auto* peer=getPeer();
        if(getCurrentlyFocusedComponent()||!peer||!peer->isFocused()||isCurrentlyBlockedByAnotherModalComponent())return false;
        const SafePointer<ViewWindow> safe(this);
        peer->handleFocusGain();
        return safe&&getCurrentlyFocusedComponent()&&getCurrentlyFocusedComponent()!=this;
    }
   #endif
};
// Local view settings never travel with a project or create musical edits.
struct Workspace20 {
    juce::File file;
    Toolbar23 toolbar;
    bool inspector=false,simple25=false;
    int zoom25=100;
    int height=54;
    juce::StringArray favorites{"search","newTrack","instrument","fx","timeline"};
    std::map<juce::String,juce::Rectangle<int>> windows;
    std::map<juce::String,display22::Screen> screens;
    display22::Layout observed;
    double lastDisplayCheck=0;
    void load(const juce::File& path) {
        file=path;
        if(file.isSymbolicLink()||!file.existsAsFile()||file.getSize()>32768)return;
        auto data=juce::JSON::parse(file);
        if(!data.isObject()||int(data["version"])!=1)return;
        simple25=data["simple25"].isBool()&&bool(data["simple25"]);
        zoom25=data["zoom25"].isInt()?int(data["zoom25"]):100;
        if(zoom25!=90&&zoom25!=110&&zoom25!=125&&zoom25!=150)zoom25=100;
        toolbar={};toolbar.decode(data["toolbar23"]);
        inspector=data["inspector"].isBool()&&bool(data["inspector"]);
        if(data["height"].isInt())height=juce::jlimit(36,100,int(data["height"]));
        if(auto* items=data["favorites"].getArray()){
            favorites.clear();
            for(auto& v:*items)if(v.isString()&&v.toString().length()<=48)
                favorites.addIfNotAlreadyThere(v.toString());
        }
        windows.clear();screens.clear();
        if(auto* obj=data["windows"].getDynamicObject()){
            for(const auto& kv:obj->getProperties()){
                auto r=juce::Rectangle<int>::fromString(kv.value.toString());
                if(r.getWidth()>=220&&r.getHeight()>=120&&r.getWidth()<=8192&&r.getHeight()<=8192
                   &&r.getX()>=-65536&&r.getX()<=65536&&r.getY()>=-65536&&r.getY()<=65536)
                    windows[kv.name.toString()]=r;
            }
        }
        if(auto* displays=data["screens"].getDynamicObject())
            for(const auto& kv:displays->getProperties()){
                auto info=display22::Screen::decode(kv.value);
                const auto key=kv.name.toString();
                if(info.valid()&&windows.contains(key))screens[key]=info;
            }
    }
    bool save()const{
        if(file==juce::File()||file.isSymbolicLink())return false;
        juce::var data(new juce::DynamicObject),rects(new juce::DynamicObject);
        auto& o=*data.getDynamicObject();
        o.setProperty("version",1);o.setProperty("inspector",inspector);o.setProperty("height",height);
        o.setProperty("simple25",simple25);o.setProperty("zoom25",zoom25);
        o.setProperty("toolbar23",toolbar.encode());
        o.setProperty("favorites",juce::var(favorites));
        for(auto& [key,r]:windows)rects.getDynamicObject()->setProperty(key,r.toString());
        o.setProperty("windows",rects);
        juce::var displays(new juce::DynamicObject);
        for(const auto& [key,d]:screens)if(windows.contains(key)&&d.valid())
            displays.getDynamicObject()->setProperty(key,d.encode());
        o.setProperty("screens",displays);
        juce::TemporaryFile next(file);
        return next.getFile().replaceWithText(juce::JSON::toString(data),false,false,"\n")
            &&next.overwriteTargetFileWithTemporary();
    }
    void remember(juce::DocumentWindow& w,const juce::String& key){
        if(w.isMinimised()||w.isFullScreen()||w.getBounds().isEmpty())return;
        windows[key]=w.getBounds();
        auto screen=display22::bestOverlap(w.getBounds(),display22::connected());
        if(screen.valid())screens[key]=screen;else screens.erase(key);
    }
    bool restore(juce::DocumentWindow& w,const juce::String& key)const{
        const auto it=windows.find(key);
        if(it==windows.end())return false;
        auto original=screens.find(key);
        return display22::apply(w,it->second,original==screens.end()?display22::Screen{}:original->second,display22::connected());
    }
    template<class Extra>void refreshDisplays(std::initializer_list<juce::DocumentWindow*> list,const Extra* extra){
        const double now=juce::Time::getMillisecondCounterHiRes();
        if(now-lastDisplayCheck<750.)return;
        lastDisplayCheck=now;
        if(juce::ModifierKeys::getCurrentModifiers().isAnyMouseButtonDown())return;
        auto layout=display22::connected();
        if(layout.empty()||layout==observed)return;
        auto recover=[&](juce::DocumentWindow* w){
            if(!w||!w->isVisible()||w->isFullScreen()||w->isMinimised()||
               dynamic_cast<juce::AudioProcessorEditor*>(w->getContentComponent()))return;
            const auto bounds=w->getBounds();
            if(std::any_of(layout.begin(),layout.end(),[&](const auto& d){
                return display22::safeArea(d.area).contains(bounds);}))return;
            display22::apply(*w,bounds,display22::bestOverlap(bounds,observed),layout);
        };
        if(!observed.empty()){
            for(auto* w:list)recover(w);
            for(auto& item:*extra)recover(item.second.window.get());
        }
        observed=std::move(layout);
    }
};

// Right-clicking the history arrows must not perform a single step before the menu opens.
struct HistoryMenuButton20 final : juce::TextButton {
    using TextButton::TextButton;
    std::function<void()> onPopup;
    void mouseDown(const juce::MouseEvent& e)override{
        if(e.mods.isPopupMenu()){if(onPopup)onPopup();return;}
        TextButton::mouseDown(e);
    }
    void mouseUp(const juce::MouseEvent& e)override{
        if(!e.mods.isPopupMenu())TextButton::mouseUp(e);
    }
};
}
