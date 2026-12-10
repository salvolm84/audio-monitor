#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

/*  Memory layout of the cross-instance / cross-process audio bus.

    The whole structure lives in a named shared-memory region that is created
    zero-filled by the OS. Every field is either an atomic or audio data that
    is published through an atomic write index, so the layout is valid without
    any explicit construction (all-zero == all slots free).

    One slot = one AM Relay instance. The relay is the single writer of its slot;
    any number of AM Monitor instances may read.

    Bump kLayoutVersion (and therefore the region name) whenever this changes.
*/
namespace am::bus
{
    constexpr uint32_t kLayoutVersion = 3;   // v3: project identity, location, render throttling

    constexpr int      kMaxSlots    = 64;
    constexpr int      kMaxChannels = 2;
    constexpr int      kRingFrames  = 1 << 16;        // ~1.36 s @ 48 kHz per channel
    constexpr uint64_t kRingMask    = (uint64_t) kRingFrames - 1;

    constexpr int kTextWords = 8;                     // 64 bytes incl. terminator
    constexpr int kBlockRecords = 1024;               // timeline records per slot (ring)

    constexpr int64_t kAliveTimeoutMs   = 3000;       // monitor shows the source as offline
    constexpr int64_t kReclaimTimeoutMs = 10000;      // slot may be reused by a new relay

   #if defined (_WIN32)
    constexpr const char* kRegionName = "Local\\SLM_AudioMonitorBus_v3";
   #else
    constexpr const char* kRegionName = "/slm_ambus_v3";   // macOS limits this to 31 chars
   #endif

    enum SlotStatus : uint32_t
    {
        statusNonRealtime = 1u << 0    // host is rendering offline (faster than real time)
    };

    constexpr int64_t kReaderLeaseTimeoutMs = 1000;     // monitor stops throttling renders after this

    // A reader that falls further behind than this skips ahead (real-time overrun guard) ...
    constexpr uint64_t kReaderMaxLag = (uint64_t) kRingFrames - (uint64_t) kRingFrames / 4;
    // ... so a throttled (offline-rendering) writer must stay well inside it.
    constexpr uint64_t kRenderMaxAhead = (uint64_t) kRingFrames / 2;

    enum SlotState : uint32_t
    {
        slotFree     = 0,
        slotClaiming = 1,
        slotActive   = 2
    };

    // State and generation are packed into one word so a claim is a single CAS.
    constexpr uint64_t packOwnership (uint32_t generation, uint32_t state) noexcept
    {
        return ((uint64_t) generation << 32) | state;
    }

    constexpr uint32_t ownershipState      (uint64_t w) noexcept { return (uint32_t) (w & 0xffffffffu); }
    constexpr uint32_t ownershipGeneration (uint64_t w) noexcept { return (uint32_t) (w >> 32); }

    /** Fixed-size UTF-8 text stored as atomic words (guarded by SlotHeader::metaSeq). */
    struct AtomicText
    {
        static constexpr int kBytes = kTextWords * 8;

        std::atomic<uint64_t> words[kTextWords];

        void store (const char* utf8, size_t numBytes) noexcept
        {
            uint64_t tmp[kTextWords] {};
            std::memcpy (tmp, utf8, numBytes < (size_t) kBytes - 1 ? numBytes : (size_t) kBytes - 1);

            for (int i = 0; i < kTextWords; ++i)
                words[i].store (tmp[i], std::memory_order_relaxed);
        }

        void load (char* dest) const noexcept   // dest must hold kBytes
        {
            uint64_t tmp[kTextWords];

            for (int i = 0; i < kTextWords; ++i)
                tmp[i] = words[i].load (std::memory_order_relaxed);

            std::memcpy (dest, tmp, (size_t) kBytes);
            dest[kBytes - 1] = 0;
        }
    };

    struct alignas (64) SlotHeader
    {
        std::atomic<uint64_t> ownership;     // packOwnership (generation, SlotState)
        std::atomic<int64_t>  heartbeatMs;   // wall clock, refreshed by the relay
        std::atomic<int64_t>  lastAudioMs;   // wall clock of the last processed block
        std::atomic<uint64_t> writePos;      // total frames ever written to the ring
        std::atomic<uint32_t> sampleRate;
        std::atomic<uint32_t> numChannels;   // 1 or 2
        std::atomic<uint32_t> colourArgb;    // 0 == none
        std::atomic<uint32_t> metaSeq;       // seqlock: odd while label/id are being written
        AtomicText            label;
        AtomicText            instanceId;

        // identity / location (also guarded by metaSeq)
        AtomicText            location;      // e.g. "Track 3 · FX 2"
        AtomicText            trackGuid;     // REAPER track GUID "{...}" (empty outside REAPER)
        std::atomic<int32_t>  fxIndex;       // REAPER FX index (+0x1000000 for input FX), -1 unknown
        std::atomic<uint32_t> processId;     // host process of the relay
        std::atomic<uint64_t> projectKey;    // host project pointer, 0 if unknown

        std::atomic<uint32_t> statusFlags;   // SlotStatus

        // Offline render: one monitor holds a lease and publishes how far it has read, so
        // the relay can wait instead of overwriting audio that hasn't been analysed yet.
        std::atomic<uint32_t> readerLease;
        std::atomic<int64_t>  readerHeartbeatMs;
        std::atomic<uint64_t> readerPos;
    };

    enum BlockFlags : uint32_t
    {
        blockHasTimeline = 1u << 0,   // host provided a timeline position
        blockPlaying     = 1u << 1    // transport was playing
    };

    /** One processed block: where it starts in the ring and where it is on the project
        timeline. Lets the monitor align different relays sample-accurately. */
    struct BlockRecord
    {
        std::atomic<uint64_t> startPos;   // writePos of the block's first frame
        std::atomic<int64_t>  timeline;   // host timeline position (samples) of that frame
        std::atomic<uint32_t> flags;      // BlockFlags
    };

    struct Slot
    {
        SlotHeader header;
        alignas (64) std::atomic<uint64_t> blockCount;   // records ever written
        BlockRecord blocks[kBlockRecords];
        alignas (64) float ring[kMaxChannels][kRingFrames];
    };

    struct Layout
    {
        alignas (64) Slot slots[kMaxSlots];
    };

    constexpr size_t kLayoutBytes = sizeof (Layout);

    static_assert (std::atomic<uint64_t>::is_always_lock_free, "bus needs lock-free 64-bit atomics");
    static_assert (std::atomic<int64_t>::is_always_lock_free,  "bus needs lock-free 64-bit atomics");
    static_assert (std::atomic<uint32_t>::is_always_lock_free, "bus needs lock-free 32-bit atomics");
    static_assert ((kRingFrames & (kRingFrames - 1)) == 0, "ring size must be a power of two");
}
