#pragma once
#include "FxAutomation.h"
#include "Appearance.h"

namespace hw {
class FxPicker final : public juce::Component, private juce::ListBoxModel {
    struct Choice { juce::String name,caption; int slot=0; FxBinding p; };
    std::vector<Choice> choices;
    std::vector<int> filtered;
    juce::TextEditor search;
    juce::ListBox list;
    juce::TextButton select{juce::String::fromUTF8("연결")};
    std::function<void(FxBinding)> complete;
    void filter(){
        auto text=search.getText().trim();
        filtered.clear();
        const auto terms=juce::StringArray::fromTokens(text," ",{});
        for(int i=0;i<(int)choices.size();++i){
            const auto& c=choices[i];bool match=true;
            for(const auto& term:terms)if(!c.caption.containsIgnoreCase(term)&&!c.name.containsIgnoreCase(term))match=false;
            if(match)filtered.push_back(i);
        }
        list.updateContent();
        list.deselectAllRows();
        if(!filtered.empty())list.selectRow(0);
        select.setEnabled(!filtered.empty());repaint();
    }
    int getNumRows()override{return (int)filtered.size();}
    void paintListBoxItem(int row,juce::Graphics& g,int w,int h,bool selected)override{
        using namespace juce;
        if(!isPositiveAndBelow(row,getNumRows()))return;
        const auto& c=choices[filtered[row]];
        if(selected)g.fillAll(studio_ui::control);
        g.setColour(studio_ui::muted);g.setFont(FontOptions(13.f));
        g.drawText(c.caption,9,0,145,h,Justification::centredLeft);
        g.setColour(selected?studio_ui::accent:studio_ui::ink);
        g.setFont(FontOptions(14.f));
        g.drawText(c.name,164,0,w-174,h,Justification::centredLeft,true);
    }
    void choose(int row){
        if(!juce::isPositiveAndBelow(row,getNumRows()))return;
        auto choice=choices[filtered[row]].p;
        if(auto* callout=findParentComponentOfClass<juce::CallOutBox>())callout->dismiss();
        complete(std::move(choice));
    }
    void listBoxItemDoubleClicked(int i,const juce::MouseEvent&)override{choose(i);}
    void returnKeyPressed(int i)override{choose(i);}
public:
    FxPicker(Studio& owner,int slotFilter,std::function<void(FxBinding)> callback,bool master=false)
        : complete(std::move(callback)){
        using namespace juce;
        const auto& t=master?owner.project.master:*owner.track();
        for(int k=0;k<(int)t.inserts.size();++k){
            if(slotFilter>=0&&k!=slotFilter)continue;
            auto* proc=owner.audio.effect(master?-1:owner.selectedTrack,k);
            if(!proc)continue;
            const auto caption=String(k+1)+"   "+proc->getName();
            auto& parameters=proc->getParameters();
            for(int i=0;i<jmin(65536,parameters.size());++i){
                auto* knob=parameters[i];
                if(!knob||!knob->isAutomatable()||knob==proc->getBypassParameter())continue;
                const auto id=automation::parameterKey(knob),name=knob->getName(128);
                if(name.isEmpty()||id.length()>256)continue;
                choices.push_back({name,caption,k,{t.inserts[k].uid,id,name,i,0.f}});
            }
        }
        addAndMakeVisible(search);addAndMakeVisible(list);addAndMakeVisible(select);
        search.setJustification(Justification::centredLeft);search.setIndents(4,0);
        search.setTextToShowWhenEmpty(String::fromUTF8("플러그인 또는 노브 이름 검색"),studio_ui::muted);
        search.onTextChange=[this]{filter();};
        search.onReturnKey=[this]{choose(list.getSelectedRow());};
        search.onEscapeKey=[this]{if(auto* box=findParentComponentOfClass<CallOutBox>())box->dismiss();};
        list.setModel(this);list.setRowHeight(28);list.setColour(ListBox::backgroundColourId,studio_ui::bg);
        select.onClick=[this]{choose(list.getSelectedRow());};
        setSize(432,348);filter();
    }
    ~FxPicker()override{list.setModel(nullptr);}
    bool available()const{return !choices.empty();}
    void resized()override{
        auto area=getLocalBounds().reduced(9);
        auto header=area.removeFromTop(31);select.setBounds(header.removeFromRight(72));
        header.removeFromRight(6);search.setBounds(header);area.removeFromTop(7);
        list.setBounds(area);
    }
    void paintOverChildren(juce::Graphics& g)override{
        if(filtered.empty()){
            g.setColour(studio_ui::muted);g.setFont(juce::FontOptions(14));
            g.drawText(juce::String::fromUTF8("일치하는 파라미터 없음"),list.getBounds(),juce::Justification::centred);
        }
    }
};
}
