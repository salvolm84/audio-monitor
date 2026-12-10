#include "SourceTile.h"
#include "Shared/Theme.h"

namespace am
{
namespace
{
    constexpr float kMeterMinDb = -60.0f, kMeterMaxDb = 6.0f;
    constexpr float kSpecMinDb = -90.0f, kSpecMaxDb = 6.0f;
    constexpr int kHeaderHeight = 24;

    float meterNorm (float db) noexcept
    {
        return juce::jlimit (0.0f, 1.0f, (db - kMeterMinDb) / (kMeterMaxDb - kMeterMinDb));
    }

    juce::String formatDb (float v, int decimals = 1)
    {
        return v <= -99.0f ? juce::String ("-inf") : juce::String (v, decimals);
    }

    juce::String formatLufs (float v)
    {
        return v <= -99.0f ? juce::String ("--") : juce::String (v, 1);
    }

    juce::String formatDuration (double seconds)
    {
        const int s = (int) seconds;
        return juce::String (s / 3600) + ":" + juce::String ((s / 60) % 60).paddedLeft ('0', 2)
               + ":" + juce::String (s % 60).paddedLeft ('0', 2);
    }

    /** Grid step for a time axis: at least ~70 px between labels. */
    double niceTimeStep (double span, float widthPx)
    {
        static const double steps[] = { 0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5,
                                        1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0 };

        for (double s : steps)
            if (s / span * widthPx >= 70.0)
                return s;

        return 600.0;
    }

    juce::String formatTime (double t, double step)
    {
        if (std::abs (t) < step * 1.0e-3)
            return "0";

        if (step >= 60.0)
        {
            const int total = juce::roundToInt (std::abs (t));
            return juce::String (t < 0 ? "-" : "") + juce::String (total / 60) + ":" + juce::String (total % 60).paddedLeft ('0', 2);
        }

        const int decimals = step >= 1.0 ? 0 : (step >= 0.1 ? 1 : (step >= 0.01 ? 2 : 3));
        return (decimals == 0 ? juce::String (juce::roundToInt (t)) : juce::String (t, decimals)) + " s";
    }

    juce::String formatSpan (double seconds)
    {
        if (seconds < 1.0)
            return (seconds < 0.1 ? juce::String (seconds * 1000.0, 1) : juce::String (juce::roundToInt (seconds * 1000.0))) + " ms";

        if (seconds < 60.0)
            return juce::String (seconds, seconds < 10.0 ? 2 : 1) + " s";

        const int total = juce::roundToInt (seconds);
        return juce::String (total / 60) + ":" + juce::String (total % 60).paddedLeft ('0', 2) + " min";
    }

    juce::Colour loudnessColour (float lufs, float target)
    {
        if (lufs <= -99.0f) return theme::textDim;
        if (lufs > target + 1.0f) return theme::bad;
        if (lufs >= target - 1.0f) return theme::good;
        return theme::text;
    }

    juce::ColourGradient meterGradient (juce::Rectangle<float> bar, float alpha)
    {
        juce::ColourGradient grad (theme::good.withAlpha (alpha), 0.0f, bar.getBottom(),
                                   theme::bad.withAlpha (alpha), 0.0f, bar.getY(), false);
        // gradient runs bottom (0) -> top (1), i.e. exactly the meter's normalised scale
        grad.addColour ((double) meterNorm (-18.0f), theme::good.withAlpha (alpha));
        grad.addColour ((double) meterNorm (-9.0f), theme::warn.withAlpha (alpha));
        grad.addColour ((double) meterNorm (-3.0f), theme::bad.withAlpha (alpha));
        return grad;
    }

    /** Vertical peak/RMS bar with hold line and clip LED. */
    void drawLevelBar (juce::Graphics& g, juce::Rectangle<float> bar, float peakDb, float holdDb, float rmsDb,
                       bool clipped, bool showClip)
    {
        if (showClip)
        {
            auto led = bar.removeFromTop (5.0f);
            bar.removeFromTop (2.0f);
            g.setColour (clipped ? theme::bad : theme::panelRaised);
            g.fillRoundedRectangle (led, 1.5f);
        }

        g.setColour (theme::background);
        g.fillRect (bar);

        const auto yFor = [&bar] (float db) { return bar.getBottom() - bar.getHeight() * meterNorm (db); };

        g.setGradientFill (meterGradient (bar, 0.45f));
        g.fillRect (bar.withTop (yFor (peakDb)));

        g.setGradientFill (meterGradient (bar, 1.0f));
        g.fillRect (bar.withTop (yFor (rmsDb)));

        if (holdDb > kMeterMinDb)
        {
            g.setColour (holdDb >= 0.0f ? theme::bad : theme::text);
            g.fillRect (bar.getX(), yFor (holdDb) - 1.0f, bar.getWidth(), 2.0f);
        }
    }

