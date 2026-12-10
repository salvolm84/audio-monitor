#pragma once

#include <juce_core/juce_core.h>

namespace am
{
    /** Zoom / scroll state of the time-based plots (waveform and loudness history).

        Horizontally the plot shows `spanSeconds` ending either at "now" (live) or at a
        frozen point in time (held). Scrolling back in time holds the view; scrolling
        forward past "now" returns to live. Vertical zoom is kept separately for the
        waveform (amplitude gain) and the loudness plot (LUFS window).

        The same object is shared by every tile when views are linked. */
    struct TimeView
    {
        static constexpr double kMinSpan = 0.005, kMaxSpan = 900.0, kDefaultSpan = 10.0;
        static constexpr float kMinLoudRange = 6.0f, kMaxLoudRange = 96.0f;
        static constexpr float kMaxWaveGain = 256.0f;

        double spanSeconds = kDefaultSpan;

        bool held = false;
        double holdEndMs = 0.0;      // right edge while held (monotonic ms, see nowMs())
        double holdOriginMs = 0.0;   // moment the hold started: origin of the time labels
        juce::uint32 holdId = 0;     // unique per hold, lets tiles cache their sample anchor

        float waveGain = 1.0f;                          // 1 .. 256 (0 .. +48 dB)
        float loudTop = 0.0f, loudRange = 48.0f;        // LUFS window [top - range, top]
        float specCeil = -20.0f, specRange = 80.0f;     // spectrogram colour range (dBFS)

        static double nowMs() noexcept   { return juce::Time::getMillisecondCounterHiRes(); }

        void hold (double atMs)
        {
            static std::atomic<juce::uint32> counter { 0 };
            held = true;
            holdEndMs = holdOriginMs = atMs;
            holdId = ++counter;
        }

        void goLive() noexcept           { held = false; }

        /** Horizontal zoom: factor < 1 zooms in. anchor = 0 (left edge) .. 1 (right edge).
            While live the right edge stays at "now". */
        void zoomTime (double factor, double anchor)
        {
            const double newSpan = juce::jlimit (kMinSpan, kMaxSpan, spanSeconds * factor);

            if (held)
            {
                anchor = juce::jlimit (0.0, 1.0, anchor);
                const double anchorMs = holdEndMs - spanSeconds * 1000.0 * (1.0 - anchor);
                holdEndMs = anchorMs + newSpan * 1000.0 * (1.0 - anchor);
            }

            spanSeconds = newSpan;
            returnToLiveIfPastNow();
        }

        /** Scrolls in time: negative = towards the past (holds the view). */
        void pan (double seconds)
        {
            if (! held)
            {
                if (seconds >= 0.0)
                    return;

                hold (nowMs());
            }

            holdEndMs += seconds * 1000.0;
            returnToLiveIfPastNow();
        }

        void returnToLiveIfPastNow() noexcept
        {
            if (held && holdEndMs >= nowMs())
                held = false;
        }

        void zoomWave (double factor)
        {
            waveGain = (float) juce::jlimit (1.0, (double) kMaxWaveGain, (double) waveGain * factor);
        }

        /** factor < 1 zooms in; anchor = 0 (top) .. 1 (bottom). */
        void zoomLoudness (double factor, double anchor)
        {
            anchor = juce::jlimit (0.0, 1.0, anchor);
            const double anchorLufs = loudTop - loudRange * anchor;
            const double newRange = juce::jlimit ((double) kMinLoudRange, (double) kMaxLoudRange, loudRange * factor);
            loudRange = (float) newRange;
            loudTop = (float) (anchorLufs + newRange * anchor);
            clampLoudness();
        }

        void panLoudness (float lu)
        {
            loudTop += lu;
            clampLoudness();
        }

        void clampLoudness() noexcept
        {
            loudTop = juce::jlimit (-40.0f, 12.0f, loudTop);
        }

        /** Spectrogram contrast: factor < 1 narrows the colour range. */
        void zoomSpectrogram (double factor)
        {
            specRange = (float) juce::jlimit (24.0, 120.0, (double) specRange * factor);
        }

        void panSpectrogram (float db)
        {
            specCeil = juce::jlimit (-60.0f, 0.0f, specCeil + db);
        }

        void resetZoom()
        {
            specCeil = -20.0f;
            specRange = 80.0f;
            spanSeconds = kDefaultSpan;
            waveGain = 1.0f;
            loudTop = 0.0f;
            loudRange = 48.0f;
            held = false;
        }
    };
}
