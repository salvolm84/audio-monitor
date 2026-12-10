// Renders the AM Monitor editor offscreen with a few simulated relays and saves
// one PNG per view mode. Usage: AMPreview <output-dir>

#include <array>
#include <juce_gui_basics/juce_gui_basics.h>
#include "Monitor/MonitorProcessor.h"
#include "Monitor/MonitorEditor.h"

using namespace am;

namespace
{
    /** Simulated relay: synthesises a test signal in real time and writes it to the bus. */
    struct FakeRelay
    {
        enum Kind { kickBass, vocal, pinkMix, pad, quietVocal, roomMics };

        FakeRelay (const juce::String& label, Kind k, int channels, juce::uint32 colour)
            : kind (k), numChannels (channels), id (juce::Uuid().toDashedString())
        {
            writer.setFormat (48000.0, channels);
            writer.connect (SlotMeta::make (label, id, colour));
        }

        void render (int n)
        {
            l.resize ((size_t) n);
            r.resize ((size_t) n);

            for (int i = 0; i < n; ++i, ++t)
            {
                const double s = (double) t / 48000.0;
                float a = 0.0f, b = 0.0f;

                switch (kind)
                {
                    case kickBass:
                    {
                        const double beat = std::fmod (s, 0.5);
                        const float kick = (float) (std::exp (-beat * 18.0) * std::sin (2.0 * juce::MathConstants<double>::pi * (50.0 + 120.0 * std::exp (-beat * 30.0)) * beat));
                        const float bass = 0.25f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 55.0 * s);
                        a = b = 0.7f * kick + bass;
                        break;
                    }
                    case vocal:
                    case quietVocal:
                    {
                        const double f0 = 220.0 + 30.0 * std::sin (s * 3.0);
                        float v = 0.0f;

                        for (int h = 1; h <= 12; ++h)
                            v += (float) (std::sin (2.0 * juce::MathConstants<double>::pi * f0 * h * s) / (h * 1.3));

                        const float env = 0.5f + 0.5f * (float) std::sin (s * 5.0);
                        a = b = v * env * (kind == vocal ? 0.25f : 0.06f);
                        break;
                    }
                    case pinkMix:
                    {
                        // Paul Kellet's pink filter on two partly correlated noises
                        const float common = rng.nextFloat() * 2.0f - 1.0f;
                        const float wl = 0.6f * common + 0.4f * (rng.nextFloat() * 2.0f - 1.0f);
                        const float wr = 0.6f * common + 0.4f * (rng.nextFloat() * 2.0f - 1.0f);
                        a = pink (wl, pl) * 0.12f;
                        b = pink (wr, pr) * 0.12f;
                        break;
                    }
                    case roomMics:
                    {
                        // decaying noise bursts; R = L inverted and 30 samples late (phase view test)
                        const double beat = std::fmod (s, 0.375);
                        const float x = (rng.nextFloat() * 2.0f - 1.0f) * (float) std::exp (-beat * 9.0) * 0.4f;
                        delay[(size_t) (t % 64)] = x;
                        a = x;
                        b = -delay[(size_t) ((t - 30 + 64) % 64)];
                        break;
                    }
                    case pad:
                    {
                        auto saw = [] (double ph) { return (float) (2.0 * (ph - std::floor (ph + 0.5))); };
                        a = 0.12f * (saw (s * 220.0) + saw (s * 220.7) + saw (s * 329.6));
                        b = 0.12f * (saw (s * 219.4) + saw (s * 221.3) + saw (s * 330.4));
                        break;
                    }
                }

                l[(size_t) i] = sign * a;
                r[(size_t) i] = sign * b;
            }

            const float* chans[2] = { l.data(), r.data() };
            // publish the timeline like a playing host: sample t of every relay is timeline t
            writer.write (chans, numChannels, n, t - n, bus::blockHasTimeline | bus::blockPlaying);
            writer.heartbeat();
        }

        static float pink (float white, float (&st)[3])
        {
            st[0] = 0.99765f * st[0] + white * 0.0990460f;
            st[1] = 0.96300f * st[1] + white * 0.2965164f;
            st[2] = 0.57000f * st[2] + white * 1.0526913f;
            return st[0] + st[1] + st[2] + white * 0.1848f;
        }