    /** Vertical loudness bar (LUFS on the same scale as the level meters). */
    void drawLoudnessBar (juce::Graphics& g, juce::Rectangle<float> bar, float lufs, float target, juce::Colour colour)
    {
        g.setColour (theme::background);
        g.fillRect (bar);

        const auto yFor = [&bar] (float db) { return bar.getBottom() - bar.getHeight() * meterNorm (db); };

        if (lufs > kMeterMinDb)
        {
            g.setColour (colour.withAlpha (0.85f));
            g.fillRect (bar.withTop (yFor (lufs)));
        }

        g.setColour (theme::warn);
        g.fillRect (bar.getX() - 2.0f, yFor (target) - 0.5f, bar.getWidth() + 4.0f, 1.5f);
    }
}

//==============================================================================
SourceTile::SourceTile (MonitorProcessor& p, std::shared_ptr<SourceAnalyzer> a)
    : monitor (p), analyzer (std::move (a))
{
    setOpaque (true);
    refresh (false);
}

ViewMode SourceTile::getEffectiveView() const
{
    const auto& settings = monitor.getSettings();

    if (snap.instanceId.isNotEmpty())
    {
        const auto it = settings.viewOverrides.find (snap.instanceId);

        if (it != settings.viewOverrides.end())
            return (ViewMode) it->second;
    }

    return settings.viewMode;
}

void SourceTile::refresh (bool visible)
{
    juce::uint32 parts = 0;

    if (visible)
    {
        const auto view = getEffectiveView();

        if (view == ViewMode::spectrum)   parts = SourceSnapshot::spectrum;
        else if (view == ViewMode::scope) parts = SourceSnapshot::scope;
    }

    // playback sync: find the sample being heard on this source's own timeline
    juce::int64 target = -1;

    if (playbackActive && snap.sampleRate > 0.0)
        target = analyzer->sampleForTimeline ((juce::int64) std::llround (playbackSeconds * snap.sampleRate));

    synced = target >= 0;
    analyzer->setDisplayDelay (synced ? (int) juce::jlimit<juce::int64> (0, SourceAnalyzer::kRecentSize, snap.newestSample - target) : 0);
    analyzer->getSnapshot (snap, parts, target);
    liveEnd = synced ? juce::jmin (target, snap.newestSample) : snap.newestSample;

    if (displayName.isEmpty())
        displayName = snap.label;

    if (visible)
        repaint();
}

TimeView& SourceTile::getTimeView()
{
    auto& settings = monitor.getSettings();
    return settings.linkViews ? settings.sharedView : localView;
}

bool SourceTile::isTimeBasedView() const
{
    const auto view = getEffectiveView();
    return view == ViewMode::waveform || view == ViewMode::loudness;
}

double SourceTile::getEndSample (const TimeView& v)
{
    if (! v.held)
        return (double) liveEnd;

    // Anchor the hold once on this source's own timeline; afterwards only the user's
    // scrolling moves it, so a held view is perfectly still.
    if (anchorHoldId != v.holdId)
    {
        anchorHoldId = v.holdId;
        anchorSample = (double) liveEnd - (TimeView::nowMs() - v.holdEndMs) * snap.sampleRate / 1000.0;
        anchorHoldEndMs = v.holdEndMs;
    }

    return anchorSample + (v.holdEndMs - anchorHoldEndMs) * snap.sampleRate / 1000.0;
}

void SourceTile::drawTimeAxis (juce::Graphics& g, juce::Rectangle<float> plot, juce::Rectangle<float> labels, const TimeView& v)
{
    if (plot.getWidth() < 2.0f)
        return;

    const double span = v.spanSeconds;
    const double rightRel = v.held ? (v.holdEndMs - v.holdOriginMs) / 1000.0 : 0.0;   // 0 = now / hold point
    const double leftRel = rightRel - span;
    const double step = niceTimeStep (span, plot.getWidth());

    g.setFont (theme::font (9.5f));

    for (double t = std::ceil (leftRel / step) * step; t <= rightRel + step * 1.0e-6; t += step)
    {
        const float x = plot.getRight() - (float) ((rightRel - t) / span) * plot.getWidth();

        g.setColour (theme::grid.withAlpha (0.45f));
        g.fillRect (x, plot.getY(), 1.0f, plot.getHeight());

        if (! labels.isEmpty())
        {
            const float w = 56.0f;
            const float lx = juce::jlimit (labels.getX(), labels.getRight() - w, x - w * 0.5f);
            const auto just = lx > x - w * 0.5f + 0.5f ? juce::Justification::centredLeft
                            : (lx < x - w * 0.5f - 0.5f ? juce::Justification::centredRight : juce::Justification::centred);
            g.setColour (theme::textDim);
            g.drawText (formatTime (t, step), juce::Rectangle<float> (lx, labels.getY(), w, labels.getHeight()), just, false);
        }
    }
}

void SourceTile::drawHoldBadge (juce::Graphics& g, juce::Rectangle<float> plot, const TimeView& v, const juce::String& extra)
{
    auto text = formatSpan (v.spanSeconds);

    if (extra.isNotEmpty())
        text << "   " << extra;

    g.setFont (theme::font (10.5f));
    const float textW = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text);
    const float holdW = v.held ? 40.0f : 0.0f;
    const float badgeW = textW + holdW + (v.held ? 22.0f : 16.0f);
    auto badge = juce::Rectangle<float> (badgeW, 17.0f).withPosition (plot.getRight() - badgeW - 4.0f, plot.getY() + 4.0f);

    g.setColour (theme::panel.withAlpha (0.85f));
    g.fillRoundedRectangle (badge, 3.0f);

    if (v.held)
    {
        auto holdArea = badge.removeFromLeft (holdW + 4.0f).reduced (3.0f, 2.0f);
        g.setColour (theme::warn);
        g.fillRoundedRectangle (holdArea, 2.0f);
        g.setColour (juce::Colours::black);
        g.setFont (theme::font (9.5f, true));
        g.drawText ("HOLD", holdArea, juce::Justification::centred, false);
        g.setFont (theme::font (10.5f));
    }

    g.setColour (theme::textDim);
    g.drawText (text, badge.reduced (6.0f, 0.0f), juce::Justification::centredRight, false);
}

//==============================================================================
void SourceTile::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds();
    plotArea = {};

    g.fillAll (theme::panel);

    drawHeader (g, bounds.removeFromTop (kHeaderHeight));

    const auto body = bounds.reduced (1);

    switch (getEffectiveView())
    {
        case ViewMode::meters:   drawMeters   (g, body); break;
        case ViewMode::waveform: drawWaveform (g, body); break;
        case ViewMode::spectrum: drawSpectrum (g, body); break;
        case ViewMode::loudness: drawLoudness (g, body); break;
        case ViewMode::scope:    drawScope    (g, body); break;
        case ViewMode::numModes: break;
    }

    if (! snap.alive)
    {
        g.setColour (theme::background.withAlpha (0.55f));
        g.fillRect (body);
    }

    if (snap.isVirtual && ! focused)
    {
        // dashed outline marks a virtual track
        const auto b = getLocalBounds().toFloat().reduced (0.5f);
        const float dashes[] = { 6.0f, 4.0f };
        g.setColour (snap.colour.withAlpha (0.55f));
        g.drawDashedLine ({ b.getTopLeft(), b.getTopRight() }, dashes, 2, 1.0f);
        g.drawDashedLine ({ b.getTopRight(), b.getBottomRight() }, dashes, 2, 1.0f);
        g.drawDashedLine ({ b.getBottomRight(), b.getBottomLeft() }, dashes, 2, 1.0f);
        g.drawDashedLine ({ b.getBottomLeft(), b.getTopLeft() }, dashes, 2, 1.0f);
    }
    else
    {
        g.setColour (focused ? snap.colour.withAlpha (0.6f) : theme::grid);
        g.drawRect (getLocalBounds(), 1);
    }
}

