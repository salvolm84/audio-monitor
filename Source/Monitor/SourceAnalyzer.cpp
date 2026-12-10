#include "SourceAnalyzer.h"
#include "Shared/Theme.h"

namespace am
{
static constexpr float kFloorDb = -100.0f;
static constexpr float kSpectrumFloorDb = -140.0f;

static float toDb (float gain) noexcept
{
    return juce::Decibels::gainToDecibels (gain, kFloorDb);
}

//==============================================================================
void SourceAnalyzer::WaveLevel::reset (int bucket, int cap)
{
    bucketSize = bucket;
    capacity = juce::jmax (1, cap);

    for (int c = 0; c < 2; ++c)
    {
        mn[c].assign ((size_t) capacity, 0.0f);
        mx[c].assign ((size_t) capacity, 0.0f);
    }

    count = 0;
    fill = 0;
}

void SourceAnalyzer::WaveLevel::push (float l, float r) noexcept
{
    if (fill == 0)
    {
        curMn[0] = curMx[0] = l;
        curMn[1] = curMx[1] = r;
    }
    else
    {
        curMn[0] = juce::jmin (curMn[0], l);  curMx[0] = juce::jmax (curMx[0], l);
        curMn[1] = juce::jmin (curMn[1], r);  curMx[1] = juce::jmax (curMx[1], r);
    }

    if (++fill >= bucketSize)
    {
        const auto idx = (size_t) (count % capacity);

        for (int c = 0; c < 2; ++c)
        {
            mn[c][idx] = curMn[c];
            mx[c][idx] = curMx[c];
        }

        ++count;
        fill = 0;
    }
}

bool SourceAnalyzer::WaveLevel::scan (juce::int64 s0, juce::int64 s1, float* mnOut, float* mxOut) const noexcept
{
    const auto firstBucket = juce::jmax (s0 / bucketSize, count - capacity);
    const auto lastBucket = (s1 - 1) / bucketSize;
    bool any = false;

    for (auto b = firstBucket; b <= lastBucket; ++b)
    {
        const float* bMn;
        const float* bMx;
        float tmpMn[2], tmpMx[2];

        if (b < count)
        {
            const auto idx = (size_t) (b % capacity);
            tmpMn[0] = mn[0][idx]; tmpMn[1] = mn[1][idx];
            tmpMx[0] = mx[0][idx]; tmpMx[1] = mx[1][idx];
            bMn = tmpMn; bMx = tmpMx;
        }
        else if (b == count && fill > 0)
        {
            bMn = curMn; bMx = curMx;
        }
        else
        {
            break;
        }

        for (int c = 0; c < 2; ++c)
        {
            mnOut[c] = any ? juce::jmin (mnOut[c], bMn[c]) : bMn[c];
            mxOut[c] = any ? juce::jmax (mxOut[c], bMx[c]) : bMx[c];
        }

        any = true;
    }

    return any;
}

//==============================================================================
SourceAnalyzer::SourceAnalyzer (int index, juce::uint32 gen)
    : slotIndex (index), generation (gen)
{
    recentL.assign (kRecentSize, 0.0f);
    recentR.assign (kRecentSize, 0.0f);

    histM.assign (kHistoryLength, kFloorDb);
    histS.assign (kHistoryLength, kFloorDb);
}

void SourceAnalyzer::resetHistory()
{
    const juce::SpinLock::ScopedLockType sl (lock);

    totalSamples = 0;
    rawCapacity = juce::jmax (1, juce::roundToInt (sampleRate * kRawSeconds));
    rawL.assign ((size_t) rawCapacity, 0.0f);
    rawR.assign ((size_t) rawCapacity, 0.0f);
    level1.reset (kLevel1Bucket, juce::roundToInt (sampleRate * kLevel1Seconds / kLevel1Bucket));
    level2.reset (kLevel2Bucket, juce::roundToInt (sampleRate * kLevel2Seconds / kLevel2Bucket));

    histTotal = 0;
    blockLength = loudness.getBlockLength();
}

//==============================================================================
void SourceAnalyzer::setFormat (double newSampleRate, int newNumChannels)
{
    newNumChannels = juce::jlimit (1, 2, newNumChannels);

    if (newSampleRate <= 0.0 || (juce::exactlyEqual (newSampleRate, sampleRate) && newNumChannels == numChannels))
        return;

    const bool rateChanged = ! juce::exactlyEqual (newSampleRate, sampleRate);
    sampleRate = newSampleRate;
    numChannels = newNumChannels;

    loudness.prepare (sampleRate, numChannels);
    truePeak[0].reset();
    truePeak[1].reset();
    integratedSamples = 0;

    rmsCoeff = 1.0 - std::exp (-1.0 / (0.3 * sampleRate));   // 300 ms RMS integration

    // VU: ~300 ms to 99 % (one-pole on the rectified signal)
    vuCoeff = 1.0 - std::exp (-1.0 / (0.065 * sampleRate));
    // Quasi-peak PPM on the full-wave rectified signal. Attack time constants are solved so the
    // IEC 60268-10 tone bursts read correctly: Type II (EBU/BBC) 10 ms burst -> -4 dB, fall
    // 24 dB in 2.8 s; Type I (DIN) 5 ms burst -> -2 dB, fall 20 dB in 1.5 s.
    ppm2Attack = 1.0 - std::exp (-1.0 / (0.005180 * sampleRate));
    ppm1Attack = 1.0 - std::exp (-1.0 / (0.001363 * sampleRate));
    ppm2Release = std::pow (10.0, -(24.0 / 2.8) / 20.0 / sampleRate);
    ppm1Release = std::pow (10.0, -(20.0 / 1.5) / 20.0 / sampleRate);

    if (rateChanged)
    {
        fftOrder = sampleRate > 50000.0 ? 13 : 12;
        const int n = 1 << fftOrder;
        fft = std::make_unique<juce::dsp::FFT> (fftOrder);
        fftBuffer.assign ((size_t) n * 2, 0.0f);
        fftBufferR.assign ((size_t) n * 2, 0.0f);
        fftWindow.resize ((size_t) n);

        double sum = 0.0;

        for (int i = 0; i < n; ++i)
        {
            fftWindow[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) (n - 1));
            sum += fftWindow[(size_t) i];
        }

        windowGain = (float) (2.0 / sum);   // full-scale sine -> 0 dB

        // average spectrum FFT: 16384 points up to 48 kHz, 32768 above (~2.9 Hz bins)
        avgOrder = sampleRate > 50000.0 ? 15 : 14;
        const int an = 1 << avgOrder;
        avgHop = an / 2;
        avgFft = std::make_unique<juce::dsp::FFT> (avgOrder);
        avgBufferL.assign ((size_t) an * 2, 0.0f);
        avgBufferR.assign ((size_t) an * 2, 0.0f);
        avgPower.assign ((size_t) an / 2 + 1, 0.0f);
        avgWindow.resize ((size_t) an);

        double avgSum = 0.0;

        for (int i = 0; i < an; ++i)
        {
            avgWindow[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) (an - 1));
            avgSum += avgWindow[(size_t) i];
        }

