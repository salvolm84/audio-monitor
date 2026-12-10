#include "MonitorEditor.h"

using namespace am;

namespace
{
    constexpr float kTilts[]   = { 0.0f, 3.0f, 4.5f };
    constexpr float kAverages[] = { 0.0f, 1.0f, 3.0f, 10.0f, 30.0f, 60.0f, 180.0f, -1.0f };   // -1 = since reset
    constexpr float kSmoothings[] = { 0.0f, 1.0f / 12.0f, 1.0f / 6.0f, 1.0f / 3.0f };
    constexpr int kTopBarHeight = 44, kTimeBarHeight = 32, kSidebarWidth = 220;

    template <size_t N>
    int indexOfClosest (const float (&values)[N], float v)
    {
        int best = 0;

        for (int i = 1; i < (int) N; ++i)
            if (std::abs (values[i] - v) < std::abs (values[best] - v))
                best = i;

        return best;
    }
}

MonitorEditor::MonitorEditor (MonitorProcessor& p)
    : AudioProcessorEditor (p), monitor (p)
{
    setLookAndFeel (&lnf);

    // --- top bar ---------------------------------------------------------------
    sidebarButton.setClickingTogglesState (true);
    sidebarButton.setTooltip ("Show / hide the sources list");
    sidebarButton.onClick = [this]
    {
        monitor.getSettings().sidebarVisible = sidebarButton.getToggleState();
        resized();
    };
    addAndMakeVisible (sidebarButton);

    const int numViews = (int) std::size (viewDisplayOrder);

    for (int i = 0; i < numViews; ++i)
    {
        const auto mode = viewDisplayOrder[i];
        auto* b = viewButtons.add (new juce::TextButton (mode == ViewMode::scope ? juce::String ("Scope") : viewModeName (mode)));
        b->setClickingTogglesState (true);
        b->setRadioGroupId (1001);
        b->setTooltip (viewModeName (mode));
        b->setConnectedEdges ((i > 0 ? juce::Button::ConnectedOnLeft : 0)
                              | (i < numViews - 1 ? juce::Button::ConnectedOnRight : 0));
        b->onClick = [this, b, mode]
        {
            if (b->getToggleState())
            {
                monitor.getSettings().viewMode = mode;

                for (auto& t : tiles)
                    t->refresh (t->isVisible());
            }
        };
        addAndMakeVisible (b);
    }

    tiltBox.addItem ("Tilt 0 dB/oct", 1);
    tiltBox.addItem ("Tilt 3 dB/oct", 2);
    tiltBox.addItem ("Tilt 4.5 dB/oct", 3);
    tiltBox.setTooltip ("Spectrum slope compensation (pivot 1 kHz)");
    tiltBox.onChange = [this] { monitor.getSettings().spectrumTilt = kTilts[juce::jmax (0, tiltBox.getSelectedItemIndex())]; };
    addAndMakeVisible (tiltBox);

    averageBox.addItem ("Average off", 1);
    averageBox.addItem ("Average 1 s", 2);
    averageBox.addItem ("Average 3 s", 3);
    averageBox.addItem ("Average 10 s", 4);
    averageBox.addItem ("Average 30 s", 5);
    averageBox.addItem ("Average 1 min", 6);
    averageBox.addItem ("Average 3 min", 7);
    averageBox.addItem ("Average since reset", 8);
    averageBox.setTooltip ("Long-term average spectrum (tonal profile), drawn over the live spectrum. "
                           "Silent passages are not counted.");
    averageBox.onChange = [this]
    {
        monitor.getSettings().spectrumAverageSeconds = kAverages[juce::jmax (0, averageBox.getSelectedItemIndex())];
        monitor.applySpectrumAverage();
        updateControlsFromSettings();
    };
    addAndMakeVisible (averageBox);

    holdAverageButton.setClickingTogglesState (true);
    holdAverageButton.setTooltip ("Freeze the average spectrum (the live spectrum keeps running)");
    holdAverageButton.setColour (juce::TextButton::buttonOnColourId, theme::warn.withAlpha (0.85f));
    holdAverageButton.onClick = [this]
    {
        monitor.getSettings().spectrumAverageFrozen = holdAverageButton.getToggleState();
        monitor.applySpectrumAverage();
    };
    addAndMakeVisible (holdAverageButton);

    resetAverageButton.setTooltip ("Restart the average spectrum of all sources");
    resetAverageButton.onClick = [this] { monitor.getEngine().requestAverageResetAll(); };
    addAndMakeVisible (resetAverageButton);

    smoothingBox.addItem ("Smooth off", 1);
    smoothingBox.addItem ("Smooth 1/12 oct", 2);
    smoothingBox.addItem ("Smooth 1/6 oct", 3);
    smoothingBox.addItem ("Smooth 1/3 oct", 4);
    smoothingBox.setTooltip ("Fractional-octave band levels (like an RTA). Live and average curves become directly "
                             "comparable and pink noise reads flat, so use Tilt 0 with it.");
    smoothingBox.onChange = [this] { monitor.getSettings().spectrumSmoothing = kSmoothings[juce::jmax (0, smoothingBox.getSelectedItemIndex())]; };
    addAndMakeVisible (smoothingBox);

    for (int i = 0; i < (int) std::size (loudnessStandards); ++i)
    {
        const auto& st = loudnessStandards[i];
        targetBox.addItem (juce::String (st.name).upToFirstOccurrenceOf (" (", false, false) + "  " + juce::String (juce::roundToInt (st.target)), i + 1);
    }

    targetBox.setTooltip ("Delivery standard: loudness target, tolerance and true-peak ceiling used for colouring, "
                          "reference lines and PASS / FAIL");
    targetBox.onChange = [this]
    {
        auto& s = monitor.getSettings();
        s.loudnessStandard = juce::jmax (0, targetBox.getSelectedItemIndex());
        s.loudnessTarget = s.standard().target;
    };
    addAndMakeVisible (targetBox);

    for (int i = 0; i < (int) MeterStandard::numStandards; ++i)
        meterBox.addItem (meterStandardName ((MeterStandard) i), i + 1);

    meterBox.setTooltip ("Scale and ballistics of the Meters view");
    meterBox.onChange = [this] { monitor.getSettings().meterStandard = (MeterStandard) juce::jmax (0, meterBox.getSelectedItemIndex()); };
    addAndMakeVisible (meterBox);

    moreButton.setTooltip ("Export loudness reports, layouts, help");
    moreButton.onClick = [this] { showMoreMenu(); };
    addAndMakeVisible (moreButton);

    resetButton.setTooltip ("Reset integrated loudness, LRA, true-peak and clip indicators of all sources");
    resetButton.onClick = [this] { monitor.getEngine().requestResetAll(); };
    addAndMakeVisible (resetButton);

    resetOnPlayToggle.setTooltip ("Automatically reset loudness when the transport starts");
    resetOnPlayToggle.onClick = [this] { monitor.setResetOnPlay (resetOnPlayToggle.getToggleState()); };
    addAndMakeVisible (resetOnPlayToggle);

    // --- time bar ----------------------------------------------------------------
    liveButton.setTooltip ("Follow incoming audio (live) or freeze the waveform / loudness plots (hold)");
    liveButton.onClick = [this]
    {
        auto& s = monitor.getSettings();
        const double now = TimeView::nowMs();

        if (s.linkViews)
        {
            if (s.sharedView.held) s.sharedView.goLive();
            else                   s.sharedView.hold (now);
        }
        else
        {
            const bool anyHeld = std::any_of (tiles.begin(), tiles.end(), [] (auto& t) { return t->getLocalTimeView().held; });

            for (auto& t : tiles)
            {
                if (anyHeld) t->getLocalTimeView().goLive();
                else         t->getLocalTimeView().hold (now);
            }
        }

        updateLiveButton();
    };
    addAndMakeVisible (liveButton);

    syncToggle.setTooltip ("REAPER renders tracks ahead of playback. When on, every view shows the audio you are "
                           "hearing right now instead of what was just rendered (needs REAPER, transport playing).");
    syncToggle.onClick = [this] { monitor.getSettings().syncToPlayback = syncToggle.getToggleState(); };
    addAndMakeVisible (syncToggle);

    linkToggle.setTooltip ("Link zoom & position: all waveform, loudness and spectrogram plots show the same time window and zoom");
    linkToggle.onClick = [this] { setLinked (linkToggle.getToggleState()); };
    addAndMakeVisible (linkToggle);

    resetZoomButton.setTooltip ("Back to a live 10 s window with default vertical zoom");
    resetZoomButton.onClick = [this]
    {
        auto& s = monitor.getSettings();
        s.sharedView.resetZoom();

        for (auto& t : tiles)
            t->getLocalTimeView().resetZoom();

        updateLiveButton();
    };
    addAndMakeVisible (resetZoomButton);

    // --- sidebar -----------------------------------------------------------------
    sidebar.onToggle = [this] (const juce::String& id, bool shown) { setSourceShown (id, shown); };
    sidebar.onSolo = [this] (const juce::String& soloId)
    {
        auto& hidden = monitor.getSettings().hiddenSources;

        for (auto& t : tiles)
        {
            const auto& id = t->getSnapshot().instanceId;

            if (id == soloId) hidden.erase (id);
            else              hidden.insert (id);
        }

        layoutDirty = true;
    };
    sidebar.onSetAll = [this] (bool shown)
    {
        auto& hidden = monitor.getSettings().hiddenSources;

        if (shown)
            hidden.clear();
        else
            for (auto& t : tiles)
                hidden.insert (t->getSnapshot().instanceId);

        layoutDirty = true;
    };
    sidebar.onNewVirtual = [this] { openVirtualPanel ({}, {}); };
    sidebar.onGroupVisibility = [this] (const juce::String& groupId)
    {
        auto& s = monitor.getSettings();
        std::vector<juce::String> members;

        for (auto& t : tiles)
        {
            const auto& id = t->getSnapshot().instanceId;
            const auto it = s.sourceGroups.find (id);
            const auto group = it != s.sourceGroups.end() ? it->second : juce::String();

            if (group == groupId || (groupId.isEmpty() && groupRank (id) == (int) s.groups.size()))
                members.push_back (id);
        }

        const bool anyShown = std::any_of (members.begin(), members.end(), [&] (const auto& id) { return s.hiddenSources.count (id) == 0; });

        for (const auto& id : members)
        {
            if (anyShown) s.hiddenSources.insert (id);
            else          s.hiddenSources.erase (id);
        }

        layoutDirty = true;
    };
    sidebar.onGroupCollapse = [this] (const juce::String& groupId)
    {
        for (auto& gr : monitor.getSettings().groups)
            if (gr.id == groupId)
                gr.collapsed = ! gr.collapsed;
    };
    sidebar.onGroupMenu = [this] (const juce::String& groupId) { showGroupMenu (groupId); };
    sidebar.onShowOtherProjects = [this] (bool all)
    {
        monitor.getSettings().showAllProjects = all;
        monitor.applyProjectScope();
    };
    sidebar.onRowMenu = [this] (const juce::String& id, bool isVirtual) { showSourceMenu (id, isVirtual); };
    addChildComponent (sidebar);

    updateControlsFromSettings();

    setWantsKeyboardFocus (true);
    setResizable (true, true);
    setResizeLimits (1140, 480, 4000, 3000);
    setSize (monitor.getSettings().editorWidth, monitor.getSettings().editorHeight);

    startTimerHz (monitor.getSettings().frameRate);
}

