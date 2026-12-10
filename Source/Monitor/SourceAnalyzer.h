#pragma once

#include <juce_dsp/juce_dsp.h>
#include <juce_graphics/juce_graphics.h>
#include "Dsp/LoudnessMeter.h"
#include "Dsp/TruePeakDetector.h"
#include "Dsp/SpectrumAverager.h"
#include "Dsp/PhaseCorrelator.h"
#include "Shared/SharedBus.h"

namespace am
{
    /** Scalars + small arrays the UI needs every frame, copied out under a lock.
        Time-based history (waveform, loudness) is queried separately by time range. */
    struct SourceSnapshot
    {
        enum Parts : juce::uint32
        {
            spectrum = 1 << 0,
            scope    = 1 << 1,
            phase    = 1 << 2
        };

        // identity / status
        int slotIndex = -1;
        juce::String label, instanceId;
        bool isVirtual = false;
        juce::String virtualDescription;    // e.g. "Kick + Bass" for a virtual track
        juce::String location, trackGuid;   // REAPER location ("Track 3 · FX 2") and track GUID
        int fxIndex = -1;
        bool rendering = false;             // relay is in an offline render
        juce::Colour colour;
        double sampleRate = 0.0;
        int numChannels = 0;
        bool alive = false, receiving = false;

        // timeline: total samples analysed (the right edge of a live view)
        juce::int64 newestSample = 0;
        int loudnessBlockSamples = 0;

        // levels (dBFS)
        float peakDb[2] { -100.0f, -100.0f }, holdDb[2] { -100.0f, -100.0f }, rmsDb[2] { -100.0f, -100.0f };
        bool clipped[2] {};
        float correlation = 0.0f;
        bool hasCorrelation = false;

        // broadcast ballistics (dBFS-equivalent: VU sine-RMS calibrated, PPM quasi-peak)
        float vuDb[2] { -100.0f, -100.0f }, ppm2Db[2] { -100.0f, -100.0f }, ppm1Db[2] { -100.0f, -100.0f };

        // loudness (LUFS / LU / dBTP)
        float momentary = -100.0f, shortTerm = -100.0f, integrated = -100.0f;
        float loudnessRange = 0.0f, truePeakMaxDb = -100.0f, truePeakDb = -100.0f;
        float maxMomentary = -100.0f, maxShortTerm = -100.0f;
        double loudnessSeconds = 0.0;   // time integrated since last reset

        // arrays
        std::vector<float> spectrumDb;  // fftSize/2 + 1 bins (live, smoothed)
        double spectrumBinHz = 0.0;

        // long-term average spectrum (tonal profile), on its own, finer bin grid
        std::vector<float> spectrumAvgDb;   // empty when averaging is off / no data yet
        double spectrumAvgBinHz = 0.0;
        bool averageEnabled = false, averageCumulative = false, averageFrozen = false;
        double averageSeconds = 0.0;        // audible time inside the average
        juce::uint32 averageVersion = 0;    // changes whenever spectrumAvgDb changes
        std::vector<float> scopeL, scopeR;

        // phase / delay between the pair (L/R of a relay, first two members of a virtual track)
        bool phaseValid = false;
        double phaseDelaySamples = 0.0;
        float phaseCoefficient = 0.0f;
        int phaseMaxLag = 0;
        std::vector<float> phaseCurve;
        juce::String phasePairA, phasePairB;
    };

    /** How the engine wants spectra averaged (same for every source). */
    struct SpectrumAverageConfig
    {
        double windowSeconds = 0.0;   // 0 = off, < 0 = cumulative since reset
        bool frozen = false;          // hold: stop accumulating, keep showing the average
    };

    /** One pixel column of waveform: min/max per channel over its time range. */
    struct WaveColumn
    {
        float mn[2], mx[2];
        bool valid;
    };

    /** One loudness history point, positioned on the analyser's sample timeline. */
    struct LoudnessPoint
    {
        double sample;
        float momentary, shortTerm;
    };

    //==============================================================================
    /** Analysis state for one relay. process()/update() run on the engine thread;
        getSnapshot(), the history queries and requestReset() are safe from any thread. */
    class SourceAnalyzer
    {
    public:
        // waveform history pyramid
        static constexpr double kRawSeconds = 4.0;
        static constexpr int kLevel1Bucket = 64;      static constexpr double kLevel1Seconds = 90.0;
        static constexpr int kLevel2Bucket = 1024;    static constexpr double kLevel2Seconds = 900.0;
        // loudness history: 30 min @ 10 Hz
        static constexpr int kHistoryLength = 18000;

        static constexpr int kRecentSize = 32768;     // >= largest (average) FFT size