        avgWindowGain = (float) (2.0 / avgSum);
        phase.prepare (sampleRate);
        samplesSinceAvgFrame = 0;

        // spectrogram bands: log-spaced, mapped onto live-FFT bins
        const double binHz = sampleRate / n;
        const double lowHz = 20.0, highHz = juce::jmin (20000.0, sampleRate * 0.5);

        const juce::SpinLock::ScopedLockType sl (lock);
        spectrumDb.assign ((size_t) n / 2 + 1, kSpectrumFloorDb);

        specTopHz = highHz;
        specBandLo.resize (kSpecBands);
        specBandHi.resize (kSpecBands);

        for (int b = 0; b < kSpecBands; ++b)
        {
            const double f0 = lowHz * std::pow (highHz / lowHz, (double) b / kSpecBands);
            const double f1 = lowHz * std::pow (highHz / lowHz, (double) (b + 1) / kSpecBands);
            const int lo = (int) std::ceil (f0 / binHz), hi = (int) std::floor (f1 / binHz);
            const int centre = juce::roundToInt (std::sqrt (f0 * f1) / binHz);
            specBandLo[(size_t) b] = juce::jlimit (0, n / 2, lo <= hi ? lo : centre);
            specBandHi[(size_t) b] = juce::jlimit (0, n / 2, lo <= hi ? hi : centre);
        }

        specData.assign ((size_t) kSpecFrames * kSpecBands, 0);
        specFrameSample.assign (kSpecFrames, 0);
        specTotal = 0;
    }

    // the timeline restarts so loudness blocks and waveform samples stay aligned
    resetHistory();
}

void SourceAnalyzer::setMeta (const SlotMeta& m)
{
    const juce::SpinLock::ScopedLockType sl (lock);
    meta = m;
}

void SourceAnalyzer::setVirtualInfo (const juce::String& description)
{
    const juce::SpinLock::ScopedLockType sl (lock);
    isVirtual = true;
    virtualDescription = description;
}

void SourceAnalyzer::setPhasePair (const juce::String& nameA, const juce::String& nameB, bool external)
{
    externalPhasePair = external;
    const juce::SpinLock::ScopedLockType sl (lock);
    phasePairA = nameA;
    phasePairB = nameB;
}

void SourceAnalyzer::pushPhasePair (const float* a, const float* b, int numSamples) noexcept
{
    if (phaseWanted())
        phase.push (a, b, numSamples);
}