MonitorEditor::~MonitorEditor()
{
    stopTimer();
    tiles.clear();
    setLookAndFeel (nullptr);
}

void MonitorEditor::settingsChanged()
{
    startTimerHz (monitor.getSettings().frameRate);
    updateControlsFromSettings();
    resized();
}

void MonitorEditor::updateControlsFromSettings()
{
    const auto& s = monitor.getSettings();

    for (int i = 0; i < (int) std::size (viewDisplayOrder); ++i)
        if (viewDisplayOrder[i] == s.viewMode)
            viewButtons[i]->setToggleState (true, juce::dontSendNotification);

    tiltBox.setSelectedItemIndex (indexOfClosest (kTilts, s.spectrumTilt), juce::dontSendNotification);
    averageBox.setSelectedItemIndex (indexOfClosest (kAverages, (float) s.spectrumAverageSeconds), juce::dontSendNotification);
    smoothingBox.setSelectedItemIndex (indexOfClosest (kSmoothings, s.spectrumSmoothing), juce::dontSendNotification);
    holdAverageButton.setToggleState (s.spectrumAverageFrozen, juce::dontSendNotification);

    const bool averaging = std::abs (s.spectrumAverageSeconds) > 0.0;
    holdAverageButton.setEnabled (averaging);
    resetAverageButton.setEnabled (averaging);
    targetBox.setSelectedItemIndex (s.loudnessStandard, juce::dontSendNotification);
    meterBox.setSelectedItemIndex ((int) s.meterStandard, juce::dontSendNotification);
    resetOnPlayToggle.setToggleState (monitor.getResetOnPlay(), juce::dontSendNotification);
    sidebarButton.setToggleState (s.sidebarVisible, juce::dontSendNotification);
    linkToggle.setToggleState (s.linkViews, juce::dontSendNotification);
    syncToggle.setToggleState (s.syncToPlayback, juce::dontSendNotification);
    syncToggle.setEnabled (monitor.isInReaper());
    sidebar.setShowOtherProjects (s.showAllProjects);
    updateLiveButton();
}

