#pragma once

#include <map>
#include <set>
#include <juce_audio_processors/juce_audio_processors.h>
#include "AnalysisEngine.h"
#include "TimeView.h"
#include "Shared/ReaperHost.h"

namespace am
{
    // Values are saved with projects: only ever append new modes.
    enum class ViewMode : int { meters = 0, waveform, spectrum, loudness, scope, spectrogram, phase, numModes };

    /** Order of the view buttons / menus. */
    inline constexpr ViewMode viewDisplayOrder[] = { ViewMode::meters, ViewMode::waveform, ViewMode::spectrum,
                                                     ViewMode::spectrogram, ViewMode::loudness, ViewMode::scope,
                                                     ViewMode::phase };

    inline juce::String viewModeName (ViewMode m)
    {
        switch (m)
        {
            case ViewMode::meters:      return "Meters";
            case ViewMode::waveform:    return "Waveform";
            case ViewMode::spectrum:    return "Spectrum";
            case ViewMode::loudness:    return "Loudness";
            case ViewMode::scope:       return "Vectorscope";
            case ViewMode::spectrogram: return "Spectrogram";
            case ViewMode::phase:       return "Phase";
            case ViewMode::numModes:    break;
        }

        return {};
    }

    /** Delivery loudness standards: integrated target +- tolerance, true-peak ceiling. */
    struct LoudnessStandard
    {
        const char* name;
        float target, tolerance, maxTruePeak;
    };

    inline constexpr LoudnessStandard loudnessStandards[] = {
        { "EBU R128",          -23.0f, 0.5f, -1.0f },
        { "ATSC A/85",         -24.0f, 2.0f, -2.0f },
        { "Streaming (-14)",   -14.0f, 1.0f, -1.0f },
        { "Apple / Podcast",   -16.0f, 1.0f, -1.0f },
    };

    /** Meter scales / ballistics for the Meters view. */
    enum class MeterStandard : int { digital = 0, vu, ppmEbu, ppmBbc, ppmDin, k20, k14, k12, numStandards };

    inline juce::String meterStandardName (MeterStandard m)
    {
        switch (m)
        {
            case MeterStandard::digital: return "Digital peak / RMS";
            case MeterStandard::vu:      return "VU (0 VU = -18 dBFS)";
            case MeterStandard::ppmEbu:  return "PPM EBU (Type IIb)";
            case MeterStandard::ppmBbc:  return "PPM BBC (Type IIa)";
            case MeterStandard::ppmDin:  return "PPM DIN (Type I)";
            case MeterStandard::k20:     return "K-20";
            case MeterStandard::k14:     return "K-14";
            case MeterStandard::k12:     return "K-12";
            case MeterStandard::numStandards: break;
        }

        return {};
    }

    /** A captured average spectrum used as a reference curve. */
    struct SpectrumReference
    {
        juce::String id, name;
        double binHz = 0.0;
        std::vector<float> db;
    };

    /** UI settings persisted with the project (message thread only, except resetOnPlay). */
    struct MonitorSettings
    {
        ViewMode viewMode = ViewMode::meters;
        float spectrumTilt = 0.0f;        // dB / octave around 1 kHz
        double spectrumAverageSeconds = 0.0;   // 0 = off, < 0 = cumulative since reset
        bool spectrumAverageFrozen = false;    // not persisted
        float spectrumSmoothing = 0.0f;        // fractional-octave smoothing width (0 = off)
        float loudnessTarget = -14.0f;    // LUFS (follows loudnessStandard)
        int loudnessStandard = 2;         // index into loudnessStandards
        MeterStandard meterStandard = MeterStandard::digital;

        const LoudnessStandard& standard() const
        {
            return loudnessStandards[(size_t) juce::jlimit (0, (int) std::size (loudnessStandards) - 1, loudnessStandard)];
        }
        int editorWidth = 1320, editorHeight = 800;
        juce::String focusedInstanceId;
        std::map<juce::String, int> viewOverrides;   // instanceId -> ViewMode

        TimeView sharedView;              // used by every tile while linkViews is on
        bool linkViews = true;

        std::set<juce::String> hiddenSources;        // instanceIds not shown in the grid
        bool sidebarVisible = true;

        std::vector<VirtualSourceDef> virtualSources; // sums of relays, analysed like relays

        std::vector<SpectrumReference> spectrumReferences;
        juce::String activeReference;     // id, empty = none
        bool spectrumDifference = false;  // plot curves relative to the active reference
        std::map<juce::String, std::set<juce::String>> spectrumOverlays;   // tile id -> overlaid source ids

        // layout
        struct Group { juce::String id, name; bool collapsed = false; };
        struct SavedLayout { juce::String name; juce::ValueTree view; };
        std::vector<juce::String> sourceOrder;                // custom tile order (others follow by label)
        std::vector<Group> groups;
        std::map<juce::String, juce::String> sourceGroups;    // source id -> group id
        std::vector<SavedLayout> layouts;

        bool syncToPlayback = true;       // REAPER: show what is being heard, not what is rendered ahead
        int frameRate = 30;               // UI refresh (15 / 30 / 60)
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

    /** Saved layouts: the view part of the settings. */
    juce::ValueTree captureLayout() const;
    void applyLayout (const juce::ValueTree&);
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
    void writeViewState (juce::ValueTree&) const;
    void readViewState (const juce::ValueTree&);

    am::ReaperHost reaper;
    am::AnalysisEngine engine;
    am::MonitorSettings settings;
    std::atomic<bool> resetOnPlay { false };
    bool wasPlaying = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MonitorProcessor)
};
