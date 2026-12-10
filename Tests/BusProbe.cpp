// Live check of relays running inside a real host (REAPER), from outside the host process.
//   AMBusProbe make-wav <file.wav>              20 s of stereo noise for the test project
//   AMBusProbe watch <seconds> <labelA> <labelB>
// "watch" acts as the monitor: it holds the render lease, records both relays with their
// timeline stamps, then verifies metadata, timeline alignment (A + inverted A must cancel)
// and that an offline render arrived complete and in order.

#include <juce_audio_formats/juce_audio_formats.h>
#include "Shared/SharedBus.h"

#include <cstdio>
#include <thread>
#include <unordered_map>

using namespace am;

static int failures = 0;

static void check (const juce::String& name, bool ok, const juce::String& detail = {})
{
    std::printf ("[%s] %s%s\n", ok ? " OK " : "FAIL", name.toRawUTF8(), detail.isEmpty() ? "" : ("  (" + detail + ")").toRawUTF8());
    std::fflush (stdout);

    if (! ok)
        ++failures;
}

static int makeWav (const juce::File& file)
{
    juce::WavAudioFormat wav;
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();

    if (stream == nullptr)
        return 1;

    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (48000.0)
                                                                              .withNumChannels (2)
                                                                              .withBitsPerSample (24));

    if (writer == nullptr)
        return 1;

    juce::Random rng (11);
    juce::AudioBuffer<float> buffer (2, 4800);

    for (int block = 0; block < 200; ++block)   // 20 s
    {
        for (int i = 0; i < 4800; ++i)
        {
            buffer.setSample (0, i, (rng.nextFloat() * 2.0f - 1.0f) * 0.25f);
            buffer.setSample (1, i, (rng.nextFloat() * 2.0f - 1.0f) * 0.25f);
        }

        writer->writeFromAudioSampleBuffer (buffer, 0, 4800);
    }

    std::printf ("wrote %s\n", file.getFullPathName().toRawUTF8());
    return 0;
}

struct Recording
{
    int slot = -1;
    SlotMeta meta;
    BusReadCursor cursor;
    std::vector<float> left;
    std::vector<juce::int64> timeline;   // per frame, -1 = no timeline
    std::vector<bool> offline;           // per frame: recorded while the relay was rendering
    juce::int64 overruns = 0;
};

