#pragma once

#include "SourceAnalyzer.h"
#include "VirtualMixer.h"
#include "VirtualSource.h"

namespace am
{
    /** Background thread that discovers relays on the shared bus, drains their
        audio rings and keeps one SourceAnalyzer per live relay. It runs for the
        lifetime of the monitor instance, whether or not its editor is open, so
        integrated loudness keeps counting.

        Virtual tracks (sums of relays) are mixed here too, aligned on the host timeline,
        and get their own analyzer, so they behave exactly like a relay. */
    class AnalysisEngine : private juce::Thread
    {
    public:
        using AnalyzerList = std::vector<std::shared_ptr<SourceAnalyzer>>;

        AnalysisEngine();
        ~AnalysisEngine() override;

        bool isBusAvailable() const noexcept     { return sharedBus->isValid(); }
        juce::String getBusError() const         { return sharedBus->getError(); }

        /** Current analyzers, in slot order (copy; safe from any thread). */
        AnalyzerList getAnalyzers() const;

        /** Realtime-safe: asks every analyzer to reset loudness, true-peak and clips. */
        void requestResetAll() noexcept          { resetAllRequested.store (true, std::memory_order_relaxed); }

        /** Average-spectrum settings for every source: window 0 = off, < 0 = cumulative. */
        void setSpectrumAverage (double windowSeconds, bool frozen) noexcept
        {
            averageWindow.store (windowSeconds, std::memory_order_relaxed);
            averageFrozen.store (frozen, std::memory_order_relaxed);
        }

        void requestAverageResetAll() noexcept   { averageResetAllRequested.store (true, std::memory_order_relaxed); }

        /** Replaces the set of virtual tracks (any thread). Unchanged ones keep their history. */
        void setVirtualSources (std::vector<VirtualSourceDef> defs);

        static constexpr int kVirtualSlotBase = 1000;   // slotIndex of virtual analyzers

    private:
        void run() override;
        void processSlot (int index, juce::int64 nowMs, const SpectrumAverageConfig&, bool& listChanged);
        void applyVirtualDefinitions();
        bool feedsAnyVirtual (const juce::String& instanceId) const;
        void feedVirtuals (int slotIndex, const float* const* data, int numChannels, int numFrames,
                           const std::vector<TimelineSegment>&, double sampleRate);
        void processVirtuals (juce::int64 nowMs, const SpectrumAverageConfig&);

        struct SlotTracker
        {
            BusReadCursor cursor;
            juce::uint32 metaSeq = 0xffffffffu;
            std::shared_ptr<SourceAnalyzer> analyzer;
            double silenceFilledUntilMs = 0.0;   // 0 = relay is delivering audio
            juce::String instanceId, label;
            bool alive = false, receiving = false;
        };

        struct VirtualTracker
        {
            VirtualSourceDef def;
            std::shared_ptr<SourceAnalyzer> analyzer;
            VirtualMixer mixer;
            std::vector<float> outL, outR;
            std::vector<bool> present;
            juce::int64 lastDescriptionMs = 0;
        };

        juce::SharedResourcePointer<SharedBus> sharedBus;
        std::array<SlotTracker, bus::kMaxSlots> slots;

        std::vector<float> scratch[2], silence;

        mutable juce::CriticalSection listLock;
        AnalyzerList published;

        std::vector<std::unique_ptr<VirtualTracker>> virtuals;   // engine thread
        std::vector<TimelineSegment> segments;
        juce::CriticalSection defsLock;
        std::vector<VirtualSourceDef> pendingDefs;
        std::atomic<bool> defsChanged { false };

        std::atomic<bool> resetAllRequested { false }, averageResetAllRequested { false };
        std::atomic<double> averageWindow { 0.0 };
        std::atomic<bool> averageFrozen { false };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AnalysisEngine)
    };
}
