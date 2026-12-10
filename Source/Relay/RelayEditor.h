#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Shared/Theme.h"

class RelayProcessor;

class RelayEditor final : public juce::AudioProcessorEditor,
                          private juce::Timer
{
public:
    explicit RelayEditor (RelayProcessor&);
    ~RelayEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    RelayProcessor& relay;
    am::theme::LookAndFeel lnf;

    juce::Label labelCaption;
    juce::TextEditor labelEditor;

    float meterDb = -100.0f;
    juce::Rectangle<int> meterArea, statusArea, chipArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RelayEditor)
};
