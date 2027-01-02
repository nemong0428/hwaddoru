#pragma once
#include <JuceHeader.h>

namespace hw::isolate22 {
inline constexpr auto command="--hw-vst-worker";
int run(const juce::StringArray&);
std::unique_ptr<juce::AudioPluginInstance> open(const juce::PluginDescription&,double,int,juce::String&);
// A live worker can be busy in a plug-in's own modal window. Do not discard it on timeout.
enum class Read23 { local, pending, ready, late, unavailable };
struct CaptureTimeout final {};
Read23 pollState23(juce::AudioProcessor*,juce::uint64,juce::String&);
juce::uint64 editSerial25(const juce::AudioProcessor*) noexcept;
bool remote23(const juce::AudioProcessor*) noexcept;
// The longest wait for a plug-in process in the current device block, in milliseconds.
inline std::atomic<double> longestWait{0};
inline std::atomic<unsigned> missedBlocks{0};
// Device blocks that stayed silent without asking any plug-in.
inline std::atomic<unsigned> gaps{0};
bool failed(const juce::AudioProcessor*) noexcept;
// True for a few seconds after the plug-in answered too late for the device.
bool late12(const juce::AudioProcessor*) noexcept;
bool testDisconnect(juce::AudioProcessor*);
// Brings the plug-in's own window, which lives in another process, to the front.
// The title and the number of plug-in windows that are already open, for a new window.
void showEditor(juce::AudioProcessor*,const juce::String& title={},int others=0);
bool editorOpen(const juce::AudioProcessor*) noexcept;
// Where a plug-in window of this content size should open, with its title bar on screen.
juce::Rectangle<int> placeEditor(juce::Rectangle<int> usable,juce::BorderSize<int> frame,int width,int height,bool canResize);
// Moves a plug-in window back when growing from its old size pushed it off screen, title bar first.
// An edge that was already outside stays where the user put it.
juce::Rectangle<int> keepEditor(juce::Rectangle<int> usable,juce::BorderSize<int> frame,juce::Rectangle<int> bounds,int oldWidth,int oldHeight);
bool verifyEditorPlacement();
// Windows lets only the program the user just started come to the front. A second start
// passes that right to the copy that is already running, which then uses bringForward.
void letRunningCopyForward();
void bringForward(juce::DocumentWindow&);
#if JUCE_WINDOWS
bool verifyTitleClickFocus();
#endif
}
