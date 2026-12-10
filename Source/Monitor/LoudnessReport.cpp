#include "LoudnessReport.h"

namespace am
{
static juce::String field (const juce::String& text, juce::juce_wchar sep)
{
    if (text.containsChar (sep) || text.containsChar ('"') || text.containsChar ('\n'))
        return "\"" + text.replace ("\"", "\"\"") + "\"";

    return text;
}

static juce::String number (float v, int decimals = 1)
{
    return v <= -99.0f ? juce::String() : juce::String (v, decimals);
}

juce::String buildLoudnessReport (const std::vector<ReportSource>& sources, const LoudnessStandard& standard, juce::juce_wchar sep)
{
    const juce::String s = juce::String::charToString (sep);
    juce::String out;

    out << "Source" << s << "Type" << s << "Location" << s << "Duration (s)" << s
        << "Integrated (LUFS)" << s << "LRA (LU)" << s << "True peak max (dBTP)" << s
        << "Max momentary (LUFS)" << s << "Max short-term (LUFS)" << s
        << "Standard" << s << "Integrated " << juce::String (standard.target, 0) << " +-" << juce::String (standard.tolerance, 1)
        << s << "True peak <= " << juce::String (standard.maxTruePeak, 0) << "\n";

    for (const auto& src : sources)
    {
        SourceSnapshot snap;
        src.analyzer->getSnapshot (snap, 0);

        out << field (src.name, sep) << s
            << (snap.isVirtual ? "virtual" : "relay") << s
            << field (snap.isVirtual ? "= " + snap.virtualDescription : snap.location, sep) << s
            << juce::String (snap.loudnessSeconds, 1) << s
            << number (snap.integrated) << s
            << juce::String (snap.loudnessRange, 1) << s
            << number (snap.truePeakMaxDb) << s
            << number (snap.maxMomentary) << s
            << number (snap.maxShortTerm) << s
            << field (standard.name, sep) << s
            << (snap.integrated <= -99.0f ? "n/a" : (integratedCompliant (snap, standard) ? "PASS" : "FAIL")) << s
            << (snap.truePeakMaxDb <= -99.0f ? "n/a" : (truePeakCompliant (snap, standard) ? "PASS" : "FAIL")) << "\n";
    }

    return out;
}

juce::String buildLoudnessHistory (const std::vector<ReportSource>& sources, juce::juce_wchar sep)
{
    const juce::String s = juce::String::charToString (sep);

    // tenths of a second before "now" -> per source (momentary, short-term)
    std::map<int, std::vector<std::pair<float, float>>> rows;
    const auto numSources = sources.size();

    for (size_t i = 0; i < numSources; ++i)
    {
        SourceSnapshot snap;
        sources[i].analyzer->getSnapshot (snap, 0);

        if (snap.sampleRate <= 0.0 || snap.loudnessBlockSamples <= 0)
            continue;

        const auto newest = (double) snap.newestSample;
        const auto start = juce::jmax (0.0, newest - (double) SourceAnalyzer::kHistoryLength * snap.loudnessBlockSamples);

        std::vector<LoudnessPoint> points;
        sources[i].analyzer->getLoudnessPoints (start, newest, SourceAnalyzer::kHistoryLength, points);

        for (const auto& p : points)
        {
            const int tenths = juce::roundToInt ((newest - p.sample) / snap.sampleRate * 10.0);
            auto& row = rows[tenths];
            row.resize (numSources, { -100.0f, -100.0f });
            row[i] = { p.momentary, p.shortTerm };
        }
    }

    juce::String out ("Time (s)");

    for (const auto& src : sources)
        out << s << field (src.name + " momentary (LUFS)", sep) << s << field (src.name + " short-term (LUFS)", sep);

    out << "\n";

    for (auto it = rows.rbegin(); it != rows.rend(); ++it)   // oldest first
    {
        out << juce::String (-it->first / 10.0, 1);
        auto row = it->second;
        row.resize (numSources, { -100.0f, -100.0f });

        for (const auto& [m, st] : row)
            out << s << number (m) << s << number (st);

        out << "\n";
    }

    return out;
}
}
