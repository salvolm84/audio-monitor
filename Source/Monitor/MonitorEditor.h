#pragma once

#include "SourceTile.h"
#include "SourceSidebar.h"
#include "VirtualTrackPanel.h"
#include "LoudnessReport.h"
#include "HelpOverlay.h"
#include "Shared/Theme.h"

class MonitorEditor final : public juce::AudioProcessorEditor,
                            private juce::Timer
{
public:
    explicit MonitorEditor (MonitorProcessor&);
    ~MonitorEditor() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void showHelp();
    void resized() override;

    /** Called when the processor's state was restored. */
    void settingsChanged();

    /** Opens the virtual-track panel: editId empty = new track (optionally preselecting a source). */
    void openVirtualPanel (const juce::String& editId, const juce::String& preselectId);

private:
    void timerCallback() override;
    void syncTiles();
    void updateSidebar();
    void layoutTiles();
    void updateControlsFromSettings();
    void updateLiveButton();
    void toggleFocus (am::SourceTile&);
    void setLinked (bool shouldLink);
    void setSourceShown (const juce::String& id, bool shown);
    bool isShown (const am::SourceTile&) const;
    am::SourceTile* getFocusedTile() const;

    // virtual tracks
    void closeVirtualPanel();
    void saveVirtual (const am::VirtualSourceDef&);
    void deleteVirtual (const juce::String& id);
    void showSourceMenu (const juce::String& id, bool isVirtual);

    // layout: order, groups, saved layouts
    int groupRank (const juce::String& sourceId) const;
    int orderRank (const juce::String& sourceId) const;
    void handleHeaderDrag (am::SourceTile&, juce::Point<int>, int phase);
    void moveToGroup (const juce::String& sourceId, const juce::String& groupId);
    void showGroupMenu (const juce::String& groupId);
    void askForName (const juce::String& title, const juce::String& initial, std::function<void (const juce::String&)> onOk);

    // export / menu
    void showMoreMenu();
    std::vector<am::ReportSource> reportSources() const;
    void saveTextFile (const juce::String& title, const juce::String& defaultName, std::function<juce::String()> makeText);

    MonitorProcessor& monitor;
    am::theme::LookAndFeel lnf;

    // top bar
    juce::TextButton sidebarButton { "Sources" };
    juce::OwnedArray<juce::TextButton> viewButtons;
    juce::ComboBox tiltBox, targetBox, meterBox;
    juce::TextButton moreButton { "More" };
    std::unique_ptr<juce::FileChooser> fileChooser;
    juce::TextButton resetButton { "Reset" };
    juce::ToggleButton resetOnPlayToggle { "Reset on play" };

    // time bar
    juce::TextButton liveButton { "Live" };
    juce::ToggleButton linkToggle { "Link views" };
    juce::ToggleButton syncToggle { "Sync to playback" };
    juce::TextButton resetZoomButton { "Reset zoom" };

    // spectrum group (second bar)
    juce::ComboBox averageBox, smoothingBox;
    juce::TextButton holdAverageButton { "Hold avg" }, resetAverageButton { "Reset avg" };

    am::SourceSidebar sidebar;
    std::unique_ptr<am::VirtualTrackPanel> virtualPanel;
    std::unique_ptr<am::HelpOverlay> helpOverlay;

    std::vector<std::unique_ptr<am::SourceTile>> tiles;   // display order
    juce::Rectangle<int> topBar, timeBar, tileArea;
    bool layoutDirty = true;
    bool renderBannerShown = false;

    am::SourceTile* dragTile = nullptr;
    am::SourceTile* dropTarget = nullptr;
    bool dropAfter = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MonitorEditor)
};
