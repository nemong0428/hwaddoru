#pragma once
#include <JuceHeader.h>
#include <algorithm>
#include <vector>

namespace hw::display22 {
using Rect=juce::Rectangle<int>;
struct Screen {
    Rect area;
    int pixelsWide=0,pixelsHigh=0;
    double scale=1;
    bool primary=false;
    bool operator==(const Screen&)const=default;
    bool valid()const{
        return area.getWidth()>=220&&area.getHeight()>=120&&area.getWidth()<=65536&&area.getHeight()<=65536
            &&area.getX()>=-65536&&area.getX()<=65536&&area.getY()>=-65536&&area.getY()<=65536
            &&pixelsWide>0&&pixelsHigh>0&&pixelsWide<=131072&&pixelsHigh<=131072
            &&std::isfinite(scale)&&scale>=.25&&scale<=8;
    }
    juce::var encode()const{
        juce::var result(new juce::DynamicObject);
        auto& o=*result.getDynamicObject();
        o.setProperty("area",area.toString());
        o.setProperty("width",pixelsWide);o.setProperty("height",pixelsHigh);
        o.setProperty("scale",scale);o.setProperty("primary",primary);
        return result;
    }
    static Screen decode(const juce::var& item){
        if(!item.isObject()||!item["area"].isString()||!item["width"].isInt()||
           !item["height"].isInt()||!item["primary"].isBool()||
           !(item["scale"].isDouble()||item["scale"].isInt()))return {};
        return {Rect::fromString(item["area"].toString()),(int)item["width"],(int)item["height"],
                (double)item["scale"],(bool)item["primary"]};
    }
};
using Layout=std::vector<Screen>;
inline Layout connected(){
    Layout result;
    for(const auto& d:juce::Desktop::getInstance().getDisplays().displays){
        Screen description{d.userBounds.getLargestIntegerWithin(),d.physicalBounds.getWidth(),
                           d.physicalBounds.getHeight(),d.scale,d.isMain};
        if(description.valid())result.push_back(description);
    }
    return result;
}
inline Screen bestOverlap(Rect window,const Layout& screens){
    Screen result;
    int64_t largest=0;
    for(const auto& d:screens){
        const auto overlap=window.getIntersection(d.area);
        const auto area=int64_t(overlap.getWidth())*overlap.getHeight();
        if(area>largest){result=d;largest=area;}
    }
    return result;
}
inline Rect safeArea(Rect area){
    // Top-level JUCE bounds exclude the native title bar. Keep it accessible
    // even on displays with a negative logical origin or a top-aligned Dock.
    return area.withTrimmedTop(32).reduced(4);
}
// A window that changed its own size: kept on its screen, moved no more than needed.
inline Rect keepInside(Rect window,const Layout& screens){
    const auto screen=bestOverlap(window,screens);
    const auto area=screen.valid()?safeArea(screen.area):Rect();
    return area.isEmpty()?window:window.withSize(juce::jmin(window.getWidth(),area.getWidth()),juce::jmin(window.getHeight(),area.getHeight())).constrainedWithin(area);
}
inline Rect place(Rect window,Screen previous,const Layout& screens,int minW,int minH,int maxW,int maxH){
    if(screens.empty()||window.isEmpty())return {};
    Screen target;
    if(previous.valid()){
        // JUCE gives logical bounds and physical extents, but no portable
        // stable monitor IDs. Prefer the original display over its old XY.
        int score=0;
        for(auto& s:screens){
            const bool samePanel=s.pixelsWide==previous.pixelsWide&&s.pixelsHigh==previous.pixelsHigh;
            const bool samePosition=s.area.getPosition()==previous.area.getPosition();
            if(!samePanel&&!samePosition)continue;
            const int weight=8*samePanel+4*(s.primary==previous.primary)+2*samePosition+
                             (std::abs(s.scale-previous.scale)<.001);
            if(weight>score){score=weight;target=s;}
        }
    }else target=bestOverlap(window,screens);
    if(!target.valid()){
        const auto primary=std::find_if(screens.begin(),screens.end(),[](const auto& s){return s.primary;});
        target=primary==screens.end()?screens.front():*primary;
    }
    const auto area=safeArea(target.area);
    if(area.isEmpty())return {};
    // Keep logical size. JUCE applies the physical DPI transform itself.
    const int w=juce::jlimit(minW,juce::jmax(minW,maxW),juce::jmin(area.getWidth(),window.getWidth()));
    const int h=juce::jlimit(minH,juce::jmax(minH,maxH),juce::jmin(area.getHeight(),window.getHeight()));
    auto adjust=[](int pos,int size,int from,int available,int to,int space,int resized){
        const int max=juce::jmax(0,space-resized);
        const double fraction=available>size?juce::jlimit(0.,1.,double(pos-from)/(available-size)):.5;
        return to+juce::roundToInt(fraction*max);
    };
    if(previous.valid()){
        auto old=safeArea(previous.area);
        return {adjust(window.getX(),window.getWidth(),old.getX(),old.getWidth(),area.getX(),area.getWidth(),w),
                adjust(window.getY(),window.getHeight(),old.getY(),old.getHeight(),area.getY(),area.getHeight(),h),w,h};
    }
    if(!target.area.intersects(window))return area.withSizeKeepingCentre(w,h).withSize(w,h)
        .withPosition(area.getX()+juce::jmax(0,(area.getWidth()-w)/2),area.getY()+juce::jmax(0,(area.getHeight()-h)/2));
    return {juce::jlimit(area.getX(),juce::jmax(area.getX(),area.getRight()-w),window.getX()),
            juce::jlimit(area.getY(),juce::jmax(area.getY(),area.getBottom()-h),window.getY()),w,h};
}
inline bool apply(juce::DocumentWindow& w,Rect bounds,Screen source,const Layout& layout){
    auto* limits=w.getConstrainer();
    const auto next=place(bounds,source,layout,
        limits?limits->getMinimumWidth():1,limits?limits->getMinimumHeight():1,
        limits?limits->getMaximumWidth():65536,limits?limits->getMaximumHeight():65536);
    if(next.isEmpty())return false;
    if(w.getBounds()!=next)w.setBoundsConstrained(next);
    return true;
}
}
