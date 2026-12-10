#include "PhaseCorrelator.h"

namespace am::dsp
{
void PhaseCorrelator::prepare (double newSampleRate)
{
    sampleRate = newSampleRate;
    fft = std::make_unique<juce::dsp::FFT> (kOrder + 1);

    const int n2 = kFrame * 2;
    window.resize (kFrame);

    for (int i = 0; i < kFrame; ++i)
        window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) (kFrame - 1));

    ringA.assign (kFrame, 0.0f);
    ringB.assign (kFrame, 0.0f);
    bufA.assign ((size_t) n2, {});
    bufB.assign ((size_t) n2, {});
    work.assign ((size_t) n2, {});
    timeDomain.assign ((size_t) n2, {});
    crossAvg.assign ((size_t) n2, {});
    autoA.assign ((size_t) n2, 0.0);
    autoB.assign ((size_t) n2, 0.0);

    reset();
}

void PhaseCorrelator::reset()
{
    std::fill (ringA.begin(), ringA.end(), 0.0f);
    std::fill (ringB.begin(), ringB.end(), 0.0f);
    std::fill (crossAvg.begin(), crossAvg.end(), std::complex<double>());
    std::fill (autoA.begin(), autoA.end(), 0.0);
    std::fill (autoB.begin(), autoB.end(), 0.0);
    ringPos = filled = sinceCompute = 0;
    haveAverage = false;
    result = {};
}

void PhaseCorrelator::push (const float* a, const float* b, int numSamples) noexcept
{
    if (ringA.empty())
        return;

    for (int i = 0; i < numSamples; ++i)
    {
        ringA[(size_t) ringPos] = a[i];
        ringB[(size_t) ringPos] = b[i];
        ringPos = (ringPos + 1) % kFrame;
    }

    filled = juce::jmin (kFrame, filled + numSamples);
    sinceCompute += numSamples;
}

void PhaseCorrelator::compute()
{
    if (fft == nullptr || filled < kFrame || sinceCompute < kFrame / 8)
        return;

    sinceCompute = 0;
    const int n2 = kFrame * 2;

    // windowed, zero-padded frames (oldest .. newest)
    double energyA = 0.0, energyB = 0.0;

    for (int i = 0; i < n2; ++i)
    {
        if (i < kFrame)
        {
            const auto idx = (size_t) ((ringPos + i) % kFrame);
            const float a = ringA[idx] * window[(size_t) i], b = ringB[idx] * window[(size_t) i];
            bufA[(size_t) i] = { a, 0.0f };
            bufB[(size_t) i] = { b, 0.0f };
            energyA += (double) a * a;
            energyB += (double) b * b;
        }
        else
        {
            bufA[(size_t) i] = bufB[(size_t) i] = {};
        }
    }

    // silence on either side: nothing to learn from this frame
    if (energyA < 1.0e-9 * kFrame || energyB < 1.0e-9 * kFrame)
        return;

    fft->perform (bufA.data(), work.data(), false);
    std::swap (bufA, work);
    fft->perform (bufB.data(), work.data(), false);
    std::swap (bufB, work);

    // exponential average over ~8 frames (~2 s at 48 kHz)
    const double alpha = haveAverage ? 0.12 : 1.0;
    haveAverage = true;

    for (int k = 0; k < n2; ++k)
    {
        const std::complex<double> A ((double) bufA[(size_t) k].real(), (double) bufA[(size_t) k].imag());
        const std::complex<double> B ((double) bufB[(size_t) k].real(), (double) bufB[(size_t) k].imag());
        crossAvg[(size_t) k] += alpha * (std::conj (A) * B - crossAvg[(size_t) k]);
        autoA[(size_t) k] += alpha * (std::norm (A) - autoA[(size_t) k]);
        autoB[(size_t) k] += alpha * (std::norm (B) - autoB[(size_t) k]);
    }

    const int maxLag = juce::jmin (kFrame / 2 - 1, juce::roundToInt (kMaxLagSeconds * sampleRate));
    const auto lagIndex = [] (int lag) { return (size_t) ((lag + 2 * kFrame) % (2 * kFrame)); };

    // GCC-PHAT for the delay
    for (int k = 0; k < n2; ++k)
    {
        const auto c = crossAvg[(size_t) k];
        const double mag = std::abs (c);
        const auto w = mag > 1.0e-20 ? c / mag : std::complex<double>();
        work[(size_t) k] = { (float) w.real(), (float) w.imag() };
    }

    fft->perform (work.data(), timeDomain.data(), true);

    int bestLag = 0;
    float best = -1.0f;

    for (int lag = -maxLag; lag <= maxLag; ++lag)
    {
        const float v = std::abs (timeDomain[lagIndex (lag)].real());

        if (v > best)
        {
            best = v;
            bestLag = lag;
        }
    }

    double delay = bestLag;

    if (bestLag > -maxLag && bestLag < maxLag)
    {
        const double ym = std::abs (timeDomain[lagIndex (bestLag - 1)].real());
        const double y0 = std::abs (timeDomain[lagIndex (bestLag)].real());
        const double yp = std::abs (timeDomain[lagIndex (bestLag + 1)].real());
        const double denom = ym - 2.0 * y0 + yp;

        if (std::abs (denom) > 1.0e-12)
            delay += juce::jlimit (-0.5, 0.5, 0.5 * (ym - yp) / denom);
    }

    // plain normalised cross-correlation for polarity / strength and the curve
    double sumA = 0.0, sumB = 0.0;

    for (int k = 0; k < n2; ++k)
    {
        const auto c = crossAvg[(size_t) k];
        work[(size_t) k] = { (float) c.real(), (float) c.imag() };
        sumA += autoA[(size_t) k];
        sumB += autoB[(size_t) k];
    }

    fft->perform (work.data(), timeDomain.data(), true);

    // inverse transform of the auto-spectra at lag 0 == their sums / n2 (same scaling as above)
    const double norm = std::sqrt ((sumA / n2) * (sumB / n2));

    if (norm <= 0.0)
        return;

    result.valid = true;
    result.maxLag = maxLag;
    result.delaySamples = delay;
    result.coefficient = (float) juce::jlimit (-1.0, 1.0, (double) timeDomain[lagIndex (bestLag)].real() / norm);
    result.curve.resize (kCurvePoints);

    for (int p = 0; p < kCurvePoints; ++p)
    {
        const int lag = juce::roundToInt (-maxLag + 2.0 * maxLag * p / (kCurvePoints - 1));
        result.curve[(size_t) p] = (float) juce::jlimit (-1.0, 1.0, (double) timeDomain[lagIndex (lag)].real() / norm);
    }
}
}
