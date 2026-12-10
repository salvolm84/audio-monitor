#include "LoudnessMeter.h"

#include <algorithm>

namespace am::dsp
{
static constexpr double kPi = 3.14159265358979323846;

//==============================================================================
int LoudnessMeter::Histogram::binFor (double lufs) noexcept
{
    const int bin = (int) std::floor ((lufs - kMinLufs) / kStep);
    return std::clamp (bin, 0, kNumBins - 1);
}

void LoudnessMeter::Histogram::add (double energy, float lufs) noexcept
{
    const int bin = binFor (lufs);
    ++counts[(size_t) bin];
    energies[(size_t) bin] += energy;
}

void LoudnessMeter::Histogram::clear() noexcept
{
    std::fill (counts.begin(), counts.end(), 0);
    std::fill (energies.begin(), energies.end(), 0.0);
}

//==============================================================================
void LoudnessMeter::prepare (double sampleRate, int numChannels)
{
    channels = std::clamp (numChannels, 1, 2);

    // K-weighting, coefficients derived for any sample rate (as in libebur128)
    {
        const double f0 = 1681.974450955533, gainDb = 3.999843853973347, q = 0.7071752369554196;
        const double k = std::tan (kPi * f0 / sampleRate);
        const double vh = std::pow (10.0, gainDb / 20.0);
        const double vb = std::pow (vh, 0.4996667741545416);
        const double a0 = 1.0 + k / q + k * k;

        Biquad b;
        b.b0 = (vh + vb * k / q + k * k) / a0;
        b.b1 = 2.0 * (k * k - vh) / a0;
        b.b2 = (vh - vb * k / q + k * k) / a0;
        b.a1 = 2.0 * (k * k - 1.0) / a0;
        b.a2 = (1.0 - k / q + k * k) / a0;
        shelf.fill (b);
    }

    {
        const double f0 = 38.13547087602444, q = 0.5003270373238773;
        const double k = std::tan (kPi * f0 / sampleRate);
        const double a0 = 1.0 + k / q + k * k;

        Biquad b;
        b.b0 = 1.0;
        b.b1 = -2.0;
        b.b2 = 1.0;
        b.a1 = 2.0 * (k * k - 1.0) / a0;
        b.a2 = (1.0 - k / q + k * k) / a0;
        highPass.fill (b);
    }

    subBlockLength = std::max (1, (int) std::lround (sampleRate / 10.0));
    subBlockPos = 0;
    subBlockAccum = 0.0;
    subBlocks.fill (0.0);
    subWrite = subFilled = 0;
    momentary = shortTerm = kSilence;
    newBlocks = 0;
    recentBlocks.fill ({ kSilence, kSilence });
    recentWrite = 0;

    resetGated();
}

void LoudnessMeter::resetGated() noexcept
{
    gatingBlocks.clear();
    shortTermBlocks.clear();
    maxMomentary = maxShortTerm = kSilence;
}

void LoudnessMeter::process (const float* const* data, int numChannels, int numSamples) noexcept
{
    const int nch = std::min (numChannels, channels);

    for (int i = 0; i < numSamples; ++i)
    {
        double sum = 0.0;

        for (int ch = 0; ch < nch; ++ch)
        {
            const double y = highPass[(size_t) ch].process (shelf[(size_t) ch].process ((double) data[ch][i]));
            sum += y * y;   // channel weight 1.0 for L / R / mono
        }

        subBlockAccum += sum;

        if (++subBlockPos >= subBlockLength)
        {
            pushSubBlock (subBlockAccum / subBlockLength);
            subBlockAccum = 0.0;
            subBlockPos = 0;
        }
    }
}

void LoudnessMeter::pushSubBlock (double energy) noexcept
{
    subBlocks[(size_t) subWrite] = energy;
    subWrite = (subWrite + 1) % kShortTermBlocks;
    subFilled = std::min (subFilled + 1, kShortTermBlocks);

    auto meanOfLast = [this] (int count)
    {
        double s = 0.0;

        for (int k = 1; k <= count; ++k)
            s += subBlocks[(size_t) ((subWrite - k + kShortTermBlocks) % kShortTermBlocks)];

        return s / count;
    };

    const double momentaryEnergy = meanOfLast (std::min (4, subFilled));
    const double shortTermEnergy = meanOfLast (subFilled);

    momentary = energyToLufs (momentaryEnergy);
    shortTerm = energyToLufs (shortTermEnergy);

    if (subFilled >= 4)
    {
        maxMomentary = std::max (maxMomentary, momentary);

        if (momentary > -70.0f)                       // absolute gate
            gatingBlocks.add (momentaryEnergy, momentary);
    }

    if (subFilled >= kShortTermBlocks)
    {
        maxShortTerm = std::max (maxShortTerm, shortTerm);

        if (shortTerm > -70.0f)
            shortTermBlocks.add (shortTermEnergy, shortTerm);
    }

    recentBlocks[(size_t) recentWrite] = { momentary, shortTerm };
    recentWrite = (recentWrite + 1) % kRecentBlocks;
    ++newBlocks;
}

//==============================================================================
float LoudnessMeter::getIntegrated() const noexcept
{
    const auto& h = gatingBlocks;
    double energy = 0.0;
    uint64_t count = 0;

    for (int b = 0; b < Histogram::kNumBins; ++b)
    {
        energy += h.energies[(size_t) b];
        count  += h.counts[(size_t) b];
    }

    if (count == 0)
        return kSilence;

    const double relativeGate = energyToLufs (energy / (double) count) - 10.0;
    const int firstBin = Histogram::binFor (relativeGate);

    double gatedEnergy = 0.0;
    uint64_t gatedCount = 0;

    for (int b = firstBin; b < Histogram::kNumBins; ++b)
    {
        gatedEnergy += h.energies[(size_t) b];
        gatedCount  += h.counts[(size_t) b];
    }

    return gatedCount > 0 ? energyToLufs (gatedEnergy / (double) gatedCount) : kSilence;
}

float LoudnessMeter::getLoudnessRange() const noexcept
{
    const auto& h = shortTermBlocks;
    double energy = 0.0;
    uint64_t count = 0;

    for (int b = 0; b < Histogram::kNumBins; ++b)
    {
        energy += h.energies[(size_t) b];
        count  += h.counts[(size_t) b];
    }

    if (count == 0)
        return 0.0f;

    const double relativeGate = energyToLufs (energy / (double) count) - 20.0;
    const int firstBin = Histogram::binFor (relativeGate);

    uint64_t gatedCount = 0;

    for (int b = firstBin; b < Histogram::kNumBins; ++b)
        gatedCount += h.counts[(size_t) b];

    if (gatedCount == 0)
        return 0.0f;

    auto percentile = [&] (double p)
    {
        const auto target = (uint64_t) std::ceil (p * (double) gatedCount);
        uint64_t cumulative = 0;

        for (int b = firstBin; b < Histogram::kNumBins; ++b)
        {
            cumulative += h.counts[(size_t) b];

            if (cumulative >= std::max<uint64_t> (target, 1))
                return Histogram::binCentre (b);
        }

        return Histogram::binCentre (Histogram::kNumBins - 1);
    };

    return (float) std::max (0.0, percentile (0.95) - percentile (0.10));
}
}
