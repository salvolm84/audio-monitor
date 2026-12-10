#include "SharedBus.h"

#include <thread>

namespace am
{
using namespace bus;

/** AM_BUS_LOG=<file>: append a diagnostic line (attach / connect / disconnect). */
static void busLog (const juce::String& text)
{
    static const auto path = juce::SystemStats::getEnvironmentVariable ("AM_BUS_LOG", {});

    if (path.isNotEmpty())
        juce::File (path).appendText (juce::Time::getCurrentTime().toISO8601 (true) + "  pid "
                                      + juce::String ((int) processIdOfThisProcess()) + "  " + text + "\n");
}

SharedBus::SharedBus()
    : region (kRegionName, kLayoutBytes)
{
    if (region.isValid())
        layout = static_cast<Layout*> (region.getData());

    // Diagnostics (inside a host there is no console): failures always go to the temp folder,
    // and AM_BUS_LOG=<file> logs every attach.
    const auto envLog = juce::SystemStats::getEnvironmentVariable ("AM_BUS_LOG", {});

    if (layout == nullptr || envLog.isNotEmpty())
    {
        const auto line = juce::Time::getCurrentTime().toISO8601 (true) + "  pid " + juce::String ((int) currentProcessId())
                        + "  " + juce::String (kRegionName) + "  " + juce::String ((juce::int64) kLayoutBytes) + " bytes  "
                        + (layout != nullptr ? juce::String ("mapped") : juce::String (region.getError())) + "\n";

        (envLog.isNotEmpty() ? juce::File (envLog)
                             : juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("AM_bus_errors.log")).appendText (line);
    }
}

//==============================================================================
static void storeText (AtomicText& dest, const juce::String& text) noexcept
{
    const char* utf8 = text.toRawUTF8();
    size_t len = std::strlen (utf8);

    if (len > (size_t) AtomicText::kBytes - 1)
    {
        len = (size_t) AtomicText::kBytes - 1;

        // don't cut a multi-byte UTF-8 sequence in half
        while (len > 0 && (((unsigned char) utf8[len]) & 0xc0) == 0x80)
            --len;
    }

    dest.store (utf8, len);
}

void writeSlotMeta (SlotHeader& h, const SlotMeta& meta) noexcept
{
    const auto seq = h.metaSeq.load (std::memory_order_relaxed);
    h.metaSeq.store (seq + 1, std::memory_order_relaxed);   // odd: write in progress
    std::atomic_thread_fence (std::memory_order_release);

    storeText (h.label, meta.label);
    storeText (h.instanceId, meta.instanceId);
    storeText (h.location, meta.location);
    storeText (h.trackGuid, meta.trackGuid);
    h.colourArgb.store (meta.colourArgb, std::memory_order_relaxed);
    h.fxIndex.store (meta.fxIndex, std::memory_order_relaxed);
    h.processId.store (meta.processId, std::memory_order_relaxed);
    h.projectKey.store (meta.projectKey, std::memory_order_relaxed);

    h.metaSeq.store (seq + 2, std::memory_order_release);
}

bool readSlotMeta (const SlotHeader& h, SlotMeta& meta)
{
    char label[AtomicText::kBytes], id[AtomicText::kBytes], location[AtomicText::kBytes], guid[AtomicText::kBytes];

    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const auto seq1 = h.metaSeq.load (std::memory_order_acquire);

        if ((seq1 & 1) != 0)
            continue;

        h.label.load (label);
        h.instanceId.load (id);
        h.location.load (location);
        h.trackGuid.load (guid);
        const auto colour = h.colourArgb.load (std::memory_order_relaxed);
        const auto fx = h.fxIndex.load (std::memory_order_relaxed);
        const auto pid = h.processId.load (std::memory_order_relaxed);
        const auto project = h.projectKey.load (std::memory_order_relaxed);

        std::atomic_thread_fence (std::memory_order_acquire);

        if (h.metaSeq.load (std::memory_order_relaxed) == seq1)
        {
            meta.label = juce::String::fromUTF8 (label);
            meta.instanceId = juce::String::fromUTF8 (id);
            meta.colourArgb = colour;
            meta.location = juce::String::fromUTF8 (location);
            meta.trackGuid = juce::String::fromUTF8 (guid);
            meta.fxIndex = fx;
            meta.processId = pid;
            meta.projectKey = project;
            return true;
        }
    }

