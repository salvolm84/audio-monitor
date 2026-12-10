#include "HelpOverlay.h"
#include "Shared/Theme.h"

namespace am
{
namespace
{
    struct Entry { const char* key; const char* action; };

    const Entry keyboard[] = {
        { "1 - 7",       "Meters, Waveform, Spectrum, Spectrogram, Loudness, Scope, Phase" },
        { "H",           "Hold / go live (time plots)" },
        { "L",           "Link zoom & position across sources" },
        { "Z",           "Reset zoom" },
        { "P",           "Sync to playback (REAPER)" },
        { "A",           "Hold / release the average spectrum" },
        { "S",           "Show / hide the sources sidebar" },
        { "F",           "Focus the source under the mouse (again: back to grid)" },
        { "Shift + R",   "Reset loudness, true peak, clips and averages" },
        { "Esc",         "Close panels / back to grid" },
        { "?  or  F1",   "This help" },
    };

    const Entry mouse[] = {
        { "Wheel",                   "Zoom time around the cursor" },
        { "Shift+wheel, swipe, drag", "Scroll in time (scrolling back holds)" },
        { "Alt / Cmd + wheel",       "Vertical zoom (gain, LUFS range, spectrogram range)" },
        { "Pinch",                   "Zoom time" },
        { "Drag a tile header",      "Reorder sources (drop next to another)" },
        { "Double-click a tile",     "Focus / back to grid" },
        { "Right-click a tile",      "View, references, overlays, REAPER actions, virtual tracks" },
        { "Sidebar: click / Alt",    "Show / hide, solo; right-click for groups" },
    };
}

HelpOverlay::HelpOverlay()
{
    setWantsKeyboardFocus (true);
}

void HelpOverlay::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.6f));

    auto card = getLocalBounds().withSizeKeepingCentre (juce::jmin (1000, getWidth() - 40), juce::jmin (420, getHeight() - 40));
    g.setColour (theme::panel);
    g.fillRoundedRectangle (card.toFloat(), 8.0f);
    g.setColour (theme::gridStrong);
    g.drawRoundedRectangle (card.toFloat(), 8.0f, 1.0f);

    auto inner = card.reduced (24, 18);
    g.setColour (theme::text);
    g.setFont (theme::font (16.0f, true));
    g.drawText ("Shortcuts & gestures", inner.removeFromTop (28), juce::Justification::centredLeft, false);
    inner.removeFromTop (8);

    const auto column = [&g] (juce::Rectangle<int> area, const char* title, const Entry* entries, size_t count, int keyWidth)
    {
        g.setColour (theme::accent);
        g.setFont (theme::font (11.0f, true));
        g.drawText (title, area.removeFromTop (20), juce::Justification::centredLeft, false);

        for (size_t i = 0; i < count; ++i)
        {
            auto line = area.removeFromTop (24);
            g.setColour (theme::text);
            g.setFont (theme::font (12.0f, true));
            g.drawText (entries[i].key, line.removeFromLeft (keyWidth), juce::Justification::centredLeft, true);
            g.setColour (theme::textDim);
            g.setFont (theme::font (12.0f));
            g.drawText (entries[i].action, line, juce::Justification::centredLeft, true);
        }
    };

    const int half = inner.getWidth() / 2;
    column (inner.removeFromLeft (half - 12), "KEYBOARD", keyboard, std::size (keyboard), 84);
    inner.removeFromLeft (24);
    column (inner, "MOUSE", mouse, std::size (mouse), 172);

    g.setColour (theme::textDim);
    g.setFont (theme::font (11.0f));
    g.drawText ("Click anywhere or press Esc to close.   Keyboard shortcuts need the plug-in window to have focus.",
                card.reduced (24, 12).removeFromBottom (16), juce::Justification::centredLeft, false);
}

void HelpOverlay::mouseDown (const juce::MouseEvent&)
{
    if (onClose != nullptr)
        onClose();
}

bool HelpOverlay::keyPressed (const juce::KeyPress&)
{
    if (onClose != nullptr)
        onClose();

    return true;
}
}
