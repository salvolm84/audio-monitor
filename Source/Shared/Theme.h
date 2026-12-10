#pragma once

#include <map>
#include <juce_gui_basics/juce_gui_basics.h>

namespace am::theme
{
    inline const juce::Colour background   { 0xff14161b };
    inline const juce::Colour panel        { 0xff1c1f26 };
    inline const juce::Colour panelRaised  { 0xff252932 };
    inline const juce::Colour grid         { 0xff2e333d };
    inline const juce::Colour gridStrong   { 0xff434a57 };
    inline const juce::Colour text         { 0xffd8dce3 };
    inline const juce::Colour textDim      { 0xff8a919e };
    inline const juce::Colour accent       { 0xff4fb3ff };
    inline const juce::Colour good         { 0xff4cd07d };
    inline const juce::Colour warn         { 0xfff2c14e };
    inline const juce::Colour bad          { 0xffff5a5f };

    /** Stable fallback colour when the track has none. */
    inline juce::Colour paletteColour (int index)
    {
        static const juce::uint32 colours[] = { 0xff4fb3ff, 0xffff8a4c, 0xff6fe08a, 0xffd17cff,
                                                0xffffd84c, 0xff4ce0d2, 0xffff5f9e, 0xffa3b8ff };
        return juce::Colour (colours[(size_t) std::abs (index) % std::size (colours)]);
    }

    /** Ensures a track colour is bright enough to read on the dark background. */
    inline juce::Colour readable (juce::Colour c)
    {
        if (c.getPerceivedBrightness() < 0.45f)
            return c.withBrightness (juce::jmax (c.getBrightness(), 0.85f)).withSaturation (c.getSaturation() * 0.8f);

        return c;
    }

    /** Fonts are cached: creating a juce::Font for every draw call is the single biggest
        UI cost (font-cache lookups), while setFont() with an identical shared font is free. */
    class FontCache final : private juce::DeletedAtShutdown
    {
    public:
        ~FontCache() override   { clearSingletonInstance(); }

        const juce::Font& get (float height, bool bold)
        {
            const int key = juce::roundToInt (height * 20.0f) * 2 + (bold ? 1 : 0);
            auto it = fonts.find (key);

            if (it == fonts.end())
                it = fonts.emplace (key, juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain))).first;

            return it->second;
        }

        JUCE_DECLARE_SINGLETON_INLINE (FontCache, false)

    private:
        std::map<int, juce::Font> fonts;
    };

    /** UI fonts (message thread only). */
    inline juce::Font font (float height, bool bold = false)
    {
        return FontCache::getInstance()->get (height, bold);
    }

    /** Dark look-and-feel shared by both editors. */
    class LookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        LookAndFeel()
            : juce::LookAndFeel_V4 (juce::LookAndFeel_V4::ColourScheme (
                  background.getARGB(),   // windowBackground
                  panel.getARGB(),        // widgetBackground
                  panelRaised.getARGB(),  // menuBackground
                  grid.getARGB(),         // outline
                  text.getARGB(),         // defaultText
                  panelRaised.getARGB(),  // defaultFill
                  juce::Colours::white.getARGB(), // highlightedText
                  accent.withAlpha (0.35f).getARGB(), // highlightedFill
                  text.getARGB()))        // menuText
        {
            setColour (juce::TextButton::buttonColourId, panelRaised);
            setColour (juce::TextButton::buttonOnColourId, accent.withAlpha (0.85f));
            setColour (juce::TextButton::textColourOffId, text);
            setColour (juce::TextButton::textColourOnId, juce::Colours::black);
            setColour (juce::ComboBox::backgroundColourId, panelRaised);
            setColour (juce::ComboBox::outlineColourId, grid);
            setColour (juce::TextEditor::backgroundColourId, panel);
            setColour (juce::TextEditor::outlineColourId, grid);
            setColour (juce::TextEditor::focusedOutlineColourId, accent);
            setColour (juce::ToggleButton::tickColourId, accent);
        }
    };
}