void MonitorEditor::updateLiveButton()
{
    const auto& s = monitor.getSettings();
    const bool held = s.linkViews ? s.sharedView.held
                                  : std::any_of (tiles.begin(), tiles.end(), [] (auto& t) { return t->getLocalTimeView().held; });

    liveButton.setButtonText (held ? "Go live" : "Live");
    liveButton.setToggleState (! held, juce::dontSendNotification);
    liveButton.setColour (juce::TextButton::buttonColourId, held ? theme::warn.withAlpha (0.85f) : theme::panelRaised);
    liveButton.setColour (juce::TextButton::textColourOffId, held ? juce::Colours::black : theme::text);
    liveButton.setColour (juce::TextButton::buttonOnColourId, theme::good.withAlpha (0.8f));
}

void MonitorEditor::setLinked (bool shouldLink)
{
    auto& s = monitor.getSettings();

    if (s.linkViews == shouldLink)
        return;

    // unlinking: every tile starts from the shared view and then goes its own way
    if (! shouldLink)
        for (auto& t : tiles)
            t->getLocalTimeView() = s.sharedView;

    s.linkViews = shouldLink;
    linkToggle.setToggleState (shouldLink, juce::dontSendNotification);
    updateLiveButton();

    for (auto& t : tiles)
        t->repaint();
}

void MonitorEditor::setSourceShown (const juce::String& id, bool shown)
{
    auto& hidden = monitor.getSettings().hiddenSources;

    if (shown) hidden.erase (id);
    else       hidden.insert (id);

    layoutDirty = true;
}

bool MonitorEditor::isShown (const SourceTile& t) const
{
    return monitor.getSettings().hiddenSources.count (t.getSnapshot().instanceId) == 0;
}

//==============================================================================
void MonitorEditor::timerCallback()
{
    // what is being heard right now (REAPER only); tiles map it onto their own timeline
    const auto play = monitor.getAudiblePosition();
    const bool syncActive = monitor.getSettings().syncToPlayback && play.valid && play.playing;

    for (auto& t : tiles)
        t->setPlaybackPosition (syncActive, play.seconds);

    syncToggle.setEnabled (monitor.isInReaper());

    if (const bool rendering = monitor.getEngine().isAnyRendering(); rendering != renderBannerShown)
    {
        renderBannerShown = rendering;
        repaint (topBar);
    }

    syncTiles();
    updateLiveButton();   // a held view returns to live when scrolled past "now"
}

SourceTile* MonitorEditor::getFocusedTile() const
{
    const auto& id = monitor.getSettings().focusedInstanceId;

    if (id.isEmpty())
        return nullptr;

    for (auto& t : tiles)
        if (t->getSnapshot().instanceId == id && isShown (*t))
            return t.get();

    return nullptr;
}

