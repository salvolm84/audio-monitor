#pragma once

#include <map>
#include <set>
#include <juce_audio_processors/juce_audio_processors.h>
#include "AnalysisEngine.h"
#include "TimeView.h"
#include "Shared/ReaperHost.h"

namespace am
{
    enum class ViewMode : int { meters = 0, waveform, spectrum, loudness, scope, numModes };

    inline juce::String viewModeName (ViewMode m)
    {
        switch (m)
        {
            case ViewMode::meters:   return "Meters";
            case ViewMode::waveform: return "Waveform";
            case ViewMode::spectrum: return "Spectrum";
            case ViewMode::loudness: return "Loudness";
            case ViewMode::scope:    return "Vectorscope";
            case ViewMode::numModes: break;
        }

        return {};
    }

    /** UI settings persisted with the project (message thread only, except resetOnPlay). */
    struct MonitorSettings
    {
        ViewMode viewMode = ViewMode::meters;
        float spectrumTilt = 0.0f;        // dB / octave around 1 kHz
        double spectrumAverageSeconds = 0.0;   // 0 = off, < 0 = cumulative since reset
        bool spectrumAverageFrozen = false;    // not persisted
        float spectrumSmoothing = 0.0f;        // fractional-octave smoothing width (0 = off)
        float loudnessTarget = -14.0f;    // LUFS
        int editorWidth = 1320, editorHeight = 800;
        juce::String focusedInstanceId;
        std::map<juce::String, int> viewOverrides;   // instanceId -> ViewMode

        TimeView sharedView;              // used by every tile while linkViews is on
        bool linkViews = true;

        std::set<juce::String> hiddenSources;        // instanceIds not shown in the grid
        bool sidebarVisible = true;

        std::vector<VirtualSourceDef> virtualSources; // sums of relays, analysed like relays

        bool syncToPlayback = true;       // REAPER: show what is being heard, not what is rendered ahead
        bool showAllProjects = false;     // also show relays of other projects / REAPER instances
    };
}

/** AM Monitor: the global dashboard. Audio passes through untouched; all the
    analysis happens on AnalysisEngine's thread, fed by the AM Relay instances. */
class MonitorProcessor final : public juce::AudioProcessor,
                               private juce::Timer
{
public:
    MonitorProcessor();
    ~MonitorProcessor() override = default;

    void prepareToPlay (double, int) override {}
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

    juce::VST3ClientExtensions* getVST3ClientExtensions() override   { return &reaper; }

    //==============================================================================
    // REAPER integration (message thread). All of these do nothing outside REAPER.
    bool isInReaper() const noexcept                     { return reaper.isAvailable(); }
    am::ReaperHost::PlayState getAudiblePosition() const { return reaper.getAudiblePosition(); }
    bool selectTrack (const juce::String& trackGuid);
    bool showRelayFx (const juce::String& trackGuid, int fxIndex);
    bool showTrackFxChain (const juce::String& trackGuid);

    /** Applies the project scope (own project + "show all") to the engine. */
    void applyProjectScope();
    //==============================================================================
    am::AnalysisEngine& getEngine() noexcept             { return engine; }
    am::MonitorSettings& getSettings() noexcept          { return settings; }

    /** Pushes the average-spectrum settings to the analysis engine. */
    void applySpectrumAverage() noexcept
    {
        engine.setSpectrumAverage (settings.spectrumAverageSeconds, settings.spectrumAverageFrozen);
    }

    /** Pushes the virtual track definitions to the analysis engine. */
    void applyVirtualSources()                           { engine.setVirtualSources (settings.virtualSources); }

    bool getResetOnPlay() const noexcept                 { return resetOnPlay.load(); }
    void setResetOnPlay (bool shouldReset) noexcept      { resetOnPlay = shouldReset; }

private:
    void timerCallback() override   { applyProjectScope(); }

    am::ReaperHost reaper;
    am::AnalysisEngine engine;
    am::MonitorSettings settings;
    std::atomic<bool> resetOnPlay { false };
    bool wasPlaying = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MonitorProcessor)
};