int main (int argc, char** argv)
{
    if (argc >= 3 && juce::String (argv[1]) == "make-wav")
        return makeWav (juce::File (juce::String (argv[2])));

    if (argc >= 2 && juce::String (argv[1]) == "list")
    {
        juce::SharedResourcePointer<SharedBus> bus;
        std::printf ("bus valid: %d %s\n", (int) bus->isValid(), bus->getError().toRawUTF8());

        for (int i = 0; bus->isValid() && i < bus::kMaxSlots; ++i)
        {
            auto& h = bus->getSlot (i)->header;
            const auto w = h.ownership.load();

            if (bus::ownershipState (w) == bus::slotFree)
                continue;

            SlotMeta meta;
            readSlotMeta (h, meta);
            std::printf ("slot %2d state %u gen %u hb-age %lld ms audio-age %lld ms writePos %llu sr %u ch %u flags %u pid %u label '%s' loc '%s' fx %d\n",
                         i + 1, bus::ownershipState (w), bus::ownershipGeneration (w),
                         (long long) (SharedBus::nowMs() - h.heartbeatMs.load()), (long long) (SharedBus::nowMs() - h.lastAudioMs.load()),
                         (unsigned long long) h.writePos.load(), h.sampleRate.load(), h.numChannels.load(), h.statusFlags.load(),
                         meta.processId, meta.label.toRawUTF8(), meta.location.toRawUTF8(), meta.fxIndex);
        }

        return 0;
    }

    if (argc < 5 || juce::String (argv[1]) != "watch")
    {
        std::printf ("usage: AMBusProbe make-wav <file.wav> | watch <seconds> <labelA> <labelB>\n");
        return 2;
    }

    const double seconds = juce::String (argv[2]).getDoubleValue();
    const juce::String labels[2] = { argv[3], argv[4] };

    juce::SharedResourcePointer<SharedBus> bus;

    if (! bus->isValid())
    {
        std::printf ("bus unavailable: %s\n", bus->getError().toRawUTF8());
        return 1;
    }

    Recording rec[2];
    const juce::uint32 leaseId = 0x70be;
    const auto start = SharedBus::nowMs();
    std::vector<float> l (8192), r (8192);
    float* dest[2] = { l.data(), r.data() };
    std::vector<TimelineSegment> segments;

    while (SharedBus::nowMs() - start < (juce::int64) (seconds * 1000.0))
    {
        const auto now = SharedBus::nowMs();

        for (int k = 0; k < 2; ++k)
        {
            auto& rc = rec[k];

            // find the relay by label (other processes only)
            if (rc.slot < 0)
            {
                for (int i = 0; i < bus::kMaxSlots; ++i)
                {
                    auto& h = bus->getSlot (i)->header;
                    SlotMeta meta;

                    if (bus::ownershipState (h.ownership.load()) == bus::slotActive && now - h.heartbeatMs.load() < 2000
                         && readSlotMeta (h, meta) && meta.label == labels[k] && meta.processId != currentProcessId())
                    {
                        rc.slot = i;
                        rc.meta = meta;
                        rc.cursor.generation = bus::ownershipGeneration (h.ownership.load());
                        rc.cursor.readPos = h.writePos.load();
                        std::printf ("found '%s' in slot %d\n", labels[k].toRawUTF8(), i + 1);
                    }
                }

                continue;
            }

            auto& slot = *bus->getSlot (rc.slot);
            readSlotMeta (slot.header, rc.meta);   // location etc. arrive a moment after connecting
            const bool offline = (slot.header.statusFlags.load() & bus::statusNonRealtime) != 0;

            for (;;)
            {
                const auto before = rc.cursor.readPos;
                const int n = readSlotFrames (slot, rc.cursor, dest, 2, 8192);

                if (rc.cursor.readPos != before + (juce::uint64) juce::jmax (0, n))
                    ++rc.overruns;   // the reader had to skip

                if (n <= 0)
                    break;

                getTimelineSegments (slot, rc.cursor.readPos - (juce::uint64) n, n, segments);
                const auto base = rc.left.size();
                rc.left.insert (rc.left.end(), l.begin(), l.begin() + n);
                rc.timeline.resize (base + (size_t) n, -1);
                rc.offline.resize (base + (size_t) n, offline);

                for (const auto& s : segments)
                    if (s.hasTimeline)
                        for (int i = 0; i < s.length; ++i)
                            rc.timeline[base + (size_t) (s.offset + i)] = s.timeline + i;
            }

            // act as the monitor: lets a rendering relay wait for us
            updateReaderLease (slot.header, leaseId, rc.cursor.readPos, now);
        }

        std::this_thread::sleep_for (std::chrono::milliseconds (5));
    }

    std::printf ("\n");

    for (int k = 0; k < 2; ++k)
    {
        const auto& m = rec[k].meta;
        check ("relay '" + labels[k] + "' seen", rec[k].slot >= 0);
        check ("  location from the REAPER API", m.location.startsWith ("Track "), m.location);
        check ("  track GUID / FX index", m.trackGuid.startsWithChar ('{') && m.fxIndex >= 0, m.trackGuid + " fx " + juce::String (m.fxIndex));
        check ("  project identity", m.projectKey != 0 && m.processId != 0);
        check ("  frames received / no overruns", ! rec[k].left.empty() && rec[k].overruns == 0,
               juce::String ((int) rec[k].left.size()) + " frames, " + juce::String (rec[k].overruns) + " overruns");
    }

    if (rec[0].left.empty() || rec[1].left.empty())
        return 1;

    check ("both relays in the same project", rec[0].meta.projectKey == rec[1].meta.projectKey);

    // timeline alignment: B is A with inverted polarity, so A(t) + B(t) must cancel
    const auto residual = [&] (bool offlinePart, juce::int64& matched)
    {
        std::unordered_map<juce::int64, size_t> indexB;
        indexB.reserve (rec[1].timeline.size());

        for (size_t i = 0; i < rec[1].timeline.size(); ++i)
            if (rec[1].timeline[i] >= 0 && rec[1].offline[i] == offlinePart)
                indexB[rec[1].timeline[i]] = i;

        double sumA = 0.0, sumResidual = 0.0;
        matched = 0;

        for (size_t i = 0; i < rec[0].timeline.size(); ++i)
        {
            if (rec[0].timeline[i] < 0 || rec[0].offline[i] != offlinePart)
                continue;

            const auto it = indexB.find (rec[0].timeline[i]);

            if (it == indexB.end())
                continue;

            const double a = rec[0].left[i], b = rec[1].left[it->second];
            sumA += a * a;
            sumResidual += (a + b) * (a + b);
            ++matched;
        }

        return matched > 0 && sumA > 0.0 ? 10.0 * std::log10 (juce::jmax (sumResidual, 1.0e-30) / sumA) : 0.0;
    };

    juce::int64 matchedRealtime = 0, matchedOffline = 0;
    const double realtimeDb = residual (false, matchedRealtime);
    const double offlineDb = residual (true, matchedOffline);

    check ("playback: tracks align on the timeline (A + inverted A cancels)", matchedRealtime > 48000 && realtimeDb < -90.0,
           juce::String (matchedRealtime / 48000.0, 1) + " s matched, residual " + juce::String (realtimeDb, 1) + " dB");

    // offline render: complete, contiguous, aligned
    juce::int64 offlineFrames = 0, gaps = 0;
    juce::int64 last = -1;

    for (size_t i = 0; i < rec[0].timeline.size(); ++i)
    {
        if (! rec[0].offline[i] || rec[0].timeline[i] < 0)
            continue;

        if (last >= 0 && rec[0].timeline[i] != last + 1)
            ++gaps;

        last = rec[0].timeline[i];
        ++offlineFrames;
    }

    check ("render: relays flagged offline and audio received", offlineFrames > 48000 * 5,
           juce::String (offlineFrames / 48000.0, 1) + " s");
    check ("render: timeline contiguous (nothing dropped)", gaps == 0, juce::String (gaps) + " gaps");
    check ("render: tracks aligned (cancels)", matchedOffline > 48000 && offlineDb < -90.0,
           "residual " + juce::String (offlineDb, 1) + " dB");

    std::printf ("\n%s (%d failure%s)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