void SourceAnalyzer::setRendering (bool isRendering) noexcept
{
    const juce::SpinLock::ScopedLockType sl (lock);
    rendering = isRendering;
}

void SourceAnalyzer::setLiveness (bool isAlive, bool isReceiving) noexcept
{
    const juce::SpinLock::ScopedLockType sl (lock);
    alive = isAlive;
    receiving = isReceiving;
}

//==============================================================================
void SourceAnalyzer::process (const float* const* channels, int numInputChannels, int numSamples,
                              const std::vector<TimelineSegment>* segments) noexcept
{
    if (sampleRate <= 0.0 || numSamples <= 0 || numInputChannels <= 0)
        return;

    const int nch = juce::jmin (numInputChannels, numChannels, 2);
    const float* left  = channels[0];
    const float* right = nch > 1 ? channels[1] : channels[0];

    loudness.process (channels, nch, numSamples);

    for (int c = 0; c < nch; ++c)
        blockTruePeak = juce::jmax (blockTruePeak, truePeak[c].process (channels[c], numSamples));

    integratedSamples += numSamples;
    samplesSinceFft += numSamples;

    if (! externalPhasePair && phaseWanted())
        phase.push (left, right, numSamples);

    const double a = rmsCoeff;

    for (int i = 0; i < numSamples; ++i)
    {
        const double l = left[i], r = right[i];
        meanSquare[0] += a * (l * l - meanSquare[0]);
        meanSquare[1] += a * (r * r - meanSquare[1]);
        corrLR += a * (l * r - corrLR);
        corrLL += a * (l * l - corrLL);
        corrRR += a * (r * r - corrRR);

        const double rect[2] = { std::abs (l), std::abs (r) };

        for (int c = 0; c < 2; ++c)
        {
            vuEnv[c] += vuCoeff * (rect[c] - vuEnv[c]);
            ppm2Env[c] = rect[c] > ppm2Env[c] ? ppm2Env[c] + ppm2Attack * (rect[c] - ppm2Env[c]) : ppm2Env[c] * ppm2Release;
            ppm1Env[c] = rect[c] > ppm1Env[c] ? ppm1Env[c] + ppm1Attack * (rect[c] - ppm1Env[c]) : ppm1Env[c] * ppm1Release;
        }
    }

    blockPeak[0] = juce::jmax (blockPeak[0], juce::FloatVectorOperations::findMaximum (left, numSamples),
                               -juce::FloatVectorOperations::findMinimum (left, numSamples));
    blockPeak[1] = juce::jmax (blockPeak[1], juce::FloatVectorOperations::findMaximum (right, numSamples),
                               -juce::FloatVectorOperations::findMinimum (right, numSamples));

    {
        const juce::SpinLock::ScopedLockType sl (lock);
        constexpr int recentMask = kRecentSize - 1;
        auto rawPos = (int) (totalSamples % rawCapacity);

        for (int i = 0; i < numSamples; ++i)
        {
            const float l = left[i], r = right[i];

            recentL[(size_t) recentPos] = l;
            recentR[(size_t) recentPos] = r;
            recentPos = (recentPos + 1) & recentMask;

            rawL[(size_t) rawPos] = l;
            rawR[(size_t) rawPos] = r;

            if (++rawPos >= rawCapacity)
                rawPos = 0;

            level1.push (l, r);
            level2.push (l, r);
        }

        if (segments != nullptr)
        {
            for (const auto& seg : *segments)
            {
                if (! seg.hasTimeline || seg.length <= 0)
                    continue;

                const auto sample = totalSamples + seg.offset;

                if (anchorCount > 0)
                {
                    auto& last = anchors[(size_t) ((anchorWrite - 1 + kAnchors) % kAnchors)];

                    if (last.sample + last.length == sample && last.timeline + last.length == seg.timeline)
                    {
                        last.length += seg.length;   // contiguous: extend
                        continue;
                    }
                }

                anchors[(size_t) anchorWrite] = { sample, seg.timeline, seg.length };
                anchorWrite = (anchorWrite + 1) % kAnchors;
                anchorCount = juce::jmin (anchorCount + 1, kAnchors);
            }
        }

        totalSamples += numSamples;
    }

    // average spectrum: one large FFT frame every hop, while averaging is running
    if (averageConfig.windowSeconds != 0.0 && ! averageConfig.frozen && avgFft != nullptr)
    {
        samplesSinceAvgFrame += numSamples;

        if (samplesSinceAvgFrame >= avgHop)
        {
            samplesSinceAvgFrame -= avgHop;
            computeAverageFrame();
        }
    }
    else
    {
        samplesSinceAvgFrame = 0;
    }
}

//==============================================================================
void SourceAnalyzer::resetLoudnessAndClips()
{
    loudness.resetGated();
    integratedSamples = 0;

    const juce::SpinLock::ScopedLockType sl (lock);
    clipped[0] = clipped[1] = false;
    truePeakMaxDb = kFloorDb;
    holdDb[0] = holdDb[1] = kFloorDb;
    integrated = kFloorDb;
    lra = 0.0f;
    maxMomentary = maxShortTerm = kFloorDb;
}

