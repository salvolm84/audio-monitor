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
// View state: everything a saved layout restores (also part of the project state)
void MonitorProcessor::writeViewState (juce::ValueTree& state) const
{
    const auto& view = settings.sharedView;
    state.setProperty ("viewMode", (int) settings.viewMode, nullptr);
    state.setProperty ("span", view.spanSeconds, nullptr);
    state.setProperty ("waveGain", view.waveGain, nullptr);
    state.setProperty ("loudTop", view.loudTop, nullptr);
    state.setProperty ("loudRange", view.loudRange, nullptr);
    state.setProperty ("specCeil", view.specCeil, nullptr);
    state.setProperty ("specRange", view.specRange, nullptr);
    state.setProperty ("linkViews", settings.linkViews, nullptr);
    state.setProperty ("sidebar", settings.sidebarVisible, nullptr);
    state.setProperty ("tilt", settings.spectrumTilt, nullptr);
    state.setProperty ("specAverage", settings.spectrumAverageSeconds, nullptr);
    state.setProperty ("specSmoothing", settings.spectrumSmoothing, nullptr);
    state.setProperty ("target", settings.loudnessTarget, nullptr);
    state.setProperty ("standard", settings.loudnessStandard, nullptr);
    state.setProperty ("meterStandard", (int) settings.meterStandard, nullptr);
    state.setProperty ("focused", settings.focusedInstanceId, nullptr);

    const auto list = [&state] (const char* type, const char* item, const auto& ids)
    {
        juce::ValueTree tree (type);

        for (const auto& id : ids)
        {
            juce::ValueTree t (item);
            t.setProperty ("id", id, nullptr);
            tree.appendChild (t, nullptr);
        }

        state.appendChild (tree, nullptr);
    };

    juce::ValueTree overrides ("Overrides");

    for (const auto& [id, mode] : settings.viewOverrides)
    {
        juce::ValueTree o ("Override");
        o.setProperty ("id", id, nullptr);
        o.setProperty ("view", mode, nullptr);
        overrides.appendChild (o, nullptr);
    }

    state.appendChild (overrides, nullptr);
    list ("Hidden", "Source", settings.hiddenSources);
    list ("Order", "Source", settings.sourceOrder);

    juce::ValueTree groups ("Groups");

    for (const auto& gr : settings.groups)
    {
        juce::ValueTree t ("Group");
        t.setProperty ("id", gr.id, nullptr);
        t.setProperty ("name", gr.name, nullptr);
        t.setProperty ("collapsed", gr.collapsed, nullptr);

        for (const auto& [source, groupId] : settings.sourceGroups)
        {
            if (groupId == gr.id)
            {
                juce::ValueTree m ("Member");
                m.setProperty ("id", source, nullptr);
                t.appendChild (m, nullptr);
            }
        }

        groups.appendChild (t, nullptr);
    }

    state.appendChild (groups, nullptr);
}

