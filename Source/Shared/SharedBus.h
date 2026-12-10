#pragma once

#include <juce_core/juce_core.h>
#include "BusLayout.h"
#include "SharedMemoryRegion.h"

namespace am
{
    /** Per-module singleton mapping the shared bus. Use through
        juce::SharedResourcePointer<SharedBus>.
    */
    class SharedBus
    {
    public:
        SharedBus();

        bool isValid() const noexcept                   { return layout != nullptr; }
        juce::String getError() const                   { return juce::String (region.getError()); }
        bus::Slot* getSlot (int index) const noexcept   { return layout != nullptr ? &layout->slots[index] : nullptr; }

        static int64_t nowMs() noexcept                 { return (int64_t) juce::Time::currentTimeMillis(); }

    private:
        SharedMemoryRegion region;
        bus::Layout* layout = nullptr;
    };

    //==============================================================================
    struct SlotMeta
    {
        juce::String label;
        juce::String instanceId;
        juce::uint32 colourArgb = 0;

        bool operator== (const SlotMeta& o) const
        {
            return label == o.label && instanceId == o.instanceId && colourArgb == o.colourArgb;
        }

        bool operator!= (const SlotMeta& o) const   { return ! operator== (o); }
    };

    void writeSlotMeta (bus::SlotHeader&, const SlotMeta&) noexcept;
    bool readSlotMeta (const bus::SlotHeader&, SlotMeta&);

    //==============================================================================
    /** Writer side, owned by one AM Relay instance. */
    class BusWriter
    {
    public:
        BusWriter() = default;
        ~BusWriter();

        bool isBusAvailable() const noexcept      { return bus->isValid(); }
        juce::String getBusError() const          { return bus->getError(); }

        // message thread ---------------------------------------------------------
        bool connect (const SlotMeta&);
        void disconnect();
        bool isConnected() const noexcept;
        /** Refreshes the heartbeat. Returns false if the slot was lost. */
        bool heartbeat() noexcept;
        void setMeta (const SlotMeta&) noexcept;
        /** True if another live slot already uses this instance id. */
        bool isInstanceIdUsedElsewhere (const juce::String& id) const;
        int getSlotIndex() const noexcept         { return slotIndex.load (std::memory_order_acquire); }

        // any non-realtime thread --------------------------------------------------
        void setFormat (double sampleRate, int numChannels) noexcept;

        // audio thread -------------------------------------------------------------
        /** timelineSamples / flags (bus::BlockFlags) describe where this block sits on the
            host timeline; pass flags = 0 when unknown. */
        void write (const float* const* channels, int numChannels, int numSamples,
                    int64_t timelineSamples = 0, uint32_t flags = 0) noexcept;

    private:
        juce::SharedResourcePointer<SharedBus> bus;
        std::atomic<int> slotIndex { -1 };
        std::atomic<uint32_t> generation { 0 };
        std::atomic<uint32_t> sampleRate { 0 };
        std::atomic<uint32_t> numChannels { 2 };
    };

    //==============================================================================
    /** Reader cursor into one slot (monitor side). */
    struct BusReadCursor
    {
        uint32_t generation = 0;
        uint64_t readPos = 0;
    };

    /** A run of frames read from a slot with its position on the host timeline. */
    struct TimelineSegment
    {
        int offset = 0, length = 0;       // within the chunk
        bool hasTimeline = false;         // true only while the host transport plays
        int64_t timeline = 0;             // timeline position of the first frame
    };

    /** Splits frames [startPos, startPos + numFrames) of a slot into timeline segments. */
    void getTimelineSegments (const bus::Slot&, uint64_t startPos, int numFrames, std::vector<TimelineSegment>& out);

    /** Copies up to maxFrames new frames into dest[0..1]. Returns the number of
        frames read (0 if nothing new or if the reader was overrun). */
    int readSlotFrames (const bus::Slot&, BusReadCursor&, float* const* dest, int numDestChannels, int maxFrames) noexcept;
}
