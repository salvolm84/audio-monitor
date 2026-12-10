#include "SourceSidebar.h"
#include "Shared/Theme.h"

namespace am
{
static constexpr int kHeaderHeight = 34, kFooterHeight = 84;

SourceSidebar::SourceSidebar()
{
    setOpaque (true);

    viewport.setViewedComponent (&list, false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);
    addAndMakeVisible (viewport);

    allButton.setTooltip ("Show all sources");
    allButton.onClick = [this] { if (onSetAll != nullptr) onSetAll (true); };
    addAndMakeVisible (allButton);

    noneButton.setTooltip ("Hide all sources");
    noneButton.onClick = [this] { if (onSetAll != nullptr) onSetAll (false); };
    addAndMakeVisible (noneButton);

    newVirtualButton.setTooltip ("Mix two or more sources into a virtual track");
    newVirtualButton.onClick = [this] { if (onNewVirtual != nullptr) onNewVirtual(); };
    addAndMakeVisible (newVirtualButton);

    otherProjectsToggle.setTooltip ("Also show relays of other REAPER projects / instances on this computer");
    otherProjectsToggle.onClick = [this] { if (onShowOtherProjects != nullptr) onShowOtherProjects (otherProjectsToggle.getToggleState()); };
    addAndMakeVisible (otherProjectsToggle);
}

void SourceSidebar::setRows (std::vector<Row> newRows)
{
    const bool sizeChanged = newRows.size() != rows.size();
    rows = std::move (newRows);

    if (sizeChanged)
        resized();

    list.repaint();
    repaint (getLocalBounds().removeFromTop (kHeaderHeight));
}

void SourceSidebar::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);

    auto header = getLocalBounds().removeFromTop (kHeaderHeight).reduced (12, 0);
    g.setColour (theme::text);
    g.setFont (theme::font (12.0f, true));
    g.drawText ("SOURCES", header, juce::Justification::centredLeft, false);

    int shown = 0, total = 0;

    for (const auto& r : rows)
    {
        if (r.isGroupHeader && r.collapsed)  { shown += r.shownCount; total += r.memberCount; }
        else if (! r.isGroupHeader)          { shown += r.shown ? 1 : 0; ++total; }
    }
    g.setColour (theme::textDim);
    g.setFont (theme::font (11.0f));
    g.drawText (juce::String ((int) shown) + "/" + juce::String ((int) total),
                header.withTrimmedLeft (64), juce::Justification::centredLeft, false);

    g.setColour (theme::textDim.withAlpha (0.7f));
    g.setFont (theme::font (10.0f));
    g.drawText ("alt-click: solo     right-click: menu", getLocalBounds().removeFromBottom (20).reduced (12, 0),
                juce::Justification::centredLeft, false);

    g.setColour (theme::grid);
    g.fillRect (getWidth() - 1, 0, 1, getHeight());
    g.fillRect (0, kHeaderHeight - 1, getWidth() - 1, 1);
}

void SourceSidebar::resized()
{
    auto bounds = getLocalBounds().withTrimmedRight (1);
    auto header = bounds.removeFromTop (kHeaderHeight).reduced (8, 6);
    noneButton.setBounds (header.removeFromRight (44));
    header.removeFromRight (4);
    allButton.setBounds (header.removeFromRight (36));

    auto footer = bounds.removeFromBottom (kFooterHeight);
    otherProjectsToggle.setBounds (footer.removeFromTop (26).reduced (8, 2));
    newVirtualButton.setBounds (footer.removeFromTop (38).reduced (10, 6));
    viewport.setBounds (bounds);
    list.setSize (viewport.getMaximumVisibleWidth(), juce::jmax (bounds.getHeight(), (int) rows.size() * List::rowHeight));
}