void MonitorProcessor::readViewState (const juce::ValueTree& state)
{
    const int numModes = (int) am::ViewMode::numModes;
    settings.viewMode = (am::ViewMode) juce::jlimit (0, numModes - 1, (int) state.getProperty ("viewMode", 0));

    auto& view = settings.sharedView;
    view = {};
    view.spanSeconds = juce::jlimit (am::TimeView::kMinSpan, am::TimeView::kMaxSpan, (double) state.getProperty ("span", am::TimeView::kDefaultSpan));
    view.waveGain = juce::jlimit (1.0f, am::TimeView::kMaxWaveGain, (float) state.getProperty ("waveGain", 1.0f));
    view.loudRange = juce::jlimit (am::TimeView::kMinLoudRange, am::TimeView::kMaxLoudRange, (float) state.getProperty ("loudRange", 48.0f));
    view.loudTop = (float) state.getProperty ("loudTop", 0.0f);
    view.clampLoudness();
    view.specCeil = juce::jlimit (-60.0f, 0.0f, (float) state.getProperty ("specCeil", -20.0f));
    view.specRange = juce::jlimit (24.0f, 120.0f, (float) state.getProperty ("specRange", 80.0f));

    settings.linkViews = (bool) state.getProperty ("linkViews", true);
    settings.sidebarVisible = (bool) state.getProperty ("sidebar", true);
    settings.spectrumTilt = (float) state.getProperty ("tilt", 0.0f);
    settings.spectrumAverageSeconds = (double) state.getProperty ("specAverage", 0.0);
    settings.spectrumSmoothing = juce::jlimit (0.0f, 1.0f, (float) state.getProperty ("specSmoothing", 0.0f));
    settings.spectrumAverageFrozen = false;
    applySpectrumAverage();
    settings.loudnessStandard = juce::jlimit (0, (int) std::size (am::loudnessStandards) - 1, (int) state.getProperty ("standard", 2));
    settings.loudnessTarget = settings.standard().target;
    settings.meterStandard = (am::MeterStandard) juce::jlimit (0, (int) am::MeterStandard::numStandards - 1,
                                                               (int) state.getProperty ("meterStandard", 0));
    settings.focusedInstanceId = state.getProperty ("focused").toString();

    settings.viewOverrides.clear();

    for (const auto& o : state.getChildWithName ("Overrides"))
        settings.viewOverrides[o.getProperty ("id").toString()] = juce::jlimit (0, numModes - 1, (int) o.getProperty ("view"));

    settings.hiddenSources.clear();

    for (const auto& h : state.getChildWithName ("Hidden"))
        settings.hiddenSources.insert (h.getProperty ("id").toString());

    settings.sourceOrder.clear();

    for (const auto& o : state.getChildWithName ("Order"))
        settings.sourceOrder.push_back (o.getProperty ("id").toString());

    settings.groups.clear();
    settings.sourceGroups.clear();

    for (const auto& gr : state.getChildWithName ("Groups"))
    {
        settings.groups.push_back ({ gr.getProperty ("id").toString(), gr.getProperty ("name").toString(),
                                     (bool) gr.getProperty ("collapsed", false) });

        for (const auto& m : gr)
            settings.sourceGroups[m.getProperty ("id").toString()] = settings.groups.back().id;
    }
}

juce::ValueTree MonitorProcessor::captureLayout() const
{
    juce::ValueTree view ("View");
    writeViewState (view);
    return view;
}

void MonitorProcessor::applyLayout (const juce::ValueTree& view)
{
    readViewState (view);

    if (auto* editor = dynamic_cast<MonitorEditor*> (getActiveEditor()))
        editor->settingsChanged();
}

//==============================================================================
void MonitorProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::ValueTree state ("AMMonitor");
    state.setProperty ("version", 2, nullptr);
    writeViewState (state);

    state.setProperty ("syncPlayback", settings.syncToPlayback, nullptr);
    state.setProperty ("frameRate", settings.frameRate, nullptr);
    state.setProperty ("allProjects", settings.showAllProjects, nullptr);
    state.setProperty ("resetOnPlay", resetOnPlay.load(), nullptr);
    state.setProperty ("width", settings.editorWidth, nullptr);
    state.setProperty ("height", settings.editorHeight, nullptr);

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
        juce::MemoryBlock blob (ref.db.data(), ref.db.size() * sizeof (float));
        r.setProperty ("data", blob.toBase64Encoding(), nullptr);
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

    juce::ValueTree layouts ("Layouts");

    for (const auto& layout : settings.layouts)
    {
        juce::ValueTree l ("Layout");
        l.setProperty ("name", layout.name, nullptr);
        l.appendChild (layout.view.createCopy(), nullptr);
        layouts.appendChild (l, nullptr);
    }

    state.appendChild (layouts, nullptr);

    juce::MemoryOutputStream out (dest, false);
    state.writeToStream (out);
}

void MonitorProcessor::setStateInformation (const void* data, int size)
{
    const auto state = juce::ValueTree::readFromData (data, (size_t) size);

    if (! state.hasType ("AMMonitor"))
        return;

    readViewState (state);

    settings.syncToPlayback = (bool) state.getProperty ("syncPlayback", true);
    settings.frameRate = juce::jlimit (10, 60, (int) state.getProperty ("frameRate", 30));
    settings.showAllProjects = (bool) state.getProperty ("allProjects", false);
    applyProjectScope();
    settings.editorWidth = (int) state.getProperty ("width", 1320);
    settings.editorHeight = (int) state.getProperty ("height", 800);
    resetOnPlay = (bool) state.getProperty ("resetOnPlay", false);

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

    settings.layouts.clear();

    for (const auto& l : state.getChildWithName ("Layouts"))
        if (const auto view = l.getChildWithName ("View"); view.isValid())
            settings.layouts.push_back ({ l.getProperty ("name").toString(), view.createCopy() });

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
