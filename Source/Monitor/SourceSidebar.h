#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace am
{
    /** Left-hand list of every relay with a show/hide checkbox, live activity and
        short-term loudness. Click toggles a source, Alt/Option-click solos it. */
    class SourceSidebar final : public juce::Component
    {
    public:
        struct Row
        {
            juce::String id, name;
            juce::Colour colour;
            bool shown = true, alive = true, receiving = true, isVirtual = false;
            float peakDb = -100.0f, shortTerm = -100.0f;

            // group header rows
            bool isGroupHeader = false, collapsed = false;
            juce::String groupId;                 // empty = "Ungrouped"
            int memberCount = 0, shownCount = 0;
        };

        SourceSidebar();

        /** Called every UI frame with the current sources in display order. */
        void setRows (std::vector<Row> rows);

        std::function<void (const juce::String& id, bool shown)> onToggle;
        std::function<void (const juce::String& id)> onSolo;
        std::function<void (bool shown)> onSetAll;
        std::function<void()> onNewVirtual;
        std::function<void (bool)> onShowOtherProjects;
        void setShowOtherProjects (bool shown)   { otherProjectsToggle.setToggleState (shown, juce::dontSendNotification); }
        std::function<void (const juce::String& id, bool isVirtual)> onRowMenu;
        std::function<void (const juce::String& groupId)> onGroupVisibility, onGroupCollapse, onGroupMenu;

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        class List final : public juce::Component
        {
        public:
            explicit List (SourceSidebar& o) : owner (o) {}
            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent&) override;
            void mouseMove (const juce::MouseEvent&) override;
            void mouseExit (const juce::MouseEvent&) override;

            static constexpr int rowHeight = 34;
            int hoverRow = -1;

        private:
            SourceSidebar& owner;
        };

        std::vector<Row> rows;
        List list { *this };
        juce::Viewport viewport;
        juce::TextButton allButton { "All" }, noneButton { "None" };
        juce::TextButton newVirtualButton { "+ Virtual track" };
        juce::ToggleButton otherProjectsToggle { "Show other projects" };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SourceSidebar)
    };
}
