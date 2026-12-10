#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Shared/SharedBus.h"
#include "Shared/ReaperHost.h"

/** AM Relay: a transparent insert that publishes the audio passing through it
    to the shared bus, so AM Monitor can analyse it. It never modifies audio.
*/
class RelayProcessor final : public juce::AudioProcessor,
                             private juce::Timer
{
public:
    RelayProcessor();
    ~RelayProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                      { return true; }

    const juce::String getName() const override          { return JucePlugin_Name; }
    bool acceptsMidi() const override                    { return false; }
    bool producesMidi() const override                   { return false; }
    bool isMidiEffect() const override                   { return false; }
    double getTailLengthSeconds() const override         { return 0.0; }

    int getNumPrograms() override                        { return 1; }
    int getCurrentProgram() override                     { return 0; }
    void setCurrentProgram (int) override                {}
    const juce::String getProgramName (int) override     { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    void updateTrackProperties (const TrackProperties&) override;

    juce::VST3ClientExtensions* getVST3ClientExtensions() override   { return &reaper; }

    //==============================================================================
    // Editor API (message thread)
    juce::String getCustomLabel() const;
    void setCustomLabel (const juce::String&);
    juce::String getTrackName() const;
    juce::String getEffectiveLabel() const;
    juce::Colour getEffectiveColour() const;
    juce::String getInstanceId() const;
    juce::String getLocation() const;   // "Track 3 · FX 2" inside REAPER, empty elsewhere
    bool isRendering() const noexcept   { return rendering.load(); }

    bool isConnected() const noexcept              { return writer.isConnected(); }
    bool isBusAvailable() const noexcept           { return writer.isBusAvailable(); }
    juce::String getBusError() const               { return writer.getBusError(); }
    int getSlotIndex() const noexcept              { return writer.getSlotIndex(); }
    int getPublishedChannels() const noexcept      { return publishedChannels.load(); }

    /** Peak since last call (linear), for the editor's activity meter. */
    float takePeak() noexcept                      { return peak.exchange (0.0f); }

private:
    void timerCallback() override;
    am::SlotMeta buildMeta() const;
    void syncBus();
    void refreshHostLocation();
    int findOwnFxIndex();

    am::BusWriter writer;
    am::ReaperHost reaper;

    // Hidden, non-automatable parameter holding a random value: lets the relay find
    // its own slot in REAPER's FX chain (TrackFX_GetParamNormalized).
    juce::AudioParameterFloat* instanceTag = nullptr;

    juce::String location, trackGuid;
    int fxIndex = -1;
    juce::uint64 projectKey = 0;
    int locationCountdown = 0;
    std::atomic<bool> rendering { false };

    mutable juce::CriticalSection metaLock;
    juce::String instanceId, customLabel, trackName;
    juce::uint32 trackColour = 0;
    std::atomic<bool> metaDirty { true };

    std::atomic<float> peak { 0.0f };
    std::atomic<int> publishedChannels { 2 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RelayProcessor)
};