void SourceTile::drawHeader (juce::Graphics& g, juce::Rectangle<int> r)
{
    g.setColour (theme::panelRaised);
    g.fillRect (r);

    // colour strip: solid for relays, dashed for virtual tracks
    {
        const auto strip = r.removeFromLeft (4);
        g.setColour (snap.colour);

        if (snap.isVirtual)
            for (int y = strip.getY(); y < strip.getBottom(); y += 6)
                g.fillRect (strip.getX(), y, strip.getWidth(), juce::jmin (3, strip.getBottom() - y));
        else
            g.fillRect (strip);
    }

    r.removeFromLeft (8);
    r.removeFromRight (8);

    // right side: status + format
    juce::String status;
    juce::Colour statusColour;

    if (! snap.alive)          { status = "offline"; statusColour = theme::bad; }
    else if (snap.rendering)   { status = "render";  statusColour = theme::warn; }
    else if (! snap.receiving) { status = "idle";    statusColour = theme::textDim; }
    else                       { status = "live";    statusColour = theme::good; }

    juce::String format;

    if (snap.sampleRate > 0.0)
        format = juce::String (snap.sampleRate / 1000.0, ((int) snap.sampleRate % 1000) == 0 ? 0 : 1)
               + " kHz  " + (snap.numChannels == 1 ? "M" : "ST");

    const auto view = getEffectiveView();
    const bool overridden = view != monitor.getSettings().viewMode;

    g.setFont (theme::font (11.0f));
    const auto right = format + "   " + status;
    const int rightWidth = r.getWidth() > 220 ? juce::roundToInt (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), right)) + 14 : 18;
    auto rightArea = r.removeFromRight (rightWidth);

    g.setColour (statusColour);
    g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ (float) rightArea.getRight() - 4.0f, (float) rightArea.getCentreY() }));

    if (rightWidth > 18)
    {
        g.setColour (theme::textDim);
        g.drawText (right, rightArea.withTrimmedRight (12), juce::Justification::centredRight, false);
    }

    // left: label, VIRTUAL tag + members, view badge when overridden
    g.setColour (theme::text);
    g.setFont (theme::font (13.0f, true));
    g.drawText (displayName, r, juce::Justification::centredLeft, true);

    auto rest = r.withTrimmedLeft (juce::roundToInt (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), displayName)) + 8);

    if (snap.isVirtual && rest.getWidth() > 60)
    {
        auto pill = rest.removeFromLeft (54).withSizeKeepingCentre (54, 15).toFloat();
        g.setColour (snap.colour.withAlpha (0.18f));
        g.fillRoundedRectangle (pill, 3.0f);
        g.setColour (snap.colour);
        g.drawRoundedRectangle (pill, 3.0f, 1.0f);
        g.setFont (theme::font (9.5f, true));
        g.drawText ("VIRTUAL", pill, juce::Justification::centred, false);

        rest.removeFromLeft (6);
    }

    if (overridden && rest.getWidth() > 60)
    {
        g.setFont (theme::font (10.0f));
        g.setColour (theme::textDim);
        const auto badge = viewModeName (view).toUpperCase();
        const int w = juce::roundToInt (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), badge)) + 10;
        g.drawText (badge, rest.removeFromLeft (w), juce::Justification::centredLeft, true);
    }

    if (snap.isVirtual && snap.virtualDescription.isNotEmpty() && rest.getWidth() > 40)
    {
        g.setFont (theme::font (11.0f));
        g.setColour (theme::textDim);
        g.drawText ("= " + snap.virtualDescription, rest, juce::Justification::centredLeft, true);
    }
    else if (! snap.isVirtual && snap.location.isNotEmpty() && rest.getWidth() > 50)
    {
        g.setFont (theme::font (11.0f));
        g.setColour (theme::textDim);
        g.drawText (snap.location, rest, juce::Justification::centredLeft, true);
    }
}

//==============================================================================
void SourceTile::drawCorrelationBar (juce::Graphics& g, juce::Rectangle<int> r)
{
    auto area = r.toFloat();
    auto labelArea = area.removeFromLeft (34.0f);

    g.setFont (theme::font (10.0f));
    g.setColour (theme::textDim);
    g.drawText ("CORR", labelArea, juce::Justification::centredLeft, false);

    auto valueArea = area.removeFromRight (34.0f);
    auto bar = area.reduced (2.0f, area.getHeight() * 0.3f);

    g.setColour (theme::background);
    g.fillRoundedRectangle (bar, 2.0f);

    const float c = snap.correlation;
    const float cx = bar.getCentreX();
    const float x = bar.getX() + bar.getWidth() * (c + 1.0f) * 0.5f;
    const auto colour = c < 0.0f ? theme::bad : (c < 0.3f ? theme::warn : theme::good);

    g.setColour (colour);
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (cx, x), bar.getY(), juce::jmax (cx, x), bar.getBottom()));
    g.setColour (theme::gridStrong);
    g.fillRect (cx - 0.5f, bar.getY() - 2.0f, 1.0f, bar.getHeight() + 4.0f);

    g.setColour (theme::text);
    g.drawText (juce::String (c, 2), valueArea, juce::Justification::centredRight, false);
}

void SourceTile::drawMeters (juce::Graphics& g, juce::Rectangle<int> r)
{
    auto area = r.reduced (10, 8);
    const float target = monitor.getSettings().loudnessTarget;

    if (snap.hasCorrelation && area.getHeight() > 110)
    {
        drawCorrelationBar (g, area.removeFromBottom (16));
        area.removeFromBottom (6);
    }

    juce::Rectangle<int> numbers;

    if (area.getWidth() > 250)
    {
        numbers = area.removeFromRight (juce::jlimit (180, 260, area.getWidth() / 3));
        area.removeFromRight (10);
    }

    const bool showScale = area.getWidth() > 90 && area.getHeight() > 70;
    auto labelRow = area.removeFromBottom (14);
    if (showScale)
        area.removeFromLeft (26);

    const int nch = juce::jmax (1, snap.numChannels);
    const int numBars = nch + 2;
    const int gap = 4, groupGap = 10;
    const int barWidth = juce::jlimit (6, 56, (area.getWidth() - (numBars - 2) * gap - groupGap) / numBars);
    const int groupWidth = numBars * barWidth + (numBars - 2) * gap + groupGap;

    auto barsArea = area.withSizeKeepingCentre (juce::jmin (area.getWidth(), groupWidth), area.getHeight()).toFloat();
    const auto scale = showScale ? juce::Rectangle<int> (juce::roundToInt (barsArea.getX()) - 26, area.getY(), 26, area.getHeight())
                                 : juce::Rectangle<int>();
    const float meterTop = barsArea.getY() + 7.0f;   // aligned below the clip LEDs
    juce::Rectangle<float> meterRange (barsArea.getX(), meterTop, barsArea.getWidth(), barsArea.getBottom() - meterTop);

    // dB scale
    if (showScale)
    {
        g.setFont (theme::font (9.5f));

        for (int db : { 6, 0, -6, -12, -18, -24, -36, -48, -60 })
        {
            const float y = meterRange.getBottom() - meterRange.getHeight() * meterNorm ((float) db);

            if (meterRange.getHeight() < 140 && (db == -6 || db == -18 || db == -36))
                continue;

            g.setColour (theme::textDim);
            g.drawText (juce::String (db), juce::Rectangle<float> ((float) scale.getX(), y - 6.0f, (float) scale.getWidth() - 4.0f, 12.0f),
                        juce::Justification::centredRight, false);
            g.setColour (theme::grid.withAlpha (0.6f));
            g.fillRect ((float) scale.getRight() - 2.0f, y, barsArea.getRight() - (float) scale.getRight() + 2.0f, 1.0f);
        }
    }

    float x = barsArea.getX();
    const char* channelNames[] = { "L", "R" };
    g.setFont (theme::font (10.0f));

    for (int c = 0; c < nch; ++c)
    {
        juce::Rectangle<float> bar (x, barsArea.getY(), (float) barWidth, barsArea.getHeight());
        drawLevelBar (g, bar, snap.peakDb[c], snap.holdDb[c], snap.rmsDb[c], snap.clipped[c], true);

        g.setColour (theme::textDim);
        g.drawText (nch == 1 ? (barWidth >= 26 ? "Mono" : "C") : channelNames[c], juce::Rectangle<float> (x, (float) labelRow.getY(), (float) barWidth, 14.0f),
                    juce::Justification::centred, false);
        x += (float) (barWidth + gap);
    }

    x += (float) (groupGap - gap);

    const std::pair<const char*, float> lufsBars[] = { { "M", snap.momentary }, { "S", snap.shortTerm } };

    for (const auto& [name, value] : lufsBars)
    {
        juce::Rectangle<float> bar (x, meterTop, (float) barWidth, meterRange.getHeight());
        drawLoudnessBar (g, bar, value, target, loudnessColour (value, target).interpolatedWith (snap.colour, 0.3f));

        g.setColour (theme::textDim);
        g.drawText (name, juce::Rectangle<float> (x, (float) labelRow.getY(), (float) barWidth, 14.0f), juce::Justification::centred, false);
        x += (float) (barWidth + gap);
    }

    // numeric readouts
    if (! numbers.isEmpty())
    {
        struct Row { juce::String name, value; juce::Colour colour; };

        const auto peakText = nch > 1 ? formatDb (snap.holdDb[0]) + "  " + formatDb (snap.holdDb[1]) : formatDb (snap.holdDb[0]);
        const auto rmsText  = nch > 1 ? formatDb (snap.rmsDb[0]) + "  " + formatDb (snap.rmsDb[1]) : formatDb (snap.rmsDb[0]);
        const bool clip = snap.clipped[0] || snap.clipped[1];

        const Row rows[] = {
            { "Peak",       peakText, clip ? theme::bad : theme::text },
            { "RMS",        rmsText, theme::text },
            { "True peak",  formatDb (snap.truePeakMaxDb) + " dBTP", snap.truePeakMaxDb > -1.0f ? theme::bad : theme::text },
            { "Momentary",  formatLufs (snap.momentary) + " LUFS", loudnessColour (snap.momentary, target) },
            { "Short-term", formatLufs (snap.shortTerm) + " LUFS", loudnessColour (snap.shortTerm, target) },
            { "Integrated", formatLufs (snap.integrated) + " LUFS", loudnessColour (snap.integrated, target) },
            { "LRA",        juce::String (snap.loudnessRange, 1) + " LU", theme::text },
        };

        const int numRows = (int) std::size (rows);
        const int rowHeight = juce::jlimit (12, 22, numbers.getHeight() / numRows);
        auto rowArea = numbers.withHeight (rowHeight * numRows).withY (numbers.getY());

        for (const auto& row : rows)
        {
            auto line = rowArea.removeFromTop (rowHeight);
            g.setFont (theme::font (juce::jmin (12.0f, (float) rowHeight - 2.0f)));
            g.setColour (theme::textDim);
            g.drawText (row.name, line, juce::Justification::centredLeft, false);
            g.setColour (row.colour);
            g.setFont (theme::font (juce::jmin (13.0f, (float) rowHeight - 1.0f), true));
            g.drawText (row.value, line, juce::Justification::centredRight, false);
        }
    }
}