        // spectrogram history: 256 log bands (20 Hz .. 20 kHz / Nyquist), ~30 frames/s, 60 s
        static constexpr int kSpecBands = 256;
        static constexpr int kSpecFrames = 1800;
        static constexpr float kSpecMinDb = -120.0f;
        static constexpr int kScopeSize = 1024;

        SourceAnalyzer (int slotIndex, juce::uint32 generation);

        int getSlotIndex() const noexcept           { return slotIndex; }
        juce::uint32 getGeneration() const noexcept { return generation; }

        // engine thread ------------------------------------------------------------
        void setFormat (double sampleRate, int numChannels);
        void setMeta (const SlotMeta&);
        void setVirtualInfo (const juce::String& description);
        void setLiveness (bool alive, bool receiving) noexcept;
        void setRendering (bool) noexcept;
        /** segments (optional) place the chunk on the host timeline, for playback sync. */
        void process (const float* const* channels, int numChannels, int numSamples,
                      const std::vector<TimelineSegment>* segments = nullptr) noexcept;
        void update (juce::int64 nowMs, const SpectrumAverageConfig& = {});
        double getSampleRate() const noexcept       { return sampleRate; }

        // any thread ---------------------------------------------------------------
        /** Resets loudness, true-peak, clips and the average spectrum. */
        void requestReset() noexcept                { resetRequested = true; }
        void requestAverageReset() noexcept         { averageResetRequested = true; }
        /** atSample >= 0: meters / scope show the state at that sample (playback sync). */
        void getSnapshot (SourceSnapshot&, juce::uint32 parts, juce::int64 atSample = -1) const;

        /** Sample index on this analyser's timeline for a host timeline position, or -1. */
        juce::int64 sampleForTimeline (juce::int64 timelineSamples) const;

        /** How far behind the newest sample the live spectrum is computed (playback sync). */
        void setDisplayDelay (int samples) noexcept  { displayDelay.store (juce::jmax (0, samples), std::memory_order_relaxed); }

        /** Keeps the phase/delay analysis running for the next ~1.5 s (it's costly, so on demand). */
        void requestPhase() noexcept                 { phaseWantedUntil.store (juce::Time::currentTimeMillis() + 1500, std::memory_order_relaxed); }

        // engine thread: virtual tracks feed their first two members instead of L/R
        void setPhasePair (const juce::String& nameA, const juce::String& nameB, bool external);
        void pushPhasePair (const float* a, const float* b, int numSamples) noexcept;

        /** Min/max per column for columns [startSample + i * samplesPerColumn, +samplesPerColumn). */
        void getWaveColumns (double startSample, double samplesPerColumn, int numColumns, std::vector<WaveColumn>& out) const;

        /** Raw samples [start, start + count); NaN where outside the kept history. */
        void getRawSamples (juce::int64 start, int count, float* left, float* right) const;

        /** Spectrogram columns for [startSample + i * samplesPerColumn, ...): kSpecBands bytes
            per column (0 = kSpecMinDb .. 255 = 0 dBFS, low band first); valid[i] = 0 if no frame.
            topFrequency receives the frequency of the top band edge. */
        void getSpectrogramColumns (double startSample, double samplesPerColumn, int numColumns,
                                    std::vector<juce::uint8>& out, std::vector<juce::uint8>& valid, double& topFrequency) const;

        /** Loudness points covering [startSample, endSample], decimated (max) to about maxPoints. */
        void getLoudnessPoints (double startSample, double endSample, int maxPoints, std::vector<LoudnessPoint>& out) const;

    private:
        struct WaveLevel
        {
            int bucketSize = 64, capacity = 1;
            std::vector<float> mn[2], mx[2];
            juce::int64 count = 0;                 // complete buckets written
            float curMn[2] {}, curMx[2] {};
            int fill = 0;

            void reset (int bucket, int cap);
            void push (float l, float r) noexcept;
            juce::int64 firstAvailableSample() const noexcept { return juce::jmax<juce::int64> (0, count - capacity) * bucketSize; }
            bool scan (juce::int64 s0, juce::int64 s1, float* mnOut, float* mxOut) const noexcept;
        };

        void resetLoudnessAndClips();
        void resetHistory();
        void computeSpectrum (float dtSeconds);
        void computeAverageFrame();

        const int slotIndex;
        const juce::uint32 generation;

        double sampleRate = 0.0;
        int numChannels = 0;

        std::atomic<bool> resetRequested { false }, averageResetRequested { false };
        std::atomic<int> displayDelay { 0 };
        std::atomic<juce::int64> phaseWantedUntil { 0 };
        bool phaseWanted() const noexcept   { return juce::Time::currentTimeMillis() < phaseWantedUntil.load (std::memory_order_relaxed); }