void MonitorEditor::syncTiles()
{
    const auto analyzers = monitor.getEngine().getAnalyzers();

    // drop tiles whose relay went away
    const auto oldCount = tiles.size();
    tiles.erase (std::remove_if (tiles.begin(), tiles.end(), [&] (const std::unique_ptr<SourceTile>& t)
    {
        return std::find (analyzers.begin(), analyzers.end(), t->getAnalyzer()) == analyzers.end();
    }), tiles.end());

    bool changed = tiles.size() != oldCount;

    // a source that disappears mid-drag must not leave dangling pointers
    const auto alive = [this] (const SourceTile* p) { return std::any_of (tiles.begin(), tiles.end(), [p] (auto& t) { return t.get() == p; }); };

    if (dragTile != nullptr && ! alive (dragTile))     dragTile = nullptr;
    if (dropTarget != nullptr && ! alive (dropTarget)) dropTarget = nullptr;

    // add tiles for new relays
    for (const auto& a : analyzers)
    {
        const bool known = std::any_of (tiles.begin(), tiles.end(), [&] (const auto& t) { return t->getAnalyzer() == a; });

        if (! known)
        {
            auto tile = std::make_unique<SourceTile> (monitor, a);
            tile->onToggleFocus = [this] (SourceTile& t) { toggleFocus (t); };
            tile->onToggleLink = [this] { setLinked (! monitor.getSettings().linkViews); };
            tile->onHeaderDrag = [this] (SourceTile& t, juce::Point<int> pos, int phase) { handleHeaderDrag (t, pos, phase); };
            tile->onEditVirtual = [this] (const juce::String& id) { openVirtualPanel (id, {}); };
            tile->onDeleteVirtual = [this] (const juce::String& id) { deleteVirtual (id); };
            tile->onNewVirtual = [this] (const juce::String& id) { openVirtualPanel ({}, id); };
            tile->findAnalyzer = [this] (const juce::String& id) -> std::shared_ptr<SourceAnalyzer>
            {
                for (auto& t : tiles)
                    if (t->getSnapshot().instanceId == id)
                        return t->getAnalyzer();

                return nullptr;
            };
            tile->listSources = [this]
            {
                std::vector<std::pair<juce::String, juce::String>> list;

                for (auto& t : tiles)
                    list.push_back ({ t->getSnapshot().instanceId, t->getDisplayName() });

                return list;
            };
            tile->onTimeViewChanged = [this]
            {
                if (monitor.getSettings().linkViews)
                    for (auto& t : tiles)
                        if (t->isVisible())
                            t->repaint();

                updateLiveButton();
            };

            if (! monitor.getSettings().linkViews)
                tile->getLocalTimeView() = monitor.getSettings().sharedView;

            addChildComponent (*tile);
            tiles.push_back (std::move (tile));
            changed = true;
        }
    }

    const auto* focusedBefore = getFocusedTile();

    for (auto& t : tiles)
        t->refresh (t->isVisible());

    // stable, label-based ordering (labels can change at any time)
    std::vector<SourceTile*> before;

    for (auto& t : tiles)
        before.push_back (t.get());

    // group, then custom order (drag & drop), then label
    std::stable_sort (tiles.begin(), tiles.end(), [this] (const auto& a, const auto& b)
    {
        const auto& sa = a->getSnapshot();
        const auto& sb = b->getSnapshot();

        if (const int ga = groupRank (sa.instanceId), gb = groupRank (sb.instanceId); ga != gb)
            return ga < gb;

        if (const int oa = orderRank (sa.instanceId), ob = orderRank (sb.instanceId); oa != ob)
            return oa < ob;

        const int c = sa.label.compareNatural (sb.label);
        return c != 0 ? c < 0 : sa.slotIndex < sb.slotIndex;
    });

    for (size_t i = 0; i < tiles.size(); ++i)
        changed = changed || before[i] != tiles[i].get();

    // disambiguate duplicate labels: "Vocals #1", "Vocals #2", ...
    std::map<juce::String, int> totals, seen;

    for (auto& t : tiles)
        ++totals[t->getSnapshot().label];

    for (auto& t : tiles)
    {
        const auto& label = t->getSnapshot().label;
        const int index = ++seen[label];
        t->setDisplayName (totals[label] > 1 ? label + " #" + juce::String (index) : label);
    }

    // visibility changes (sidebar) also need a new layout
    for (auto& t : tiles)
        if (! isShown (*t) && t->isVisible())
            layoutDirty = true;

    if (changed || layoutDirty || focusedBefore != getFocusedTile())
        layoutTiles();

    if (changed)
        repaint (topBar);

    updateSidebar();
}

void MonitorEditor::updateSidebar()
{
    if (! sidebar.isVisible())
        return;

    std::vector<SourceSidebar::Row> rows;
    rows.reserve (tiles.size() + monitor.getSettings().groups.size() + 1);

    const auto& settings = monitor.getSettings();
    const bool haveGroups = ! settings.groups.empty();
    int currentGroup = -1;
    size_t headerIndex = 0;

    for (auto& t : tiles)
    {
        const auto& s = t->getSnapshot();
        const int rank = groupRank (s.instanceId);

        if (haveGroups && rank != currentGroup)
        {
            currentGroup = rank;
            SourceSidebar::Row header;
            header.isGroupHeader = true;

            if (rank < (int) settings.groups.size())
            {
                header.groupId = settings.groups[(size_t) rank].id;
                header.name = settings.groups[(size_t) rank].name;
                header.collapsed = settings.groups[(size_t) rank].collapsed;
            }
            else
            {
                header.name = "Ungrouped";
            }

            headerIndex = rows.size();
            rows.push_back (header);
        }

        if (haveGroups)
        {
            auto& header = rows[headerIndex];
            ++header.memberCount;
            header.shownCount += isShown (*t) ? 1 : 0;

            if (header.collapsed)
                continue;
        }

        SourceSidebar::Row row;
        row.id = s.instanceId;
        row.name = t->getDisplayName();
        row.colour = s.colour;
        row.shown = isShown (*t);
        row.isVirtual = s.isVirtual;
        row.alive = s.alive;
        row.receiving = s.receiving;
        row.peakDb = juce::jmax (s.peakDb[0], s.numChannels > 1 ? s.peakDb[1] : -100.0f);
        row.shortTerm = s.shortTerm;
        rows.push_back (std::move (row));
    }

    sidebar.setRows (std::move (rows));
}

void MonitorEditor::toggleFocus (SourceTile& tile)
{
    auto& id = monitor.getSettings().focusedInstanceId;
    id = (getFocusedTile() == &tile) ? juce::String() : tile.getSnapshot().instanceId;
    layoutTiles();
}