//==============================================================================
void SourceTile::drawWaveform (juce::Graphics& g, juce::Rectangle<int> r)
{
    auto area = r.reduced (4);
    juce::Rectangle<int> labels;

    if (area.getHeight() > 70)
        labels = area.removeFromBottom (14);

    const auto plot = area.toFloat();
    plotArea = plot;

    auto& v = getTimeView();
    const bool stereo = snap.numChannels > 1;
    const bool splitLanes = stereo && plot.getHeight() > 120.0f;
    const int numLanes = splitLanes ? 2 : 1;
    const float laneHeight = plot.getHeight() / (float) numLanes;
    const float gain = v.waveGain;

    drawTimeAxis (g, plot, labels.toFloat(), v);

    // amplitude grid: centre, and the levels at half lane height (shown in dBFS for the current zoom)
    for (int lane = 0; lane < numLanes; ++lane)
    {
        const float top = plot.getY() + laneHeight * (float) lane;
        const float mid = top + laneHeight * 0.5f;

        g.setColour (theme::grid);
        g.fillRect (plot.getX(), mid, plot.getWidth(), 1.0f);
        g.setColour (theme::grid.withAlpha (0.45f));
        g.fillRect (plot.getX(), mid - laneHeight * 0.25f, plot.getWidth(), 1.0f);
        g.fillRect (plot.getX(), mid + laneHeight * 0.25f, plot.getWidth(), 1.0f);

        if (laneHeight > 60.0f)
        {
            g.setColour (theme::textDim);
            g.setFont (theme::font (9.5f));
            const auto halfDb = juce::Decibels::gainToDecibels (0.5f / gain);
            const float labelX = plot.getX() + (splitLanes ? 16.0f : 3.0f);
            g.drawText (juce::String (halfDb, 1) + " dB", juce::Rectangle<float> (labelX, mid - laneHeight * 0.25f - 12.0f, 56.0f, 11.0f),
                        juce::Justification::centredLeft, false);

            if (splitLanes)
                g.drawText (lane == 0 ? "L" : "R", juce::Rectangle<float> (plot.getX() + 2.0f, top + 2.0f, 12.0f, 12.0f),
                            juce::Justification::centredLeft, false);
        }
    }

    const double sr = snap.sampleRate;
    const int width = (int) plot.getWidth();

    if (sr > 0.0 && width > 1)
    {
        const double total = v.spanSeconds * sr;
        const double endSample = getEndSample (v);
        const double startSample = endSample - total;
        const double spp = total / width;

        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (plot.toNearestInt());

        const auto scaled = [gain] (float x) { return juce::jlimit (-1.0f, 1.0f, x * gain); };

        if (spp >= 2.0)
        {
            analyzer->getWaveColumns (startSample, spp, width, columns);

            for (int lane = 0; lane < numLanes; ++lane)
            {
                const float mid = plot.getY() + laneHeight * ((float) lane + 0.5f);
                const float half = laneHeight * 0.5f - 1.0f;
                juce::RectangleList<float> peaks;

                for (int x = 0; x < width; ++x)
                {
                    const auto& col = columns[(size_t) x];

                    if (! col.valid)
                        continue;

                    float lo, hi;

                    if (splitLanes)       { lo = col.mn[lane]; hi = col.mx[lane]; }
                    else if (stereo)      { lo = juce::jmin (col.mn[0], col.mn[1]); hi = juce::jmax (col.mx[0], col.mx[1]); }
                    else                  { lo = col.mn[0]; hi = col.mx[0]; }

                    const float yTop = mid - scaled (hi) * half;
                    const float yBottom = mid - scaled (lo) * half;
                    peaks.addWithoutMerging ({ plot.getX() + (float) x, yTop, 1.0f, juce::jmax (1.0f, yBottom - yTop) });
                }

                g.setColour (snap.colour.withAlpha (0.9f));
                g.fillRectList (peaks);
            }
        }
        else
        {
            // zoomed in to sample level: draw the samples themselves
            const auto first = (juce::int64) std::floor (startSample);
            const int count = (int) std::ceil (total) + 2;
            rawL.resize ((size_t) count);
            rawR.resize ((size_t) count);
            analyzer->getRawSamples (first, count, rawL.data(), rawR.data());

            const int numPaths = splitLanes ? 2 : (stereo ? 2 : 1);

            for (int p = 0; p < numPaths; ++p)
            {
                const int lane = splitLanes ? p : 0;
                const float mid = plot.getY() + laneHeight * ((float) lane + 0.5f);
                const float half = laneHeight * 0.5f - 1.0f;
                const auto& data = p == 0 ? rawL : rawR;

                juce::Path path;
                bool penDown = false;

                for (int i = 0; i < count; ++i)
                {
                    const float value = data[(size_t) i];

                    if (std::isnan (value))
                    {
                        penDown = false;
                        continue;
                    }

                    const float x = plot.getX() + (float) (((double) (first + i) - startSample) / spp);
                    const float y = mid - scaled (value) * half;

                    if (! penDown) { path.startNewSubPath (x, y); penDown = true; }
                    else           { path.lineTo (x, y); }

                    if (spp < 0.25)
                    {
                        g.setColour (snap.colour.withAlpha (p == 0 ? 1.0f : 0.6f));
                        g.fillEllipse (x - 2.0f, y - 2.0f, 4.0f, 4.0f);
                    }
                }

                g.setColour (snap.colour.withAlpha (splitLanes || p == 0 ? 0.95f : 0.55f));
                g.strokePath (path, juce::PathStrokeType (1.5f));
            }
        }
    }

    juce::String extra;

    if (gain > 1.001f)
        extra = "+" + juce::String (juce::Decibels::gainToDecibels (gain), 1) + " dB";

    drawHoldBadge (g, plot, v, extra);
}

