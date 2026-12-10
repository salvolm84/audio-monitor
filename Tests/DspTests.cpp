// Headless checks for the loudness / true-peak DSP and the shared bus.
// Reference values follow EBU Tech 3341 / 3342 test cases (stereo 1 kHz sines).

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include "Monitor/Dsp/LoudnessMeter.h"
#include "Monitor/Dsp/TruePeakDetector.h"
#include "Shared/SharedBus.h"
#include "Monitor/SourceAnalyzer.h"
#include "Monitor/VirtualMixer.h"
#include "Monitor/Dsp/PhaseCorrelator.h"

#include <cstdio>
#include <vector>

using namespace am;

static int failures = 0;

static void expectNear (const char* name, double actual, double expected, double tolerance)
{
    const bool ok = std::abs (actual - expected) <= tolerance;
    std::printf ("[%s] %-48s %9.3f  (expected %.2f +/- %.2f)\n", ok ? " OK " : "FAIL", name, actual, expected, tolerance);

    if (! ok)
        ++failures;
}

static void expectTrue (const char* name, bool condition)
{
    std::printf ("[%s] %s\n", condition ? " OK " : "FAIL", name);

    if (! condition)
        ++failures;
}

struct Segment { double dbfs, seconds; };

/** Feeds stereo 1 kHz sine segments through the meter in 512-sample blocks. */
static void runSine (dsp::LoudnessMeter& meter, double sampleRate, std::initializer_list<Segment> segments)
{
    std::vector<float> l (512), r (512);
    const float* chans[2] = { l.data(), r.data() };
    double phase = 0.0;
    const double inc = 2.0 * juce::MathConstants<double>::pi * 1000.0 / sampleRate;

    for (const auto& seg : segments)
    {
        const double amp = std::pow (10.0, seg.dbfs / 20.0);
        auto remaining = (juce::int64) std::llround (seg.seconds * sampleRate);

        while (remaining > 0)
        {
            const int n = (int) juce::jmin<juce::int64> (512, remaining);

            for (int i = 0; i < n; ++i)
            {
                l[(size_t) i] = r[(size_t) i] = (float) (amp * std::sin (phase));
                phase += inc;
            }

            meter.process (chans, 2, n);
            remaining -= n;
        }
    }
}