    return false;
}

//==============================================================================
BusWriter::~BusWriter()
{
    disconnect();
}

bool BusWriter::connect (const SlotMeta& meta)
{
    if (! bus->isValid())
    {
        busLog ("connect '" + meta.label + "': bus not mapped");
        return false;
    }

    disconnect();

    const auto now = SharedBus::nowMs();

    for (int i = 0; i < kMaxSlots; ++i)
    {
        auto& slot = *bus->getSlot (i);
        auto& h = slot.header;

        auto word = h.ownership.load (std::memory_order_acquire);
        const auto state = ownershipState (word);

        // Never steal a slot mid-claim; reclaim active ones only once their owner is long gone.
        const bool claimable = state == slotFree
                            || (state == slotActive && now - h.heartbeatMs.load (std::memory_order_relaxed) > kReclaimTimeoutMs);

        if (! claimable)
            continue;

        auto newGen = ownershipGeneration (word) + 1;

        if (newGen == 0)
            newGen = 1;

        if (! h.ownership.compare_exchange_strong (word, packOwnership (newGen, slotClaiming), std::memory_order_acq_rel))
            continue;

        h.heartbeatMs.store (now, std::memory_order_relaxed);
        h.lastAudioMs.store (0, std::memory_order_relaxed);
        h.writePos.store (0, std::memory_order_relaxed);
        slot.blockCount.store (0, std::memory_order_relaxed);
        h.sampleRate.store (sampleRate.load(), std::memory_order_relaxed);
        h.numChannels.store (numChannels.load(), std::memory_order_relaxed);
        h.statusFlags.store (nonRealtime.load() ? statusNonRealtime : 0u, std::memory_order_relaxed);
        h.readerPos.store (0, std::memory_order_relaxed);

        // clears stale audio and pre-faults the pages so the audio thread doesn't take page faults
        std::memset (slot.ring, 0, sizeof (slot.ring));

        writeSlotMeta (h, meta);

        h.ownership.store (packOwnership (newGen, slotActive), std::memory_order_release);

        generation.store (newGen, std::memory_order_relaxed);
        slotIndex.store (i, std::memory_order_release);
        busLog ("connect '" + meta.label + "' -> slot " + juce::String (i + 1));
        return true;
    }

    busLog ("connect '" + meta.label + "': no free slot");
    return false;
}

void BusWriter::disconnect()
{
    const int idx = slotIndex.exchange (-1, std::memory_order_acq_rel);

    if (idx < 0 || ! bus->isValid())
        return;

    busLog ("disconnect slot " + juce::String (idx + 1));

    auto expected = packOwnership (generation.load(), slotActive);
    bus->getSlot (idx)->header.ownership.compare_exchange_strong (expected,
                                                                  packOwnership (generation.load(), slotFree),
                                                                  std::memory_order_acq_rel);
}

bool BusWriter::isConnected() const noexcept
{
    const int idx = slotIndex.load (std::memory_order_acquire);

    if (idx < 0)
        return false;

    return bus->getSlot (idx)->header.ownership.load (std::memory_order_acquire)
             == packOwnership (generation.load (std::memory_order_relaxed), slotActive);
}

bool BusWriter::heartbeat() noexcept
{
    if (! isConnected())
        return false;

    bus->getSlot (slotIndex.load())->header.heartbeatMs.store (SharedBus::nowMs(), std::memory_order_relaxed);
    return true;
}

void BusWriter::setMeta (const SlotMeta& meta) noexcept
{
    if (isConnected())
        writeSlotMeta (bus->getSlot (slotIndex.load())->header, meta);
}

bool BusWriter::isInstanceIdUsedElsewhere (const juce::String& id) const
{
    if (! bus->isValid() || id.isEmpty())
        return false;

    const auto now = SharedBus::nowMs();
    const int own = slotIndex.load();

    for (int i = 0; i < kMaxSlots; ++i)
    {
        if (i == own)
            continue;

        auto& h = bus->getSlot (i)->header;

        if (ownershipState (h.ownership.load (std::memory_order_acquire)) != slotActive
             || now - h.heartbeatMs.load (std::memory_order_relaxed) > kAliveTimeoutMs)
            continue;

        SlotMeta other;

        if (readSlotMeta (h, other) && other.instanceId == id)
            return true;
    }

    return false;
}