        BusWriter writer;
        Kind kind;
        int numChannels;
        juce::String id;
        juce::int64 t = 0;
        float sign = 1.0f;          // -1: polarity-inverted copy
        int startDelayTicks = 0;    // starts delivering late (alignment test)
        juce::Random rng { 42 };
        float pl[3] {}, pr[3] {};
        std::array<float, 64> delay {};
        std::vector<float> l, r;
    };

    struct Feeder : juce::Thread
    {
        Feeder() : juce::Thread ("feeder") {}

        void run() override
        {
            auto next = juce::Time::getMillisecondCounterHiRes();

            while (! threadShouldExit())
            {
                for (auto* relay : relays)
                {
                    if (relay->startDelayTicks > 0)
                        --relay->startDelayTicks;
                    else
                        relay->render (480);
                }

                next += 10.0;
                juce::Thread::sleep (juce::jmax (0, (int) (next - juce::Time::getMillisecondCounterHiRes())));
            }
        }

        juce::OwnedArray<FakeRelay> relays;
    };
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;

    const juce::File outDir (argc > 1 ? juce::String (argv[1]) : juce::File::getCurrentWorkingDirectory().getFullPathName());
    outDir.createDirectory();

    Feeder feeder;
    auto* kick   = feeder.relays.add (new FakeRelay ("Kick & Bass", FakeRelay::kickBass, 2, 0xffe0533b));
    auto* vocals = feeder.relays.add (new FakeRelay ("Vocals",      FakeRelay::vocal,    1, 0xff3fa7d6));
    auto* quiet  = feeder.relays.add (new FakeRelay ("Vocals",      FakeRelay::quietVocal, 1, 0xff3fa7d6));   // second tap on same track
    auto* mixBus = feeder.relays.add (new FakeRelay ("Mix Bus",     FakeRelay::pinkMix,  2, 0));
    auto* pad    = feeder.relays.add (new FakeRelay ("Synth Pad",   FakeRelay::pad,      2, 0xff9b59d0));
    auto* room   = feeder.relays.add (new FakeRelay ("Room mics",   FakeRelay::roomMics, 2, 0xff4ce0d2));

    // polarity-inverted copy of "Vocals", starting 3 blocks late: summed with "Vocals" it
    // cancels only if the virtual mixer aligns them on the timeline (not on arrival)
    auto* inverted = feeder.relays.add (new FakeRelay ("Vocals inv", FakeRelay::vocal, 1, 0xff888888));
    inverted->sign = -1.0f;
    inverted->startDelayTicks = 3;
    feeder.startThread();

    MonitorProcessor monitor;
    std::unique_ptr<juce::AudioProcessorEditor> editor (monitor.createEditor());
    editor->setSize (1280, 760);

    auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };

    pump (6000);   // let loudness / waveform history fill

    // profiling: AM_BENCH_ONLY=<view index> repaints that view for AM_BENCH_FRAMES frames and exits
    if (const auto only = juce::SystemStats::getEnvironmentVariable ("AM_BENCH_ONLY", {}); only.isNotEmpty())
    {
        monitor.getSettings().viewMode = viewDisplayOrder[(size_t) juce::jlimit (0, (int) std::size (viewDisplayOrder) - 1, only.getIntValue())];
        dynamic_cast<MonitorEditor*> (editor.get())->settingsChanged();
        pump (300);
        const int frames = juce::jmax (1, juce::SystemStats::getEnvironmentVariable ("AM_BENCH_FRAMES", "300").getIntValue());

        for (int i = 0; i < frames; ++i)
            (void) editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);

        feeder.stopThread (1000);
        editor.reset();
        return 0;
    }

    auto save = [&] (const juce::String& name)
    {
        pump (400);
        const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
        const auto file = outDir.getChildFile (name + ".png");
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat().writeImageToStream (image, out);
        std::printf ("wrote %s\n", file.getFullPathName().toRawUTF8());
    };

    for (int m = 0; m < (int) ViewMode::numModes; ++m)
    {
        monitor.getSettings().viewMode = (ViewMode) m;
        dynamic_cast<MonitorEditor*> (editor.get())->settingsChanged();
        save ("view_" + viewModeName ((ViewMode) m).toLowerCase());
    }

    // per-tile override + focus
    monitor.getSettings().viewMode = ViewMode::meters;
    for (auto& a : monitor.getEngine().getAnalyzers())
    {
        SourceSnapshot s;
        a->getSnapshot (s, 0);

        if (s.label == "Mix Bus")    monitor.getSettings().viewOverrides[s.instanceId] = (int) ViewMode::spectrum;
        if (s.label == "Synth Pad")  monitor.getSettings().viewOverrides[s.instanceId] = (int) ViewMode::scope;
        if (s.label == "Kick & Bass") monitor.getSettings().focusedInstanceId = s.instanceId;
    }

    dynamic_cast<MonitorEditor*> (editor.get())->settingsChanged();
    save ("mixed_overrides_focus");

    monitor.getSettings().focusedInstanceId = {};
    dynamic_cast<MonitorEditor*> (editor.get())->settingsChanged();
    save ("mixed_overrides_grid");

    // --- zoom / hold / sidebar scenarios -------------------------------------
    auto& settings = monitor.getSettings();
    settings.viewOverrides.clear();

    auto idOf = [&] (const juce::String& label)
    {
        for (auto& a : monitor.getEngine().getAnalyzers())
        {
            SourceSnapshot s;
            a->getSnapshot (s, 0);

            if (s.label == label)
                return s.instanceId;
        }

        return juce::String();
    };

    // hide the "Mix Bus" via the sidebar model
    settings.hiddenSources.insert (idOf ("Mix Bus"));

    // waveform, linked, zoomed to 40 ms and held
    settings.viewMode = ViewMode::waveform;
    settings.linkViews = true;
    settings.sharedView.resetZoom();
    settings.sharedView.spanSeconds = 0.04;
    settings.sharedView.waveGain = 2.0f;
    settings.sharedView.hold (TimeView::nowMs() - 500.0);
    dynamic_cast<MonitorEditor*> (editor.get())->settingsChanged();
    save ("zoom_waveform_40ms_hold");

    // sample-level zoom (5 ms)
    settings.sharedView.zoomTime (0.125, 0.5);
    save ("zoom_waveform_5ms");

    // loudness, live, 30 s span with vertical zoom
    settings.viewMode = ViewMode::loudness;
    settings.sharedView.goLive();
    settings.sharedView.spanSeconds = 8.0;
    settings.sharedView.loudTop = -6.0f;
    settings.sharedView.loudRange = 30.0f;
    dynamic_cast<MonitorEditor*> (editor.get())->settingsChanged();
    save ("zoom_loudness");

    // linked waveform + loudness on the same section
    settings.viewMode = ViewMode::waveform;
    settings.viewOverrides[idOf ("Vocals")] = (int) ViewMode::loudness;
    settings.sharedView.spanSeconds = 4.0;
    settings.sharedView.hold (TimeView::nowMs() - 1000.0);
    dynamic_cast<MonitorEditor*> (editor.get())->settingsChanged();
    save ("linked_mixed");

    // --- average spectrum (tonal profile) --------------------------------------
    settings.viewOverrides.clear();
    settings.hiddenSources.clear();
    settings.viewMode = ViewMode::spectrum;
    settings.spectrumAverageSeconds = -1.0;     // since reset
    settings.spectrumSmoothing = 1.0f / 6.0f;
    settings.spectrumTilt = 3.0f;
    monitor.applySpectrumAverage();
    monitor.getEngine().requestAverageResetAll();
    dynamic_cast<MonitorEditor*> (editor.get())->settingsChanged();
    pump (4000);
    save ("spectrum_average");

    settings.spectrumAverageFrozen = true;
    monitor.applySpectrumAverage();
    dynamic_cast<MonitorEditor*> (editor.get())->settingsChanged();
    save ("spectrum_average_hold");

    // --- virtual tracks --------------------------------------------------------
    settings.spectrumAverageSeconds = 0.0;
    settings.spectrumAverageFrozen = false;
    settings.spectrumSmoothing = 0.0f;
    settings.spectrumTilt = 0.0f;
    monitor.applySpectrumAverage();

    VirtualSourceDef cancel;
    cancel.id = VirtualSourceDef::makeId();
    cancel.name = "Vocals + inverted";
    cancel.colourArgb = 0xff6fe08a;
    cancel.members = { { vocals->id, 0.0f }, { inverted->id, 0.0f } };

    VirtualSourceDef drums;
    drums.id = VirtualSourceDef::makeId();
    drums.name = "Rhythm section";
    drums.colourArgb = 0xffffd84c;
    drums.members = { { kick->id, 0.0f }, { pad->id, -3.0f } };

    settings.virtualSources = { cancel, drums };
    settings.hiddenSources = { mixBus->id, quiet->id };
    monitor.applyVirtualSources();

    settings.viewMode = ViewMode::meters;
    settings.sharedView.resetZoom();
    dynamic_cast<MonitorEditor*> (editor.get())->settingsChanged();
    pump (4000);

    // end-to-end alignment check through bus timeline records + engine + mixer
    for (auto& a : monitor.getEngine().getAnalyzers())
    {
        SourceSnapshot s;
        a->getSnapshot (s, 0);

        if (s.isVirtual)
            std::printf ("virtual '%s' = %s : peak %.1f dBFS, momentary %.1f LUFS, live=%d\n",
                         s.label.toRawUTF8(), s.virtualDescription.toRawUTF8(), juce::jmax (s.peakDb[0], s.peakDb[1]),
                         s.momentary, (int) s.receiving);
    }

    save ("virtual_meters");

    settings.viewMode = ViewMode::waveform;
    dynamic_cast<MonitorEditor*> (editor.get())->settingsChanged();
    save ("virtual_waveform");

    dynamic_cast<MonitorEditor*> (editor.get())->openVirtualPanel (drums.id, {});
    save ("virtual_panel");
    dynamic_cast<MonitorEditor*> (editor.get())->settingsChanged();   // (panel stays open; reopen editor state below)

    // --- new views ---------------------------------------------------------------
    auto* mon = dynamic_cast<MonitorEditor*> (editor.get());
    const auto apply = [&] { mon->settingsChanged(); };

    editor.reset();   // closes the virtual panel
    editor.reset (monitor.createEditor());
    editor->setSize (1320, 800);
    mon = dynamic_cast<MonitorEditor*> (editor.get());
    pump (600);

    settings.hiddenSources = { mixBus->id, quiet->id };
    settings.viewOverrides.clear();
    settings.viewMode = ViewMode::spectrogram;
    settings.sharedView.resetZoom();
    apply();
    save ("view_spectrogram");

    settings.viewMode = ViewMode::phase;
    apply();
    pump (2500);   // phase analysis starts on demand
    save ("view_phase");

    for (auto st : { MeterStandard::vu, MeterStandard::ppmBbc, MeterStandard::k20 })
    {
        settings.viewMode = ViewMode::meters;
        settings.meterStandard = st;
        apply();
        save ("meters_" + juce::String ((int) st));
    }

    settings.meterStandard = MeterStandard::digital;

    // groups + loudness compliance
    settings.groups = { { "g-drums", "Drums", false }, { "g-vox", "Vocals", false } };
    settings.sourceGroups = { { kick->id, "g-drums" }, { room->id, "g-drums" }, { vocals->id, "g-vox" }, { inverted->id, "g-vox" } };
    settings.viewMode = ViewMode::loudness;
    settings.loudnessStandard = 2;
    apply();
    save ("groups_loudness");

    // spectrum: reference (captured from the pad's average) + overlay + difference
    settings.viewMode = ViewMode::spectrum;
    settings.spectrumAverageSeconds = -1.0;
    settings.spectrumSmoothing = 1.0f / 6.0f;
    monitor.applySpectrumAverage();
    apply();
    pump (3000);

    for (auto& a : monitor.getEngine().getAnalyzers())
    {
        SourceSnapshot s;
        a->getSnapshot (s, SourceSnapshot::spectrum);

        if (s.instanceId == pad->id && ! s.spectrumAvgDb.empty())
            settings.spectrumReferences.push_back ({ "ref-1", "Pad reference", s.spectrumAvgBinHz, s.spectrumAvgDb });
    }

    settings.activeReference = "ref-1";
    settings.spectrumOverlays[kick->id] = { vocals->id, room->id };
    apply();
    save ("spectrum_reference_overlay");

    settings.spectrumDifference = true;
    apply();
    save ("spectrum_difference");

    mon->keyPressed (juce::KeyPress ('?'));
    save ("help_overlay");
    mon->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    pump (100);

    // --- UI cost: full-editor repaint per view (all visible tiles) ----------------
    settings.hiddenSources.clear();
    settings.spectrumOverlays.clear();
    settings.activeReference = {};
    settings.spectrumDifference = false;
    std::printf ("\nUI paint time, %d tiles at %dx%d:\n", (int) monitor.getEngine().getAnalyzers().size(), editor->getWidth(), editor->getHeight());

    for (const auto mode : viewDisplayOrder)
    {
        settings.viewMode = mode;
        apply();
        pump (300);

        static const int frames = juce::jmax (1, juce::SystemStats::getEnvironmentVariable ("AM_BENCH_FRAMES", "20").getIntValue());
        const auto start = juce::Time::getMillisecondCounterHiRes();

        for (int i = 0; i < frames; ++i)
            (void) editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);

        const auto ms = (juce::Time::getMillisecondCounterHiRes() - start) / frames;

        // what the plug-in actually repaints each frame: the tiles (+ the small sidebar list)
        const auto tileStart = juce::Time::getMillisecondCounterHiRes();

        for (int i = 0; i < frames; ++i)
            for (auto* child : editor->getChildren())
                if (dynamic_cast<SourceTile*> (child) != nullptr && child->isVisible())
                    (void) child->createComponentSnapshot (child->getLocalBounds(), false, 1.0f);

        const auto tileMs = (juce::Time::getMillisecondCounterHiRes() - tileStart) / frames;
        std::printf ("  %-12s full editor %5.2f ms   tiles only %5.2f ms / frame  (%4.1f %% of a core at 30 fps)\n",
                     viewModeName (mode).toRawUTF8(), ms, tileMs, tileMs * 30.0 / 10.0);
    }

    feeder.stopThread (1000);
    editor.reset();
    return 0;
}