//==============================================================================
void SourceTile::drawSpectrum (juce::Graphics& g, juce::Rectangle<int> r)
{
    auto area = r.reduced (4);
    const bool showLabels = area.getWidth() > 220 && area.getHeight() > 90;
    juce::Rectangle<int> freqLabels, dbLabels;

    if (showLabels)
    {
        freqLabels = area.removeFromBottom (14);
        dbLabels = area.removeFromLeft (26);
        freqLabels.removeFromLeft (26);
    }

    const auto plot = area.toFloat();
    const double nyquist = snap.sampleRate > 0.0 ? snap.sampleRate * 0.5 : 24000.0;
    const double minF = 20.0, maxF = juce::jmin (20000.0, nyquist);
    const double logRange = std::log (maxF / minF);
    const float tilt = monitor.getSettings().spectrumTilt;

    const auto xForFreq = [&] (double f) { return plot.getX() + plot.getWidth() * (float) (std::log (f / minF) / logRange); };
    const auto freqForX = [&] (float x) { return minF * std::exp (logRange * (double) ((x - plot.getX()) / plot.getWidth())); };
    const auto yForDb   = [&] (float db) { return plot.getBottom() - plot.getHeight() * juce::jlimit (0.0f, 1.0f, (db - kSpecMinDb) / (kSpecMaxDb - kSpecMinDb)); };

    // grid
    g.setFont (theme::font (9.5f));

    for (double f : { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
    {
        if (f > maxF)
            continue;

        const float x = xForFreq (f);
        g.setColour ((juce::exactlyEqual (f, 100.0) || juce::exactlyEqual (f, 1000.0) || juce::exactlyEqual (f, 10000.0)) ? theme::gridStrong.withAlpha (0.6f) : theme::grid.withAlpha (0.6f));
        g.fillRect (x, plot.getY(), 1.0f, plot.getHeight());

        if (showLabels)
        {
            g.setColour (theme::textDim);
            const auto text = f >= 1000.0 ? juce::String ((int) (f / 1000.0)) + "k" : juce::String ((int) f);
            const float lx = juce::jlimit (plot.getX(), plot.getRight() - 30.0f, x - 15.0f);
            g.drawText (text, juce::Rectangle<float> (lx, (float) freqLabels.getY(), 30.0f, 14.0f),
                        juce::exactlyEqual (lx, x - 15.0f) ? juce::Justification::centred
                                                          : (lx > x - 15.0f ? juce::Justification::centredLeft : juce::Justification::centredRight), false);
        }
    }

    for (float db = 0.0f; db >= kSpecMinDb; db -= 12.0f)
    {
        const float y = yForDb (db);
        g.setColour (theme::grid.withAlpha (juce::exactlyEqual (db, 0.0f) ? 0.9f : 0.5f));
        g.fillRect (plot.getX(), y, plot.getWidth(), 1.0f);

        if (showLabels)
        {
            g.setColour (theme::textDim);
            g.drawText (juce::String ((int) db), juce::Rectangle<float> ((float) dbLabels.getX(), y - 6.0f, (float) dbLabels.getWidth() - 4.0f, 12.0f),
                        juce::Justification::centredRight, false);
        }
    }

    if (snap.spectrumDb.size() < 2 || snap.spectrumBinHz <= 0.0)
        return;

    const float smoothing = monitor.getSettings().spectrumSmoothing;
    const bool hasAverage = snap.averageEnabled && snap.spectrumAvgDb.size() > 1 && snap.spectrumAvgBinHz > 0.0;

    /* Builds the curve for one set of bins.
       - Smoothing off: per-bin levels (sine-calibrated); interpolate when zoomed in, max of
         covered bins when zoomed out.
       - Smoothing on: fractional-octave BAND levels (RTA): power summed over
         [fc / 2^(w/2), fc * 2^(w/2)] and divided by the Hann ENBW (1.5 bins). Band levels
         don't depend on the FFT size, so the live curve (4k FFT) and the average (16k FFT)
         are directly comparable for tones and noise alike; pink noise reads flat. */
    const auto buildCurve = [&] (const std::vector<float>& bins, double binHz)
    {
        const int numBins = (int) bins.size();

        if (smoothing > 0.0f)
        {
            spectrumPrefix.resize ((size_t) numBins + 1);
            spectrumPrefix[0] = 0.0;

            for (int k = 0; k < numBins; ++k)
                spectrumPrefix[(size_t) k + 1] = spectrumPrefix[(size_t) k] + std::pow (10.0, bins[(size_t) k] * 0.1);
        }

        const auto interpolate = [&] (double k)
        {
            k = juce::jlimit (0.0, (double) numBins - 1.001, k);
            const int i = (int) k;
            return bins[(size_t) i] + (bins[(size_t) i + 1] - bins[(size_t) i]) * (float) (k - i);
        };

        const auto valueFor = [&] (double f0, double f1)
        {
            const double fc = std::sqrt (f0 * f1);

            if (smoothing > 0.0f)
            {
                const double half = std::pow (2.0, smoothing * 0.5);
                const double k0 = fc / half / binHz, k1 = fc * half / binHz;

                if (k1 - k0 >= 1.0)
                {
                    // bin k covers [k - 0.5, k + 0.5): weight the band edges fractionally
                    const auto cumulative = [&] (double x)
                    {
                        x = juce::jlimit (0.0, (double) numBins, x + 0.5);
                        const int i = juce::jmin ((int) x, numBins - 1);
                        return spectrumPrefix[(size_t) i] + (x - i) * (spectrumPrefix[(size_t) i + 1] - spectrumPrefix[(size_t) i]);
                    };

                    constexpr double hannEnbw = 1.5;
                    const double power = (cumulative (k1) - cumulative (k0)) / hannEnbw;
                    return (float) (10.0 * std::log10 (juce::jmax (power, 1.0e-14)));
                }

                return interpolate (fc / binHz);
            }

            const double k0 = f0 / binHz, k1 = f1 / binHz;

            if (k1 - k0 < 1.0)
                return interpolate (0.5 * (k0 + k1));

            float best = -200.0f;

            for (int i = juce::jmax (0, (int) std::ceil (k0)); i <= juce::jmin (numBins - 1, (int) std::floor (k1)); ++i)
                best = juce::jmax (best, bins[(size_t) i]);

            return best;
        };

        juce::Path line;
        const float step = 1.5f;
        bool started = false;

        for (float x = plot.getX(); x <= plot.getRight(); x += step)
        {
            const double f0 = freqForX (x), f1 = freqForX (x + step);
            const float db = valueFor (f0, f1) + tilt * (float) std::log2 (std::sqrt (f0 * f1) / 1000.0);
            const float y = yForDb (db);

            if (! started) { line.startNewSubPath (x, y); started = true; }
            else           { line.lineTo (x, y); }
        }

        return line;
    };

    const auto fillUnder = [&] (const juce::Path& line, float alpha)
    {
        juce::Path fill (line);
        fill.lineTo (plot.getRight(), plot.getBottom());
        fill.lineTo (plot.getX(), plot.getBottom());
        fill.closeSubPath();

        g.setGradientFill (juce::ColourGradient (snap.colour.withAlpha (alpha), 0.0f, plot.getY(),
                                                 snap.colour.withAlpha (0.03f), 0.0f, plot.getBottom(), false));
        g.fillPath (fill);
    };

    const auto live = buildCurve (snap.spectrumDb, snap.spectrumBinHz);

    if (hasAverage)
    {
        // live spectrum faint in the background, the long-term average on top
        g.setColour (snap.colour.withAlpha (0.35f));
        g.strokePath (live, juce::PathStrokeType (1.0f));

        const auto average = buildCurve (snap.spectrumAvgDb, snap.spectrumAvgBinHz);
        fillUnder (average, 0.28f);
        g.setColour (snap.averageFrozen ? snap.colour.interpolatedWith (theme::warn, 0.35f) : snap.colour);
        g.strokePath (average, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved));
    }
    else
    {
        fillUnder (live, 0.35f);
        g.setColour (snap.colour);
        g.strokePath (live, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));
    }

    // info badge: average / smoothing / tilt
    juce::StringArray info;

    if (snap.averageEnabled)
    {
        const auto duration = formatDuration (snap.averageSeconds).fromFirstOccurrenceOf (":", false, false);

        if (! hasAverage)
            info.add ("avg: waiting for audio");
        else if (snap.averageCumulative)
            info.add ("avg since reset " + duration);
        else
        {
            const int window = juce::roundToInt (std::abs (monitor.getSettings().spectrumAverageSeconds));
            info.add ("avg " + (window < 60 ? juce::String (window) + " s" : juce::String (window / 60) + " min"));
        }
    }

    if (smoothing > 0.0f)
        info.add ("1/" + juce::String (juce::roundToInt (1.0f / smoothing)) + " oct");

    if (tilt != 0.0f)
        info.add ("tilt " + juce::String (tilt, 1));

    if (! info.isEmpty() && plot.getWidth() > 160.0f)
    {
        const auto text = info.joinIntoString ("   ");
        const bool frozen = snap.averageEnabled && snap.averageFrozen;

        g.setFont (theme::font (10.5f));
        const float textW = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text);
        const float holdW = frozen ? 40.0f : 0.0f;
        const float badgeW = textW + holdW + (frozen ? 22.0f : 16.0f);
        auto badge = juce::Rectangle<float> (badgeW, 17.0f).withPosition (plot.getRight() - badgeW - 4.0f, plot.getY() + 4.0f);

        g.setColour (theme::panel.withAlpha (0.85f));
        g.fillRoundedRectangle (badge, 3.0f);

        if (frozen)
        {
            auto holdArea = badge.removeFromLeft (holdW + 4.0f).reduced (3.0f, 2.0f);
            g.setColour (theme::warn);
            g.fillRoundedRectangle (holdArea, 2.0f);
            g.setColour (juce::Colours::black);
            g.setFont (theme::font (9.5f, true));
            g.drawText ("HOLD", holdArea, juce::Justification::centred, false);
            g.setFont (theme::font (10.5f));
        }

        g.setColour (theme::textDim);
        g.drawText (text, badge.reduced (6.0f, 0.0f), juce::Justification::centredRight, false);
    }
}