void SourceAnalyzer::update (juce::int64 nowMs, const SpectrumAverageConfig& config)
{
    averageConfig = config;

    if (avgFft != nullptr)
        averager.configure (config.windowSeconds, (1 << avgOrder) / 2 + 1);

    if (resetRequested.exchange (false))
    {
        resetLoudnessAndClips();
        averager.reset();
        averageDirty = true;
    }

    if (averageResetRequested.exchange (false))
    {
        averager.reset();
        averageDirty = true;
    }

    const float dt = lastUpdateMs > 0 ? juce::jlimit (0.0f, 0.5f, (float) (nowMs - lastUpdateMs) * 0.001f) : 0.0f;
    lastUpdateMs = nowMs;

    // Only this thread writes the published values, so reading them here without the lock is safe.
    float newPeak[2], newHold[2], newRms[2];
    bool newClip[2];

    for (int c = 0; c < 2; ++c)
    {
        const float bp = toDb (blockPeak[c]);
        newPeak[c] = juce::jmax (bp, peakDb[c] - 24.0f * dt);   // 24 dB/s fall-back

        newHold[c] = holdDb[c];

        if (bp >= holdDb[c])
        {
            newHold[c] = bp;
            holdTimeMs[c] = nowMs;
        }
        else if (nowMs - holdTimeMs[c] > 2000)
        {
            newHold[c] = juce::jmax (newPeak[c], holdDb[c] - 40.0f * dt);
        }

        newClip[c] = clipped[c] || blockPeak[c] >= 0.999999f;
        newRms[c] = juce::Decibels::gainToDecibels ((float) std::sqrt (meanSquare[c]), kFloorDb);
        blockPeak[c] = 0.0f;
    }

    const float tp = toDb (blockTruePeak);
    blockTruePeak = 0.0f;

    const double denom = std::sqrt (corrLL * corrRR);
    const float corr = denom > 1.0e-10 ? (float) juce::jlimit (-1.0, 1.0, corrLR / denom) : 0.0f;

    const int newBlocks = loudness.takeNewBlocks();
    const float newIntegrated = newBlocks > 0 ? loudness.getIntegrated() : integrated;
    const float newLra = newBlocks > 0 ? loudness.getLoudnessRange() : lra;

    {
        const juce::SpinLock::ScopedLockType sl (lock);

        for (int c = 0; c < 2; ++c)
        {
            peakDb[c] = newPeak[c];
            holdDb[c] = newHold[c];
            rmsDb[c] = newRms[c];
            clipped[c] = newClip[c];
        }

        correlation = corr;

        for (int c = 0; c < 2; ++c)
        {
            constexpr double sineAverageToRms = 1.1107207345;   // pi / (2 sqrt 2): VU reads sine RMS
            vuDb[c] = toDb ((float) (vuEnv[c] * sineAverageToRms));
            // steady-tone calibration (the detector settles slightly below the crest)
            ppm2Db[c] = toDb ((float) (ppm2Env[c] * 1.0370));
            ppm1Db[c] = toDb ((float) (ppm1Env[c] * 1.0203));
        }

        truePeakDb = juce::jmax (tp, truePeakDb - 24.0f * dt);
        truePeakMaxDb = juce::jmax (truePeakMaxDb, tp);

        momentary = loudness.getMomentary();
        shortTerm = loudness.getShortTerm();

        levelFrames[(size_t) levelWrite] = { totalSamples, { peakDb[0], peakDb[1] }, { rmsDb[0], rmsDb[1] },
                                             momentary, shortTerm, truePeakDb, correlation,
                                             { vuDb[0], vuDb[1] }, { ppm2Db[0], ppm2Db[1] }, { ppm1Db[0], ppm1Db[1] } };
        levelWrite = (levelWrite + 1) % kLevelFrames;
        levelCount = juce::jmin (levelCount + 1, kLevelFrames);

        maxMomentary = loudness.getMaxMomentary();
        maxShortTerm = loudness.getMaxShortTerm();
        integrated = newIntegrated;
        lra = newLra;

        // blocks that can't be recovered any more (huge backlog) are recorded as silence
        const int recoverable = juce::jmin (newBlocks, dsp::LoudnessMeter::kRecentBlocks);

        for (int b = 0; b < newBlocks; ++b)
        {
            const int ago = newBlocks - 1 - b;
            float m = kFloorDb, s = kFloorDb;

            if (ago < recoverable)
                loudness.getRecentBlock (ago, m, s);

            const auto idx = (size_t) (histTotal % kHistoryLength);
            histM[idx] = m;
            histS[idx] = s;
            ++histTotal;
        }
    }

    // ~30 Hz spectrum
    if (fft != nullptr && nowMs - lastFftMs >= 33)
    {
        const float fftDt = lastFftMs > 0 ? juce::jlimit (0.0f, 0.5f, (float) (nowMs - lastFftMs) * 0.001f) : 0.033f;
        lastFftMs = nowMs;
        computeSpectrum (fftDt);
    }

    // phase / delay analysis, only while someone looks at it
    if (const bool wanted = phaseWanted(); wanted && nowMs - lastPhaseMs >= 250)
    {
        if (! phaseWasWanted)
            phase.reset();   // start from fresh audio

        lastPhaseMs = nowMs;
        phase.compute();

        const juce::SpinLock::ScopedLockType sl (lock);
        phaseResult = phase.getResult();
        phaseWasWanted = true;
    }
    else if (! wanted)
    {
        phaseWasWanted = false;
    }

    // publish the average ~10 times a second (or right away when its state changes)
    const bool stateChanged = averager.isEnabled() != averageEnabled || config.frozen != averageFrozen;

    if (stateChanged || (averageDirty && nowMs - lastAveragePublishMs >= 100))
    {
        averageDirty = false;
        lastAveragePublishMs = nowMs;
        const bool hasAverage = averager.getAverageDb (averageWork, kSpectrumFloorDb);

        const juce::SpinLock::ScopedLockType sl (lock);
        averageEnabled = averager.isEnabled();
        averageCumulative = averager.isCumulative();
        averageFrozen = config.frozen;
        averageHasData = hasAverage;
        averageSeconds = averager.getAveragedSeconds();

        if (hasAverage)
            spectrumAvgDb = averageWork;

        ++averageVersion;
    }
}

