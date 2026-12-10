#include "VirtualTrackPanel.h"
#include "Shared/Theme.h"

namespace am
{
static constexpr int kRowHeight = 34;

static juce::Colour swatchColour (int index)
{
    return theme::paletteColour (index);
}

//==============================================================================
VirtualTrackPanel::Row::Row (const Candidate& c, bool selected, float gainDb)
    : candidate (c)
{
    toggle.setButtonText (c.name);
    toggle.setToggleState (selected, juce::dontSendNotification);
    addAndMakeVisible (toggle);

    gain.setSliderStyle (juce::Slider::LinearHorizontal);
    gain.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
    gain.setRange (-24.0, 12.0, 0.5);
    gain.setTextValueSuffix (" dB");
    gain.setDoubleClickReturnValue (true, 0.0);
    gain.setValue (gainDb, juce::dontSendNotification);
    gain.setTooltip ("Member gain in the mix (double-click: 0 dB)");
    gain.setEnabled (selected);
    gain.setColour (juce::Slider::trackColourId, theme::readable (c.colour).withAlpha (0.8f));
    gain.setColour (juce::Slider::thumbColourId, theme::text);
    addAndMakeVisible (gain);
}

void VirtualTrackPanel::Row::paint (juce::Graphics& g)
{
    g.setColour (theme::readable (candidate.colour));
    g.fillRoundedRectangle (getLocalBounds().removeFromLeft (4).reduced (0, 7).toFloat(), 2.0f);
}

void VirtualTrackPanel::Row::resized()
{
    auto r = getLocalBounds().withTrimmedLeft (10);
    gain.setBounds (r.removeFromRight (200).reduced (0, 6));
    toggle.setBounds (r.reduced (0, 4));
}

//==============================================================================
VirtualTrackPanel::VirtualTrackPanel (std::vector<Candidate> candidates, const VirtualSourceDef& initial, bool creating)
    : def (initial), isNew (creating)
{
    setWantsKeyboardFocus (true);

    nameCaption.setText ("Name", juce::dontSendNotification);
    nameCaption.setColour (juce::Label::textColourId, theme::textDim);
    addAndMakeVisible (nameCaption);

    nameEdited = ! isNew;
    nameEditor.setText (def.name, juce::dontSendNotification);
    nameEditor.setIndents (8, 5);
    nameEditor.onTextChange = [this] { nameEdited = nameEditor.getText().isNotEmpty(); };
    nameEditor.onReturnKey = [this] { save(); };
    addAndMakeVisible (nameEditor);

    sourcesCaption.setText ("Mix these sources (at least two)", juce::dontSendNotification);
    sourcesCaption.setColour (juce::Label::textColourId, theme::textDim);
    addAndMakeVisible (sourcesCaption);

    for (const auto& c : candidates)
    {
        bool selected = false;
        float gainDb = 0.0f;

        for (const auto& m : def.members)
        {
            if (m.instanceId == c.id)
            {
                selected = true;
                gainDb = m.gainDb;
            }
        }

        auto* row = rows.add (new Row (c, selected, gainDb));
        row->toggle.onClick = [this, row]
        {
            row->gain.setEnabled (row->toggle.getToggleState());
            error.clear();
            updateAutoName();
            repaint();
        };
        rowsHolder.addAndMakeVisible (row);
    }

    viewport.setViewedComponent (&rowsHolder, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    saveButton.setButtonText (isNew ? "Create" : "Save");
    saveButton.setColour (juce::TextButton::buttonColourId, theme::accent.withAlpha (0.85f));
    saveButton.setColour (juce::TextButton::textColourOffId, juce::Colours::black);
    saveButton.onClick = [this] { save(); };
    addAndMakeVisible (saveButton);

    cancelButton.onClick = [this] { if (onCancel != nullptr) onCancel(); };
    addAndMakeVisible (cancelButton);

    deleteButton.setColour (juce::TextButton::textColourOffId, theme::bad);
    deleteButton.onClick = [this] { if (onDelete != nullptr) onDelete(); };
    addChildComponent (deleteButton);
    deleteButton.setVisible (! isNew);

    updateAutoName();
}

void VirtualTrackPanel::updateAutoName()
{
    if (nameEdited)
        return;

    juce::StringArray names;

    for (auto* r : rows)
        if (r->toggle.getToggleState())
            names.add (r->candidate.name);

    nameEditor.setText (names.isEmpty() ? juce::String ("Virtual mix") : names.joinIntoString (" + "), juce::dontSendNotification);
}

void VirtualTrackPanel::save()
{
    VirtualSourceDef result = def;
    result.name = nameEditor.getText().trim();
    result.members.clear();

    for (auto* r : rows)
        if (r->toggle.getToggleState())
            result.members.push_back ({ r->candidate.id, (float) r->gain.getValue() });

    if (result.members.size() < 2)
    {
        error = "Select at least two sources to mix.";
        repaint();
        return;
    }

    if (result.name.isEmpty())
        result.name = "Virtual mix";

    if (onSave != nullptr)
        onSave (result);
}

//==============================================================================
juce::Rectangle<int> VirtualTrackPanel::swatchBounds (int index) const
{
    return { swatchRow.getX() + 52 + index * 28, swatchRow.getY() + 4, 20, 20 };
}

void VirtualTrackPanel::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.55f));

    g.setColour (theme::panel);
    g.fillRoundedRectangle (card.toFloat(), 8.0f);
    g.setColour (theme::gridStrong);
    g.drawRoundedRectangle (card.toFloat(), 8.0f, 1.0f);

    auto header = card.reduced (20, 0).withHeight (52);
    g.setColour (theme::text);
    g.setFont (theme::font (16.0f, true));
    g.drawText (isNew ? "New virtual track" : "Edit virtual track", header, juce::Justification::centredLeft, false);

    g.setColour (theme::textDim);
    g.setFont (theme::font (11.5f));
    g.drawText ("Sum of relays, aligned on the project timeline", header, juce::Justification::centredRight, false);

    // colour swatches
    g.setFont (theme::font (13.0f));
    g.drawText ("Colour", swatchRow.withWidth (50), juce::Justification::centredLeft, false);

    for (int i = 0; i < kNumSwatches; ++i)
    {
        const auto r = swatchBounds (i).toFloat();
        const auto c = swatchColour (i);
        g.setColour (c);
        g.fillEllipse (r);

        if (c.getARGB() == def.colourArgb)
        {
            g.setColour (theme::text);
            g.drawEllipse (r.expanded (3.0f), 1.5f);
        }
    }

    if (error.isNotEmpty())
    {
        g.setColour (theme::bad);
        g.setFont (theme::font (12.5f));
        g.drawText (error, juce::Rectangle<int> (card.getX() + 20, saveButton.getY() - 26, card.getWidth() - 40, 20),
                    juce::Justification::centredLeft, false);
    }
}