//==============================================================================
void SourceTile::drawLoudness (juce::Graphics& g, juce::Rectangle<int> r)
{
    auto area = r.reduced (10, 8);
    const float target = monitor.getSettings().loudnessTarget;
    const bool showGraph = area.getHeight() > 150 && area.getWidth() > 220;

    auto top = showGraph ? area.removeFromTop (juce::jlimit (70, 110, area.getHeight() * 2 / 5)) : area;

    // big integrated value
    {
        const bool wide = top.getWidth() > 300;
        auto big = wide ? top.removeFromLeft (top.getWidth() / 2) : top.removeFromTop (top.getHeight() / 2);
        const float bigSize = juce::jlimit (16.0f, 44.0f, (float) big.getHeight() * 0.55f);

        g.setColour (theme::textDim);
        g.setFont (theme::font (10.5f));
        g.drawText ("INTEGRATED", big.removeFromTop (14), juce::Justification::centredLeft, false);

        g.setColour (loudnessColour (snap.integrated, target));
        g.setFont (theme::font (bigSize, true));
        auto valueArea = big.removeFromTop (juce::roundToInt (bigSize * 1.1f));
        const auto text = formatLufs (snap.integrated);
        g.drawText (text, valueArea, juce::Justification::centredLeft, false);

        const int textWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text));
        g.setColour (theme::textDim);
        g.setFont (theme::font (juce::jmax (11.0f, bigSize * 0.35f)));
        g.drawText ("LUFS", valueArea.withTrimmedLeft (textWidth + 6), juce::Justification::centredLeft, false);

        g.setFont (theme::font (10.5f));
        g.drawText (formatDuration (snap.loudnessSeconds) + "   target " + juce::String (juce::roundToInt (target)),
                    big.removeFromTop (14), juce::Justification::centredLeft, false);

        if (! wide)
            top.removeFromTop (4);
    }

    // secondary readouts in a 2 x 3 grid
    {
        struct Item { const char* name; juce::String value; juce::Colour colour; };
        const Item items[] = {
            { "MOMENTARY",  formatLufs (snap.momentary),  loudnessColour (snap.momentary, target) },
            { "SHORT-TERM", formatLufs (snap.shortTerm),  loudnessColour (snap.shortTerm, target) },
            { "LRA (LU)",   juce::String (snap.loudnessRange, 1), theme::text },
            { "TP (dBTP)", formatDb (snap.truePeakMaxDb), snap.truePeakMaxDb > -1.0f ? theme::bad : theme::text },
            { "MAX M",      formatLufs (snap.maxMomentary), theme::text },
            { "MAX S",      formatLufs (snap.maxShortTerm), theme::text },
        };

        const int cols = 3, rows = 2;
        const int cellW = top.getWidth() / cols, cellH = top.getHeight() / rows;
        const float valueSize = juce::jlimit (11.0f, 18.0f, (float) cellH * 0.42f);

        for (int i = 0; i < 6; ++i)
        {
            juce::Rectangle<int> cell (top.getX() + (i % cols) * cellW, top.getY() + (i / cols) * cellH, cellW, cellH);
            cell.reduce (2, 2);

            g.setColour (theme::textDim);
            g.setFont (theme::font (9.5f));
            g.drawText (items[i].name, cell.removeFromTop (12), juce::Justification::centredLeft, false);

            g.setColour (items[i].colour);
            g.setFont (theme::font (valueSize, true));
            g.drawText (items[i].value, cell, juce::Justification::centredLeft, false);
        }
    }

    if (! showGraph)
        return;

    // short-term / momentary history, on the shared time axis
    area.removeFromTop (8);
    auto labelsRow = area.removeFromBottom (14).withTrimmedLeft (26).toFloat();
    auto graph = area.withTrimmedLeft (26).toFloat();
    plotArea = graph;

    auto& v = getTimeView();
    const auto yFor = [&] (float lufs) { return graph.getY() + graph.getHeight() * (v.loudTop - lufs) / v.loudRange; };

    g.setColour (theme::background);
    g.fillRect (graph);

    // LUFS grid with a step that suits the vertical zoom
    float step = 12.0f;

    for (float s : { 1.0f, 2.0f, 3.0f, 6.0f, 12.0f })
    {
        if (s / v.loudRange * graph.getHeight() >= 18.0f)
        {
            step = s;
            break;
        }
    }

    g.setFont (theme::font (9.5f));

    for (float l = std::floor (v.loudTop / step) * step; l >= v.loudTop - v.loudRange - 0.001f; l -= step)
    {
        const float y = yFor (l);

        if (y < graph.getY() - 0.5f || y > graph.getBottom() + 0.5f)
            continue;

        g.setColour (theme::grid.withAlpha (0.6f));
        g.fillRect (graph.getX(), y, graph.getWidth(), 1.0f);
        g.setColour (theme::textDim);
        g.drawText (juce::String (juce::roundToInt (l)), juce::Rectangle<float> ((float) area.getX(), y - 6.0f, 22.0f, 12.0f),
                    juce::Justification::centredRight, false);
    }

    drawTimeAxis (g, graph, labelsRow, v);

    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (graph.toNearestInt());

        const float dashes[] = { 5.0f, 4.0f };
        g.setColour (theme::warn.withAlpha (0.9f));
        g.drawDashedLine ({ graph.getX(), yFor (target), graph.getRight(), yFor (target) }, dashes, 2, 1.2f);

        const double sr = snap.sampleRate;

        if (sr > 0.0 && snap.loudnessBlockSamples > 0 && graph.getWidth() > 1.0f)
        {
            const double total = v.spanSeconds * sr;
            const double endSample = getEndSample (v);
            const double startSample = endSample - total;
            const double spp = total / graph.getWidth();

            analyzer->getLoudnessPoints (startSample, endSample, (int) graph.getWidth(), loudPoints);

            const auto drawLine = [&] (bool shortTermLine, juce::Colour colour, float thickness)
            {
                juce::Path p;
                bool penDown = false;

                for (const auto& pt : loudPoints)
                {
                    const float value = shortTermLine ? pt.shortTerm : pt.momentary;

                    if (value <= -99.0f) { penDown = false; continue; }

                    const float x = graph.getX() + (float) ((pt.sample - startSample) / spp);
                    const float y = yFor (value);

                    if (! penDown) { p.startNewSubPath (x, y); penDown = true; }
                    else           { p.lineTo (x, y); }
                }

                g.setColour (colour);
                g.strokePath (p, juce::PathStrokeType (thickness));
            };

            drawLine (false, snap.colour.withAlpha (0.35f), 1.0f);
            drawLine (true, snap.colour, 1.8f);
        }
    }

    g.setColour (theme::textDim);
    g.setFont (theme::font (9.5f));
    g.drawText ("short-term  /  momentary", graph.reduced (6.0f, 5.0f), juce::Justification::topLeft, false);

    drawHoldBadge (g, graph, v, juce::String (juce::roundToInt (v.loudRange)) + " LU");
}

