#include "MonitorProcessor.h"
#include "MonitorEditor.h"

MonitorProcessor::MonitorProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    startTimerHz (1);   // the host context (REAPER project) arrives after construction
}

void MonitorProcessor::applyProjectScope()
{
    engine.setProjectScope ((juce::uint64) (juce::pointer_sized_uint) reaper.getProject(), settings.showAllProjects);
}

bool MonitorProcessor::selectTrack (const juce::String& trackGuid)
{
    auto* track = reaper.findTrackByGuid (trackGuid);

    if (track == nullptr || reaper.setOnlyTrackSelected == nullptr)
        return false;

    reaper.setOnlyTrackSelected (track);

    if (reaper.mainOnCommand != nullptr)
        reaper.mainOnCommand (40913, 0);   // Track: Vertical scroll selected tracks into view

    return true;
}

bool MonitorProcessor::showRelayFx (const juce::String& trackGuid, int fxIndex)
{
    auto* track = reaper.findTrackByGuid (trackGuid);

    if (track == nullptr || reaper.trackFxShow == nullptr || fxIndex < 0)
        return false;

    reaper.trackFxShow (track, fxIndex, 3);   // floating window
    return true;
}

bool MonitorProcessor::showTrackFxChain (const juce::String& trackGuid)
{
    auto* track = reaper.findTrackByGuid (trackGuid);

    if (track == nullptr || reaper.trackFxShow == nullptr)
        return false;

    reaper.trackFxShow (track, 0, 1);         // FX chain window
    return true;
}

bool MonitorProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& in  = layouts.getMainInputChannelSet();
    const auto& out = layouts.getMainOutputChannelSet();

    return in == out && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
}

void MonitorProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    for (int ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    if (auto* playHead = getPlayHead())
    {
        if (const auto position = playHead->getPosition())
        {
            const bool playing = position->getIsPlaying();

            if (playing && ! wasPlaying && resetOnPlay.load (std::memory_order_relaxed))
                engine.requestResetAll();

            wasPlaying = playing;
        }
    }
}

//==============================================================================
void MonitorProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::ValueTree state ("AMMonitor");
    state.setProperty ("version", 1, nullptr);
    state.setProperty ("viewMode", (int) settings.viewMode, nullptr);
    state.setProperty ("span", settings.sharedView.spanSeconds, nullptr);
    state.setProperty ("waveGain", settings.sharedView.waveGain, nullptr);
    state.setProperty ("loudTop", settings.sharedView.loudTop, nullptr);
    state.setProperty ("loudRange", settings.sharedView.loudRange, nullptr);
    state.setProperty ("linkViews", settings.linkViews, nullptr);
    state.setProperty ("sidebar", settings.sidebarVisible, nullptr);
    state.setProperty ("syncPlayback", settings.syncToPlayback, nullptr);
    state.setProperty ("allProjects", settings.showAllProjects, nullptr);
    state.setProperty ("tilt", settings.spectrumTilt, nullptr);
    state.setProperty ("specAverage", settings.spectrumAverageSeconds, nullptr);
    state.setProperty ("specSmoothing", settings.spectrumSmoothing, nullptr);
    state.setProperty ("target", settings.loudnessTarget, nullptr);
    state.setProperty ("standard", settings.loudnessStandard, nullptr);
    state.setProperty ("meterStandard", (int) settings.meterStandard, nullptr);
    state.setProperty ("resetOnPlay", resetOnPlay.load(), nullptr);
    state.setProperty ("width", settings.editorWidth, nullptr);
    state.setProperty ("height", settings.editorHeight, nullptr);
    state.setProperty ("focused", settings.focusedInstanceId, nullptr);

    juce::ValueTree overrides ("Overrides");

    for (const auto& [id, mode] : settings.viewOverrides)
    {
        juce::ValueTree o ("Override");
        o.setProperty ("id", id, nullptr);
        o.setProperty ("view", mode, nullptr);
        overrides.appendChild (o, nullptr);
    }

    state.appendChild (overrides, nullptr);

    juce::ValueTree hidden ("Hidden");

    for (const auto& id : settings.hiddenSources)
    {
        juce::ValueTree h ("Source");
        h.setProperty ("id", id, nullptr);
        hidden.appendChild (h, nullptr);
    }

    state.appendChild (hidden, nullptr);

    juce::ValueTree virtuals ("Virtuals");

    for (const auto& def : settings.virtualSources)
    {
        juce::ValueTree v ("Virtual");
        v.setProperty ("id", def.id, nullptr);
        v.setProperty ("name", def.name, nullptr);
        v.setProperty ("colour", (juce::int64) def.colourArgb, nullptr);

        for (const auto& m : def.members)
        {
            juce::ValueTree mt ("Member");
            mt.setProperty ("id", m.instanceId, nullptr);
            mt.setProperty ("gain", m.gainDb, nullptr);
            v.appendChild (mt, nullptr);
        }

        virtuals.appendChild (v, nullptr);
    }

    state.appendChild (virtuals, nullptr);

    juce::ValueTree refs ("References");
    refs.setProperty ("active", settings.activeReference, nullptr);
    refs.setProperty ("difference", settings.spectrumDifference, nullptr);

    for (const auto& ref : settings.spectrumReferences)
    {
        juce::ValueTree r ("Reference");
        r.setProperty ("id", ref.id, nullptr);
        r.setProperty ("name", ref.name, nullptr);
        r.setProperty ("binHz", ref.binHz, nullptr);
        juce::MemoryBlock data (ref.db.data(), ref.db.size() * sizeof (float));
        r.setProperty ("data", data.toBase64Encoding(), nullptr);
        refs.appendChild (r, nullptr);
    }

    state.appendChild (refs, nullptr);

    juce::ValueTree overlays ("Overlays");

    for (const auto& [tileId, ids] : settings.spectrumOverlays)
    {
        for (const auto& id : ids)
        {
            juce::ValueTree o ("Overlay");
            o.setProperty ("tile", tileId, nullptr);
            o.setProperty ("source", id, nullptr);
            overlays.appendChild (o, nullptr);
        }
    }

    state.appendChild (overlays, nullptr);

    juce::MemoryOutputStream out (dest, false);
    state.writeToStream (out);
}

