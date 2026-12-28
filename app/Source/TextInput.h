#pragma once
#include <JuceHeader.h>

namespace hw {
// Windows sends an emoji as two UTF-16 halves in separate key messages, and JUCE
// inserts each half as a character of its own. Join them again before they reach
// the text field. Other systems never send halves, so nothing changes there.
struct SurrogateJoiner {
    enum class Result { pass, held, joined, dropped };
    juce::juce_wchar text = 0;
    Result feed(juce::juce_wchar c) noexcept {
        const auto high = std::exchange(pending, 0);
        if (c >= 0xd800 && c < 0xdc00) { pending = c; return Result::held; }
        if (c < 0xdc00 || c >= 0xe000) return Result::pass;
        if (high == 0) return Result::dropped;
        text = (juce::juce_wchar)(0x10000 + ((high - 0xd800) << 10) + (c - 0xdc00));
        return Result::joined;
    }

  private:
    juce::juce_wchar pending = 0;
};

// Follows the keyboard focus, so it covers every text field in the app.
class TextInput final : private juce::FocusChangeListener, private juce::KeyListener {
  public:
    TextInput() {
        juce::Desktop::getInstance().addFocusChangeListener(this);
        globalFocusChanged(juce::Component::getCurrentlyFocusedComponent());
    }
    ~TextInput() override {
        juce::Desktop::getInstance().removeFocusChangeListener(this);
        globalFocusChanged(nullptr);
    }

  private:
    struct Paused {
        juce::Component::SafePointer<juce::TextEditor> field;
        juce::String text;
        juce::Range<int> selection;
    };
    static bool sameWindow(const juce::Component& a, const juce::Component& b) {
        return a.getTopLevelComponent() == b.getTopLevelComponent();
    }
    void pause(juce::TextEditor& field) {
        auto selection = field.getHighlightedRegion();
        if (selection.isEmpty()) selection = juce::Range<int>::emptyRange(field.getCaretPosition());
        std::erase_if(paused, [&](const Paused& p) { return p.field == &field; });
        paused.push_back({&field, field.getText(), selection});
    }
    // Fields that select everything on focus also did so when the user only came back
    // from another window, and the next key then replaced the text typed before.
    // JUCE leaves the caret at the end in that case, and at the start after selectAll(),
    // which a command such as Rename uses on purpose.
    void restore(juce::TextEditor& field) const {
        const auto length = field.getTotalNumChars();
        if (field.getHighlightedRegion() != juce::Range<int>(0, length) || field.getCaretPosition() != length) return;
        for (auto& p : paused)
            if (p.field == &field && p.text == field.getText()) field.setHighlightedRegion(p.selection);
    }
    void globalFocusChanged(juce::Component* focused) override {
        auto* next = dynamic_cast<juce::TextEditor*>(focused);
        if (next == editor.getComponent()) return;
        if (next) restore(*next);
        if (editor) {
            editor->removeKeyListener(this);
            if (!focused || !sameWindow(*focused, *editor)) pause(*editor);
        }
        // Moving on inside a window ends the visit to its paused field.
        std::erase_if(paused, [&](const Paused& p) { return !p.field || (focused && sameWindow(*focused, *p.field)); });
        editor = next;
        joiner = {};
        if (next) next->addKeyListener(this);
    }
    bool keyPressed(const juce::KeyPress& key, juce::Component*) override {
        using Result = SurrogateJoiner::Result;
        const auto result = joiner.feed(key.getTextCharacter());
        if (result == Result::joined && editor && !editor->isReadOnly())
            editor->insertTextAtCaret(juce::String::charToString(joiner.text));
        return result != Result::pass;
    }
    juce::Component::SafePointer<juce::TextEditor> editor;
    std::vector<Paused> paused;
    SurrogateJoiner joiner;
};
}