void VirtualTrackPanel::resized()
{
    const int height = juce::jlimit (300, 560, 250 + rows.size() * kRowHeight);
    card = getLocalBounds().withSizeKeepingCentre (juce::jmin (520, getWidth() - 40), juce::jmin (height, getHeight() - 40));

    auto r = card.reduced (20, 0);
    r.removeFromTop (52);

    auto nameRow = r.removeFromTop (30);
    nameCaption.setBounds (nameRow.removeFromLeft (52));
    nameEditor.setBounds (nameRow);

    r.removeFromTop (10);
    swatchRow = r.removeFromTop (28);

    r.removeFromTop (10);
    sourcesCaption.setBounds (r.removeFromTop (22));

    auto buttons = r.removeFromBottom (52).withSizeKeepingCentre (r.getWidth(), 30);
    saveButton.setBounds (buttons.removeFromRight (90));
    buttons.removeFromRight (8);
    cancelButton.setBounds (buttons.removeFromRight (80));
    deleteButton.setBounds (buttons.removeFromLeft (80));

    r.removeFromBottom (30);   // error line
    viewport.setBounds (r);
    rowsHolder.setSize (viewport.getMaximumVisibleWidth(), rows.size() * kRowHeight);

    for (int i = 0; i < rows.size(); ++i)
        rows[i]->setBounds (0, i * kRowHeight, rowsHolder.getWidth(), kRowHeight);
}

void VirtualTrackPanel::mouseDown (const juce::MouseEvent& e)
{
    for (int i = 0; i < kNumSwatches; ++i)
    {
        if (swatchBounds (i).expanded (3).contains (e.getPosition()))
        {
            def.colourArgb = swatchColour (i).getARGB();
            repaint();
            return;
        }
    }
}

bool VirtualTrackPanel::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (onCancel != nullptr)
            onCancel();

        return true;
    }

    return false;
}
}