//==============================================================================
void SourceTile::drawScope (juce::Graphics& g, juce::Rectangle<int> r)
{
    auto area = r.reduced (8);
    juce::Rectangle<int> corrArea;

    if (area.getHeight() > 100)
    {
        corrArea = area.removeFromBottom (16);
        area.removeFromBottom (6);
    }

    const int size = juce::jmin (area.getWidth(), area.getHeight());
    const auto square = area.withSizeKeepingCentre (size, size).toFloat();
    const auto centre = square.getCentre();
    const float radius = (float) size * 0.5f;

    // grid: circle, L/R diagonals, M/S axes
    g.setColour (theme::background);
    g.fillEllipse (square);
    g.setColour (theme::grid);
    g.drawEllipse (square, 1.0f);
    g.drawEllipse (square.reduced (radius * 0.5f), 1.0f);
    g.drawLine (centre.x, square.getY(), centre.x, square.getBottom(), 1.0f);
    g.drawLine (square.getX(), centre.y, square.getRight(), centre.y, 1.0f);

    const float d = radius * 0.7071f;
    g.setColour (theme::grid.withAlpha (0.6f));
    g.drawLine (centre.x - d, centre.y - d, centre.x + d, centre.y + d, 1.0f);
    g.drawLine (centre.x + d, centre.y - d, centre.x - d, centre.y + d, 1.0f);

    if (size > 120)
    {
        g.setColour (theme::textDim);
        g.setFont (theme::font (10.0f));
        g.drawText ("L", juce::Rectangle<float> (centre.x - d - 14.0f, centre.y - d - 14.0f, 12.0f, 12.0f), juce::Justification::centred, false);
        g.drawText ("R", juce::Rectangle<float> (centre.x + d + 2.0f,  centre.y - d - 14.0f, 12.0f, 12.0f), juce::Justification::centred, false);
        g.drawText ("M", juce::Rectangle<float> (centre.x + 3.0f, square.getY() + 2.0f, 12.0f, 12.0f), juce::Justification::centred, false);
    }

    const int n = (int) snap.scopeL.size();

    if (n > 0)
    {
        // gentle auto-gain so quiet material is still visible
        float peak = 0.0f;

        for (int i = 0; i < n; ++i)
            peak = juce::jmax (peak, std::abs (snap.scopeL[(size_t) i]), std::abs (snap.scopeR[(size_t) i]));

        const float wanted = juce::jlimit (1.0f, 8.0f, 0.8f / juce::jmax (peak, 1.0e-4f));
        scopeGain += (wanted - scopeGain) * (wanted < scopeGain ? 0.5f : 0.05f);

        const float scale = radius * scopeGain;
        juce::RectangleList<float> dots;

        for (int i = 0; i < n; ++i)
        {
            const float l = snap.scopeL[(size_t) i], rr = snap.scopeR[(size_t) i];
            float px = (rr - l) * 0.5f * scale;
            float py = (l + rr) * 0.5f * scale;

            const float len = std::sqrt (px * px + py * py);

            if (len > radius)
            {
                px *= radius / len;
                py *= radius / len;
            }

            dots.addWithoutMerging ({ centre.x + px - 0.75f, centre.y - py - 0.75f, 1.5f, 1.5f });
        }

        g.setColour (snap.colour.withAlpha (0.55f));
        g.fillRectList (dots);

        if (scopeGain > 1.05f && size > 120)
        {
            g.setColour (theme::textDim);
            g.setFont (theme::font (10.0f));
            g.drawText ("+" + juce::String (juce::roundToInt (juce::Decibels::gainToDecibels (scopeGain))) + " dB",
                        square.reduced (4.0f), juce::Justification::bottomRight, false);
        }
    }

    if (! corrArea.isEmpty())
        drawCorrelationBar (g, corrArea.withSizeKeepingCentre (juce::jmax (size, 160), corrArea.getHeight()));
}