        // --- engine-thread private state ---
        dsp::LoudnessMeter loudness;
        dsp::TruePeakDetector truePeak[2];
        float blockPeak[2] {}, blockTruePeak = 0.0f;
        double meanSquare[2] {}, rmsCoeff = 0.0;
        double vuEnv[2] {}, ppm2Env[2] {}, ppm1Env[2] {};
        double vuCoeff = 0.0, ppm2Attack = 0.0, ppm1Attack = 0.0, ppm2Release = 1.0, ppm1Release = 1.0;
        double corrLR = 0.0, corrLL = 0.0, corrRR = 0.0;
        juce::int64 lastUpdateMs = 0, holdTimeMs[2] {}, lastFftMs = 0;
        juce::int64 samplesSinceFft = 0;
        juce::int64 integratedSamples = 0;

        int fftOrder = 12;
        std::unique_ptr<juce::dsp::FFT> fft;
        std::vector<float> fftWindow, fftBuffer, fftBufferR, spectrumWork;
        float windowGain = 1.0f;

        // average spectrum: larger FFT (~3 Hz bins), sample-driven frames with 50 % overlap
        int avgOrder = 14, avgHop = 8192;
        std::unique_ptr<juce::dsp::FFT> avgFft;
        std::vector<float> avgWindow, avgBufferL, avgBufferR, avgPower, averageWork;
        float avgWindowGain = 1.0f;
        juce::int64 samplesSinceAvgFrame = 0, lastAveragePublishMs = 0;
        bool averageDirty = false;
        SpectrumAverageConfig averageConfig;
        dsp::SpectrumAverager averager;

        dsp::PhaseCorrelator phase;
        bool externalPhasePair = false, phaseWasWanted = false;
        juce::int64 lastPhaseMs = 0;

        // --- published state (guarded by lock) ---
        mutable juce::SpinLock lock;

        SlotMeta meta;
        bool alive = false, receiving = false, rendering = false;
        bool isVirtual = false;
        juce::String virtualDescription;
        dsp::PhaseCorrelator::Result phaseResult;
        juce::String phasePairA { "L" }, phasePairB { "R" };

        float peakDb[2] { -100.0f, -100.0f }, holdDb[2] { -100.0f, -100.0f }, rmsDb[2] { -100.0f, -100.0f };
        bool clipped[2] {};
        float correlation = 0.0f;
        float vuDb[2] { -100.0f, -100.0f }, ppm2Db[2] { -100.0f, -100.0f }, ppm1Db[2] { -100.0f, -100.0f };
        float truePeakDb = -100.0f, truePeakMaxDb = -100.0f;
        float momentary = -100.0f, shortTerm = -100.0f, integrated = -100.0f, lra = 0.0f;
        float maxMomentary = -100.0f, maxShortTerm = -100.0f;

        std::vector<float> spectrumDb, spectrumAvgDb;
        bool averageEnabled = false, averageCumulative = false, averageFrozen = false, averageHasData = false;
        double averageSeconds = 0.0;
        juce::uint32 averageVersion = 0;

        std::vector<float> recentL, recentR;               // kRecentSize rings (FFT / scope)
        int recentPos = 0;

        juce::int64 totalSamples = 0;                      // samples analysed since format change
        std::vector<float> rawL, rawR;                     // raw history ring
        int rawCapacity = 1;
        WaveLevel level1, level2;

        std::vector<float> histM, histS;                   // kHistoryLength rings
        juce::int64 histTotal = 0;                         // loudness blocks pushed
        int blockLength = 0;                               // samples per loudness block

        // host timeline anchors: sample range of this analyser <-> project timeline
        struct TimelineAnchor { juce::int64 sample, timeline, length; };
        static constexpr int kAnchors = 512;
        std::vector<TimelineAnchor> anchors = std::vector<TimelineAnchor> (kAnchors);
        int anchorCount = 0, anchorWrite = 0;

        // spectrogram ring (published, guarded by lock)
        std::vector<juce::uint8> specData;          // kSpecFrames x kSpecBands
        std::vector<juce::int64> specFrameSample;   // sample index at the end of each frame's window
        juce::int64 specTotal = 0;
        std::vector<int> specBandLo, specBandHi;    // live-FFT bin range per band
        double specTopHz = 20000.0;

        // recent meter states, so meters can show what is being heard (playback sync)
        struct LevelFrame
        {
            juce::int64 sample;
            float peak[2], rms[2], momentary, shortTerm, truePeak, correlation;
            float vu[2], ppm2[2], ppm1[2];
        };
        static constexpr int kLevelFrames = 256;
        std::vector<LevelFrame> levelFrames = std::vector<LevelFrame> (kLevelFrames);
        int levelCount = 0, levelWrite = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SourceAnalyzer)
    };
}
