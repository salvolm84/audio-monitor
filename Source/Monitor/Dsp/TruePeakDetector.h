#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace am::dsp
{
    /** 4x oversampling inter-sample peak detector (BS.1770-4 Annex 2 style),
        using a 48-tap windowed-sinc polyphase interpolator. */
    class TruePeakDetector
    {
    public:
        static constexpr int kPhases = 4, kTapsPerPhase = 12;

        TruePeakDetector()
        {
            constexpr int n = kPhases * kTapsPerPhase;
            constexpr double pi = 3.14159265358979323846;
            const double centre = (n - 1) * 0.5;
            double h[n];
            double sum = 0.0;

            for (int i = 0; i < n; ++i)
            {
                const double t = (i - centre) / kPhases;
                const double sinc = std::abs (t) < 1.0e-9 ? 1.0 : std::sin (pi * t) / (pi * t);
                const double w = 0.42 - 0.5 * std::cos (2.0 * pi * (i + 0.5) / n)
                                      + 0.08 * std::cos (4.0 * pi * (i + 0.5) / n);   // Blackman
                h[i] = sinc * w;
                sum += h[i];
            }

            for (int p = 0; p < kPhases; ++p)
                for (int k = 0; k < kTapsPerPhase; ++k)
                    coeffs[(size_t) p][(size_t) k] = (float) (h[k * kPhases + p] * kPhases / sum);
        }

        void reset() noexcept
        {
            history.fill (0.0f);
            pos = 0;
        }

        /** Returns the max absolute (interpolated) value of this block. */
        float process (const float* x, int numSamples) noexcept
        {
            float peak = 0.0f;

            for (int i = 0; i < numSamples; ++i)
            {
                pos = (pos + kTapsPerPhase - 1) % kTapsPerPhase;
                history[(size_t) pos] = history[(size_t) (pos + kTapsPerPhase)] = x[i];

                const float* hist = &history[(size_t) pos];   // hist[k] == x[n-k]

                for (int p = 0; p < kPhases; ++p)
                {
                    float y = 0.0f;
                    const auto& c = coeffs[(size_t) p];

                    for (int k = 0; k < kTapsPerPhase; ++k)
                        y += c[(size_t) k] * hist[k];

                    peak = std::max (peak, std::abs (y));
                }

                peak = std::max (peak, std::abs (x[i]));
            }

            return peak;
        }

    private:
        std::array<std::array<float, kTapsPerPhase>, kPhases> coeffs {};
        std::array<float, kTapsPerPhase * 2> history {};   // mirrored for contiguous reads
        int pos = 0;
    };
}
