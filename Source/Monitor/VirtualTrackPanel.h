#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "VirtualSource.h"

namespace am
{
    /** Overlay inside the monitor editor to create or edit a virtual track:
        name, colour, member sources (two or more) and a gain per member. */
    class VirtualTrackPanel final : public juce::Component
    {
    public:
        struct Candidate
        {
            juce::String id, name;
            juce::Colour colour;
        };

        VirtualTrackPanel (std::vector<Candidate> candidates, const VirtualSourceDef& initial, bool isNew);

        std::function<void (const VirtualSourceDef&)> onSave;
        std::function<void()> onCancel, onDelete;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;

    private:
        class Row final : public juce::Component
        {
        public:
            Row (const Candidate&, bool selected, float gainDb);
            void paint (juce::Graphics&) override;
            void resized() override;

            Candidate candidate;
            juce::ToggleButton toggle;
            juce::Slider gain;
        };

        void updateAutoName();
        void save();
        juce::Rectangle<int> swatchBounds (int index) const;

        VirtualSourceDef def;
        bool isNew;
        bool nameEdited = false;

        juce::Rectangle<int> card, swatchRow;
        juce::Label nameCaption, sourcesCaption;
        juce::TextEditor nameEditor;
        juce::Component rowsHolder;
        juce::Viewport viewport;
        juce::OwnedArray<Row> rows;
        juce::TextButton saveButton, cancelButton { "Cancel" }, deleteButton { "Delete" };
        juce::String error;

        static constexpr int kNumSwatches = 8;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VirtualTrackPanel)
    };
}