void SourceAnalyzer::computeSpectrum (float dt)
{
    const int n = 1 << fftOrder;
    const bool hasNewAudio = samplesSinceFft > 0;
    samplesSinceFft = 0;

    const int numBins = n / 2 + 1;
    spectrumWork.resize ((size_t) numBins);

    if (hasNewAudio)
    {
        const bool stereo = numChannels > 1;

        {
            const juce::SpinLock::ScopedLockType sl (lock);
            constexpr int recentMask = kRecentSize - 1;
            const int delay = juce::jmin (displayDelay.load (std::memory_order_relaxed), kRecentSize - n);
            int idx = (recentPos - delay - n + 2 * kRecentSize) & recentMask;

            for (int i = 0; i < n; ++i)
            {
                fftBuffer[(size_t) i] = recentL[(size_t) idx] * fftWindow[(size_t) i];

                if (stereo)
                    fftBufferR[(size_t) i] = recentR[(size_t) idx] * fftWindow[(size_t) i];

                idx = (idx + 1) & recentMask;
            }
        }

        std::fill (fftBuffer.begin() + n, fftBuffer.end(), 0.0f);
        fft->performFrequencyOnlyForwardTransform (fftBuffer.data(), true);

        if (stereo)
        {
            std::fill (fftBufferR.begin() + n, fftBufferR.end(), 0.0f);
            fft->performFrequencyOnlyForwardTransform (fftBufferR.data(), true);
        }

        // power average of L and R: no cancellation of out-of-phase content
        const float g2 = windowGain * windowGain;
        constexpr float floorPower = 1.0e-14f;   // -140 dB

        for (int k = 0; k < numBins; ++k)
        {
            const float ml = fftBuffer[(size_t) k], mr = stereo ? fftBufferR[(size_t) k] : ml;
            const float power = 0.5f * (ml * ml + mr * mr) * g2;
            spectrumWork[(size_t) k] = power > floorPower ? 10.0f * std::log10 (power) : kSpectrumFloorDb;
        }

        // spectrogram frame, stamped with the sample at the end of the analysed window
        const juce::SpinLock::ScopedLockType sl (lock);
        const auto frameSample = totalSamples - juce::jmin (displayDelay.load (std::memory_order_relaxed), kRecentSize - n);
        const bool monotonic = specTotal == 0 || frameSample > specFrameSample[(size_t) ((specTotal - 1) % kSpecFrames)];

        if (monotonic && ! specBandLo.empty())
        {
            const auto frame = (size_t) (specTotal % kSpecFrames);
            auto* row = specData.data() + frame * kSpecBands;

            for (int b = 0; b < kSpecBands; ++b)
            {
                float db = kSpectrumFloorDb;

                for (int k = specBandLo[(size_t) b]; k <= specBandHi[(size_t) b]; ++k)
                    db = juce::jmax (db, spectrumWork[(size_t) k]);

                row[b] = (juce::uint8) juce::jlimit (0, 255, juce::roundToInt ((db - kSpecMinDb) / -kSpecMinDb * 255.0f));
            }

            specFrameSample[frame] = frameSample;
            ++specTotal;
        }
    }
    else
    {
        std::fill (spectrumWork.begin(), spectrumWork.end(), kSpectrumFloorDb);   // no audio: let it fall
    }

    const float release = 1.0f - std::exp (-dt / 0.18f);
    const float attack  = 1.0f - std::exp (-dt / 0.01f);

    const juce::SpinLock::ScopedLockType sl (lock);

    if ((int) spectrumDb.size() != numBins)
        spectrumDb.assign ((size_t) numBins, kSpectrumFloorDb);

    for (int k = 0; k < numBins; ++k)
    {
        auto& cur = spectrumDb[(size_t) k];
        const float target = spectrumWork[(size_t) k];
        cur += (target - cur) * (target > cur ? attack : release);
    }
}

