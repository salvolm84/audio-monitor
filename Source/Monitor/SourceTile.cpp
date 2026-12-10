#include "SourceTile.h"
#include "LoudnessReport.h"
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

    /** Scale of the Meters view for one meter standard (values in the standard's units). */
    struct MeterScale
    {
        float minU = 0.0f, maxU = 1.0f;                       // displayed range
        float greenTo = 0.0f, warnAt = 0.0f, badAt = 0.0f;    // colour zones
        float offset = 0.0f;            // units = dBFS - offset ...
        bool bbcMarks = false;          // ... or BBC marks: 4 = -18 dBFS, 4 dB per mark
        bool showPeak = false, loudnessBars = false;
        juce::String readout;
        std::vector<std::pair<float, juce::String>> ticks;

        float toUnits (float dbfs) const noexcept
        {
            if (dbfs <= -99.0f)
                return minU - 1.0f;

            return bbcMarks ? (dbfs + 18.0f) / 4.0f + 4.0f : dbfs - offset;
        }

        float norm (float units) const noexcept   { return juce::jlimit (0.0f, 1.0f, (units - minU) / (maxU - minU)); }

        static MeterScale range (float lo, float hi, float green, float warn, float bad)
        {
            MeterScale m;
            m.minU = lo; m.maxU = hi;
            m.greenTo = green; m.warnAt = warn; m.badAt = bad;
            return m;
        }
    };

    MeterScale meterScale (MeterStandard st)
    {
        const auto ticks = [] (std::initializer_list<float> values, bool plusSign, const char* zeroLabel = nullptr)
        {
            std::vector<std::pair<float, juce::String>> t;

            for (float v : values)
            {
                juce::String label = juce::approximatelyEqual (v, 0.0f) && zeroLabel != nullptr ? juce::String (zeroLabel)
                                   : ((plusSign && v > 0.0f ? "+" : "") + juce::String (juce::roundToInt (v)));
                t.push_back ({ v, label });
            }

            return t;
        };

        auto s = MeterScale::range (kMeterMinDb, kMeterMaxDb, -18.0f, -9.0f, -3.0f);

        switch (st)
        {
            case MeterStandard::vu:
                s = MeterScale::range (-20.0f, 3.0f, -3.0f, -1.0f, 0.0f);
                s.offset = -18.0f;
                s.readout = "VU";
                s.ticks = ticks ({ 3, 2, 1, 0, -1, -2, -3, -5, -7, -10, -20 }, true);
                break;

            case MeterStandard::ppmEbu:
                s = MeterScale::range (-12.0f, 12.0f, 0.0f, 4.0f, 9.0f);
                s.offset = -18.0f;
                s.readout = "PPM (rel. TEST)";
                s.ticks = ticks ({ 12, 8, 4, 0, -4, -8, -12 }, true, "TEST");
                break;

            case MeterStandard::ppmBbc:
                s = MeterScale::range (0.0f, 7.0f, 4.0f, 6.0f, 6.25f);
                s.bbcMarks = true;
                s.readout = "PPM mark";
                s.ticks = ticks ({ 7, 6, 5, 4, 3, 2, 1 }, false);
                break;

            case MeterStandard::ppmDin:
                s = MeterScale::range (-50.0f, 5.0f, -10.0f, -3.0f, 0.0f);
                s.offset = -9.0f;
                s.readout = "PPM (dB)";
                s.ticks = ticks ({ 5, 0, -5, -10, -20, -30, -40, -50 }, true);
                break;

            case MeterStandard::k20:
            case MeterStandard::k14:
            case MeterStandard::k12:
            {
                const float k = st == MeterStandard::k20 ? 20.0f : (st == MeterStandard::k14 ? 14.0f : 12.0f);
                s = MeterScale::range (-k - 20.0f, k, 0.0f, 4.0f, 8.0f);
                s.offset = -k;
                s.showPeak = true;
                s.readout = st == MeterStandard::k20 ? "K-20" : (st == MeterStandard::k14 ? "K-14" : "K-12");

                for (float v = k; v >= -k - 20.0f; v -= 4.0f)
                    s.ticks.push_back ({ v, (v > 0 ? "+" : "") + juce::String (juce::roundToInt (v)) });

                break;
            }

            case MeterStandard::digital:
            case MeterStandard::numStandards:
                s = MeterScale::range (kMeterMinDb, kMeterMaxDb, -18.0f, -9.0f, -3.0f);
                s.showPeak = true;
                s.loudnessBars = true;
                s.ticks = ticks ({ 6, 0, -6, -12, -18, -24, -36, -48, -60 }, false);
                break;
        }

        return s;
    }

    /** Main bar value (dBFS-equivalent) for a channel under a meter standard. */
    float meterValue (MeterStandard st, const SourceSnapshot& s, int c)
    {
        switch (st)
        {
            case MeterStandard::vu:     return s.vuDb[c];
            case MeterStandard::ppmEbu:
            case MeterStandard::ppmBbc: return s.ppm2Db[c];
            case MeterStandard::ppmDin: return s.ppm1Db[c];
            case MeterStandard::digital:
            case MeterStandard::k20:
            case MeterStandard::k14:
            case MeterStandard::k12:
            case MeterStandard::numStandards: break;
        }

        return s.rmsDb[c];
    }

    juce::ColourGradient meterGradient (juce::Rectangle<float> bar, float alpha, const MeterScale& sc)
    {
        juce::ColourGradient grad (theme::good.withAlpha (alpha), 0.0f, bar.getBottom(),
                                   theme::bad.withAlpha (alpha), 0.0f, bar.getY(), false);
        // gradient runs bottom (0) -> top (1), i.e. exactly the meter's normalised scale
        grad.addColour ((double) sc.norm (sc.greenTo), theme::good.withAlpha (alpha));
        grad.addColour ((double) sc.norm (sc.warnAt), theme::warn.withAlpha (alpha));
        grad.addColour ((double) sc.norm (sc.badAt), theme::bad.withAlpha (alpha));
        return grad;
    }

    /** Vertical meter bar: main value (solid), optional peak (translucent) + hold line, clip LED.
        NaN peak/hold = not shown. */
    void drawLevelBar (juce::Graphics& g, juce::Rectangle<float> bar, const MeterScale& sc,
                       float peakU, float holdU, float valueU, bool clipped, bool showClip)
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

        const auto yFor = [&] (float u) { return bar.getBottom() - bar.getHeight() * sc.norm (u); };

        if (! std::isnan (peakU))
        {
            g.setGradientFill (meterGradient (bar, 0.45f, sc));
            g.fillRect (bar.withTop (yFor (peakU)));
        }

        g.setGradientFill (meterGradient (bar, 1.0f, sc));
        g.fillRect (bar.withTop (yFor (valueU)));

        if (! std::isnan (holdU) && holdU > sc.minU)
        {
            g.setColour (holdU >= sc.badAt ? theme::bad : theme::text);
            g.fillRect (bar.getX(), yFor (holdU) - 1.0f, bar.getWidth(), 2.0f);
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
        else if (view == ViewMode::phase)
        {
            parts = SourceSnapshot::phase;
            analyzer->requestPhase();
        }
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

    // sources that aren't receiving audio change little: repaint them at ~4 fps
    idleFrames = (snap.receiving || ! snap.alive) ? 0 : idleFrames + 1;

    if (visible && (idleFrames == 0 || idleFrames % 8 == 1))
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
    return view == ViewMode::waveform || view == ViewMode::loudness || view == ViewMode::spectrogram;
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
        case ViewMode::spectrogram: drawSpectrogram (g, body); break;
        case ViewMode::phase:    drawPhase    (g, body); break;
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

void SourceTile::drawCached (juce::Graphics& g, CachedLayer& layer, juce::Rectangle<int> area, const juce::String& key,
                             const std::function<void (juce::Graphics&)>& draw)
{
    if (area.isEmpty())
        return;

    const float scale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const int w = (int) std::ceil ((float) area.getWidth() * scale), h = (int) std::ceil ((float) area.getHeight() * scale);

    if (layer.key != key || ! juce::approximatelyEqual (layer.scale, scale) || layer.image.getWidth() != w || layer.image.getHeight() != h)
    {
        layer.image = juce::Image (juce::Image::ARGB, w, h, true);
        juce::Graphics ig (layer.image);
        ig.addTransform (juce::AffineTransform::translation ((float) -area.getX(), (float) -area.getY()).scaled (scale));
        draw (ig);
        layer.key = key;
        layer.scale = scale;
    }

    g.drawImage (layer.image, area.toFloat());
}

void SourceTile::drawHeader (juce::Graphics& g, juce::Rectangle<int> r)
{
    juce::String key;
    key << displayName << '|' << (int) snap.alive << (int) snap.rendering << (int) snap.receiving << '|' << snap.sampleRate << '|'
        << snap.numChannels << '|' << snap.location << '|' << snap.virtualDescription << '|' << (int) snap.isVirtual << '|'
        << (int) getEffectiveView() << (int) monitor.getSettings().viewMode << '|' << (int) snap.colour.getARGB() << '|' << r.toString();

    drawCached (g, headerLayer, r, key, [this, r] (juce::Graphics& lg) { drawHeaderContent (lg, r); });
}

void SourceTile::drawHeaderContent (juce::Graphics& g, juce::Rectangle<int> r)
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
    const auto& settings = monitor.getSettings();
    const float target = settings.loudnessTarget;
    const auto standard = settings.meterStandard;
    const auto sc = meterScale (standard);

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
        area.removeFromLeft (30);

    const int nch = juce::jmax (1, snap.numChannels);
    const int numLufsBars = sc.loudnessBars ? 2 : 0;
    const int numBars = nch + numLufsBars;
    const int gap = 4, groupGap = numLufsBars > 0 ? 10 : 0;
    const int barWidth = juce::jlimit (6, 56, (area.getWidth() - (numBars - 1) * gap - groupGap) / numBars);
    const int groupWidth = numBars * barWidth + (numBars - 1) * gap + groupGap;

    auto barsArea = area.withSizeKeepingCentre (juce::jmin (area.getWidth(), groupWidth), area.getHeight()).toFloat();
    const auto scaleArea = showScale ? juce::Rectangle<int> (juce::roundToInt (barsArea.getX()) - 30, area.getY(), 30, area.getHeight())
                                     : juce::Rectangle<int>();
    const float meterTop = barsArea.getY() + 7.0f;   // aligned below the clip LEDs
    juce::Rectangle<float> meterRange (barsArea.getX(), meterTop, barsArea.getWidth(), barsArea.getBottom() - meterTop);

    // scale (static: cached)
    if (showScale)
    {
        const auto layerArea = juce::Rectangle<int>::leftTopRightBottom (scaleArea.getX(), scaleArea.getY() - 6,
                                                                         juce::roundToInt (barsArea.getRight()) + 1, scaleArea.getBottom() + 6);
        juce::String key;
        key << (int) standard << '|' << layerArea.toString() << '|' << meterRange.toString();

        drawCached (g, meterScaleLayer, layerArea, key, [&] (juce::Graphics& lg)
        {
            lg.setFont (theme::font (9.5f));
            float lastY = -100.0f;

            for (const auto& [units, label] : sc.ticks)
            {
                const float y = meterRange.getBottom() - meterRange.getHeight() * sc.norm (units);

                if (std::abs (y - lastY) < 11.0f)
                    continue;   // too dense for this height

                lastY = y;
                lg.setColour (units >= sc.badAt ? theme::bad.withAlpha (0.8f) : theme::textDim);
                lg.drawText (label, juce::Rectangle<float> ((float) scaleArea.getX(), y - 6.0f, (float) scaleArea.getWidth() - 4.0f, 12.0f),
                             juce::Justification::centredRight, false);
                lg.setColour (theme::grid.withAlpha (0.6f));
                lg.fillRect ((float) scaleArea.getRight() - 2.0f, y, barsArea.getRight() - (float) scaleArea.getRight() + 2.0f, 1.0f);
            }
        });
    }

    float x = barsArea.getX();
    const char* channelNames[] = { "L", "R" };
    g.setFont (theme::font (10.0f));

    for (int c = 0; c < nch; ++c)
    {
        juce::Rectangle<float> bar (x, barsArea.getY(), (float) barWidth, barsArea.getHeight());
        const auto value = meterValue (standard, snap, c);
        drawLevelBar (g, bar, sc,
                      sc.showPeak ? sc.toUnits (snap.peakDb[c]) : std::numeric_limits<float>::quiet_NaN(),
                      sc.showPeak ? sc.toUnits (snap.holdDb[c]) : std::numeric_limits<float>::quiet_NaN(),
                      sc.toUnits (value), snap.clipped[c], true);

        g.setColour (theme::textDim);
        g.drawText (nch == 1 ? (barWidth >= 26 ? "Mono" : "C") : channelNames[c], juce::Rectangle<float> (x, (float) labelRow.getY(), (float) barWidth, 14.0f),
                    juce::Justification::centred, false);
        x += (float) (barWidth + gap);
    }

    if (numLufsBars > 0)
    {
        x += (float) (groupGap - gap) + (float) gap;
        x -= (float) gap;

        const std::pair<const char*, float> lufsBars[] = { { "M", snap.momentary }, { "S", snap.shortTerm } };

        for (const auto& [name, value] : lufsBars)
        {
            juce::Rectangle<float> bar (x, meterTop, (float) barWidth, meterRange.getHeight());
            drawLoudnessBar (g, bar, value, target, loudnessColour (value, target).interpolatedWith (snap.colour, 0.3f));

            g.setColour (theme::textDim);
            g.drawText (name, juce::Rectangle<float> (x, (float) labelRow.getY(), (float) barWidth, 14.0f), juce::Justification::centred, false);
            x += (float) (barWidth + gap);
        }
    }

    // numeric readouts
    if (! numbers.isEmpty())
    {
        struct Row { juce::String name, value; juce::Colour colour; };
        std::vector<Row> rows;

        const auto pair = [nch] (const juce::String& a, const juce::String& b) { return nch > 1 ? a + "  " + b : a; };
        const bool clip = snap.clipped[0] || snap.clipped[1];

        if (standard != MeterStandard::digital)
        {
            const auto fmt = [&] (int c)
            {
                const float u = sc.toUnits (meterValue (standard, snap, c));
                return u <= sc.minU ? juce::String ("--") : juce::String (u, 1);
            };

            const bool over = sc.toUnits (meterValue (standard, snap, 0)) >= sc.badAt
                           || (nch > 1 && sc.toUnits (meterValue (standard, snap, 1)) >= sc.badAt);
            rows.push_back ({ sc.readout, pair (fmt (0), fmt (1)), over ? theme::bad : theme::text });
        }

        rows.push_back ({ "Peak", pair (formatDb (snap.holdDb[0]), formatDb (snap.holdDb[1])), clip ? theme::bad : theme::text });
        rows.push_back ({ "RMS", pair (formatDb (snap.rmsDb[0]), formatDb (snap.rmsDb[1])), theme::text });
        rows.push_back ({ "True peak", formatDb (snap.truePeakMaxDb) + " dBTP",
                          snap.truePeakMaxDb > settings.standard().maxTruePeak ? theme::bad : theme::text });
        rows.push_back ({ "Momentary", formatLufs (snap.momentary) + " LUFS", loudnessColour (snap.momentary, target) });
        rows.push_back ({ "Short-term", formatLufs (snap.shortTerm) + " LUFS", loudnessColour (snap.shortTerm, target) });
        rows.push_back ({ "Integrated", formatLufs (snap.integrated) + " LUFS", loudnessColour (snap.integrated, target) });
        rows.push_back ({ "LRA", juce::String (snap.loudnessRange, 1) + " LU", theme::text });

        const int numRows = (int) rows.size();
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
                // one filled outline per run of valid columns (much cheaper than per-column rects)
                juce::Path envelope;
                int runStart = -1;

                const auto flush = [&] (int end)
                {
                    if (runStart < 0)
                        return;

                    envelope.startNewSubPath (plot.getX() + (float) runStart, envelopeTop[(size_t) runStart]);

                    for (int x = runStart + 1; x < end; ++x)
                        envelope.lineTo (plot.getX() + (float) x + 0.5f, envelopeTop[(size_t) x]);

                    envelope.lineTo (plot.getX() + (float) end, envelopeTop[(size_t) end - 1]);
                    envelope.lineTo (plot.getX() + (float) end, envelopeBottom[(size_t) end - 1]);

                    for (int x = end - 1; x > runStart; --x)
                        envelope.lineTo (plot.getX() + (float) x + 0.5f, envelopeBottom[(size_t) x]);

                    envelope.lineTo (plot.getX() + (float) runStart, envelopeBottom[(size_t) runStart]);
                    envelope.closeSubPath();
                    runStart = -1;
                };

                envelopeTop.resize ((size_t) width);
                envelopeBottom.resize ((size_t) width);

                for (int x = 0; x < width; ++x)
                {
                    const auto& col = columns[(size_t) x];

                    if (! col.valid)
                    {
                        flush (x);
                        continue;
                    }

                    float lo, hi;

                    if (splitLanes)       { lo = col.mn[lane]; hi = col.mx[lane]; }
                    else if (stereo)      { lo = juce::jmin (col.mn[0], col.mn[1]); hi = juce::jmax (col.mx[0], col.mx[1]); }
                    else                  { lo = col.mn[0]; hi = col.mx[0]; }

                    const float yTop = mid - scaled (hi) * half;
                    envelopeTop[(size_t) x] = yTop;
                    envelopeBottom[(size_t) x] = juce::jmax (yTop + 1.0f, mid - scaled (lo) * half);

                    if (runStart < 0)
                        runStart = x;
                }

                flush (width);
                g.setColour (snap.colour.withAlpha (0.9f));
                g.fillPath (envelope);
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

    auto& settings = monitor.getSettings();
    const auto plot = area.toFloat();
    const double nyquist = snap.sampleRate > 0.0 ? snap.sampleRate * 0.5 : 24000.0;
    const double minF = 20.0, maxF = juce::jmin (20000.0, nyquist);
    const double logRange = std::log (maxF / minF);
    const float tilt = settings.spectrumTilt;
    const float smoothing = settings.spectrumSmoothing;

    const SpectrumReference* reference = nullptr;

    for (const auto& ref : settings.spectrumReferences)
        if (ref.id == settings.activeReference)
            reference = &ref;

    const bool difference = settings.spectrumDifference && reference != nullptr;
    const float yMin = difference ? -24.0f : kSpecMinDb, yMax = difference ? 24.0f : kSpecMaxDb;

    const auto xForFreq = [&] (double f) { return plot.getX() + plot.getWidth() * (float) (std::log (f / minF) / logRange); };
    const auto freqForX = [&] (float x) { return minF * std::exp (logRange * (double) ((x - plot.getX()) / plot.getWidth())); };
    const auto yForDb   = [&] (float db) { return plot.getBottom() - plot.getHeight() * juce::jlimit (0.0f, 1.0f, (db - yMin) / (yMax - yMin)); };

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

    const float gridStep = difference ? 6.0f : 12.0f;

    for (float db = yMax - std::fmod (yMax, gridStep); db >= yMin; db -= gridStep)
    {
        const float y = yForDb (db);
        g.setColour (theme::grid.withAlpha (juce::exactlyEqual (db, 0.0f) ? 0.9f : 0.5f));
        g.fillRect (plot.getX(), y, plot.getWidth(), 1.0f);

        if (showLabels)
        {
            g.setColour (theme::textDim);
            g.drawText ((difference && db > 0 ? "+" : "") + juce::String ((int) db),
                        juce::Rectangle<float> ((float) dbLabels.getX(), y - 6.0f, (float) dbLabels.getWidth() - 4.0f, 12.0f),
                        juce::Justification::centredRight, false);
        }
    }

    if (snap.spectrumDb.size() < 2 || snap.spectrumBinHz <= 0.0)
        return;

    /* Evaluates one set of bins at every plot step (dB, tilt applied).
       - Smoothing off: per-bin levels (sine-calibrated); interpolate when zoomed in, max of
         covered bins when zoomed out.
       - Smoothing on: fractional-octave BAND levels (RTA): power summed over
         [fc / 2^(w/2), fc * 2^(w/2)] and divided by the Hann ENBW (1.5 bins). Band levels
         don't depend on the FFT size, so the live curve (4k FFT), the average (16k FFT) and
         references are directly comparable for tones and noise alike; pink noise reads flat. */
    constexpr float step = 1.5f;
    const int numPoints = juce::jmax (2, (int) (plot.getWidth() / step) + 1);

    const auto evaluate = [&] (const std::vector<float>& bins, double binHz, std::vector<float>& out)
    {
        const int numBins = (int) bins.size();
        out.resize ((size_t) numPoints);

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

        for (int p = 0; p < numPoints; ++p)
        {
            const float x = plot.getX() + (float) p * step;
            const double f0 = freqForX (x), f1 = freqForX (x + step);
            const double fc = std::sqrt (f0 * f1);
            float value;

            if (smoothing > 0.0f)
            {
                const double half = std::pow (2.0, smoothing * 0.5);
                const double k0 = fc / half / binHz, k1 = fc * half / binHz;

                if (k1 - k0 >= 1.0)
                {
                    // bin k covers [k - 0.5, k + 0.5): weight the band edges fractionally
                    const auto cumulative = [&] (double xb)
                    {
                        xb = juce::jlimit (0.0, (double) numBins, xb + 0.5);
                        const int i = juce::jmin ((int) xb, numBins - 1);
                        return spectrumPrefix[(size_t) i] + (xb - i) * (spectrumPrefix[(size_t) i + 1] - spectrumPrefix[(size_t) i]);
                    };

                    constexpr double hannEnbw = 1.5;
                    const double power = (cumulative (k1) - cumulative (k0)) / hannEnbw;
                    value = (float) (10.0 * std::log10 (juce::jmax (power, 1.0e-14)));
                }
                else
                {
                    value = interpolate (fc / binHz);
                }
            }
            else
            {
                const double k0 = f0 / binHz, k1 = f1 / binHz;

                if (k1 - k0 < 1.0)
                {
                    value = interpolate (0.5 * (k0 + k1));
                }
                else
                {
                    value = -200.0f;

                    for (int i = juce::jmax (0, (int) std::ceil (k0)); i <= juce::jmin (numBins - 1, (int) std::floor (k1)); ++i)
                        value = juce::jmax (value, bins[(size_t) i]);
                }
            }

            out[(size_t) p] = value + tilt * (float) std::log2 (fc / 1000.0);
        }
    };

    const auto toPath = [&] (const std::vector<float>& values)
    {
        juce::Path path;

        for (int p = 0; p < (int) values.size(); ++p)
        {
            const float x = plot.getX() + (float) p * step;
            const float v = difference ? values[(size_t) p] - curveRef[(size_t) p] : values[(size_t) p];

            if (p == 0) path.startNewSubPath (x, yForDb (v));
            else        path.lineTo (x, yForDb (v));
        }

        return path;
    };

    const auto fillUnder = [&] (const juce::Path& line, float alpha)
    {
        juce::Path fill (line);
        const float base = difference ? yForDb (0.0f) : plot.getBottom();
        fill.lineTo (plot.getRight(), base);
        fill.lineTo (plot.getX(), base);
        fill.closeSubPath();

        g.setGradientFill (juce::ColourGradient (snap.colour.withAlpha (alpha), 0.0f, plot.getY(),
                                                 snap.colour.withAlpha (0.03f), 0.0f, plot.getBottom(), false));
        g.fillPath (fill);
    };

    // the average and reference curves change rarely: re-evaluate only when they or the geometry change
    const int geometryKey = juce::String (juce::String (plot.getX()) + "/" + juce::String (plot.getWidth()) + "/"
                                          + juce::String (smoothing) + "/" + juce::String (tilt)).hashCode();
    const bool geometryChanged = geometryKey != curveCacheKey;
    curveCacheKey = geometryKey;

    if (reference != nullptr && (geometryChanged || refCacheId != reference->id || curveRef.size() != (size_t) numPoints))
    {
        evaluate (reference->db, reference->binHz, curveRef);
        refCacheId = reference->id;
    }

    const bool hasAverage = snap.averageEnabled && snap.spectrumAvgDb.size() > 1 && snap.spectrumAvgBinHz > 0.0;
    evaluate (snap.spectrumDb, snap.spectrumBinHz, curveLive);

    juce::Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (plot.toNearestInt());

    // reference curve (absolute mode), dashed
    if (reference != nullptr && ! difference)
    {
        juce::Path refPath;
        const auto refLine = toPath (curveRef);
        const float dashes[] = { 6.0f, 4.0f };
        juce::PathStrokeType (1.4f).createDashedStroke (refPath, refLine, dashes, 2);
        g.setColour (juce::Colours::white.withAlpha (0.7f));
        g.fillPath (refPath);
    }

    if (hasAverage)
    {
        // live spectrum faint in the background, the long-term average on top
        g.setColour (snap.colour.withAlpha (0.35f));
        g.strokePath (toPath (curveLive), juce::PathStrokeType (1.0f));

        if (geometryChanged || avgCacheVersion != snap.averageVersion || curveAvg.size() != (size_t) numPoints)
        {
            evaluate (snap.spectrumAvgDb, snap.spectrumAvgBinHz, curveAvg);
            avgCacheVersion = snap.averageVersion;
        }

        const auto average = toPath (curveAvg);
        fillUnder (average, 0.28f);
        g.setColour (snap.averageFrozen ? snap.colour.interpolatedWith (theme::warn, 0.35f) : snap.colour);
        g.strokePath (average, juce::PathStrokeType (2.2f));
    }
    else
    {
        const auto live = toPath (curveLive);
        fillUnder (live, 0.35f);
        g.setColour (snap.colour);
        g.strokePath (live, juce::PathStrokeType (1.4f));
    }

    // overlays: other sources' curves (their average when available) in their own colours
    juce::StringArray legend;
    juce::Array<juce::Colour> legendColours;

    if (findAnalyzer != nullptr)
    {
        const auto it = settings.spectrumOverlays.find (snap.instanceId);

        if (it != settings.spectrumOverlays.end())
        {
            for (const auto& id : it->second)
            {
                auto other = findAnalyzer (id);

                if (other == nullptr)
                    continue;

                other->getSnapshot (overlaySnap, SourceSnapshot::spectrum);
                const bool otherAvg = overlaySnap.averageEnabled && overlaySnap.spectrumAvgDb.size() > 1 && overlaySnap.spectrumAvgBinHz > 0.0;

                if (otherAvg)
                    evaluate (overlaySnap.spectrumAvgDb, overlaySnap.spectrumAvgBinHz, curveOverlay);
                else if (overlaySnap.spectrumDb.size() > 1 && overlaySnap.spectrumBinHz > 0.0)
                    evaluate (overlaySnap.spectrumDb, overlaySnap.spectrumBinHz, curveOverlay);
                else
                    continue;

                g.setColour (overlaySnap.colour.withAlpha (0.9f));
                g.strokePath (toPath (curveOverlay), juce::PathStrokeType (1.4f));
                legend.add (overlaySnap.label);
                legendColours.add (overlaySnap.colour);
            }
        }
    }

    if (difference)
    {
        g.setColour (juce::Colours::white.withAlpha (0.6f));
        g.fillRect (plot.getX(), yForDb (0.0f) - 0.5f, plot.getWidth(), 1.0f);
    }

    // legend (overlays / reference), bottom-left
    if (plot.getHeight() > 80.0f && (! legend.isEmpty() || reference != nullptr))
    {
        g.setFont (theme::font (10.0f));
        float y = plot.getBottom() - 16.0f;
        const auto entry = [&] (const juce::String& text, juce::Colour colour)
        {
            g.setColour (colour);
            g.fillRect (plot.getX() + 6.0f, y + 6.0f, 10.0f, 2.0f);
            g.setColour (theme::text.withAlpha (0.85f));
            g.drawText (text, juce::Rectangle<float> (plot.getX() + 20.0f, y, 220.0f, 14.0f), juce::Justification::centredLeft, true);
            y -= 14.0f;
        };

        if (reference != nullptr)
            entry ((difference ? "difference to: " : "reference: ") + reference->name, juce::Colours::white.withAlpha (0.7f));

        for (int i = 0; i < legend.size(); ++i)
            entry (legend[i], legendColours[i]);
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
            const int window = juce::roundToInt (std::abs (settings.spectrumAverageSeconds));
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

void SourceTile::captureReference()
{
    if (! (snap.averageEnabled && snap.spectrumAvgDb.size() > 1))
        return;

    SpectrumReference ref;
    ref.id = juce::Uuid().toDashedString();
    ref.binHz = snap.spectrumAvgBinHz;
    ref.db = snap.spectrumAvgDb;

    auto* window = new juce::AlertWindow ("Capture spectrum reference",
                                          "Save the current average spectrum of \"" + displayName + "\" as a reference curve.",
                                          juce::MessageBoxIconType::NoIcon);
    window->addTextEditor ("name", displayName + " " + juce::Time::getCurrentTime().formatted ("%H:%M"), "Name");
    window->addButton ("Capture", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    window->enterModalState (true, juce::ModalCallbackFunction::create (
        [window, ref, safe = juce::Component::SafePointer<SourceTile> (this)] (int result) mutable
        {
            if (result != 1 || safe == nullptr)
                return;

            ref.name = window->getTextEditorContents ("name").trim();

            if (ref.name.isEmpty())
                ref.name = "Reference";

            auto& s = safe->monitor.getSettings();
            s.spectrumReferences.push_back (ref);
            s.activeReference = ref.id;
            safe->repaint();
        }), true);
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
        const float bigSize = juce::jlimit (16.0f, 44.0f, ((float) big.getHeight() - 48.0f) / 1.1f);   // leaves room for caption, duration and PASS / FAIL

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

        // duration + compliance with the selected delivery standard
        {
            const auto& standard = monitor.getSettings().standard();
            auto line = big.removeFromTop (14);
            g.setFont (theme::font (10.5f));
            g.setColour (theme::textDim);
            g.drawText (formatDuration (snap.loudnessSeconds) + "   " + standard.name, line, juce::Justification::centredLeft, true);

            line = big.removeFromTop (17);

            if (snap.loudnessSeconds >= 3.0 && line.getHeight() >= 12 && line.getWidth() > 100)
            {
                const auto drawBadge = [&] (const juce::String& badgeText, bool ok)
                {
                    g.setFont (theme::font (9.5f, true));
                    const int w = juce::roundToInt (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), badgeText)) + 10;
                    auto r2 = line.removeFromLeft (w).reduced (0, 1).toFloat();
                    g.setColour ((ok ? theme::good : theme::bad).withAlpha (0.85f));
                    g.fillRoundedRectangle (r2, 2.5f);
                    g.setColour (juce::Colours::black);
                    g.drawText (badgeText, r2, juce::Justification::centred, false);
                    line.removeFromLeft (4);
                };

                if (snap.integrated > -99.0f)
                    drawBadge (integratedCompliant (snap, standard) ? "I PASS" : "I FAIL", integratedCompliant (snap, standard));
                drawBadge (truePeakCompliant (snap, standard) ? "TP PASS" : "TP FAIL", truePeakCompliant (snap, standard));
            }
        }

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
            { "TP (dBTP)", formatDb (snap.truePeakMaxDb), snap.truePeakMaxDb > monitor.getSettings().standard().maxTruePeak ? theme::bad : theme::text },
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
namespace
{
    /** Perceptual "magma"-like colour map, 256 entries. */
    const juce::PixelRGB* spectrogramPalette()
    {
        static const auto table = []
        {
            std::array<juce::PixelRGB, 256> t {};
            const juce::uint32 stops[] = { 0xff000004, 0xff1c1044, 0xff4f127b, 0xff812581, 0xffb5367a,
                                           0xffe55064, 0xfffb8761, 0xfffec287, 0xfffcfdbf };
            juce::ColourGradient grad (juce::Colour (stops[0]), 0.0f, 0.0f, juce::Colour (stops[8]), 1.0f, 0.0f, false);

            for (int i = 1; i < 8; ++i)
                grad.addColour (i / 8.0, juce::Colour (stops[i]));

            for (int i = 0; i < 256; ++i)
            {
                const auto c = grad.getColourAtPosition (i / 255.0);
                t[(size_t) i].setARGB (255, c.getRed(), c.getGreen(), c.getBlue());
            }

            return t;
        }();

        return table.data();
    }
}

void SourceTile::drawSpectrogram (juce::Graphics& g, juce::Rectangle<int> r)
{
    auto area = r.reduced (4);
    juce::Rectangle<int> timeLabels, freqLabels;

    if (area.getHeight() > 70)
        timeLabels = area.removeFromBottom (14);

    if (area.getWidth() > 200)
        freqLabels = area.removeFromLeft (30);

    if (! timeLabels.isEmpty() && ! freqLabels.isEmpty())
        timeLabels.removeFromLeft (30);

    const auto plot = area.toFloat();
    plotArea = plot;

    auto& v = getTimeView();
    const double sr = snap.sampleRate;
    const int width = (int) plot.getWidth();
    double topHz = 20000.0;

    g.setColour (juce::Colour (0xff000004));
    g.fillRect (plot);

    if (sr > 0.0 && width > 1)
    {
        const double total = v.spanSeconds * sr;
        const double endSample = getEndSample (v);
        analyzer->getSpectrogramColumns (endSample - total, total / width, width, specColumns, specValid, topHz);

        if (! specImage.isValid() || specImage.getWidth() != width)
            specImage = juce::Image (juce::Image::RGB, width, SourceAnalyzer::kSpecBands, false);

        // byte (0 = -120 dB .. 255 = 0 dB) -> colour index within the chosen dB window
        const float lowDb = v.specCeil - v.specRange;
        const float scale = 255.0f / v.specRange;
        std::array<juce::uint8, 256> remap {};

        for (int i = 0; i < 256; ++i)
        {
            const float db = SourceAnalyzer::kSpecMinDb * (1.0f - (float) i / 255.0f);
            remap[(size_t) i] = (juce::uint8) juce::jlimit (0, 255, juce::roundToInt ((db - lowDb) * scale));
        }

        const auto* palette = spectrogramPalette();
        juce::Image::BitmapData bitmap (specImage, juce::Image::BitmapData::writeOnly);

        for (int x = 0; x < width; ++x)
        {
            const bool ok = specValid[(size_t) x] != 0;
            const auto* col = specColumns.data() + (size_t) x * SourceAnalyzer::kSpecBands;

            for (int b = 0; b < SourceAnalyzer::kSpecBands; ++b)
            {
                auto* px = reinterpret_cast<juce::PixelRGB*> (bitmap.getPixelPointer (x, SourceAnalyzer::kSpecBands - 1 - b));
                *px = ok ? palette[remap[col[b]]] : palette[0];
            }
        }
    }

    {
        juce::Graphics::ScopedSaveState save (g);
        g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
        g.drawImage (specImage, plot, juce::RectanglePlacement::stretchToFit);
    }

    drawTimeAxis (g, plot, timeLabels.toFloat(), v);

    // frequency grid (log, 20 Hz .. top)
    const auto yForFreq = [&] (double f) { return plot.getBottom() - plot.getHeight() * (float) (std::log (f / 20.0) / std::log (topHz / 20.0)); };
    g.setFont (theme::font (9.5f));

    for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
    {
        if (f >= topHz)
            continue;

        const float y = yForFreq (f);
        g.setColour (juce::Colours::white.withAlpha (0.12f));
        g.fillRect (plot.getX(), y, plot.getWidth(), 1.0f);

        if (! freqLabels.isEmpty())
        {
            g.setColour (theme::textDim);
            g.drawText (f >= 1000.0 ? juce::String ((int) (f / 1000.0)) + "k" : juce::String ((int) f),
                        juce::Rectangle<float> ((float) freqLabels.getX(), y - 6.0f, (float) freqLabels.getWidth() - 4.0f, 12.0f),
                        juce::Justification::centredRight, false);
        }
    }

    drawHoldBadge (g, plot, v, juce::String (juce::roundToInt (v.specCeil - v.specRange)) + " .. "
                               + juce::String (juce::roundToInt (v.specCeil)) + " dB");
}

void SourceTile::drawPhase (juce::Graphics& g, juce::Rectangle<int> r)
{
    auto area = r.reduced (10, 8);
    const bool pairAvailable = snap.isVirtual || snap.numChannels > 1;
    const auto nameA = snap.phasePairA.isNotEmpty() ? snap.phasePairA : juce::String ("A");
    const auto nameB = snap.phasePairB.isNotEmpty() ? snap.phasePairB : juce::String ("B");

    if (! pairAvailable || ! snap.phaseValid)
    {
        g.setColour (theme::textDim);
        g.setFont (theme::font (13.0f));
        g.drawFittedText (! pairAvailable ? juce::String ("Phase needs a stereo source (L vs R) or a virtual track (its first two members).")
                                          : "Measuring " + nameB + " against " + nameA + "...  (needs signal on both)",
                          area, juce::Justification::centred, 3);
        return;
    }

    const double sr = snap.sampleRate > 0.0 ? snap.sampleRate : 48000.0;
    const double delayMs = snap.phaseDelaySamples / sr * 1000.0;
    const float strength = std::abs (snap.phaseCoefficient);
    const bool inverted = snap.phaseCoefficient < 0.0f;
    const bool reliable = strength >= 0.3f;

    // readouts
    auto top = area.removeFromTop (juce::jmin (70, area.getHeight() / 2));
    {
        g.setColour (theme::textDim);
        g.setFont (theme::font (10.5f));
        g.drawText (nameB + "  vs  " + nameA, top.removeFromTop (14), juce::Justification::centredLeft, true);

        auto row = top.removeFromTop (juce::jmin (34, top.getHeight()));
        const float big = juce::jlimit (14.0f, 26.0f, (float) row.getHeight() * 0.75f);

        juce::String delayText;

        if (std::abs (snap.phaseDelaySamples) < 0.25)
            delayText = "aligned";
        else
            delayText = (delayMs > 0 ? "+" : "") + juce::String (delayMs, 2) + " ms";

        g.setColour (reliable ? theme::text : theme::textDim);
        g.setFont (theme::font (big, true));
        g.drawText (delayText, row.removeFromLeft (row.getWidth() * 45 / 100), juce::Justification::centredLeft, true);

        g.setFont (theme::font (big * 0.62f, true));
        g.setColour (! reliable ? theme::textDim : (inverted ? theme::bad : theme::good));
        g.drawText (inverted ? "INVERTED" : "polarity ok", row.removeFromLeft (row.getWidth() * 60 / 100), juce::Justification::centredLeft, true);

        g.setColour (strength >= 0.7f ? theme::good : (reliable ? theme::warn : theme::textDim));
        g.drawText ("r " + juce::String (snap.phaseCoefficient, 2), row, juce::Justification::centredRight, true);

        g.setColour (theme::textDim);
        g.setFont (theme::font (10.5f));
        juce::String detail;
        detail << juce::String (snap.phaseDelaySamples, 1) << " samples   "
               << (std::abs (snap.phaseDelaySamples) < 0.25 ? juce::String() : (delayMs > 0 ? nameB + " arrives later" : nameB + " arrives earlier"))
               << (reliable ? juce::String() : juce::String ("   (weak correlation: unreliable)"));
        g.drawText (detail, top, juce::Justification::centredLeft, true);
    }

    // cross-correlation curve over +- max lag
    area.removeFromTop (6);
    auto labels = area.removeFromBottom (14);
    const auto plot = area.toFloat();
    const int n = (int) snap.phaseCurve.size();

    g.setColour (theme::background);
    g.fillRect (plot);

    const double maxLagMs = snap.phaseMaxLag / sr * 1000.0;
    const auto xForMs = [&] (double ms) { return plot.getCentreX() + (float) (ms / maxLagMs) * plot.getWidth() * 0.5f; };
    const auto yFor = [&] (float c) { return plot.getCentreY() - c * plot.getHeight() * 0.48f; };

    g.setFont (theme::font (9.5f));

    const double labelStep = plot.getWidth() / (2.0 * maxLagMs / 5.0) >= 46.0 ? 5.0 : 10.0;

    for (double ms = -20.0; ms <= 20.0 + 1.0e-9; ms += labelStep)
    {
        if (std::abs (ms) > maxLagMs + 1.0e-9)
            continue;

        const float x = xForMs (ms);
        g.setColour (juce::exactlyEqual (ms, 0.0) ? theme::gridStrong : theme::grid.withAlpha (0.6f));
        g.fillRect (x, plot.getY(), 1.0f, plot.getHeight());
        g.setColour (theme::textDim);
        g.drawText ((ms > 0 ? "+" : "") + juce::String (juce::roundToInt (ms)) + " ms",
                    juce::Rectangle<float> (juce::jlimit (plot.getX(), plot.getRight() - 40.0f, x - 20.0f), (float) labels.getY(), 40.0f, 14.0f),
                    juce::Justification::centred, false);
    }

    g.setColour (theme::grid);
    g.fillRect (plot.getX(), plot.getCentreY(), plot.getWidth(), 1.0f);

    if (n > 1)
    {
        juce::Path curve;

        for (int i = 0; i < n; ++i)
        {
            const float x = plot.getX() + plot.getWidth() * (float) i / (float) (n - 1);
            const float y = yFor (snap.phaseCurve[(size_t) i]);

            if (i == 0) curve.startNewSubPath (x, y);
            else        curve.lineTo (x, y);
        }

        g.setColour (snap.colour.withAlpha (reliable ? 1.0f : 0.5f));
        g.strokePath (curve, juce::PathStrokeType (1.5f));
    }

    // peak marker
    const float px = xForMs (delayMs);
    g.setColour ((inverted ? theme::bad : theme::good).withAlpha (reliable ? 0.9f : 0.4f));
    g.fillRect (px - 0.75f, plot.getY(), 1.5f, plot.getHeight());

    g.setColour (theme::textDim);
    g.drawText ("cross-correlation  (positive lag: " + nameB + " later)", plot.reduced (6.0f, 4.0f), juce::Justification::topLeft, true);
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

        // plot the dots into a small image (one blit instead of ~1000 rectangles)
        if (! scopeImage.isValid() || scopeImage.getWidth() != size)
            scopeImage = juce::Image (juce::Image::ARGB, size, size, true);
        else
            scopeImage.clear (scopeImage.getBounds());

        {
            juce::Image::BitmapData bitmap (scopeImage, juce::Image::BitmapData::readWrite);
            const auto colour = snap.colour;

            for (int i = 0; i < n; ++i)
            {
                const float l = snap.scopeL[(size_t) i], rr = snap.scopeR[(size_t) i];
                float px = (rr - l) * 0.5f * scale;
                float py = (l + rr) * 0.5f * scale;
                const float len = std::sqrt (px * px + py * py);

                if (len > radius - 1.0f)
                {
                    px *= (radius - 1.0f) / len;
                    py *= (radius - 1.0f) / len;
                }

                const int ix = juce::jlimit (0, size - 1, (int) (radius + px));
                const int iy = juce::jlimit (0, size - 1, (int) (radius - py));
                auto* pixel = reinterpret_cast<juce::PixelARGB*> (bitmap.getPixelPointer (ix, iy));
                const int a = juce::jmin (255, (int) pixel->getAlpha() + 110);   // dense areas get brighter
                pixel->setARGB ((juce::uint8) a, colour.getRed(), colour.getGreen(), colour.getBlue());
                pixel->premultiply();
            }
        }

        g.drawImageAt (scopeImage, (int) square.getX(), (int) square.getY());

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
    // keep keyboard shortcuts working after clicking into the grid
    if (auto* editor = getParentComponent())
        editor->grabKeyboardFocus();

    if (e.mods.isPopupMenu())
    {
        showContextMenu();
        return;
    }

    if (e.mods.isLeftButtonDown() && e.y < kHeaderHeight)
    {
        headerDrag = true;   // may become a reorder drag
        headerDragActive = false;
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
    if (headerDrag)
    {
        const auto pos = e.getEventRelativeTo (getParentComponent()).getPosition();

        if (! headerDragActive && e.getDistanceFromDragStart() > 6 && onHeaderDrag != nullptr)
        {
            headerDragActive = true;
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            onHeaderDrag (*this, pos, 0);
        }

        if (headerDragActive && onHeaderDrag != nullptr)
            onHeaderDrag (*this, pos, 1);

        return;
    }

    if (! dragging || plotArea.isEmpty())
        return;

    const auto delta = e.position - lastDrag;
    lastDrag = e.position;

    auto& v = getTimeView();

    if (std::abs (delta.x) > 0.0f)
        v.pan (-(double) delta.x / plotArea.getWidth() * v.spanSeconds);   // content follows the mouse

    if (getEffectiveView() == ViewMode::loudness && std::abs (delta.y) > 0.0f)
        v.panLoudness (delta.y / plotArea.getHeight() * v.loudRange);

    if (getEffectiveView() == ViewMode::spectrogram && std::abs (delta.y) > 0.0f)
        v.panSpectrogram (delta.y / plotArea.getHeight() * v.specRange);

    timeViewChanged();
}

void SourceTile::mouseUp (const juce::MouseEvent& e)
{
    if (headerDrag && headerDragActive && onHeaderDrag != nullptr)
        onHeaderDrag (*this, e.getEventRelativeTo (getParentComponent()).getPosition(), 2);

    headerDrag = headerDragActive = false;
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
        else if (getEffectiveView() == ViewMode::spectrogram)
            v.zoomSpectrogram (1.0 / factor);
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

    for (const auto mode : viewDisplayOrder)
    {
        const int m = (int) mode;
        menu.addItem (10 + m, viewModeName (mode), id.isNotEmpty(), hasOverride && it->second == m);
    }

    menu.addSeparator();

    if (isTimeBasedView())
    {
        menu.addItem (200, "Go live", getTimeView().held);
        menu.addItem (201, "Reset zoom");
        menu.addItem (202, "Link zoom & position across sources", true, settings.linkViews);
        menu.addSeparator();
    }

    if (getEffectiveView() == ViewMode::spectrum)
    {
        if (snap.averageEnabled)
            menu.addItem (102, "Reset average spectrum");

        menu.addItem (500, "Capture average as reference...", snap.averageEnabled && ! snap.spectrumAvgDb.empty());

        juce::PopupMenu refs;
        refs.addItem (510, "None", true, settings.activeReference.isEmpty());

        for (int i = 0; i < (int) settings.spectrumReferences.size(); ++i)
            refs.addItem (520 + i, settings.spectrumReferences[(size_t) i].name, true,
                          settings.spectrumReferences[(size_t) i].id == settings.activeReference);

        refs.addSeparator();
        refs.addItem (511, "Show difference to reference", settings.activeReference.isNotEmpty(), settings.spectrumDifference);
        refs.addItem (512, "Delete selected reference", settings.activeReference.isNotEmpty());
        menu.addSubMenu ("Reference", refs);

        juce::PopupMenu overlays;
        const auto& mine = settings.spectrumOverlays[snap.instanceId];

        if (listSources != nullptr)
        {
            overlaySources = listSources();

            for (int i = 0; i < (int) overlaySources.size(); ++i)
                if (overlaySources[(size_t) i].first != snap.instanceId)
                    overlays.addItem (600 + i, overlaySources[(size_t) i].second, true, mine.count (overlaySources[(size_t) i].first) > 0);
        }

        overlays.addSeparator();
        overlays.addItem (599, "Clear overlays", ! mine.empty());
        menu.addSubMenu ("Overlay sources", overlays);
        menu.addSeparator();
    }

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
        else if (result == 500)
            safe->captureReference();
        else if (result == 510)
            s.activeReference = {};
        else if (result == 511)
            s.spectrumDifference = ! s.spectrumDifference;
        else if (result == 512)
        {
            s.spectrumReferences.erase (std::remove_if (s.spectrumReferences.begin(), s.spectrumReferences.end(),
                                                        [&] (const SpectrumReference& r) { return r.id == s.activeReference; }),
                                        s.spectrumReferences.end());
            s.activeReference = {};
        }
        else if (result >= 520 && result < 520 + (int) s.spectrumReferences.size())
            s.activeReference = s.spectrumReferences[(size_t) (result - 520)].id;
        else if (result == 599)
            s.spectrumOverlays.erase (id);
        else if (result >= 600 && result < 600 + (int) safe->overlaySources.size())
        {
            auto& set = s.spectrumOverlays[id];
            const auto& other = safe->overlaySources[(size_t) (result - 600)].first;

            if (set.count (other) > 0) set.erase (other);
            else                       set.insert (other);
        }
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