void MonitorProcessor::setStateInformation (const void* data, int size)
{
    const auto state = juce::ValueTree::readFromData (data, (size_t) size);

    if (! state.hasType ("AMMonitor"))
        return;

    const int numModes = (int) am::ViewMode::numModes;
    settings.viewMode = (am::ViewMode) juce::jlimit (0, numModes - 1, (int) state.getProperty ("viewMode", 0));
    auto& view = settings.sharedView;
    view = {};
    view.spanSeconds = juce::jlimit (am::TimeView::kMinSpan, am::TimeView::kMaxSpan, (double) state.getProperty ("span", am::TimeView::kDefaultSpan));
    view.waveGain = juce::jlimit (1.0f, am::TimeView::kMaxWaveGain, (float) state.getProperty ("waveGain", 1.0f));
    view.loudRange = juce::jlimit (am::TimeView::kMinLoudRange, am::TimeView::kMaxLoudRange, (float) state.getProperty ("loudRange", 48.0f));
    view.loudTop = (float) state.getProperty ("loudTop", 0.0f);
    view.clampLoudness();
    settings.linkViews = (bool) state.getProperty ("linkViews", true);
    settings.sidebarVisible = (bool) state.getProperty ("sidebar", true);
    settings.syncToPlayback = (bool) state.getProperty ("syncPlayback", true);
    settings.showAllProjects = (bool) state.getProperty ("allProjects", false);
    applyProjectScope();
    settings.spectrumTilt = (float) state.getProperty ("tilt", 0.0f);
    settings.spectrumAverageSeconds = (double) state.getProperty ("specAverage", 0.0);
    settings.spectrumSmoothing = juce::jlimit (0.0f, 1.0f, (float) state.getProperty ("specSmoothing", 0.0f));
    settings.spectrumAverageFrozen = false;
    applySpectrumAverage();
    settings.loudnessStandard = juce::jlimit (0, (int) std::size (am::loudnessStandards) - 1, (int) state.getProperty ("standard", 2));
    settings.loudnessTarget = settings.standard().target;
    settings.meterStandard = (am::MeterStandard) juce::jlimit (0, (int) am::MeterStandard::numStandards - 1,
                                                               (int) state.getProperty ("meterStandard", 0));
    settings.editorWidth = (int) state.getProperty ("width", 1320);
    settings.editorHeight = (int) state.getProperty ("height", 800);
    settings.focusedInstanceId = state.getProperty ("focused").toString();
    resetOnPlay = (bool) state.getProperty ("resetOnPlay", false);

    settings.viewOverrides.clear();

    for (const auto& o : state.getChildWithName ("Overrides"))
        settings.viewOverrides[o.getProperty ("id").toString()] = juce::jlimit (0, numModes - 1, (int) o.getProperty ("view"));

    settings.hiddenSources.clear();

    for (const auto& h : state.getChildWithName ("Hidden"))
        settings.hiddenSources.insert (h.getProperty ("id").toString());

    settings.virtualSources.clear();

    for (const auto& v : state.getChildWithName ("Virtuals"))
    {
        am::VirtualSourceDef def;
        def.id = v.getProperty ("id").toString();
        def.name = v.getProperty ("name").toString();
        def.colourArgb = (juce::uint32) (juce::int64) v.getProperty ("colour", 0);

        for (const auto& m : v)
            def.members.push_back ({ m.getProperty ("id").toString(), (float) m.getProperty ("gain", 0.0f) });

        if (am::VirtualSourceDef::isVirtualId (def.id) && def.members.size() >= 2)
            settings.virtualSources.push_back (std::move (def));
    }

    applyVirtualSources();

    const auto refs = state.getChildWithName ("References");
    settings.spectrumReferences.clear();
    settings.activeReference = refs.getProperty ("active").toString();
    settings.spectrumDifference = (bool) refs.getProperty ("difference", false);

    for (const auto& r : refs)
    {
        am::SpectrumReference ref;
        ref.id = r.getProperty ("id").toString();
        ref.name = r.getProperty ("name").toString();
        ref.binHz = (double) r.getProperty ("binHz", 0.0);

        juce::MemoryBlock blob;

        if (blob.fromBase64Encoding (r.getProperty ("data").toString()) && blob.getSize() >= sizeof (float) * 2 && ref.binHz > 0.0)
        {
            ref.db.resize (blob.getSize() / sizeof (float));
            std::memcpy (ref.db.data(), blob.getData(), ref.db.size() * sizeof (float));
            settings.spectrumReferences.push_back (std::move (ref));
        }
    }

    settings.spectrumOverlays.clear();

    for (const auto& o : state.getChildWithName ("Overlays"))
        settings.spectrumOverlays[o.getProperty ("tile").toString()].insert (o.getProperty ("source").toString());

    if (auto* editor = dynamic_cast<MonitorEditor*> (getActiveEditor()))
        editor->settingsChanged();
}

//==============================================================================
juce::AudioProcessorEditor* MonitorProcessor::createEditor()
{
    return new MonitorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MonitorProcessor();
}