void MonitorEditor::layoutTiles()
{
    layoutDirty = false;

    auto* focusedTile = getFocusedTile();
    std::vector<SourceTile*> shown;

    for (auto& t : tiles)
    {
        t->setFocused (t.get() == focusedTile);

        if (isShown (*t) && (focusedTile == nullptr || t.get() == focusedTile))
            shown.push_back (t.get());
        else
            t->setVisible (false);
    }

    const int n = (int) shown.size();

    if (n == 0)
    {
        repaint();
        return;
    }

    // pick the column count that gives the largest tiles close to 16:10
    constexpr int gap = 6;
    constexpr float aspect = 1.6f;
    int bestCols = 1;
    float bestScore = 0.0f;

    for (int cols = 1; cols <= n; ++cols)
    {
        const int rows = (n + cols - 1) / cols;
        const float w = (float) (tileArea.getWidth() - gap * (cols - 1)) / (float) cols;
        const float h = (float) (tileArea.getHeight() - gap * (rows - 1)) / (float) rows;
        const float score = juce::jmin (w / aspect, h);

        if (score > bestScore)
        {
            bestScore = score;
            bestCols = cols;
        }
    }

    const int cols = bestCols;
    const int rows = (n + cols - 1) / cols;
    const float w = (float) (tileArea.getWidth() - gap * (cols - 1)) / (float) cols;
    const float h = (float) (tileArea.getHeight() - gap * (rows - 1)) / (float) rows;

    for (int i = 0; i < n; ++i)
    {
        const int c = i % cols, r = i / cols;
        const int x0 = tileArea.getX() + juce::roundToInt ((float) c * (w + gap));
        const int y0 = tileArea.getY() + juce::roundToInt ((float) r * (h + gap));
        const int x1 = tileArea.getX() + juce::roundToInt ((float) c * (w + gap) + w);
        const int y1 = tileArea.getY() + juce::roundToInt ((float) r * (h + gap) + h);

        shown[(size_t) i]->setBounds (juce::Rectangle<int>::leftTopRightBottom (x0, y0, x1, y1));
        shown[(size_t) i]->setVisible (true);
    }

    repaint();
}

//==============================================================================
void MonitorEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);

    g.setColour (theme::panel);
    g.fillRect (topBar);
    g.fillRect (timeBar);
    g.setColour (theme::grid);
    g.fillRect (topBar.withTop (topBar.getBottom() - 1));
    g.fillRect (timeBar.withTop (timeBar.getBottom() - 1));

    {
        auto bar = topBar.reduced (12, 0);
        bar.removeFromLeft (84);
        g.setColour (theme::text);
        g.setFont (theme::font (15.0f, true));
        g.drawText ("AM MONITOR", bar.removeFromLeft (120), juce::Justification::centredLeft, false);

        const int n = (int) tiles.size();

        if (renderBannerShown)
        {
            g.setColour (theme::warn);
            g.setFont (theme::font (12.0f, true));
            g.drawText ("OFFLINE RENDER", bar, juce::Justification::centredRight, false);
        }
        else
        {
            g.setColour (theme::textDim);
            g.setFont (theme::font (12.0f));
            g.drawText (juce::String (n) + (n == 1 ? " source" : " sources"), bar, juce::Justification::centredRight, false);
        }
    }

    {
        g.setColour (theme::gridStrong);
        g.fillRect (syncToggle.getRight() + 10, timeBar.getY() + 7, 1, timeBar.getHeight() - 14);

        g.setColour (theme::textDim);
        g.setFont (theme::font (10.5f, true));
        g.drawText ("SPECTRUM", juce::Rectangle<int> (syncToggle.getRight() + 20, timeBar.getY(), 70, timeBar.getHeight()),
                    juce::Justification::centredLeft, false);


    }

    const bool anyShown = std::any_of (tiles.begin(), tiles.end(), [this] (auto& t) { return isShown (*t); });

    if (anyShown)
        return;

    auto msg = tileArea.withSizeKeepingCentre (juce::jmin (560, tileArea.getWidth()), 80);

    if (! monitor.getEngine().isBusAvailable())
    {
        g.setColour (theme::bad);
        g.setFont (theme::font (16.0f, true));
        g.drawText ("Shared bus unavailable", msg.removeFromTop (28), juce::Justification::centred, false);
        g.setColour (theme::textDim);
        g.setFont (theme::font (13.0f));
        g.drawFittedText (monitor.getEngine().getBusError(), msg, juce::Justification::centredTop, 3);
        return;
    }

    const bool none = tiles.empty();
    g.setColour (theme::text);
    g.setFont (theme::font (16.0f, true));
    g.drawText (none ? "No AM Relay instances found" : "All sources are hidden",
                msg.removeFromTop (28), juce::Justification::centred, false);
    g.setColour (theme::textDim);
    g.setFont (theme::font (13.0f));
    g.drawFittedText (none ? "Insert AM Relay on any track, at any point of an FX chain.\n"
                             "Each instance appears here automatically with its label."
                           : "Enable them in the Sources list on the left.",
                      msg, juce::Justification::centredTop, 3);
}

void MonitorEditor::resized()
{
    auto& s = monitor.getSettings();
    s.editorWidth = getWidth();
    s.editorHeight = getHeight();

    auto bounds = getLocalBounds();
    topBar = bounds.removeFromTop (kTopBarHeight);
    timeBar = bounds.removeFromTop (kTimeBarHeight);

    sidebar.setVisible (s.sidebarVisible);

    if (s.sidebarVisible)
        sidebar.setBounds (bounds.removeFromLeft (kSidebarWidth));

    tileArea = bounds.reduced (8);

    // top bar
    auto bar = topBar.reduced (12, 8);
    sidebarButton.setBounds (bar.removeFromLeft (76));
    bar.removeFromLeft (8);
    bar.removeFromLeft (120);   // title
    bar.removeFromRight (80);   // source count

    const int viewWidth = juce::jlimit (60, 92, (bar.getWidth() - 400) / viewButtons.size());

    for (auto* b : viewButtons)
        b->setBounds (bar.removeFromLeft (viewWidth));

    bar.removeFromLeft (12);

    targetBox.setBounds (bar.removeFromLeft (juce::jlimit (120, 176, bar.getWidth() - 260)));
    bar.removeFromLeft (10);
    resetButton.setBounds (bar.removeFromLeft (56));
    bar.removeFromLeft (6);
    moreButton.setBounds (bar.removeFromLeft (56));
    bar.removeFromLeft (8);
    resetOnPlayToggle.setBounds (bar.removeFromLeft (juce::jmin (120, bar.getWidth())));

    // time bar
    auto tb = timeBar.reduced (12, 5);
    liveButton.setBounds (tb.removeFromLeft (76));
    tb.removeFromLeft (12);
    linkToggle.setBounds (tb.removeFromLeft (104));
    tb.removeFromLeft (4);
    resetZoomButton.setBounds (tb.removeFromLeft (92));
    tb.removeFromLeft (8);
    syncToggle.setBounds (tb.removeFromLeft (142));

    tb.removeFromLeft (86);   // separator + "SPECTRUM" caption
    averageBox.setBounds (tb.removeFromLeft (150));
    tb.removeFromLeft (6);
    holdAverageButton.setBounds (tb.removeFromLeft (72));
    tb.removeFromLeft (4);
    resetAverageButton.setBounds (tb.removeFromLeft (76));
    tb.removeFromLeft (10);
    smoothingBox.setBounds (tb.removeFromLeft (124));
    tb.removeFromLeft (6);
    tiltBox.setBounds (tb.removeFromLeft (118));
    tb.removeFromLeft (16);
    meterBox.setBounds (tb.removeFromLeft (juce::jlimit (0, 176, tb.getWidth())));

    if (virtualPanel != nullptr)
        virtualPanel->setBounds (getLocalBounds());

    if (helpOverlay != nullptr)
        helpOverlay->setBounds (getLocalBounds());

    layoutTiles();
    repaint();
}

