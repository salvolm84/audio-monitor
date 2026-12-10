#include "RelayEditor.h"
#include "RelayProcessor.h"

using namespace am;

RelayEditor::RelayEditor (RelayProcessor& p)
    : AudioProcessorEditor (p), relay (p)
{
    setLookAndFeel (&lnf);

    labelCaption.setText ("Label", juce::dontSendNotification);
    labelCaption.setFont (theme::font (13.0f));
    labelCaption.setColour (juce::Label::textColourId, theme::textDim);
    addAndMakeVisible (labelCaption);

    labelEditor.setFont (theme::font (15.0f));
    labelEditor.setText (relay.getCustomLabel(), juce::dontSendNotification);
    labelEditor.setTextToShowWhenEmpty (relay.getTrackName().isNotEmpty() ? relay.getTrackName() + "  (track name)"
                                                                          : "Relay",
                                        theme::textDim);
    labelEditor.setIndents (8, 6);
    labelEditor.onTextChange = [this] { relay.setCustomLabel (labelEditor.getText()); };
    labelEditor.onReturnKey  = [] { juce::Component::unfocusAllComponents(); };
    labelEditor.onEscapeKey  = [] { juce::Component::unfocusAllComponents(); };
    addAndMakeVisible (labelEditor);

    setSize (380, 190);
    startTimerHz (30);
}

RelayEditor::~RelayEditor()
{
    setLookAndFeel (nullptr);
}

void RelayEditor::timerCallback()
{
    const float peakDb = juce::Decibels::gainToDecibels (relay.takePeak(), -100.0f);
    meterDb = juce::jmax (peakDb, meterDb - 1.2f);   // ~36 dB/s fall at 30 Hz

    if (! labelEditor.hasKeyboardFocus (true) && labelEditor.getText() != relay.getCustomLabel())
        labelEditor.setText (relay.getCustomLabel(), juce::dontSendNotification);

    const auto trackName = relay.getTrackName();
    labelEditor.setTextToShowWhenEmpty (trackName.isNotEmpty() ? trackName + "  (track name)" : "Relay", theme::textDim);

    repaint();
}

void RelayEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);

    auto bounds = getLocalBounds().reduced (14);

    // title
    auto titleRow = bounds.removeFromTop (22);
    g.setColour (theme::text);
    g.setFont (theme::font (16.0f, true));
    g.drawText ("AM RELAY", titleRow, juce::Justification::centredLeft);

    // status (right of title)
    juce::String status;
    juce::Colour statusColour;

    if (! relay.isBusAvailable())
    {
        status = "Bus unavailable";
        statusColour = theme::bad;
    }
    else if (relay.isConnected())
    {
        status = (relay.isRendering() ? "Offline render  -  slot " : "Connected  -  slot ") + juce::String (relay.getSlotIndex() + 1)
               + "  -  " + (relay.getPublishedChannels() == 1 ? "mono" : "stereo");
        statusColour = relay.isRendering() ? theme::warn : theme::good;
    }
    else
    {
        status = "No free slot";
        statusColour = theme::warn;
    }

    g.setFont (theme::font (12.0f));
    const auto statusWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), status)) + 4;
    auto statusRect = titleRow.removeFromRight (statusWidth);
    g.setColour (theme::textDim);
    g.drawText (status, statusRect, juce::Justification::centredRight);
    g.setColour (statusColour);
    g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ (float) statusRect.getX() - 8.0f, (float) statusRect.getCentreY() }));

    // "appears in monitor as" chip
    g.setColour (theme::textDim);
    g.setFont (theme::font (12.0f));
    g.drawText ("Shown in AM Monitor as", chipArea.withHeight (16), juce::Justification::centredLeft);

    auto chip = chipArea.withTrimmedTop (18).toFloat();
    const auto colour = theme::readable (relay.getEffectiveColour());
    g.setColour (theme::panel);
    g.fillRoundedRectangle (chip, 4.0f);
    g.setColour (colour);
    g.fillRoundedRectangle (chip.withWidth (5.0f), 2.0f);
    g.setColour (theme::text);
    g.setFont (theme::font (14.0f, true));
    g.drawText (relay.getEffectiveLabel(), chip.withTrimmedLeft (14.0f).withTrimmedRight (8.0f), juce::Justification::centredLeft, true);

    if (const auto where = relay.getLocation(); where.isNotEmpty())
    {
        g.setColour (theme::textDim);
        g.setFont (theme::font (11.5f));
        g.drawText (where, chip.withTrimmedRight (10.0f), juce::Justification::centredRight, true);
    }

    // activity meter (-60..0 dBFS)
    auto meter = meterArea.toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (meter, 3.0f);

    const float norm = juce::jlimit (0.0f, 1.0f, (meterDb + 60.0f) / 60.0f);

    if (norm > 0.0f)
    {
        g.setColour (meterDb > -0.1f ? theme::bad : (meterDb > -6.0f ? theme::warn : colour));
        g.fillRoundedRectangle (meter.withWidth (meter.getWidth() * norm), 3.0f);
    }
}

void RelayEditor::resized()
{
    auto bounds = getLocalBounds().reduced (14);
    bounds.removeFromTop (22 + 12);

    auto row = bounds.removeFromTop (30);
    labelCaption.setBounds (row.removeFromLeft (46));
    labelEditor.setBounds (row);

    bounds.removeFromTop (12);
    chipArea = bounds.removeFromTop (18 + 28);

    bounds.removeFromTop (12);
    meterArea = bounds.removeFromTop (6);
}
