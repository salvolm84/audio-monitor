#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace am::dsp
{
    /** ITU-R BS.1770-4 / EBU R128 loudness meter (mono or stereo).

        - Momentary (400 ms), Short-term (3 s), Integrated (gated), Loudness Range
          (EBU Tech 3342), max momentary / short-term.
        - Gating blocks are produced every 100 ms (75 % overlap), integrated and
          LRA use 0.1 LU histograms so memory stays constant for any duration.
    */
    class LoudnessMeter
    {
    public:
        static constexpr float kSilence = -100.0f;

        void prepare (double sampleRate, int numChannels);
        void process (const float* const* channels, int numChannels, int numSamples) noexcept;

        /** Clears integrated / LRA / maxima (momentary & short-term keep running). */
        void resetGated() noexcept;

        /** Number of 100 ms blocks completed since last call. */
        int takeNewBlocks() noexcept            { const int n = newBlocks; newBlocks = 0; return n; }

        /** Momentary / short-term value of a recent block (ago = 0 is the newest, < kRecentBlocks). */
        void getRecentBlock (int ago, float& momentaryOut, float& shortTermOut) const noexcept
        {
            const auto& b = recentBlocks[(size_t) ((recentWrite - 1 - ago + 2 * kRecentBlocks) % kRecentBlocks)];
            momentaryOut = b[0];
            shortTermOut = b[1];
        }

        static constexpr int kRecentBlocks = 64;

        /** Samples per 100 ms gating step (block b ends at sample (b + 1) * blockLength). */
        int getBlockLength() const noexcept     { return subBlockLength; }

        float getMomentary() const noexcept     { return momentary; }
        float getShortTerm() const noexcept     { return shortTerm; }
        float getMaxMomentary() const noexcept  { return maxMomentary; }
        float getMaxShortTerm() const noexcept  { return maxShortTerm; }
        float getIntegrated() const noexcept;
        float getLoudnessRange() const noexcept;

        static float energyToLufs (double energy) noexcept
        {
            return energy > 1.0e-20 ? (float) (-0.691 + 10.0 * std::log10 (energy)) : kSilence;
        }

    private:
        struct Biquad
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
            double z1 = 0, z2 = 0;

            double process (double x) noexcept
            {
                const double y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }

            void reset() noexcept   { z1 = z2 = 0; }
        };

        struct Histogram
        {
            static constexpr double kMinLufs = -70.0, kStep = 0.1;
            static constexpr int kNumBins = 800;   // -70 .. +10 LUFS

            std::vector<uint64_t> counts = std::vector<uint64_t> (kNumBins, 0);
            std::vector<double> energies = std::vector<double> (kNumBins, 0.0);

            static int binFor (double lufs) noexcept;
            static double binCentre (int bin) noexcept   { return kMinLufs + (bin + 0.5) * kStep; }

            void add (double energy, float lufs) noexcept;
            void clear() noexcept;
        };

        void pushSubBlock (double energy) noexcept;

        int channels = 2;
        std::array<Biquad, 2> shelf, highPass;

        int subBlockLength = 4800, subBlockPos = 0;
        double subBlockAccum = 0.0;

        static constexpr int kShortTermBlocks = 30;
        std::array<double, kShortTermBlocks> subBlocks {};
        int subWrite = 0, subFilled = 0;

        float momentary = kSilence, shortTerm = kSilence;
        float maxMomentary = kSilence, maxShortTerm = kSilence;
        int newBlocks = 0;
        std::array<std::array<float, 2>, kRecentBlocks> recentBlocks {};
        int recentWrite = 0;

        Histogram gatingBlocks, shortTermBlocks;
    };
}