//==============================================================================
void MonitorEditor::showHelp()
{
    helpOverlay = std::make_unique<HelpOverlay>();
    helpOverlay->onClose = [safe = juce::Component::SafePointer<MonitorEditor> (this)]
    {
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr) { safe->helpOverlay.reset(); safe->grabKeyboardFocus(); } });
    };
    addAndMakeVisible (*helpOverlay);
    helpOverlay->setBounds (getLocalBounds());
    helpOverlay->grabKeyboardFocus();
}

bool MonitorEditor::keyPressed (const juce::KeyPress& key)
{
    auto& s = monitor.getSettings();
    // text character when the host provides it, otherwise the key code (synthesised events, some hosts)
    const auto raw = key.getTextCharacter() != 0 ? key.getTextCharacter() : (juce::juce_wchar) key.getKeyCode();
    const auto c = juce::CharacterFunctions::toLowerCase (raw);
    const auto click = [] (juce::Button& b) { if (b.isEnabled()) b.triggerClick(); };

    if (c >= '1' && c <= '0' + (int) std::size (viewDisplayOrder))
    {
        if (auto* b = viewButtons[(int) (c - '1')])
            b->triggerClick();

        return true;
    }

    if (key == juce::KeyPress::escapeKey)
    {
        if (virtualPanel != nullptr) { closeVirtualPanel(); return true; }

        s.focusedInstanceId = {};
        layoutDirty = true;
        return true;
    }

    if (key.getKeyCode() == juce::KeyPress::F1Key || raw == '?')
    {
        showHelp();
        return true;
    }

    if (key.getModifiers().isShiftDown() && c == 'r')
    {
        monitor.getEngine().requestResetAll();
        return true;
    }

    if (key.getModifiers().isCommandDown() || key.getModifiers().isCtrlDown() || key.getModifiers().isAltDown())
        return false;   // leave host shortcuts alone

    switch (c)
    {
        case 'h': click (liveButton);         return true;
        case 'l': click (linkToggle);         return true;
        case 'z': click (resetZoomButton);    return true;
        case 'p': click (syncToggle);         return true;
        case 'a': click (holdAverageButton);  return true;
        case 's': click (sidebarButton);      return true;
        case 'f':
        {
            const auto mouse = getMouseXYRelative();

            for (auto& t : tiles)
            {
                if (t->isVisible() && t->getBounds().contains (mouse))
                {
                    toggleFocus (*t);
                    return true;
                }
            }

            return true;
        }
        default: break;
    }

    return false;
}

//==============================================================================
int MonitorEditor::groupRank (const juce::String& sourceId) const
{
    const auto& s = monitor.getSettings();
    const auto it = s.sourceGroups.find (sourceId);

    if (it != s.sourceGroups.end())
        for (size_t i = 0; i < s.groups.size(); ++i)
            if (s.groups[i].id == it->second)
                return (int) i;

    return (int) s.groups.size();   // ungrouped sources come last
}

int MonitorEditor::orderRank (const juce::String& sourceId) const
{
    const auto& order = monitor.getSettings().sourceOrder;
    const auto it = std::find (order.begin(), order.end(), sourceId);
    return it != order.end() ? (int) std::distance (order.begin(), it) : std::numeric_limits<int>::max();
}

void MonitorEditor::moveToGroup (const juce::String& sourceId, const juce::String& groupId)
{
    auto& s = monitor.getSettings();

    if (groupId.isEmpty()) s.sourceGroups.erase (sourceId);
    else                   s.sourceGroups[sourceId] = groupId;

    layoutDirty = true;
}

void MonitorEditor::askForName (const juce::String& title, const juce::String& initial, std::function<void (const juce::String&)> onOk)
{
    auto* window = new juce::AlertWindow (title, {}, juce::MessageBoxIconType::NoIcon);
    window->addTextEditor ("name", initial, "Name");
    window->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    window->enterModalState (true, juce::ModalCallbackFunction::create ([window, onOk] (int result)
    {
        const auto name = window->getTextEditorContents ("name").trim();

        if (result == 1 && name.isNotEmpty() && onOk != nullptr)
            onOk (name);
    }), true);
}

