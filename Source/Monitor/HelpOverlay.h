#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace am
{
    /** Keyboard shortcuts and mouse gestures, shown over the monitor. Click or Esc closes. */
    class HelpOverlay final : public juce::Component
    {
    public:
        HelpOverlay();

        std::function<void()> onClose;

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
    };
}
