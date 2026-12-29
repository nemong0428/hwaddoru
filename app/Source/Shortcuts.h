#pragma once
#include <JuceHeader.h>
namespace hw {
enum class Shortcut { none,mute,solo,clearMute,clearSolo,loop,click,rename,mixer,instrument,help,
    start,loopStart,end,previousTrack,nextTrack,addTrack,deleteTrack,importMidi,exportMidi,
    newProject,open,save,saveAs,undo,redo,split,play,editor };
inline Shortcut shortcutFor(const juce::KeyPress& key,bool editingText=false){
    if(editingText)return Shortcut::none;
    const auto mods=key.getModifiers();const int k=key.getKeyCode();
    const bool command=mods.isCommandDown(),shift=mods.isShiftDown(),alt=mods.isAltDown();
    if(command&&!alt){
        if(k=='S')return shift?Shortcut::saveAs:Shortcut::save;
        if(k=='Z')return shift?Shortcut::redo:Shortcut::undo;
        if(k=='Y'&&!shift)return Shortcut::redo;
        if(k=='E')return shift?Shortcut::exportMidi:Shortcut::split;
        if(shift&&k=='T')return Shortcut::addTrack;
        if(shift&&(k==juce::KeyPress::backspaceKey||k==juce::KeyPress::deleteKey))return Shortcut::deleteTrack;
        if(!shift&&k=='O')return Shortcut::open;
        if(!shift&&k=='N')return Shortcut::newProject;
        if(!shift&&k=='I')return Shortcut::importMidi;
        return Shortcut::none;
    }
    if(command||mods.isCtrlDown())return Shortcut::none;
    if(alt&&!shift){
        if(k==juce::KeyPress::upKey)return Shortcut::previousTrack;
        if(k==juce::KeyPress::downKey)return Shortcut::nextTrack;
    }
    if(alt)return Shortcut::none;
    if(k=='M')return shift?Shortcut::clearMute:Shortcut::mute;
    if(k=='S')return shift?Shortcut::clearSolo:Shortcut::solo;
    if(k==juce::KeyPress::homeKey)return shift?Shortcut::loopStart:Shortcut::start;
    if(shift)return Shortcut::none;
    if(k=='L')return Shortcut::loop;
    if(k=='C')return Shortcut::click;
    if(k==juce::KeyPress::endKey)return Shortcut::end;
    if(k==juce::KeyPress::spaceKey)return Shortcut::play;
    if(k==juce::KeyPress::returnKey)return Shortcut::editor;
    if(k==juce::KeyPress::F1Key)return Shortcut::help;
    if(k==juce::KeyPress::F2Key)return Shortcut::rename;
    if(k==juce::KeyPress::F3Key)return Shortcut::mixer;
    if(k==juce::KeyPress::F4Key)return Shortcut::instrument;
    return Shortcut::none;
}
}
