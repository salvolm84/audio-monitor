#pragma once

#include <juce_dsp/juce_dsp.h>

namespace am::dsp
{
    /** Time offset and polarity between two aligned signals A and B.

        Frames of N samples are windowed and transformed; cross- and auto-spectra are
        averaged over time (~2 s). From them:
        - delay: peak of the GCC-PHAT correlation (sharp and robust for any spectrum),
          refined with parabolic interpolation; positive = B arrives later than A
        - coefficient: plain normalised cross-correlation at that lag (-1 .. +1);
          negative = B is polarity-inverted relative to A
        - curve: normalised cross-correlation over +-maxLag for display
    */
    class PhaseCorrelator
    {
    public:
        static constexpr int kOrder = 14;                 // N = 16384 frame
        static constexpr int kFrame = 1 << kOrder;
        static constexpr double kMaxLagSeconds = 0.020;   // +-20 ms
        static constexpr int kCurvePoints = 401;

        struct Result
        {
            bool valid = false;
            double delaySamples = 0.0;
            float coefficient = 0.0f;
            int maxLag = 0;
            std::vector<float> curve;   // kCurvePoints values, lag -maxLag .. +maxLag
        };

        void prepare (double sampleRate);
        void reset();

        /** Appends aligned samples of A and B. */
        void push (const float* a, const float* b, int numSamples) noexcept;

        /** Analyses the newest frame (if enough new audio) and updates the result. */
        void compute();

        const Result& getResult() const noexcept   { return result; }

    private:
        double sampleRate = 48000.0;
        std::unique_ptr<juce::dsp::FFT> fft;          // complex, 2N (zero-padded: no circular wrap)
        std::vector<float> window, ringA, ringB;
        int ringPos = 0, filled = 0, sinceCompute = 0;

        std::vector<juce::dsp::Complex<float>> bufA, bufB, work, timeDomain;
        std::vector<std::complex<double>> crossAvg;   // S_ab
        std::vector<double> autoA, autoB;             // S_aa, S_bb
        bool haveAverage = false;

        Result result;
    };
}
