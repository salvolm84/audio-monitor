// Host-side validation of the built VST3s, loading them exactly like a DAW does:
// instantiation, layouts, bit-exact pass-through at several rates / block sizes, NaN safety,
// state round-trip, editor lifecycle, relay -> bus transport and offline-render throttling.
//   AMHostTest <path to AM Relay.vst3> <path to AM Monitor.vst3>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "Shared/SharedBus.h"

#include <cstdio>
#include <thread>

using namespace am;

static int failures = 0;

static void check (const juce::String& name, bool ok, const juce::String& detail = {})
{
    std::printf ("[%s] %s%s\n", ok ? " OK " : "FAIL", name.toRawUTF8(), detail.isEmpty() ? "" : ("  (" + detail + ")").toRawUTF8());

    if (! ok)
        ++failures;
}

static std::unique_ptr<juce::AudioPluginInstance> load (juce::AudioPluginFormatManager& fm, const juce::String& path,
                                                        double rate, int block)
{
    juce::OwnedArray<juce::PluginDescription> found;
    juce::VST3PluginFormat vst3;
    vst3.findAllTypesForFile (found, path);

    if (found.isEmpty())
        return nullptr;

    juce::String error;
    auto instance = fm.createPluginInstance (*found[0], rate, block, error);

    if (instance == nullptr)
        std::printf ("    load error: %s\n", error.toRawUTF8());

    return instance;
}

/** Processes noise in blocks of the given sizes and checks the output is the input, bit for bit. */
static bool passThrough (juce::AudioPluginInstance& p, double rate, std::initializer_list<int> blockSizes, int totalBlocks, juce::String& detail)
{
    const int maxBlock = std::max (blockSizes);
    p.releaseResources();
    p.setRateAndBufferSizeDetails (rate, maxBlock);
    p.prepareToPlay (rate, maxBlock);

    juce::Random rng (3);
    juce::AudioBuffer<float> buffer (2, maxBlock), expected (2, maxBlock);
    juce::MidiBuffer midi;
    const std::vector<int> sizes (blockSizes);

    for (int b = 0; b < totalBlocks; ++b)
    {
        const int n = sizes[(size_t) b % sizes.size()];
        buffer.setSize (2, n, false, false, true);
        expected.setSize (2, n, false, false, true);

        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i)
                expected.setSample (c, i, rng.nextFloat() * 2.0f - 1.0f);

        buffer.makeCopyOf (expected, true);
        p.processBlock (buffer, midi);

        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i)
            {
                const float v = buffer.getSample (c, i);

                if (std::isnan (v) || std::isinf (v) || ! juce::exactlyEqual (v, expected.getSample (c, i)))
                {
                    detail = "block " + juce::String (b) + " size " + juce::String (n) + " ch " + juce::String (c) + " sample " + juce::String (i);
                    return false;
                }
            }
    }

    return true;
}