int main()
{
    // --- EBU 3341 case 1: -23 dBFS stereo sine reads -23 LUFS (M, S, I) at several rates
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        dsp::LoudnessMeter m;
        m.prepare (sr, 2);
        runSine (m, sr, { { -23.0, 20.0 } });

        const auto tag = juce::String ((int) sr) + " Hz";
        expectNear (("Momentary  -23 dBFS @ " + tag).toRawUTF8(), m.getMomentary(), -23.0, 0.1);
        expectNear (("Short-term -23 dBFS @ " + tag).toRawUTF8(), m.getShortTerm(), -23.0, 0.1);
        expectNear (("Integrated -23 dBFS @ " + tag).toRawUTF8(), m.getIntegrated(), -23.0, 0.1);
    }

    // --- EBU 3341 case 3: relative gate drops the -36 dBFS sections
    {
        dsp::LoudnessMeter m;
        m.prepare (48000.0, 2);
        runSine (m, 48000.0, { { -36.0, 10.0 }, { -23.0, 60.0 }, { -36.0, 10.0 } });
        expectNear ("Integrated, gated (3341 case 3)", m.getIntegrated(), -23.0, 0.1);
    }

    // --- EBU 3341 case 5: -26 / -20 / -26 dBFS -> -23 LUFS
    {
        dsp::LoudnessMeter m;
        m.prepare (48000.0, 2);
        runSine (m, 48000.0, { { -26.0, 20.0 }, { -20.0, 20.1 }, { -26.0, 20.0 } });
        expectNear ("Integrated (3341 case 5)", m.getIntegrated(), -23.0, 0.1);
    }

    // --- EBU 3342 case 1 & 2: loudness range
    {
        dsp::LoudnessMeter m;
        m.prepare (48000.0, 2);
        runSine (m, 48000.0, { { -20.0, 20.0 }, { -30.0, 20.0 } });
        expectNear ("LRA (3342 case 1)", m.getLoudnessRange(), 10.0, 1.0);
    }
    {
        dsp::LoudnessMeter m;
        m.prepare (48000.0, 2);
        runSine (m, 48000.0, { { -20.0, 20.0 }, { -15.0, 20.0 } });
        expectNear ("LRA (3342 case 2)", m.getLoudnessRange(), 5.0, 1.0);
    }

    // --- reset clears integrated but keeps momentary running
    {
        dsp::LoudnessMeter m;
        m.prepare (48000.0, 2);
        runSine (m, 48000.0, { { -23.0, 5.0 } });
        m.resetGated();
        expectTrue ("resetGated clears integrated", m.getIntegrated() <= -99.0f);
        expectNear ("momentary survives reset", m.getMomentary(), -23.0, 0.1);
    }

    // --- true peak: fs/4 sine at 45 deg has samples at 0.707 but a true peak of 1.0
    {
        dsp::TruePeakDetector tp;
        std::vector<float> x (4800);

        for (size_t i = 0; i < x.size(); ++i)
            x[i] = (float) std::sin (juce::MathConstants<double>::halfPi * (double) i + juce::MathConstants<double>::pi / 4.0);

        const float samplePeak = juce::FloatVectorOperations::findMaximum (x.data(), (int) x.size());
        const float truePeak = tp.process (x.data(), (int) x.size());
        expectNear ("sample peak of fs/4 sine (dBFS)", juce::Decibels::gainToDecibels (samplePeak), -3.01, 0.05);
        expectNear ("true peak of fs/4 sine (dBTP)", juce::Decibels::gainToDecibels (truePeak), 0.0, 0.5);
    }

    // --- analyser history: pyramid levels, raw access, loudness timeline
    {
        SourceAnalyzer an (0, 1);
        an.setFormat (48000.0, 2);

        // 10 s: L = +0.5 / R = -0.5 for 5 s, then L = -0.25 / R = +0.25; fed in 100 ms chunks
        std::vector<float> l (4800), r (4800);
        const float* chans[2] = { l.data(), r.data() };
        juce::int64 now = 1000;

        for (int chunk = 0; chunk < 100; ++chunk)
        {
            const float v = chunk < 50 ? 0.5f : -0.25f;
            std::fill (l.begin(), l.end(), v);
            std::fill (r.begin(), r.end(), -v);
            an.process (chans, 2, 4800);
            an.update (now += 100);
        }

        SourceSnapshot snap;
        an.getSnapshot (snap, 0);
        expectTrue ("timeline counts every sample", snap.newestSample == 480000);

        std::vector<WaveColumn> cols;
        an.getWaveColumns (0.0, 4800.0, 100, cols);   // coarse level (1024-sample buckets)
        expectTrue ("coarse columns: first half +0.5 / -0.5",
                    cols[10].valid && juce::approximatelyEqual (cols[10].mx[0], 0.5f) && juce::approximatelyEqual (cols[10].mn[1], -0.5f));
        expectTrue ("coarse columns: second half -0.25",
                    cols[80].valid && juce::approximatelyEqual (cols[80].mn[0], -0.25f) && juce::approximatelyEqual (cols[80].mx[0], -0.25f));
        expectTrue ("transition column spans both values",
                    cols[49].valid && juce::approximatelyEqual (cols[49].mx[0], 0.5f) && cols[50].valid);

        an.getWaveColumns (470000.0, 512.0, 30, cols);  // mid level (64-sample buckets)
        expectTrue ("mid columns valid up to the newest sample, invalid after",
                    cols[0].valid && cols[19].valid && ! cols[25].valid);

        an.getWaveColumns (0.0, 8.0, 10, cols);         // raw requested but too old -> falls back to a coarser level
        expectTrue ("old fine-zoom columns fall back to a coarser level", cols[0].valid && juce::approximatelyEqual (cols[0].mx[0], 0.5f));

        float rl[20], rr[20];
        an.getRawSamples (480000 - 10, 20, rl, rr);
        expectTrue ("raw samples: valid history, NaN beyond the newest",
                    juce::approximatelyEqual (rl[0], -0.25f) && juce::approximatelyEqual (rr[9], 0.25f) && std::isnan (rl[10]));

        std::vector<LoudnessPoint> pts;
        an.getLoudnessPoints (0.0, 480000.0, 1000, pts);
        expectTrue ("one loudness point per 100 ms block", pts.size() == 100);
        expectTrue ("loudness blocks sit on the sample timeline",
                    ! pts.empty() && juce::approximatelyEqual (pts.front().sample, 4800.0) && juce::approximatelyEqual (pts.back().sample, 480000.0));
        expectTrue ("DC is removed by K-weighting (momentary reads silent)", pts[30].momentary < -70.0f);

        an.getLoudnessPoints (0.0, 480000.0, 10, pts);
        expectTrue ("loudness points are decimated to the requested count", pts.size() == 10);
    }

    // --- average spectrum (tonal profile)
    {
        constexpr int bins = 4;
        const float p1[bins] = { 1.0f, 0.1f, 0.01f, 0.001f };   //   0 / -10 / -20 / -30 dB
        const float p2[bins] = { 0.01f, 0.01f, 0.01f, 0.01f };  // -20 dB flat
        std::vector<float> avg;

        dsp::SpectrumAverager cumulative;
        cumulative.configure (-1.0, bins);

        for (int i = 0; i < 10; ++i) cumulative.addFrame (p1, 0.05, false);
        for (int i = 0; i < 10; ++i) cumulative.addFrame (p2, 0.05, false);

        cumulative.getAverageDb (avg, -140.0f);
        expectNear ("cumulative average is a power average (bin 0)", avg[0], 10.0 * std::log10 ((1.0 + 0.01) / 2.0), 0.01);
        expectNear ("cumulative average counts audible time", cumulative.getAveragedSeconds(), 1.0, 1.0e-9);

        for (int i = 0; i < 50; ++i) cumulative.addFrame (p2, 0.05, true);   // silent frames
        cumulative.getAverageDb (avg, -140.0f);
        expectNear ("silent frames don't change the average", avg[0], 10.0 * std::log10 ((1.0 + 0.01) / 2.0), 0.01);

        dsp::SpectrumAverager sliding;
        sliding.configure (1.0, bins);

        for (int i = 0; i < 40; ++i) sliding.addFrame (p1, 0.05, false);   // 2 s of p1
        for (int i = 0; i < 40; ++i) sliding.addFrame (p2, 0.05, false);   // then 2 s of p2

        sliding.getAverageDb (avg, -140.0f);
        expectNear ("1 s sliding window forgets older audio", avg[0], -20.0, 0.01);
        expectNear ("sliding window covers about the window length", sliding.getAveragedSeconds(), 1.0, 0.07);

        sliding.configure (3.0, bins);
        expectTrue ("changing the window restarts the average", ! sliding.getAverageDb (avg, -140.0f));
    }

    // --- analyser: out-of-phase stereo no longer cancels; silence is gated out of the profile
    {
        SourceAnalyzer an (1, 1);
        an.setFormat (48000.0, 2);

        std::vector<float> l (2400), r (2400);
        const float* chans[2] = { l.data(), r.data() };
        juce::int64 now = 1000;
        double phase = 0.0;
        const SpectrumAverageConfig config { -1.0, false };

        for (int chunk = 0; chunk < 40; ++chunk)   // 2 s of 1 kHz at -6 dBFS, R = -L
        {
            for (size_t i = 0; i < l.size(); ++i)
            {
                l[i] = 0.5f * (float) std::sin (phase);
                r[i] = -l[i];
                phase += 2.0 * juce::MathConstants<double>::pi * 1000.0 / 48000.0;
            }

            an.process (chans, 2, (int) l.size());
            an.update (now += 50, config);
        }

        SourceSnapshot snap;
        an.getSnapshot (snap, SourceSnapshot::spectrum);

        const auto peakNear1k = [] (const std::vector<float>& v, double binHz)
        {
            const int centre = juce::roundToInt (1000.0 / binHz);
            float best = -200.0f;

            for (int k = centre - 3; k <= centre + 3; ++k)
                best = juce::jmax (best, v[(size_t) k]);

            return best;
        };

        expectTrue ("average spectrum available on its finer grid",
                    snap.averageEnabled && snap.spectrumAvgDb.size() == 8193 && snap.spectrumAvgBinHz < 3.0);
        expectNear ("out-of-phase 1 kHz shows at -6 dB (average)", peakNear1k (snap.spectrumAvgDb, snap.spectrumAvgBinHz), -6.0, 1.5);
        const float before = peakNear1k (snap.spectrumAvgDb, snap.spectrumAvgBinHz);

        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);

        for (int chunk = 0; chunk < 40; ++chunk)   // 2 s of silence
        {
            an.process (chans, 2, (int) l.size());
            an.update (now += 50, config);
        }

        an.getSnapshot (snap, SourceSnapshot::spectrum);
        // only the 1-2 frames straddling the transition count; ungated it would drop by ~3 dB
        expectNear ("silence barely moves the profile (gated)", peakNear1k (snap.spectrumAvgDb, snap.spectrumAvgBinHz), before, 0.75);
        expectTrue ("live spectrum falls during silence", peakNear1k (snap.spectrumDb, snap.spectrumBinHz) < before - 20.0f);
    }

    // --- virtual track mixer
    {
        constexpr double sr = 48000.0;
        const auto signal = [] (juce::int64 t) { return (float) std::sin (2.0 * juce::MathConstants<double>::pi * 997.0 * (double) t / sr); };

        struct Feed
        {
            juce::int64 next;      // next timeline position to deliver
            float sign;
        };

        const auto deliver = [&] (VirtualMixer& mixer, int member, Feed& f, int n, bool timeline)
        {
            std::vector<float> l ((size_t) n), r ((size_t) n);

            for (int i = 0; i < n; ++i)
                l[(size_t) i] = r[(size_t) i] = f.sign * signal (f.next + i);

            const float* chans[2] = { l.data(), r.data() };
            const std::vector<TimelineSegment> segs { { 0, n, timeline, f.next } };
            mixer.ingest (member, chans, 2, n, segs);
            f.next += n;
        };

        std::vector<float> outL, outR;
        const std::vector<bool> bothPresent { true, true };

        // 1) timeline alignment: A and -A delivered in different chunk sizes, B starting 3 ticks late
        {
            VirtualMixer mixer;
            mixer.prepare ({ 1.0f, 1.0f }, sr);
            Feed a { 100000, 1.0f }, b { 100000, -1.0f };
            float worst = 0.0f;
            juce::int64 produced = 0;

            for (int tick = 0; tick < 200; ++tick)
            {
                deliver (mixer, 0, a, 512, true);

                if (tick >= 3)
                    deliver (mixer, 1, b, 500, true);

                const int n = mixer.produce (outL, outR, bothPresent);

                for (int i = 0; i < n; ++i)
                    worst = juce::jmax (worst, std::abs (outL[(size_t) i]));

                produced += n;
            }

            expectTrue ("timeline-aligned A + (-A) cancels exactly", worst < 1.0e-5f && produced > 90000);
            expectTrue ("no resync for continuous delivery", mixer.getResyncCount() == 0);

            // 2) seek: both jump to a new timeline position
            a.next = b.next = 900000;
            worst = 0.0f;

            for (int tick = 0; tick < 50; ++tick)
            {
                deliver (mixer, 0, a, 512, true);
                deliver (mixer, 1, b, 512, true);
                const int n = mixer.produce (outL, outR, bothPresent);

                for (int i = 0; i < n; ++i)
                    worst = juce::jmax (worst, std::abs (outL[(size_t) i]));
            }

            expectTrue ("seek resyncs and stays aligned", mixer.getResyncCount() >= 1 && worst < 1.0e-5f);
        }

        // 1b) members starting at different timeline positions: the mix starts where both have data
        {
            VirtualMixer mixer;
            mixer.prepare ({ 1.0f, 1.0f }, sr);
            Feed a { 100000, 1.0f }, b { 101000, -1.0f };
            float worst = 0.0f;
            juce::int64 produced = 0;

            for (int tick = 0; tick < 60; ++tick)
            {
                deliver (mixer, 0, a, 512, true);
                deliver (mixer, 1, b, 512, true);
                const int n = mixer.produce (outL, outR, bothPresent);

                for (int i = 0; i < n; ++i)
                    worst = juce::jmax (worst, std::abs (outL[(size_t) i]));

                produced += n;
            }

            expectTrue ("mix never starts with one member alone", worst < 1.0e-5f && produced > 25000);
        }

        // 3) arrival alignment (no timeline): A + A = 2A
        {
            VirtualMixer mixer;
            mixer.prepare ({ 1.0f, 0.5f }, sr);
            Feed a { 0, 1.0f }, b { 0, 1.0f };
            std::vector<float> all;

            for (int tick = 0; tick < 50; ++tick)
            {
                deliver (mixer, 0, a, 480, false);
                deliver (mixer, 1, b, 480, false);
                mixer.produce (outL, outR, bothPresent);
                all.insert (all.end(), outL.begin(), outL.end());
            }

            float worst = 0.0f;

            for (size_t i = 0; i < all.size(); ++i)
                worst = juce::jmax (worst, std::abs (all[i] - 1.5f * signal ((juce::int64) i)));

            expectTrue ("arrival-aligned mix applies member gains", all.size() == 24000 && worst < 1.0e-5f);
        }

        // 4) a member whose relay is gone is ignored; 5) a stalled member stops holding the mix
        {
            VirtualMixer mixer;
            mixer.prepare ({ 1.0f, 1.0f }, sr);
            Feed a { 0, 1.0f };
            juce::int64 produced = 0;

            for (int tick = 0; tick < 20; ++tick)
            {
                deliver (mixer, 0, a, 512, true);
                produced += mixer.produce (outL, outR, { true, false });
            }

            expectTrue ("absent member doesn't hold the mix back", produced == 20 * 512);

            VirtualMixer stalled;
            stalled.prepare ({ 1.0f, 1.0f }, sr);
            Feed x { 0, 1.0f }, y { 0, 1.0f };
            produced = 0;

            for (int tick = 0; tick < 200; ++tick)
            {
                deliver (stalled, 0, x, 512, true);

                if (tick < 10)
                    deliver (stalled, 1, y, 512, true);   // y stops after 10 blocks

                produced += stalled.produce (outL, outR, bothPresent);
            }

            expectTrue ("stalled member: mix continues within the lead limit",
                        produced > 200 * 512 - (juce::int64) (VirtualMixer::kMaxLeadSeconds * sr) && produced < 200 * 512);
        }
    }

    // --- phase / delay between two sources
    {
        const auto run = [] (int delay, float polarity, bool lowpass)
        {
            dsp::PhaseCorrelator pc;
            pc.prepare (48000.0);
            juce::Random rng (7);
            std::vector<float> src (48000 * 3 + 1000), a (480), b (480);
            float lp = 0.0f;

            for (auto& x : src)
            {
                const float w = rng.nextFloat() * 2.0f - 1.0f;
                lp += 0.05f * (w - lp);                  // ~400 Hz one-pole: hard case for plain xcorr
                x = lowpass ? lp * 4.0f : w * 0.3f;
            }

            for (int pos = 500; pos + 480 + 500 < (int) src.size(); pos += 480)
            {
                for (int i = 0; i < 480; ++i)
                {
                    a[(size_t) i] = src[(size_t) (pos + i)];
                    b[(size_t) i] = polarity * src[(size_t) (pos + i - delay)];   // B lags A by 'delay'
                }

                pc.push (a.data(), b.data(), 480);
                pc.compute();
            }

            return pc.getResult();
        };

        const auto r1 = run (37, 1.0f, false);
        expectNear ("delay of B behind A (white noise, samples)", r1.delaySamples, 37.0, 0.25);
        expectTrue ("in-phase correlation is strong and positive", r1.valid && r1.coefficient > 0.9f);

        const auto r2 = run (-12, -1.0f, true);
        expectNear ("B ahead of A (lowpassed noise, samples)", r2.delaySamples, -12.0, 0.25);
        expectTrue ("polarity inversion detected", r2.coefficient < -0.9f);
    }

    // --- broadcast meter ballistics (VU, PPM Type II / Type I)
    {
        const auto feed = [] (SourceAnalyzer& an, double amplitude, double seconds, juce::int64& now, float* maxPpm2, float* maxPpm1)
        {
            std::vector<float> l (48), r (48);
            const float* chans[2] = { l.data(), r.data() };
            static double phase = 0.0;

            for (int block = 0; block < juce::roundToInt (seconds * 1000.0); ++block)   // 1 ms blocks
            {
                for (int i = 0; i < 48; ++i)
                {
                    l[(size_t) i] = r[(size_t) i] = (float) (amplitude * std::sin (phase));
                    phase += 2.0 * juce::MathConstants<double>::pi * 1000.0 / 48000.0;
                }

                an.process (chans, 2, 48);
                an.update (now += 1);

                SourceSnapshot snap;
                an.getSnapshot (snap, 0);

                if (maxPpm2 != nullptr) *maxPpm2 = juce::jmax (*maxPpm2, snap.ppm2Db[0]);
                if (maxPpm1 != nullptr) *maxPpm1 = juce::jmax (*maxPpm1, snap.ppm1Db[0]);
            }
        };

        const double amp = std::pow (10.0, -15.0 / 20.0);   // sine peak -15 dBFS = RMS -18 dBFS
        juce::int64 now = 1000;

        SourceAnalyzer steady (2, 1);
        steady.setFormat (48000.0, 2);
        feed (steady, amp, 2.0, now, nullptr, nullptr);
        SourceSnapshot snap;
        steady.getSnapshot (snap, 0);
        expectNear ("VU reads sine RMS (-18 dBFS -> 0 VU)", snap.vuDb[0], -18.0, 0.3);
        expectNear ("PPM Type II reads sine peak on steady tone", snap.ppm2Db[0], -15.0, 0.3);

        SourceAnalyzer burst (3, 1);
        burst.setFormat (48000.0, 2);
        float max2 = -100.0f, max1 = -100.0f;
        feed (burst, 0.0, 0.5, now, nullptr, nullptr);
        feed (burst, amp, 0.010, now, &max2, nullptr);
        expectNear ("PPM Type II: 10 ms burst reads ~4 dB low", max2 - (-15.0f), -4.0, 1.0);

        SourceAnalyzer burst1 (4, 1);
        burst1.setFormat (48000.0, 2);
        feed (burst1, 0.0, 0.5, now, nullptr, nullptr);
        feed (burst1, amp, 0.005, now, nullptr, &max1);
        expectNear ("PPM Type I: 5 ms burst reads ~2 dB low", max1 - (-15.0f), -2.0, 1.0);
    }

    // --- shared bus round-trip
    {
        BusWriter a, b;
        expectTrue ("bus available", a.isBusAvailable());

        a.setFormat (48000.0, 2);
        b.setFormat (44100.0, 1);
        const bool connected = a.connect (SlotMeta::make ("Test A", "test-a")) && b.connect (SlotMeta::make ("Test B", "test-b"));
        expectTrue ("two writers connect", connected);
        expectTrue ("writers get distinct slots", a.getSlotIndex() != b.getSlotIndex());

        juce::SharedResourcePointer<SharedBus> bus;
        auto& slot = *bus->getSlot (a.getSlotIndex());

        SlotMeta meta;
        expectTrue ("meta readable", readSlotMeta (slot.header, meta) && meta.label == "Test A" && meta.instanceId == "test-a");
        expectTrue ("id seen as used by the other writer", b.isInstanceIdUsedElsewhere ("test-a") && ! a.isInstanceIdUsedElsewhere ("test-a"));

        BusReadCursor cursor;
        cursor.generation = bus::ownershipGeneration (slot.header.ownership.load());
        cursor.readPos = slot.header.writePos.load();

        // write 3 blocks of a ramp that wraps nowhere special, then read back
        std::vector<float> l (1000), r (1000);

        for (int blk = 0; blk < 3; ++blk)
        {
            for (int i = 0; i < 1000; ++i)
            {
                l[(size_t) i] = (float) (blk * 1000 + i);
                r[(size_t) i] = -(float) (blk * 1000 + i);
            }

            const float* chans[2] = { l.data(), r.data() };
            a.write (chans, 2, 1000);
        }

        std::vector<float> outL (4096), outR (4096);
        float* dest[2] = { outL.data(), outR.data() };
        const int n = readSlotFrames (slot, cursor, dest, 2, 4096);

        bool match = n == 3000;

        for (int i = 0; i < n && match; ++i)
            match = juce::exactlyEqual (outL[(size_t) i], (float) i) && juce::exactlyEqual (outR[(size_t) i], -(float) i);

        expectTrue ("audio round-trips through the ring", match);
        expectTrue ("nothing left to read", readSlotFrames (slot, cursor, dest, 2, 4096) == 0);

        const int idx = a.getSlotIndex();
        a.disconnect();
        expectTrue ("disconnect frees the slot",
                    bus::ownershipState (bus->getSlot (idx)->header.ownership.load()) == bus::slotFree);
        b.disconnect();
    }

    std::printf ("\n%s (%d failure%s)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