void SourceAnalyzer::computeAverageFrame()
{
    const int n = 1 << avgOrder;
    const int numBins = n / 2 + 1;
    const bool stereo = numChannels > 1;
    double sumSquares = 0.0;

    {
        const juce::SpinLock::ScopedLockType sl (lock);
        constexpr int recentMask = kRecentSize - 1;
        int idx = (recentPos - n + kRecentSize) & recentMask;

        for (int i = 0; i < n; ++i)
        {
            const float l = recentL[(size_t) idx], r = recentR[(size_t) idx];
            sumSquares += (double) l * l + (double) r * r;
            avgBufferL[(size_t) i] = l * avgWindow[(size_t) i];
            avgBufferR[(size_t) i] = r * avgWindow[(size_t) i];
            idx = (idx + 1) & recentMask;
        }
    }

    // gate: frames quieter than -70 dBFS RMS don't contribute to the tonal profile
    const bool silent = std::sqrt (sumSquares / (2.0 * n)) < 3.1623e-4;

    if (! silent)
    {
        std::fill (avgBufferL.begin() + n, avgBufferL.end(), 0.0f);
        avgFft->performFrequencyOnlyForwardTransform (avgBufferL.data(), true);

        if (stereo)
        {
            std::fill (avgBufferR.begin() + n, avgBufferR.end(), 0.0f);
            avgFft->performFrequencyOnlyForwardTransform (avgBufferR.data(), true);
        }

        const float g2 = avgWindowGain * avgWindowGain;

        for (int k = 0; k < numBins; ++k)
        {
            const float ml = avgBufferL[(size_t) k], mr = stereo ? avgBufferR[(size_t) k] : ml;
            avgPower[(size_t) k] = 0.5f * (ml * ml + mr * mr) * g2;
        }
    }

    averager.addFrame (avgPower.data(), (double) avgHop / sampleRate, silent);
    averageDirty = true;
}

//==============================================================================
juce::int64 SourceAnalyzer::sampleForTimeline (juce::int64 timeline) const
{
    const juce::SpinLock::ScopedLockType sl (lock);

    for (int i = 0; i < anchorCount; ++i)
    {
        const auto& a = anchors[(size_t) ((anchorWrite - 1 - i + 2 * kAnchors) % kAnchors)];

        if (timeline >= a.timeline && timeline <= a.timeline + a.length)
            return a.sample + (timeline - a.timeline);

        if (i == 0 && timeline > a.timeline + a.length)
            return a.sample + a.length;   // audible point is past the newest data: show the newest
    }

    return -1;
}

