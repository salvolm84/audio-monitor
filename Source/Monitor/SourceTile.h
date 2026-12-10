#pragma once

#include "MonitorProcessor.h"

namespace am
{
    /** One relay in the monitor grid: header (label / status) + the selected view.

        Waveform and loudness plots are zoomable / scrollable:
          wheel                 zoom time around the cursor
          shift+wheel, h-swipe  scroll time (scrolling back holds the view)
          alt/cmd+wheel         zoom vertically
          pinch                 zoom time
          drag                  scroll time (and the LUFS range vertically)
    */
    class SourceTile final : public juce::Component
    {
    public:
        SourceTile (MonitorProcessor&, std::shared_ptr<SourceAnalyzer>);

        const std::shared_ptr<SourceAnalyzer>& getAnalyzer() const noexcept  { return analyzer; }
        const SourceSnapshot& getSnapshot() const noexcept                   { return snap; }

        /** Pulls a fresh snapshot (only the cheap scalars when not visible). */
        void refresh (bool visible);

        void setDisplayName (const juce::String& name)   { displayName = name; }
        const juce::String& getDisplayName() const       { return displayName; }
        void setFocused (bool f)                         { focused = f; }

        /** REAPER playback sync: the project position being heard (seconds), if any. */
        void setPlaybackPosition (bool active, double seconds) noexcept { playbackActive = active; playbackSeconds = seconds; }
        bool isSyncedToPlayback() const noexcept         { return synced; }
        ViewMode getEffectiveView() const;

        /** The view this tile currently follows (shared when linked). */
        TimeView& getTimeView();
        TimeView& getLocalTimeView() noexcept            { return localView; }

        std::function<void (SourceTile&)> onToggleFocus;
        std::function<void()> onTimeViewChanged;
        std::function<void()> onToggleLink;

        /** Header drag to reorder: phase 0 = start, 1 = move, 2 = drop. Position in parent coordinates. */
        std::function<void (SourceTile&, juce::Point<int>, int phase)> onHeaderDrag;
        std::function<void (const juce::String& virtualId)> onEditVirtual, onDeleteVirtual;
        std::function<void (const juce::String& withSourceId)> onNewVirtual;

        /** Editor services: look up another source's analyser / list all sources (id, name). */
        std::function<std::shared_ptr<SourceAnalyzer> (const juce::String& id)> findAnalyzer;
        std::function<std::vector<std::pair<juce::String, juce::String>>()> listSources;

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        void mouseMagnify (const juce::MouseEvent&, float scaleFactor) override;

    private:
        bool isTimeBasedView() const;
        void showContextMenu();
        void timeViewChanged();

        /** Right edge of the visible window on this source's sample timeline. */
        double getEndSample (const TimeView&);

        void drawHeader   (juce::Graphics&, juce::Rectangle<int>);
        void drawHeaderContent (juce::Graphics&, juce::Rectangle<int>);

        /** Static parts (text, grids) are drawn once into an image at the display's pixel
            density and blitted until `key` changes: text layout is the main UI cost. */
        struct CachedLayer { juce::Image image; juce::String key; float scale = 0.0f; };
        static void drawCached (juce::Graphics&, CachedLayer&, juce::Rectangle<int> area, const juce::String& key,
                                const std::function<void (juce::Graphics&)>& draw);
        CachedLayer headerLayer, meterScaleLayer;
        void drawMeters   (juce::Graphics&, juce::Rectangle<int>);
        void drawWaveform (juce::Graphics&, juce::Rectangle<int>);
        void drawSpectrum (juce::Graphics&, juce::Rectangle<int>);
        void captureReference();
        void drawLoudness (juce::Graphics&, juce::Rectangle<int>);
        void drawScope    (juce::Graphics&, juce::Rectangle<int>);
        void drawSpectrogram (juce::Graphics&, juce::Rectangle<int>);
        void drawPhase    (juce::Graphics&, juce::Rectangle<int>);

        void drawCorrelationBar (juce::Graphics&, juce::Rectangle<int>);
        void drawTimeAxis (juce::Graphics&, juce::Rectangle<float> plot, juce::Rectangle<float> labels, const TimeView&);
        void drawHoldBadge (juce::Graphics&, juce::Rectangle<float> plot, const TimeView&, const juce::String& extra);

        MonitorProcessor& monitor;
        std::shared_ptr<SourceAnalyzer> analyzer;
        SourceSnapshot snap;
        juce::String displayName;
        bool focused = false;
        float scopeGain = 1.0f;

        TimeView localView;

        bool playbackActive = false, synced = false;
        double playbackSeconds = 0.0;
        juce::int64 liveEnd = 0;   // right edge of a live view: newest sample, or the audible one

        // per-hold anchor on this source's timeline, so a held view never jitters
        juce::uint32 anchorHoldId = 0;
        double anchorSample = 0.0, anchorHoldEndMs = 0.0;

        // plot area of the last paint (for mouse mapping)
        juce::Rectangle<float> plotArea;
        juce::Point<float> lastDrag;
        bool dragging = false, headerDrag = false, headerDragActive = false;

        std::vector<WaveColumn> columns;
        std::vector<float> rawL, rawR;
        std::vector<LoudnessPoint> loudPoints;
        std::vector<double> spectrumPrefix;
        std::vector<float> curveLive, curveAvg, curveRef, curveOverlay;
        SourceSnapshot overlaySnap;
        std::vector<std::pair<juce::String, juce::String>> overlaySources;   // menu snapshot
        std::vector<juce::uint8> specColumns, specValid;
        juce::Image specImage, scopeImage;
        std::vector<float> envelopeTop, envelopeBottom;
        int idleFrames = 0;

        // cached average / reference curves (they change ~10x/s, the plot repaints 30x/s)
        juce::uint32 avgCacheVersion = 0;
        juce::String refCacheId;
        int curveCacheKey = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SourceTile)
    };
}