static void validatePlugin (juce::AudioPluginFormatManager& fm, const juce::String& path, const juce::String& expectedName, bool isRelay)
{
    std::printf ("\n=== %s\n", expectedName.toRawUTF8());

    auto p = load (fm, path, 48000.0, 512);
    check ("loads as VST3", p != nullptr);

    if (p == nullptr)
        return;

    check ("name", p->getName() == expectedName, p->getName());
    check ("stereo in / out by default", p->getTotalNumInputChannels() == 2 && p->getTotalNumOutputChannels() == 2);

    auto monoLayout = p->getBusesLayout();
    monoLayout.getMainInputChannelSet() = juce::AudioChannelSet::mono();
    monoLayout.getMainOutputChannelSet() = juce::AudioChannelSet::mono();
    check ("accepts mono", p->checkBusesLayoutSupported (monoLayout));

    juce::String detail;

    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        detail.clear();
        check ("bit-exact pass-through @ " + juce::String ((int) rate) + " Hz, blocks 512",
               passThrough (*p, rate, { 512 }, 200, detail), detail);
    }

    detail.clear();
    check ("bit-exact pass-through, varying blocks 1 / 7 / 64 / 333 / 4096",
           passThrough (*p, 48000.0, { 1, 7, 64, 333, 4096 }, 400, detail), detail);

    // silence and denormal-range input must stay finite and unchanged
    {
        juce::AudioBuffer<float> buffer (2, 256);
        juce::MidiBuffer midi;
        buffer.clear();
        buffer.setSample (0, 10, 1.0e-38f);
        p->processBlock (buffer, midi);
        check ("tiny / zero input passes untouched", juce::exactlyEqual (buffer.getSample (0, 10), 1.0e-38f)
                                                      && juce::exactlyEqual (buffer.getSample (1, 10), 0.0f));
    }

    // state round trip, like a project reload (the original is gone)
    {
        juce::MemoryBlock state;
        p->getStateInformation (state);

        if (isRelay)
        {
            // a *live* duplicate (duplicated track / FX) must not keep the same identity
            auto duplicate = load (fm, path, 48000.0, 512);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (600);
            duplicate->setStateInformation (state.getData(), (int) state.getSize());
            juce::MemoryBlock dupState;
            duplicate->getStateInformation (dupState);
            check ("a live duplicate gets its own identity", dupState != state);
        }

        p.reset();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (200);

        p = load (fm, path, 48000.0, 512);
        p->setStateInformation (state.getData(), (int) state.getSize());
        juce::MemoryBlock again;
        p->getStateInformation (again);
        check ("state round-trips (project reload)", state.getSize() > 0 && state == again,
               juce::String ((int) state.getSize()) + " bytes");
    }

    // editor lifecycle (a few times, resizing)
    {
        bool ok = p->hasEditor();

        for (int i = 0; i < 3 && ok; ++i)
        {
            std::unique_ptr<juce::AudioProcessorEditor> editor (p->createEditorIfNeeded());
            ok = editor != nullptr;

            if (ok)
            {
                editor->setSize (editor->getWidth() + 40, editor->getHeight() + 30);
                juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
                p->editorBeingDeleted (editor.get());
            }
        }

        check ("editor opens / resizes / closes (x3)", ok);
    }

    p->releaseResources();
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;

    if (argc < 3)
    {
        std::printf ("usage: AMHostTest <AM Relay.vst3> <AM Monitor.vst3>\n");
        return 2;
    }

    const juce::String relayPath (argv[1]), monitorPath (argv[2]);
    juce::AudioPluginFormatManager fm;
    fm.addFormat (std::make_unique<juce::VST3PluginFormat>());

    validatePlugin (fm, relayPath, "AM Relay", true);
    validatePlugin (fm, monitorPath, "AM Monitor", false);

    // --- relay -> shared bus: the audio arrives bit-exact ---------------------------
    std::printf ("\n=== Relay -> bus\n");
    {
        auto relay = load (fm, relayPath, 48000.0, 480);
        relay->prepareToPlay (48000.0, 480);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (600);   // relay connects on its timer

        juce::SharedResourcePointer<SharedBus> bus;
        int slotIndex = -1;
        SlotMeta meta;

        for (int i = 0; i < bus::kMaxSlots; ++i)
        {
            auto& h = bus->getSlot (i)->header;

            if (bus::ownershipState (h.ownership.load()) == bus::slotActive
                 && SharedBus::nowMs() - h.heartbeatMs.load() < 2000
                 && readSlotMeta (h, meta) && meta.processId == currentProcessId())
                slotIndex = i;
        }

        check ("relay claimed a bus slot from this process", slotIndex >= 0, slotIndex >= 0 ? "slot " + juce::String (slotIndex + 1) : juce::String());

        if (slotIndex >= 0)
        {
            auto& slot = *bus->getSlot (slotIndex);
            check ("slot format 48 kHz stereo", slot.header.sampleRate.load() == 48000 && slot.header.numChannels.load() == 2);

            BusReadCursor cursor;
            cursor.readPos = slot.header.writePos.load();

            juce::AudioBuffer<float> buffer (2, 480);
            juce::MidiBuffer midi;
            juce::int64 counter = 0;

            for (int b = 0; b < 50; ++b)
            {
                for (int i = 0; i < 480; ++i, ++counter)
                {
                    buffer.setSample (0, i, (float) (counter % 10000) / 10000.0f);
                    buffer.setSample (1, i, -(float) (counter % 10000) / 10000.0f);
                }

                relay->processBlock (buffer, midi);
            }

            std::vector<float> l (30000), r (30000);
            float* dest[2] = { l.data(), r.data() };
            const int n = readSlotFrames (slot, cursor, dest, 2, 30000);
            bool exact = n == 24000;

            for (int i = 0; i < n && exact; ++i)
                exact = juce::exactlyEqual (l[(size_t) i], (float) (i % 10000) / 10000.0f)
                     && juce::exactlyEqual (r[(size_t) i], -(float) (i % 10000) / 10000.0f);

            check ("audio arrives on the bus bit-exact", exact, juce::String (n) + " frames");

            // --- offline render: relay runs ~100x real time, a reader holds the lease -----
            std::printf ("\n=== Offline render throttling\n");
            relay->setNonRealtime (true);
            relay->prepareToPlay (48000.0, 480);   // hosts switch to offline processing in setupProcessing

            std::atomic<bool> stop { false };
            std::atomic<juce::int64> received { 0 }, mismatches { 0 };
            const juce::uint32 leaseId = 0x5eed;
            cursor.readPos = slot.header.writePos.load();
            juce::int64 expectedCounter = counter;

            std::thread reader ([&]
            {
                std::vector<float> rl (4096), rr (4096);
                float* d[2] = { rl.data(), rr.data() };
                auto expect = expectedCounter;

                while (! stop.load())
                {
                    updateReaderLease (slot.header, leaseId, cursor.readPos, SharedBus::nowMs());
                    const int got = readSlotFrames (slot, cursor, d, 2, 4096);

                    for (int i = 0; i < got; ++i, ++expect)
                        if (! juce::exactlyEqual (rl[(size_t) i], (float) (expect % 10000) / 10000.0f))
                            ++mismatches;

                    received += got;

                    if (got == 0)
                        std::this_thread::sleep_for (std::chrono::milliseconds (1));
                }
            });

            std::this_thread::sleep_for (std::chrono::milliseconds (50));   // lease taken

            const int renderBlocks = 6000;   // 60 s of audio
            const auto start = juce::Time::getMillisecondCounterHiRes();

            for (int b = 0; b < renderBlocks; ++b)
            {
                for (int i = 0; i < 480; ++i, ++counter)
                {
                    buffer.setSample (0, i, (float) (counter % 10000) / 10000.0f);
                    buffer.setSample (1, i, -(float) (counter % 10000) / 10000.0f);
                }

                relay->processBlock (buffer, midi);
            }

            const auto seconds = (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0;
            check ("relay flags the offline render on the bus",
                   (slot.header.statusFlags.load() & bus::statusNonRealtime) != 0,
                   "lease " + juce::String::toHexString ((int) slot.header.readerLease.load())
                   + ", heartbeat age " + juce::String (SharedBus::nowMs() - slot.header.readerHeartbeatMs.load()) + " ms");

            while (received.load() < (juce::int64) renderBlocks * 480 && juce::Time::getMillisecondCounterHiRes() - start < 20000.0)
                std::this_thread::sleep_for (std::chrono::milliseconds (5));

            stop = true;
            reader.join();

            check ("render of 60 s faster than real time", seconds < 30.0, juce::String (60.0 / seconds, 0) + "x real time");
            check ("every rendered frame reached the reader, in order (no overrun)",
                   received.load() == (juce::int64) renderBlocks * 480 && mismatches.load() == 0,
                   juce::String (received.load()) + " frames, " + juce::String (mismatches.load()) + " mismatches");

            relay->setNonRealtime (false);
        }

        relay->releaseResources();
    }

    std::printf ("\n%s (%d failure%s)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