void BusWriter::setFormat (double newSampleRate, int newNumChannels) noexcept
{
    sampleRate.store ((uint32_t) juce::roundToInt (newSampleRate));
    numChannels.store ((uint32_t) juce::jlimit (1, kMaxChannels, newNumChannels));

    if (isConnected())
    {
        auto& h = bus->getSlot (slotIndex.load())->header;
        h.sampleRate.store (sampleRate.load(), std::memory_order_relaxed);
        h.numChannels.store (numChannels.load(), std::memory_order_relaxed);
    }
}

void BusWriter::setNonRealtime (bool shouldBeNonRealtime) noexcept
{
    if (nonRealtime.exchange (shouldBeNonRealtime) == shouldBeNonRealtime)
        return;

    if (const int idx = slotIndex.load(); idx >= 0 && bus->isValid())
        bus->getSlot (idx)->header.statusFlags.store (shouldBeNonRealtime ? statusNonRealtime : 0u, std::memory_order_relaxed);
}

void BusWriter::write (const float* const* channels, int numInputChannels, int numSamples,
                       int64_t timelineSamples, uint32_t flags) noexcept
{
    const int idx = slotIndex.load (std::memory_order_acquire);

    if (idx < 0 || numSamples <= 0 || numInputChannels <= 0)
        return;

    auto& slot = *bus->getSlot (idx);
    auto& h = slot.header;

    // bail out if our slot was reclaimed while we were stalled
    if (h.ownership.load (std::memory_order_relaxed) != packOwnership (generation.load (std::memory_order_relaxed), slotActive))
        return;

    const int nch = juce::jmin (numInputChannels, kMaxChannels);
    auto pos = h.writePos.load (std::memory_order_relaxed);

    // Offline render runs faster than real time: wait for the monitor rather than lapping it.
    // (Only when a monitor holds the lease; never in real time.)
    if (nonRealtime.load (std::memory_order_relaxed))
    {
        const auto deadline = SharedBus::nowMs() + 3000;

        while (SharedBus::nowMs() - h.readerHeartbeatMs.load (std::memory_order_relaxed) < kReaderLeaseTimeoutMs
               && pos + (uint64_t) numSamples > h.readerPos.load (std::memory_order_acquire) + kRenderMaxAhead
               && SharedBus::nowMs() < deadline)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        }
    }
    int offset = 0;

    if (numSamples > kRingFrames)
    {
        offset = numSamples - kRingFrames;
        pos += (uint64_t) offset;
        numSamples = kRingFrames;
    }

    // timeline record first, so a reader that sees these frames also sees their record
    {
        const auto count = slot.blockCount.load (std::memory_order_relaxed);
        auto& rec = slot.blocks[count % (uint64_t) kBlockRecords];
        rec.startPos.store (pos, std::memory_order_relaxed);
        rec.timeline.store (timelineSamples + offset, std::memory_order_relaxed);
        rec.flags.store (flags, std::memory_order_relaxed);
        slot.blockCount.store (count + 1, std::memory_order_release);
    }

    const auto start = (int) (pos & kRingMask);
    const int first = juce::jmin (numSamples, kRingFrames - start);

    for (int c = 0; c < nch; ++c)
    {
        const float* src = channels[c] + offset;
        std::memcpy (&slot.ring[c][start], src, (size_t) first * sizeof (float));

        if (first < numSamples)
            std::memcpy (&slot.ring[c][0], src + first, (size_t) (numSamples - first) * sizeof (float));
    }

    if (h.numChannels.load (std::memory_order_relaxed) != (uint32_t) nch)
        h.numChannels.store ((uint32_t) nch, std::memory_order_relaxed);

    h.writePos.store (pos + (uint64_t) numSamples, std::memory_order_release);

    const auto now = SharedBus::nowMs();
    h.lastAudioMs.store (now, std::memory_order_relaxed);
    h.heartbeatMs.store (now, std::memory_order_relaxed);
}

//==============================================================================
juce::uint32 currentProcessId() noexcept
{
    return (juce::uint32) processIdOfThisProcess();
}