//==============================================================================
void SourceSidebar::List::paint (juce::Graphics& g)
{
    const auto& items = owner.rows;

    if (items.empty())
    {
        g.setColour (theme::textDim);
        g.setFont (theme::font (11.5f));
        g.drawFittedText ("No relays yet", getLocalBounds().reduced (12).withHeight (40), juce::Justification::centredLeft, 2);
        return;
    }

    for (int i = 0; i < (int) items.size(); ++i)
    {
        const auto& row = items[(size_t) i];
        auto r = juce::Rectangle<int> (0, i * rowHeight, getWidth(), rowHeight);

        if (i == hoverRow)
        {
            g.setColour (theme::panelRaised);
            g.fillRect (r);
        }

        if (row.isGroupHeader)
        {
            g.setColour (theme::grid);
            g.fillRect (r.getX(), r.getY(), r.getWidth(), 1);
            r = r.reduced (10, 0);

            // tri-state checkbox: all / some / none shown
            auto box = r.removeFromLeft (16).withSizeKeepingCentre (14, 14).toFloat();
            const bool all = row.memberCount > 0 && row.shownCount == row.memberCount;
            const bool some = row.shownCount > 0 && ! all;
            g.setColour (all ? theme::accent : theme::panelRaised.brighter (0.1f));
            g.fillRoundedRectangle (box, 3.0f);
            g.setColour (all || some ? theme::accent : theme::gridStrong);
            g.drawRoundedRectangle (box, 3.0f, 1.0f);

            if (some)
                g.fillRect (box.reduced (3.0f, 6.0f));

            r.removeFromLeft (8);

            // caret
            if (row.groupId.isNotEmpty())
            {
                auto caret = r.removeFromLeft (12).toFloat().withSizeKeepingCentre (8.0f, 8.0f);
                juce::Path p;

                if (row.collapsed) p.addTriangle (caret.getX(), caret.getY(), caret.getRight(), caret.getCentreY(), caret.getX(), caret.getBottom());
                else               p.addTriangle (caret.getX(), caret.getY(), caret.getRight(), caret.getY(), caret.getCentreX(), caret.getBottom());

                g.setColour (theme::textDim);
                g.fillPath (p);
                r.removeFromLeft (4);
            }

            g.setColour (theme::textDim);
            g.setFont (theme::font (11.0f));
            g.drawText (juce::String (row.shownCount) + "/" + juce::String (row.memberCount), r.removeFromRight (40),
                        juce::Justification::centredRight, false);

            g.setColour (theme::text);
            g.setFont (theme::font (11.5f, true));
            g.drawText (row.name.toUpperCase(), r, juce::Justification::centredLeft, true);
            continue;
        }

        r = r.reduced (10, 0);

        // checkbox
        auto box = r.removeFromLeft (16).withSizeKeepingCentre (14, 14).toFloat();
        g.setColour (row.shown ? row.colour : theme::panelRaised.brighter (0.1f));
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (row.shown ? row.colour : theme::gridStrong);
        g.drawRoundedRectangle (box, 3.0f, 1.0f);

        if (row.shown)
        {
            juce::Path tick;
            tick.startNewSubPath (box.getX() + 3.0f, box.getCentreY());
            tick.lineTo (box.getX() + 6.0f, box.getBottom() - 3.5f);
            tick.lineTo (box.getRight() - 3.0f, box.getY() + 3.5f);
            g.setColour (juce::Colours::black.withAlpha (0.8f));
            g.strokePath (tick, juce::PathStrokeType (1.8f));
        }

        r.removeFromLeft (8);

        // short-term loudness on the right
        auto right = r.removeFromRight (40);
        g.setFont (theme::font (11.0f));
        g.setColour (row.shown ? theme::text : theme::textDim);
        g.drawText (row.shortTerm <= -99.0f ? juce::String ("--") : juce::String (row.shortTerm, 1),
                    right, juce::Justification::centredRight, false);

        // name + status
        auto nameArea = r.withTrimmedBottom (10);
        const auto alpha = row.shown ? 1.0f : 0.45f;

        if (row.isVirtual)
        {
            auto tag = nameArea.removeFromLeft (16).withSizeKeepingCentre (14, 13).withY (nameArea.getBottom() - 14).toFloat();
            g.setColour (row.colour.withAlpha (0.2f * alpha));
            g.fillRoundedRectangle (tag, 2.5f);
            g.setColour (row.colour.withAlpha (alpha));
            g.drawRoundedRectangle (tag, 2.5f, 1.0f);
            g.setFont (theme::font (9.0f, true));
            g.drawText ("V", tag, juce::Justification::centred, false);
            nameArea.removeFromLeft (4);
        }

        g.setColour (theme::text.withAlpha (alpha));
        g.setFont (theme::font (12.5f, row.shown));
        g.drawText (row.name, nameArea.withTrimmedRight (12), juce::Justification::bottomLeft, true);

        const auto statusColour = ! row.alive ? theme::bad : (row.receiving ? theme::good : theme::textDim);
        g.setColour (statusColour.withAlpha (alpha));
        g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ (float) nameArea.getRight() - 4.0f, (float) nameArea.getBottom() - 6.0f }));

        // activity meter
        auto meter = juce::Rectangle<float> ((float) r.getX(), (float) r.getBottom() - 7.0f, (float) r.getWidth() - 4.0f, 3.0f);
        g.setColour (theme::background);
        g.fillRoundedRectangle (meter, 1.5f);

        const float norm = juce::jlimit (0.0f, 1.0f, (row.peakDb + 60.0f) / 60.0f);

        if (norm > 0.0f)
        {
            g.setColour ((row.peakDb > -0.1f ? theme::bad : row.colour).withAlpha (alpha));
            g.fillRoundedRectangle (meter.withWidth (meter.getWidth() * norm), 1.5f);
        }
    }
}

void SourceSidebar::List::mouseDown (const juce::MouseEvent& e)
{
    const int i = e.getPosition().y / rowHeight;

    if (! juce::isPositiveAndBelow (i, (int) owner.rows.size()))
        return;

    const auto& row = owner.rows[(size_t) i];

    if (row.isGroupHeader)
    {
        if (e.mods.isPopupMenu())
        {
            if (owner.onGroupMenu != nullptr && row.groupId.isNotEmpty())
                owner.onGroupMenu (row.groupId);
        }
        else if (e.x < 34 || row.groupId.isEmpty())
        {
            if (owner.onGroupVisibility != nullptr)
                owner.onGroupVisibility (row.groupId);
        }
        else if (owner.onGroupCollapse != nullptr)
        {
            owner.onGroupCollapse (row.groupId);
        }

        return;
    }

    if (e.mods.isPopupMenu())
    {
        if (owner.onRowMenu != nullptr)
            owner.onRowMenu (row.id, row.isVirtual);
    }
    else if (e.mods.isAltDown())
    {
        if (owner.onSolo != nullptr)
            owner.onSolo (row.id);
    }
    else if (owner.onToggle != nullptr)
    {
        owner.onToggle (row.id, ! row.shown);
    }
}

void SourceSidebar::List::mouseMove (const juce::MouseEvent& e)
{
    const int i = e.getPosition().y / rowHeight;

    if (i != hoverRow)
    {
        hoverRow = i;
        repaint();
    }
}

void SourceSidebar::List::mouseExit (const juce::MouseEvent&)
{
    hoverRow = -1;
    repaint();
}
}
