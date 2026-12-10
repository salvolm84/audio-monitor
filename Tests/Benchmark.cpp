// Analysis-engine cost per source: how much of one CPU core it takes to analyse
// one second of stereo 48 kHz audio, for different feature combinations.
//   AMBench [numSources]

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include "Monitor/SourceAnalyzer.h"
#include "Monitor/VirtualMixer.h"

#include <cstdio>

using namespace am;

namespace
{
    struct Result { double coreFraction; };

    Result run (int numSources, double seconds, const SpectrumAverageConfig& avg, bool phase)
    {
        std::vector<std::unique_ptr<SourceAnalyzer>> analyzers;

        for (int i = 0; i < numSources; ++i)
        {
            analyzers.push_back (std::make_unique<SourceAnalyzer> (i, 1));
            analyzers.back()->setFormat (48000.0, 2);
        }

        juce::Random rng (1);
        std::vector<float> l (480), r (480);
        const float* chans[2] = { l.data(), r.data() };

        for (size_t i = 0; i < l.size(); ++i)
        {
            l[i] = rng.nextFloat() * 0.5f - 0.25f;
            r[i] = rng.nextFloat() * 0.5f - 0.25f;
        }

        const int ticks = juce::roundToInt (seconds * 100.0);   // engine runs every 10 ms
        juce::int64 now = 1000;
        const auto start = juce::Time::getMillisecondCounterHiRes();

        for (int t = 0; t < ticks; ++t)
        {
            now += 10;

            for (auto& a : analyzers)
            {
                if (phase)
                    a->requestPhase();

                a->process (chans, 2, 480);
                a->update (now, avg);
            }
        }

        const auto elapsed = (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0;
        return { elapsed / seconds };
    }
}

int main (int argc, char** argv)
{
    const int n = argc > 1 ? juce::jmax (1, juce::String (argv[1]).getIntValue()) : 16;
    const double seconds = 10.0;

    struct Case { const char* name; SpectrumAverageConfig avg; bool phase; };
    const Case cases[] = {
        { "meters + loudness + live FFT + spectrogram", { 0.0, false }, false },
        { "+ average spectrum (16k FFT)",               { -1.0, false }, false },
        { "+ average + phase analysis",                 { -1.0, false }, true  },
    };

    std::printf ("%d sources, %.0f s of stereo 48 kHz each\n\n", n, seconds);

    for (const auto& c : cases)
    {
        const auto r = run (n, seconds, c.avg, c.phase);
        std::printf ("  %-46s  %6.2f %% of one core total   (%5.3f %% per source)\n",
                     c.name, r.coreFraction * 100.0, r.coreFraction * 100.0 / n);
    }

    // virtual mixer: two members, real-time blocks
    {
        VirtualMixer mixer;
        mixer.prepare ({ 1.0f, 1.0f }, 48000.0);
        std::vector<float> a (480, 0.1f), outL, outR;
        const float* chans[2] = { a.data(), a.data() };
        juce::int64 tl = 0;
        const auto start = juce::Time::getMillisecondCounterHiRes();

        for (int t = 0; t < 1000 * n; ++t)
        {
            const std::vector<TimelineSegment> segs { { 0, 480, true, tl } };
            mixer.ingest (0, chans, 2, 480, segs);
            mixer.ingest (1, chans, 2, 480, segs);
            mixer.produce (outL, outR, { true, true });
            tl += 480;
        }

        const auto elapsed = (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0;
        std::printf ("  %-46s  %6.2f %% of one core per virtual track\n", "virtual mixer (2 members)",
                     elapsed / (10.0 * n) * 100.0);
    }

    return 0;
}