//==============================================================================
void SourceTile::timeViewChanged()
{
    repaint();

    if (onTimeViewChanged != nullptr)
        onTimeViewChanged();
}

void SourceTile::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        showContextMenu();
        return;
    }

    if (isTimeBasedView() && plotArea.contains (e.position))
    {
        dragging = true;
        lastDrag = e.position;
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }
}

void SourceTile::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging || plotArea.isEmpty())
        return;

    const auto delta = e.position - lastDrag;
    lastDrag = e.position;

    auto& v = getTimeView();

    if (std::abs (delta.x) > 0.0f)
        v.pan (-(double) delta.x / plotArea.getWidth() * v.spanSeconds);   // content follows the mouse

    if (getEffectiveView() == ViewMode::loudness && std::abs (delta.y) > 0.0f)
        v.panLoudness (delta.y / plotArea.getHeight() * v.loudRange);

    timeViewChanged();
}

void SourceTile::mouseUp (const juce::MouseEvent&)
{
    dragging = false;
    setMouseCursor (juce::MouseCursor::NormalCursor);
}

void SourceTile::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() && onToggleFocus != nullptr)
        onToggleFocus (*this);
}

void SourceTile::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (! isTimeBasedView() || plotArea.isEmpty())
    {
        Component::mouseWheelMove (e, wheel);
        return;
    }

    auto& v = getTimeView();
    const double anchorX = (e.position.x - plotArea.getX()) / plotArea.getWidth();

    if (e.mods.isAltDown() || e.mods.isCommandDown())
    {
        const double factor = std::exp ((double) wheel.deltaY * 3.0);   // scroll up = zoom in

        if (getEffectiveView() == ViewMode::waveform)
            v.zoomWave (factor);
        else
            v.zoomLoudness (1.0 / factor, (e.position.y - plotArea.getY()) / plotArea.getHeight());
    }
    else
    {
        float dx = wheel.deltaX, dy = wheel.deltaY;

        if (e.mods.isShiftDown() && juce::approximatelyEqual (dx, 0.0f))
            std::swap (dx, dy);

        if (std::abs (dx) > std::abs (dy))
            v.pan (-(double) dx * v.spanSeconds * 0.8);
        else
            v.zoomTime (std::exp (-(double) dy * 3.0), anchorX);
    }

    timeViewChanged();
}

void SourceTile::mouseMagnify (const juce::MouseEvent& e, float scaleFactor)
{
    if (! isTimeBasedView() || plotArea.isEmpty() || scaleFactor <= 0.0f)
        return;

    getTimeView().zoomTime (1.0 / scaleFactor, (e.position.x - plotArea.getX()) / plotArea.getWidth());
    timeViewChanged();
}

void SourceTile::showContextMenu()
{
    auto& settings = monitor.getSettings();
    const auto id = snap.instanceId;
    const auto it = settings.viewOverrides.find (id);
    const bool hasOverride = it != settings.viewOverrides.end();

    juce::PopupMenu menu;
    menu.addSectionHeader (displayName);
    menu.addItem (1, "Follow global view (" + viewModeName (settings.viewMode) + ")", true, ! hasOverride);

    for (int m = 0; m < (int) ViewMode::numModes; ++m)
        menu.addItem (10 + m, viewModeName ((ViewMode) m), id.isNotEmpty(), hasOverride && it->second == m);

    menu.addSeparator();

    if (isTimeBasedView())
    {
        menu.addItem (200, "Go live", getTimeView().held);
        menu.addItem (201, "Reset zoom");
        menu.addItem (202, "Link zoom & position across sources", true, settings.linkViews);
        menu.addSeparator();
    }

    if (getEffectiveView() == ViewMode::spectrum && snap.averageEnabled)
        menu.addItem (102, "Reset average spectrum");

    menu.addItem (100, "Reset loudness, true-peak, clips and average");

    if (! snap.isVirtual && monitor.isInReaper() && snap.trackGuid.isNotEmpty())
    {
        menu.addSeparator();
        menu.addItem (400, "Select track in REAPER");
        menu.addItem (401, "Open this relay's FX window", snap.fxIndex >= 0);
        menu.addItem (402, "Open track FX chain");
    }

    if (snap.isVirtual)
    {
        menu.addSeparator();
        menu.addItem (300, "Edit virtual track...");
        menu.addItem (301, "Delete virtual track");
    }
    else
    {
        menu.addSeparator();
        menu.addItem (302, "New virtual track with this source...");
    }
    menu.addItem (101, focused ? "Back to grid" : "Focus (double-click)");

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                        [safe = juce::Component::SafePointer<SourceTile> (this), id] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        auto& s = safe->monitor.getSettings();

        if (result == 1)
            s.viewOverrides.erase (id);
        else if (result >= 10 && result < 10 + (int) ViewMode::numModes)
            s.viewOverrides[id] = result - 10;
        else if (result == 100)
            safe->analyzer->requestReset();
        else if (result == 102)
            safe->analyzer->requestAverageReset();
        else if (result == 101 && safe->onToggleFocus != nullptr)
            safe->onToggleFocus (*safe);
        else if (result == 200)
            safe->getTimeView().goLive();
        else if (result == 201)
            safe->getTimeView().resetZoom();
        else if (result == 202 && safe->onToggleLink != nullptr)
            safe->onToggleLink();
        else if (result == 300 && safe->onEditVirtual != nullptr)
            safe->onEditVirtual (id);
        else if (result == 301 && safe->onDeleteVirtual != nullptr)
            safe->onDeleteVirtual (id);
        else if (result == 302 && safe->onNewVirtual != nullptr)
            safe->onNewVirtual (id);
        else if (result == 400)
            safe->monitor.selectTrack (safe->snap.trackGuid);
        else if (result == 401)
            safe->monitor.showRelayFx (safe->snap.trackGuid, safe->snap.fxIndex);
        else if (result == 402)
            safe->monitor.showTrackFxChain (safe->snap.trackGuid);

        if (result >= 300)
            return;   // the tile may be gone

        if (safe != nullptr)
        {
            safe->refresh (true);

            if (result >= 200)
                safe->timeViewChanged();
        }
    });
}
}