void SourceAnalyzer::getSnapshot (SourceSnapshot& s, juce::uint32 parts, juce::int64 atSample) const
{
    const juce::SpinLock::ScopedLockType sl (lock);

    s.slotIndex = slotIndex;
    s.label = meta.label;
    s.instanceId = meta.instanceId;
    s.isVirtual = isVirtual;
    s.virtualDescription = virtualDescription;
    s.location = meta.location;
    s.trackGuid = meta.trackGuid;
    s.fxIndex = meta.fxIndex;
    s.rendering = rendering;
    s.colour = theme::readable (meta.colourArgb != 0 ? juce::Colour (meta.colourArgb).withAlpha (1.0f)
                                                     : theme::paletteColour (slotIndex));
    s.sampleRate = sampleRate;
    s.numChannels = numChannels;
    s.alive = alive;
    s.receiving = receiving;
    s.newestSample = totalSamples;
    s.loudnessBlockSamples = blockLength;

    for (int c = 0; c < 2; ++c)
    {
        s.peakDb[c] = peakDb[c];
        s.holdDb[c] = holdDb[c];
        s.rmsDb[c] = rmsDb[c];
        s.clipped[c] = clipped[c];
    }

    s.correlation = correlation;
    s.hasCorrelation = numChannels > 1;

    for (int c = 0; c < 2; ++c)
    {
        s.vuDb[c] = vuDb[c];
        s.ppm2Db[c] = ppm2Db[c];
        s.ppm1Db[c] = ppm1Db[c];
    }
    s.momentary = momentary;
    s.shortTerm = shortTerm;
    s.integrated = integrated;
    s.loudnessRange = lra;
    s.truePeakDb = truePeakDb;
    s.truePeakMaxDb = truePeakMaxDb;
    s.maxMomentary = maxMomentary;
    s.maxShortTerm = maxShortTerm;
    s.loudnessSeconds = sampleRate > 0.0 ? (double) integratedSamples / sampleRate : 0.0;

    // playback sync: meter state at the requested (audible) sample
    if (atSample >= 0 && atSample < totalSamples)
    {
        for (int i = 0; i < levelCount; ++i)
        {
            const auto& f = levelFrames[(size_t) ((levelWrite - 1 - i + 2 * kLevelFrames) % kLevelFrames)];

            if (f.sample <= atSample)
            {
                for (int c = 0; c < 2; ++c)
                {
                    s.peakDb[c] = f.peak[c];
                    s.rmsDb[c] = f.rms[c];
                    s.vuDb[c] = f.vu[c];
                    s.ppm2Db[c] = f.ppm2[c];
                    s.ppm1Db[c] = f.ppm1[c];
                }

                s.momentary = f.momentary;
                s.shortTerm = f.shortTerm;
                s.truePeakDb = f.truePeak;
                s.correlation = f.correlation;
                break;
            }
        }
    }

    if ((parts & SourceSnapshot::spectrum) != 0)
    {
        s.spectrumDb = spectrumDb;
        s.spectrumBinHz = sampleRate > 0.0 ? sampleRate / (double) (1 << fftOrder) : 0.0;
        s.spectrumAvgBinHz = sampleRate > 0.0 ? sampleRate / (double) (1 << avgOrder) : 0.0;

        s.averageEnabled = averageEnabled;
        s.averageCumulative = averageCumulative;
        s.averageFrozen = averageFrozen;
        s.averageSeconds = averageSeconds;
        s.averageVersion = averageVersion;

        if (averageEnabled && averageHasData)
            s.spectrumAvgDb = spectrumAvgDb;
        else
            s.spectrumAvgDb.clear();
    }

    if ((parts & SourceSnapshot::phase) != 0)
    {
        s.phaseValid = phaseResult.valid;
        s.phaseDelaySamples = phaseResult.delaySamples;
        s.phaseCoefficient = phaseResult.coefficient;
        s.phaseMaxLag = phaseResult.maxLag;
        s.phaseCurve = phaseResult.curve;
        s.phasePairA = phasePairA;
        s.phasePairB = phasePairB;
    }

    if ((parts & SourceSnapshot::scope) != 0)
    {
        s.scopeL.resize (kScopeSize);
        s.scopeR.resize (kScopeSize);
        constexpr int recentMask = kRecentSize - 1;
        const auto delay = atSample >= 0 ? (int) juce::jlimit<juce::int64> (0, kRecentSize - kScopeSize, totalSamples - atSample) : 0;
        int idx = (recentPos - delay - kScopeSize + 2 * kRecentSize) & recentMask;

        for (int i = 0; i < kScopeSize; ++i)
        {
            s.scopeL[(size_t) i] = recentL[(size_t) idx];
            s.scopeR[(size_t) i] = recentR[(size_t) idx];
            idx = (idx + 1) & recentMask;
        }
    }
}

//==============================================================================
void SourceAnalyzer::getWaveColumns (double startSample, double samplesPerColumn, int numColumns,
                                     std::vector<WaveColumn>& out) const
{
    out.resize ((size_t) juce::jmax (0, numColumns));

    const juce::SpinLock::ScopedLockType sl (lock);
    const auto rawFrom = juce::jmax<juce::int64> (0, totalSamples - rawCapacity);

    for (int c = 0; c < numColumns; ++c)
    {
        auto& col = out[(size_t) c];
        col.valid = false;

        const double s0 = startSample + c * samplesPerColumn;
        auto i0 = (juce::int64) std::floor (s0);
        auto i1 = juce::jmax (i0 + 1, (juce::int64) std::floor (s0 + samplesPerColumn));

        if (i1 <= 0 || i0 >= totalSamples)
            continue;

        i0 = juce::jmax<juce::int64> (i0, 0);
        i1 = juce::jmin (i1, totalSamples);

        if (samplesPerColumn < kLevel1Bucket && i0 >= rawFrom)
        {
            float mn[2] = { 1.0e9f, 1.0e9f }, mx[2] = { -1.0e9f, -1.0e9f };

            for (auto i = i0; i < i1; ++i)
            {
                const auto idx = (size_t) (i % rawCapacity);
                mn[0] = juce::jmin (mn[0], rawL[idx]);  mx[0] = juce::jmax (mx[0], rawL[idx]);
                mn[1] = juce::jmin (mn[1], rawR[idx]);  mx[1] = juce::jmax (mx[1], rawR[idx]);
            }

            col = { { mn[0], mn[1] }, { mx[0], mx[1] }, true };
            continue;
        }

        if (samplesPerColumn < kLevel2Bucket && i0 >= level1.firstAvailableSample())
        {
            col.valid = level1.scan (i0, i1, col.mn, col.mx);

            if (col.valid)
                continue;
        }

        const auto from = juce::jmax (i0, level2.firstAvailableSample());

        if (from < i1)
            col.valid = level2.scan (from, i1, col.mn, col.mx);
    }
}