void MonitorEditor::showGroupMenu (const juce::String& groupId)
{
    juce::PopupMenu menu;

    menu.addItem ("Rename...", [this, groupId]
    {
        juce::String current;

        for (const auto& gr : monitor.getSettings().groups)
            if (gr.id == groupId)
                current = gr.name;

        askForName ("Rename group", current, [this, groupId] (const juce::String& name)
        {
            for (auto& gr : monitor.getSettings().groups)
                if (gr.id == groupId)
                    gr.name = name;
        });
    });

    menu.addItem ("Show only this group", [this, groupId]
    {
        auto& s = monitor.getSettings();

        for (auto& t : tiles)
        {
            const auto& id = t->getSnapshot().instanceId;
            const auto it = s.sourceGroups.find (id);

            if (it != s.sourceGroups.end() && it->second == groupId) s.hiddenSources.erase (id);
            else                                                     s.hiddenSources.insert (id);
        }

        layoutDirty = true;
    });

    menu.addSeparator();
    menu.addItem ("Delete group (keeps the sources)", [this, groupId]
    {
        auto& s = monitor.getSettings();
        s.groups.erase (std::remove_if (s.groups.begin(), s.groups.end(), [&] (const auto& gr) { return gr.id == groupId; }), s.groups.end());

        for (auto it = s.sourceGroups.begin(); it != s.sourceGroups.end();)
            it = it->second == groupId ? s.sourceGroups.erase (it) : std::next (it);

        layoutDirty = true;
    });

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

void MonitorEditor::handleHeaderDrag (SourceTile& tile, juce::Point<int> pos, int phase)
{
    if (phase == 0)
        dragTile = &tile;

    if (dragTile == nullptr)
        return;

    // the shown tile under the mouse becomes the drop target
    SourceTile* target = nullptr;

    for (auto& t : tiles)
        if (t.get() != dragTile && t->isVisible() && t->getBounds().contains (pos))
            target = t.get();

    dropTarget = target;
    dropAfter = target != nullptr && pos.x > target->getBounds().getCentreX();

    if (phase == 2)
    {
        if (dropTarget != nullptr)
        {
            auto& s = monitor.getSettings();
            const auto draggedId = dragTile->getSnapshot().instanceId;
            const auto targetId = dropTarget->getSnapshot().instanceId;

            std::vector<juce::String> order;

            for (auto& t : tiles)
                if (t.get() != dragTile)
                    order.push_back (t->getSnapshot().instanceId);

            auto it = std::find (order.begin(), order.end(), targetId);
            order.insert (dropAfter ? std::next (it) : it, draggedId);
            s.sourceOrder = order;

            // dropping next to a source of another group moves it into that group
            const auto targetGroup = s.sourceGroups.count (targetId) > 0 ? s.sourceGroups[targetId] : juce::String();
            moveToGroup (draggedId, targetGroup);
        }

        dragTile = dropTarget = nullptr;
        layoutDirty = true;
    }

    repaint();
}

void MonitorEditor::paintOverChildren (juce::Graphics& g)
{
    if (dragTile == nullptr)
        return;

    g.setColour (theme::accent.withAlpha (0.25f));
    g.fillRect (dragTile->getBounds());

    if (dropTarget != nullptr)
    {
        const auto b = dropTarget->getBounds();
        const int x = dropAfter ? b.getRight() + 1 : b.getX() - 4;
        g.setColour (theme::accent);
        g.fillRoundedRectangle (juce::Rectangle<float> ((float) x, (float) b.getY(), 3.0f, (float) b.getHeight()), 1.5f);
    }
}

//==============================================================================
std::vector<ReportSource> MonitorEditor::reportSources() const
{
    std::vector<ReportSource> list;

    for (auto& t : tiles)
        list.push_back ({ t->getDisplayName(), t->getAnalyzer() });

    return list;
}

void MonitorEditor::saveTextFile (const juce::String& title, const juce::String& defaultName, std::function<juce::String()> makeText)
{
    const auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (defaultName);
    fileChooser = std::make_unique<juce::FileChooser> (title, start, "*.csv");

    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                | juce::FileBrowserComponent::warnAboutOverwriting,
                              [makeText] (const juce::FileChooser& chooser)
    {
        auto file = chooser.getResult();

        if (file == juce::File())
            return;

        if (! file.hasFileExtension ("csv"))
            file = file.withFileExtension ("csv");

        if (! file.replaceWithText (makeText()))
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Export failed",
                                                    "Could not write " + file.getFullPathName());
    });
}