void updateReaderLease (SlotHeader& h, uint32_t leaseId, uint64_t readPos, int64_t nowMs) noexcept
{
    auto lease = h.readerLease.load (std::memory_order_relaxed);

    if (lease != leaseId)
    {
        if (nowMs - h.readerHeartbeatMs.load (std::memory_order_relaxed) < kReaderLeaseTimeoutMs)
            return;   // another monitor holds it

        if (! h.readerLease.compare_exchange_strong (lease, leaseId))
            return;
    }

    h.readerPos.store (readPos, std::memory_order_release);
    h.readerHeartbeatMs.store (nowMs, std::memory_order_relaxed);
}

//==============================================================================
void getTimelineSegments (const Slot& slot, uint64_t startPos, int numFrames, std::vector<TimelineSegment>& out)
{
    out.clear();

    if (numFrames <= 0)
        return;

    const auto count = slot.blockCount.load (std::memory_order_acquire);
    const auto oldest = count > (uint64_t) kBlockRecords ? count - (uint64_t) kBlockRecords : 0;
    const auto recordAt = [&slot] (uint64_t i) -> const BlockRecord& { return slot.blocks[i % (uint64_t) kBlockRecords]; };

    // newest record starting at or before startPos
    auto idx = (int64_t) count - 1;

    while (idx >= (int64_t) oldest && recordAt ((uint64_t) idx).startPos.load (std::memory_order_relaxed) > startPos)
        --idx;

    if (idx < (int64_t) oldest)
    {
        out.push_back ({ 0, numFrames, false, 0 });   // records already overwritten: unknown
        return;
    }

    const auto end = startPos + (uint64_t) numFrames;
    auto pos = startPos;

    while (pos < end)
    {
        const auto& rec = recordAt ((uint64_t) idx);
        const auto recStart = rec.startPos.load (std::memory_order_relaxed);
        const auto flags = rec.flags.load (std::memory_order_relaxed);
        const auto timeline = rec.timeline.load (std::memory_order_relaxed);

        auto segEnd = end;

        if ((uint64_t) idx + 1 < count)
        {
            const auto nextStart = recordAt ((uint64_t) idx + 1).startPos.load (std::memory_order_relaxed);

            if (nextStart > pos)
                segEnd = juce::jmin (end, nextStart);
        }

        const bool hasTimeline = (flags & blockHasTimeline) != 0 && (flags & blockPlaying) != 0;
        out.push_back ({ (int) (pos - startPos), (int) (segEnd - pos), hasTimeline,
                         timeline + (int64_t) (pos - juce::jmin (pos, recStart)) });
        pos = segEnd;
        ++idx;
    }
}

//==============================================================================
int readSlotFrames (const Slot& slot, BusReadCursor& cursor, float* const* dest, int numDestChannels, int maxFrames) noexcept
{
    const auto& h = slot.header;
    const auto w = h.writePos.load (std::memory_order_acquire);

    if (w < cursor.readPos)          // writer restarted
    {
        cursor.readPos = w;
        return 0;
    }

    auto available = w - cursor.readPos;

    if (available == 0)
        return 0;

    // Fell too far behind: skip ahead rather than read data that is being overwritten.
    if (available > kReaderMaxLag)
    {
        cursor.readPos = w - (uint64_t) juce::jmin (maxFrames, 4096);
        available = w - cursor.readPos;
    }

    const int n = (int) juce::jmin<uint64_t> (available, (uint64_t) maxFrames);
    const int srcChannels = (int) juce::jlimit<uint32_t> (1, kMaxChannels, h.numChannels.load (std::memory_order_relaxed));
    const auto start = (int) (cursor.readPos & kRingMask);
    const int first = juce::jmin (n, kRingFrames - start);

    for (int c = 0; c < numDestChannels; ++c)
    {
        const float* src = slot.ring[juce::jmin (c, srcChannels - 1)];
        std::memcpy (dest[c], src + start, (size_t) first * sizeof (float));

        if (first < n)
            std::memcpy (dest[c] + first, src, (size_t) (n - first) * sizeof (float));
    }

    // If the writer lapped us during the copy, the data is torn: drop it.
    const auto w2 = h.writePos.load (std::memory_order_acquire);

    if (w2 - cursor.readPos > (uint64_t) kRingFrames)
    {
        cursor.readPos = w2;
        return 0;
    }

    cursor.readPos += (uint64_t) n;
    return n;
}
}