void SourceAnalyzer::getSpectrogramColumns (double startSample, double samplesPerColumn, int numColumns,
                                            std::vector<juce::uint8>& out, std::vector<juce::uint8>& valid, double& topFrequency) const
{
    out.assign ((size_t) juce::jmax (0, numColumns) * kSpecBands, 0);
    valid.assign ((size_t) juce::jmax (0, numColumns), 0);

    const juce::SpinLock::ScopedLockType sl (lock);
    topFrequency = specTopHz;

    if (specTotal == 0 || numColumns <= 0 || sampleRate <= 0.0)
        return;

    const auto first = juce::jmax<juce::int64> (0, specTotal - kSpecFrames);
    const auto sampleOf = [this] (juce::int64 f) { return specFrameSample[(size_t) (f % kSpecFrames)]; };
    const double maxGap = 0.1 * sampleRate;   // don't stretch a frame over more than 100 ms

    // first frame whose window ends at or after s
    const auto lowerBound = [&] (double s)
    {
        auto lo = first, hi = specTotal;

        while (lo < hi)
        {
            const auto mid = (lo + hi) / 2;

            if ((double) sampleOf (mid) < s) lo = mid + 1;
            else                             hi = mid;
        }

        return lo;
    };

    for (int c = 0; c < numColumns; ++c)
    {
        const double s0 = startSample + c * samplesPerColumn;
        const double s1 = s0 + samplesPerColumn;
        auto f = lowerBound (s0);

        if (f >= specTotal || (double) sampleOf (f) > s1 + maxGap)
            continue;

        auto* col = out.data() + (size_t) c * kSpecBands;
        valid[(size_t) c] = 1;

        // all frames inside the column (zoomed out), at least the nearest one (zoomed in)
        do
        {
            const auto* row = specData.data() + (size_t) (f % kSpecFrames) * kSpecBands;

            for (int b = 0; b < kSpecBands; ++b)
                col[b] = juce::jmax (col[b], row[b]);

            ++f;
        }
        while (f < specTotal && (double) sampleOf (f) <= s1);
    }
}

void SourceAnalyzer::getRawSamples (juce::int64 start, int count, float* left, float* right) const
{
    const juce::SpinLock::ScopedLockType sl (lock);
    const auto rawFrom = juce::jmax<juce::int64> (0, totalSamples - rawCapacity);
    const float nan = std::numeric_limits<float>::quiet_NaN();

    for (int i = 0; i < count; ++i)
    {
        const auto s = start + i;

        if (s >= rawFrom && s < totalSamples)
        {
            const auto idx = (size_t) (s % rawCapacity);
            left[i] = rawL[idx];
            right[i] = rawR[idx];
        }
        else
        {
            left[i] = right[i] = nan;
        }
    }
}

void SourceAnalyzer::getLoudnessPoints (double startSample, double endSample, int maxPoints,
                                        std::vector<LoudnessPoint>& out) const
{
    out.clear();

    const juce::SpinLock::ScopedLockType sl (lock);

    if (blockLength <= 0 || histTotal == 0 || maxPoints <= 0)
        return;

    // block b covers the 100 ms step ending at sample (b + 1) * blockLength
    auto first = (juce::int64) std::floor (startSample / blockLength) - 1;
    auto last  = (juce::int64) std::ceil (endSample / blockLength);
    first = juce::jmax (first, histTotal - kHistoryLength, (juce::int64) 0);
    last  = juce::jmin (last, histTotal - 1);

    const auto n = last - first + 1;

    if (n <= 0)
        return;

    const auto groups = juce::jmin<juce::int64> (n, maxPoints);
    out.reserve ((size_t) groups);

    for (juce::int64 g = 0; g < groups; ++g)
    {
        const auto b0 = first + g * n / groups;
        const auto b1 = juce::jmax (b0 + 1, first + (g + 1) * n / groups);
        float m = -1000.0f, s = -1000.0f;

        for (auto b = b0; b < b1; ++b)
        {
            const auto idx = (size_t) (b % kHistoryLength);
            m = juce::jmax (m, histM[idx]);
            s = juce::jmax (s, histS[idx]);
        }

        out.push_back ({ (double) (b1) * blockLength, m, s });   // end of the last block in the group
    }
}
}
