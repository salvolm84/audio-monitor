#pragma once

#include "MonitorProcessor.h"

namespace am
{
    struct ReportSource
    {
        juce::String name;
        std::shared_ptr<SourceAnalyzer> analyzer;
    };

    /** One row per source: integrated, LRA, true peak, maxima, duration, compliance. */
    juce::String buildLoudnessReport (const std::vector<ReportSource>&, const LoudnessStandard&, juce::juce_wchar separator);

    /** 10 Hz momentary / short-term history of every source, aligned on "seconds before now". */
    juce::String buildLoudnessHistory (const std::vector<ReportSource>&, juce::juce_wchar separator);

    /** Integrated within target +- tolerance (after at least a few seconds of audio). */
    inline bool integratedCompliant (const SourceSnapshot& s, const LoudnessStandard& st)
    {
        return s.integrated > -99.0f && std::abs (s.integrated - st.target) <= st.tolerance;
    }

    inline bool truePeakCompliant (const SourceSnapshot& s, const LoudnessStandard& st)
    {
        return s.truePeakMaxDb <= st.maxTruePeak;
    }
}
