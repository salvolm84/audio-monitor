#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace am::dsp
{
    /** Long-term average of power spectra, for reading the tonal profile of a source.

        - windowSeconds > 0: sliding window, kept as sub-blocks of >= window/16 so memory
          is constant whatever the window. The newest blocks are included until they cover
          the window (the average spans window .. window + one block).
        - windowSeconds < 0: cumulative ("infinite") average since the last reset.
        - Frames flagged silent (below the gate) advance time but add no energy, so
          pauses and a stopped transport don't pull the profile down.

        Averaging is done on linear power, never on dB values.
    */
    class SpectrumAverager
    {
    public:
        static constexpr int kSubBlocks = 16;           // block length = window / kSubBlocks
        static constexpr int kMaxBlocks = kSubBlocks + 4;

        /** Resets the average if the window or the bin count changed. */
        void configure (double newWindowSeconds, int newNumBins)
        {
            if (std::abs (newWindowSeconds - windowSeconds) < 1.0e-9 && newNumBins == numBins)
                return;

            windowSeconds = newWindowSeconds;
            numBins = newNumBins;
            reset();
        }

        void reset()
        {
            const auto n = (size_t) std::max (0, numBins);

            cumulative.assign (n, 0.0);
            cumulativeFrames = 0.0;
            cumulativeSeconds = 0.0;

            blockSum.assign (kMaxBlocks, std::vector<float> (n, 0.0f));
            blockFrames.assign (kMaxBlocks, 0);
            blockSeconds.assign (kMaxBlocks, 0.0);
            blockElapsed.assign (kMaxBlocks, 0.0);
            current.assign (n, 0.0f);
            currentFrames = 0;
            currentElapsed = currentSeconds = 0.0;
            writeIndex = filled = 0;
        }

        bool isEnabled() const noexcept    { return std::abs (windowSeconds) > 1.0e-9 && numBins > 0; }
        bool isCumulative() const noexcept { return windowSeconds < 0.0; }

        /** power: linear power per bin (numBins values); frameSeconds: time the frame stands for. */
        void addFrame (const float* power, double frameSeconds, bool silent)
        {
            if (! isEnabled())
                return;

            if (isCumulative())
            {
                if (! silent)
                {
                    for (int k = 0; k < numBins; ++k)
                        cumulative[(size_t) k] += power[k];

                    cumulativeFrames += 1.0;
                    cumulativeSeconds += frameSeconds;
                }

                return;
            }

            if (! silent)
            {
                for (int k = 0; k < numBins; ++k)
                    current[(size_t) k] += power[k];

                ++currentFrames;
                currentSeconds += frameSeconds;
            }

            currentElapsed += frameSeconds;

            if (currentElapsed >= windowSeconds / kSubBlocks)
            {
                std::swap (blockSum[(size_t) writeIndex], current);
                blockFrames[(size_t) writeIndex] = currentFrames;
                blockSeconds[(size_t) writeIndex] = currentSeconds;
                blockElapsed[(size_t) writeIndex] = currentElapsed;
                writeIndex = (writeIndex + 1) % kMaxBlocks;
                filled = std::min (filled + 1, kMaxBlocks);

                std::fill (current.begin(), current.end(), 0.0f);
                currentFrames = 0;
                currentElapsed = currentSeconds = 0.0;
            }
        }

        /** Average in dB per bin. Returns false while there is nothing to average. */
        bool getAverageDb (std::vector<float>& out, float floorDb) const
        {
            out.resize ((size_t) std::max (0, numBins));

            if (! isEnabled())
                return false;

            const double floorPower = std::pow (10.0, floorDb / 10.0);

            if (isCumulative())
            {
                if (cumulativeFrames <= 0.0)
                    return false;

                for (int k = 0; k < numBins; ++k)
                    out[(size_t) k] = toDb (cumulative[(size_t) k] / cumulativeFrames, floorPower, floorDb);

                return true;
            }

            const int used = blocksInWindow();
            int frames = currentFrames;

            for (int i = 0; i < used; ++i)
                frames += blockFrames[blockIndex (i)];

            if (frames == 0)
                return false;

            for (int k = 0; k < numBins; ++k)
            {
                double sum = current[(size_t) k];

                for (int i = 0; i < used; ++i)
                    sum += blockSum[blockIndex (i)][(size_t) k];

                out[(size_t) k] = toDb (sum / frames, floorPower, floorDb);
            }

            return true;
        }

        /** Audible (non-silent) time contained in the current average. */
        double getAveragedSeconds() const noexcept
        {
            if (isCumulative())
                return cumulativeSeconds;

            double s = currentSeconds;
            const int used = blocksInWindow();

            for (int i = 0; i < used; ++i)
                s += blockSeconds[blockIndex (i)];

            return s;
        }

    private:
        /** i = 0 is the newest complete block. */
        size_t blockIndex (int i) const noexcept   { return (size_t) ((writeIndex - 1 - i + 2 * kMaxBlocks) % kMaxBlocks); }

        /** How many of the newest blocks are needed to cover the window (with the partial block). */
        int blocksInWindow() const noexcept
        {
            double covered = currentElapsed;
            int used = 0;

            while (used < filled && covered < windowSeconds - 1.0e-9)
                covered += blockElapsed[blockIndex (used++)];

            return used;
        }

        static float toDb (double power, double floorPower, float floorDb) noexcept
        {
            return power > floorPower ? (float) (10.0 * std::log10 (power)) : floorDb;
        }

        double windowSeconds = 0.0;
        int numBins = 0;

        std::vector<double> cumulative;
        double cumulativeFrames = 0.0, cumulativeSeconds = 0.0;

        std::vector<std::vector<float>> blockSum;
        std::vector<int> blockFrames;
        std::vector<double> blockSeconds, blockElapsed;
        std::vector<float> current;
        int currentFrames = 0;
        double currentElapsed = 0.0, currentSeconds = 0.0;
        int writeIndex = 0, filled = 0;
    };
}
