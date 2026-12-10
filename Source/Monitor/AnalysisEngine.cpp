#include "AnalysisEngine.h"

namespace am
{
static constexpr int kChunkFrames = 4096;
static constexpr juce::int64 kReceivingTimeoutMs = 300;

AnalysisEngine::AnalysisEngine()
    : juce::Thread ("AM Monitor analysis")
{
    scratch[0].assign (kChunkFrames, 0.0f);
    scratch[1].assign (kChunkFrames, 0.0f);
    silence.assign (kChunkFrames, 0.0f);

    if (sharedBus->isValid())
        startThread (juce::Thread::Priority::normal);
}

AnalysisEngine::~AnalysisEngine()
{
    stopThread (2000);
}

AnalysisEngine::AnalyzerList AnalysisEngine::getAnalyzers() const
{
    const juce::ScopedLock sl (listLock);
    return published;
}

void AnalysisEngine::run()
{
    while (! threadShouldExit())
    {
        const auto now = SharedBus::nowMs();
        bool listChanged = false;

        const SpectrumAverageConfig averageConfig { averageWindow.load (std::memory_order_relaxed),
                                                    averageFrozen.load (std::memory_order_relaxed) };

        if (defsChanged.exchange (false))
        {
            applyVirtualDefinitions();
            listChanged = true;
        }

        for (int i = 0; i < bus::kMaxSlots; ++i)
            processSlot (i, now, averageConfig, listChanged);

        processVirtuals (now, averageConfig);

        const auto forEachAnalyzer = [this] (auto&& fn)
        {
            for (auto& s : slots)
                if (s.analyzer != nullptr)
                    fn (*s.analyzer);

            for (auto& v : virtuals)
                fn (*v->analyzer);
        };

        if (resetAllRequested.exchange (false, std::memory_order_relaxed))
            forEachAnalyzer ([] (SourceAnalyzer& a) { a.requestReset(); });

        if (averageResetAllRequested.exchange (false, std::memory_order_relaxed))
            forEachAnalyzer ([] (SourceAnalyzer& a) { a.requestAverageReset(); });

        if (listChanged)
        {
            AnalyzerList list;

            for (auto& s : slots)
                if (s.analyzer != nullptr)
                    list.push_back (s.analyzer);

            for (auto& v : virtuals)
                list.push_back (v->analyzer);

            const juce::ScopedLock sl (listLock);
            published = std::move (list);
        }

        wait (10);
    }
}

void AnalysisEngine::processSlot (int index, juce::int64 now, const SpectrumAverageConfig& averageConfig, bool& listChanged)
{
    auto& slot = *sharedBus->getSlot (index);
    auto& h = slot.header;
    auto& state = slots[(size_t) index];

    const auto word = h.ownership.load (std::memory_order_acquire);
    const auto heartbeat = h.heartbeatMs.load (std::memory_order_relaxed);
    const bool present = bus::ownershipState (word) == bus::slotActive
                      && now - heartbeat < bus::kReclaimTimeoutMs;

    if (! present)
    {
        if (state.analyzer != nullptr)
        {
            state.analyzer.reset();
            listChanged = true;
        }

        state.instanceId = {};
        state.label = {};
        state.alive = state.receiving = false;
        return;
    }

    const auto gen = bus::ownershipGeneration (word);

    if (state.analyzer == nullptr || state.cursor.generation != gen)
    {
        state.analyzer = std::make_shared<SourceAnalyzer> (index, gen);
        state.cursor.generation = gen;
        state.cursor.readPos = h.writePos.load (std::memory_order_acquire);
        state.metaSeq = 0xffffffffu;
        state.silenceFilledUntilMs = 0.0;
        state.instanceId = {};
        listChanged = true;
    }

    auto& analyzer = *state.analyzer;

    const auto seq = h.metaSeq.load (std::memory_order_acquire);

    if (seq != state.metaSeq && (seq & 1u) == 0)
    {
        SlotMeta meta;

        if (readSlotMeta (h, meta))
        {
            analyzer.setMeta (meta);
            state.metaSeq = seq;
            state.instanceId = meta.instanceId;
            state.label = meta.label;
        }
    }

    const int numChannels = (int) juce::jlimit<juce::uint32> (1, bus::kMaxChannels, h.numChannels.load (std::memory_order_relaxed));
    analyzer.setFormat ((double) h.sampleRate.load (std::memory_order_relaxed), numChannels);

    float* dest[2] = { scratch[0].data(), scratch[1].data() };
    int framesRead = 0;
    const bool feedsVirtual = feedsAnyVirtual (state.instanceId);

    for (;;)
    {
        const int n = readSlotFrames (slot, state.cursor, dest, numChannels, kChunkFrames);

        if (n <= 0)
            break;

        analyzer.process (dest, numChannels, n);
        framesRead += n;

        if (feedsVirtual)
        {
            getTimelineSegments (slot, state.cursor.readPos - (juce::uint64) n, n, segments);
            feedVirtuals (index, dest, numChannels, n, segments, analyzer.getSampleRate());
        }
    }

    const auto lastAudio = h.lastAudioMs.load (std::memory_order_relaxed);
    const bool receiving = now - lastAudio < kReceivingTimeoutMs;

    // A relay whose track isn't being processed delivers nothing. Feed silence in
    // real time so its timeline stays aligned with the other sources (linked views).
    if (framesRead > 0 || receiving)
    {
        state.silenceFilledUntilMs = 0.0;
    }
    else if (const double sr = analyzer.getSampleRate(); sr > 0.0)
    {
        auto& from = state.silenceFilledUntilMs;

        if (from <= 0.0)
            from = (double) juce::jmax (lastAudio, now - kReceivingTimeoutMs);

        from = juce::jmax (from, (double) (now - 1000));   // never catch up more than 1 s at once

        auto frames = (juce::int64) (((double) now - from) * sr / 1000.0);
        from += (double) frames * 1000.0 / sr;

        const float* zeros[2] = { silence.data(), silence.data() };

        while (frames > 0)
        {
            const int n = (int) juce::jmin<juce::int64> (frames, kChunkFrames);
            analyzer.process (zeros, numChannels, n);

            if (feedsVirtual)
            {
                segments.assign (1, { 0, n, false, 0 });
                feedVirtuals (index, zeros, numChannels, n, segments, sr);
            }

            frames -= n;
        }
    }

    state.alive = now - heartbeat < bus::kAliveTimeoutMs;
    state.receiving = receiving;
    analyzer.setLiveness (state.alive, receiving);
    analyzer.update (now, averageConfig);
}

//==============================================================================
void AnalysisEngine::setVirtualSources (std::vector<VirtualSourceDef> defs)
{
    {
        const juce::ScopedLock sl (defsLock);
        pendingDefs = std::move (defs);
    }

    defsChanged = true;
}

void AnalysisEngine::applyVirtualDefinitions()
{
    std::vector<VirtualSourceDef> defs;

    {
        const juce::ScopedLock sl (defsLock);
        defs = pendingDefs;
    }

    std::vector<std::unique_ptr<VirtualTracker>> next;

    for (size_t i = 0; i < defs.size(); ++i)
    {
        const auto& def = defs[i];
        std::unique_ptr<VirtualTracker> tracker;

        for (auto& v : virtuals)
        {
            if (v != nullptr && v->def.id == def.id && v->def.sameMembers (def))
            {
                tracker = std::move (v);   // same members: keep history (gains may differ)

                if (! tracker->def.sameMix (def))
                    tracker->mixer = VirtualMixer();   // re-prepared with the new gains on next audio

                break;
            }
        }

        if (tracker == nullptr)
        {
            tracker = std::make_unique<VirtualTracker>();
            tracker->analyzer = std::make_shared<SourceAnalyzer> (kVirtualSlotBase + (int) i, 1);
        }

        tracker->def = def;
        tracker->analyzer->setMeta ({ def.name, def.id, def.colourArgb });
        tracker->lastDescriptionMs = 0;
        next.push_back (std::move (tracker));
    }

    virtuals = std::move (next);
}

bool AnalysisEngine::feedsAnyVirtual (const juce::String& instanceId) const
{
    if (instanceId.isEmpty())
        return false;

    for (const auto& v : virtuals)
        for (const auto& m : v->def.members)
            if (m.instanceId == instanceId)
                return true;

    return false;
}

void AnalysisEngine::feedVirtuals (int slotIndex, const float* const* data, int numChannels, int numFrames,
                                   const std::vector<TimelineSegment>& segs, double sampleRate)
{
    const auto& id = slots[(size_t) slotIndex].instanceId;

    if (sampleRate <= 0.0)
        return;

    for (auto& v : virtuals)
    {
        for (size_t m = 0; m < v->def.members.size(); ++m)
        {
            if (v->def.members[m].instanceId != id)
                continue;

            if (! v->mixer.isPrepared())
            {
                std::vector<float> gains;

                for (const auto& member : v->def.members)
                    gains.push_back (juce::Decibels::decibelsToGain (member.gainDb, -120.0f));

                v->mixer.prepare (gains, sampleRate);
            }

            // members must share the sample rate (they do within one Reaper project)
            if (juce::exactlyEqual (v->mixer.getSampleRate(), sampleRate))
                v->mixer.ingest ((int) m, data, numChannels, numFrames, segs);
        }
    }
}

void AnalysisEngine::processVirtuals (juce::int64 now, const SpectrumAverageConfig& averageConfig)
{
    for (auto& v : virtuals)
    {
        auto& analyzer = *v->analyzer;
        const auto& members = v->def.members;
        bool alive = false, receiving = false;

        v->present.assign (members.size(), false);

        for (size_t m = 0; m < members.size(); ++m)
        {
            for (const auto& s : slots)
            {
                if (s.analyzer != nullptr && s.instanceId == members[m].instanceId)
                {
                    v->present[m] = true;
                    alive = alive || s.alive;
                    receiving = receiving || s.receiving;
                    break;
                }
            }
        }

        if (v->mixer.isPrepared())
        {
            analyzer.setFormat (v->mixer.getSampleRate(), 2);

            for (int guard = 0; guard < 8; ++guard)
            {
                const int n = v->mixer.produce (v->outL, v->outR, v->present);

                if (n <= 0)
                    break;

                for (int offset = 0; offset < n; offset += kChunkFrames)
                {
                    const float* chans[2] = { v->outL.data() + offset, v->outR.data() + offset };
                    analyzer.process (chans, 2, juce::jmin (kChunkFrames, n - offset));
                }
            }
        }

        // "Kick + Bass (-6 dB)", refreshed as member labels change
        if (now - v->lastDescriptionMs >= 500)
        {
            v->lastDescriptionMs = now;
            juce::StringArray parts;

            for (size_t m = 0; m < members.size(); ++m)
            {
                juce::String name = "(missing)";

                for (const auto& s : slots)
                    if (s.analyzer != nullptr && s.instanceId == members[m].instanceId)
                        name = s.label;

                if (! juce::approximatelyEqual (members[m].gainDb, 0.0f))
                    name << " (" << (members[m].gainDb > 0.0f ? "+" : "") << juce::String (members[m].gainDb, 1) << " dB)";

                parts.add (name);
            }

            analyzer.setVirtualInfo (parts.joinIntoString (" + "));
        }

        analyzer.setLiveness (alive, receiving);
        analyzer.update (now, averageConfig);
    }
}
}