void MonitorEditor::showMoreMenu()
{
    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M");

    juce::PopupMenu exportMenu;
    exportMenu.addItem ("Copy loudness report (paste into a spreadsheet)", [this]
    {
        juce::SystemClipboard::copyTextToClipboard (buildLoudnessReport (reportSources(), monitor.getSettings().standard(), '\t'));
    });
    exportMenu.addItem ("Save loudness report (CSV)...", [this, stamp]
    {
        saveTextFile ("Save loudness report", "Loudness report " + stamp + ".csv",
                      [this] { return buildLoudnessReport (reportSources(), monitor.getSettings().standard(), ','); });
    });
    exportMenu.addItem ("Save loudness history, 10 Hz (CSV)...", [this, stamp]
    {
        saveTextFile ("Save loudness history", "Loudness history " + stamp + ".csv",
                      [this] { return buildLoudnessHistory (reportSources(), ','); });
    });

    juce::PopupMenu layoutMenu, deleteMenu;
    auto& layouts = monitor.getSettings().layouts;

    layoutMenu.addItem ("Save current layout as...", [this]
    {
        askForName ("Save layout", "Layout " + juce::String (monitor.getSettings().layouts.size() + 1), [this] (const juce::String& name)
        {
            auto& list = monitor.getSettings().layouts;
            const auto it = std::find_if (list.begin(), list.end(), [&] (const auto& l) { return l.name == name; });

            if (it != list.end()) it->view = monitor.captureLayout();          // same name: overwrite
            else                  list.push_back ({ name, monitor.captureLayout() });
        });
    });

    if (! layouts.empty())
    {
        layoutMenu.addSeparator();

        for (size_t i = 0; i < layouts.size(); ++i)
        {
            layoutMenu.addItem (layouts[i].name, [this, i]
            {
                const auto& list = monitor.getSettings().layouts;

                if (i < list.size())
                    monitor.applyLayout (list[i].view);
            });

            deleteMenu.addItem (layouts[i].name, [this, i]
            {
                auto& list = monitor.getSettings().layouts;

                if (i < list.size())
                    list.erase (list.begin() + (std::ptrdiff_t) i);
            });
        }

        layoutMenu.addSeparator();
        layoutMenu.addSubMenu ("Delete layout", deleteMenu);
    }

    juce::PopupMenu menu;
    menu.addSubMenu ("Export", exportMenu, ! tiles.empty());
    menu.addSubMenu ("Layouts", layoutMenu);
    juce::PopupMenu rateMenu;

    for (int fps : { 15, 30, 60 })
    {
        rateMenu.addItem (juce::String (fps) + " fps" + (fps == 15 ? "  (lowest CPU)" : ""), true, monitor.getSettings().frameRate == fps, [this, fps]
        {
            monitor.getSettings().frameRate = fps;
            startTimerHz (fps);
        });
    }

    menu.addSubMenu ("Display rate", rateMenu);
    menu.addSeparator();
    menu.addItem ("Shortcuts & gestures  (?)", [this] { showHelp(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&moreButton));
}

//==============================================================================
void MonitorEditor::openVirtualPanel (const juce::String& editId, const juce::String& preselectId)
{
    auto& settings = monitor.getSettings();

    std::vector<VirtualTrackPanel::Candidate> candidates;

    for (auto& t : tiles)
        if (! t->getSnapshot().isVirtual)
            candidates.push_back ({ t->getSnapshot().instanceId, t->getDisplayName(), t->getSnapshot().colour });

    VirtualSourceDef def;
    const bool isNew = editId.isEmpty();

    if (isNew)
    {
        def.id = VirtualSourceDef::makeId();
        def.colourArgb = theme::paletteColour ((int) settings.virtualSources.size() + 5).getARGB();

        if (preselectId.isNotEmpty())
            def.members.push_back ({ preselectId, 0.0f });
    }
    else
    {
        const auto it = std::find_if (settings.virtualSources.begin(), settings.virtualSources.end(),
                                      [&] (const VirtualSourceDef& d) { return d.id == editId; });

        if (it == settings.virtualSources.end())
            return;

        def = *it;

        // keep members whose relay is currently missing selectable
        for (const auto& m : def.members)
        {
            const bool known = std::any_of (candidates.begin(), candidates.end(), [&] (const auto& c) { return c.id == m.instanceId; });

            if (! known)
                candidates.push_back ({ m.instanceId, "(offline source)", theme::textDim });
        }
    }

    virtualPanel = std::make_unique<VirtualTrackPanel> (std::move (candidates), def, isNew);

    auto safe = juce::Component::SafePointer<MonitorEditor> (this);
    virtualPanel->onSave = [safe] (const VirtualSourceDef& d)
    {
        juce::MessageManager::callAsync ([safe, d] { if (safe != nullptr) { safe->saveVirtual (d); safe->closeVirtualPanel(); } });
    };
    virtualPanel->onCancel = [safe]
    {
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->closeVirtualPanel(); });
    };
    virtualPanel->onDelete = [safe, id = def.id]
    {
        juce::MessageManager::callAsync ([safe, id] { if (safe != nullptr) { safe->deleteVirtual (id); safe->closeVirtualPanel(); } });
    };

    addAndMakeVisible (*virtualPanel);
    virtualPanel->setBounds (getLocalBounds());
    virtualPanel->grabKeyboardFocus();
}

void MonitorEditor::closeVirtualPanel()
{
    virtualPanel.reset();
}

void MonitorEditor::saveVirtual (const VirtualSourceDef& def)
{
    auto& list = monitor.getSettings().virtualSources;
    const auto it = std::find_if (list.begin(), list.end(), [&] (const VirtualSourceDef& d) { return d.id == def.id; });

    if (it != list.end())
        *it = def;
    else
        list.push_back (def);

    monitor.applyVirtualSources();
    layoutDirty = true;
}

void MonitorEditor::deleteVirtual (const juce::String& id)
{
    auto& s = monitor.getSettings();
    s.virtualSources.erase (std::remove_if (s.virtualSources.begin(), s.virtualSources.end(),
                                            [&] (const VirtualSourceDef& d) { return d.id == id; }),
                            s.virtualSources.end());
    s.hiddenSources.erase (id);
    s.viewOverrides.erase (id);

    if (s.focusedInstanceId == id)
        s.focusedInstanceId = {};

    monitor.applyVirtualSources();
    layoutDirty = true;
}

void MonitorEditor::showSourceMenu (const juce::String& id, bool isVirtual)
{
    juce::PopupMenu menu;

    if (isVirtual)
    {
        menu.addItem (1, "Edit virtual track...");
        menu.addItem (2, "Delete virtual track");
    }
    else
    {
        menu.addItem (3, "New virtual track with this source...");
    }

    // groups
    {
        auto& s = monitor.getSettings();
        const auto current = s.sourceGroups.count (id) > 0 ? s.sourceGroups[id] : juce::String();
        juce::PopupMenu groupMenu;

        for (const auto& gr : s.groups)
        {
            const auto groupId = gr.id;
            groupMenu.addItem (gr.name, true, gr.id == current, [this, id, groupId] { moveToGroup (id, groupId); });
        }

        if (! s.groups.empty())
            groupMenu.addSeparator();

        groupMenu.addItem ("New group...", [this, id]
        {
            askForName ("New group", "Group", [this, id] (const juce::String& name)
            {
                auto& st = monitor.getSettings();
                st.groups.push_back ({ juce::Uuid().toDashedString(), name, false });
                moveToGroup (id, st.groups.back().id);
            });
        });
        groupMenu.addItem ("Remove from group", current.isNotEmpty(), false, [this, id] { moveToGroup (id, {}); });

        menu.addSeparator();
        menu.addSubMenu ("Move to group", groupMenu);
    }

    menu.addSeparator();
    menu.addItem (4, "Show only this source");

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                        [safe = juce::Component::SafePointer<MonitorEditor> (this), id] (int result)
    {
        if (safe == nullptr)
            return;

        if (result == 1)      safe->openVirtualPanel (id, {});
        else if (result == 2) safe->deleteVirtual (id);
        else if (result == 3) safe->openVirtualPanel ({}, id);
        else if (result == 4 && safe->sidebar.onSolo != nullptr) safe->sidebar.onSolo (id);
    });
}
