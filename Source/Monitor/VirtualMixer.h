#pragma once

#include "Shared/SharedBus.h"

namespace am
{
    /** Sums the audio of several relays into one stream, aligned sample-accurately on
        the host timeline.

        Relays deliver audio independently (Reaper renders tracks ahead at different
        moments), so each member is buffered in its own FIFO positioned on a common
        timeline and the mix is produced only where every present member has data.

        - While the transport plays, members carry real timeline positions.
        - Without a timeline (transport stopped) a member is aligned on arrival: the
          end of its first chunk is placed where the other members' newest data ends.
        - A jump in any member's timeline (seek, loop) or a change between the two
          modes resynchronises the whole mix.
        - A member that falls more than kMaxLeadSeconds behind the others no longer
          holds the mix back: it contributes silence until it catches up.
    */
    class VirtualMixer
    {
    public:
        static constexpr double kFifoSeconds = 4.0, kMaxLeadSeconds = 0.75;

        void prepare (const std::vector<float>& linearGains, double sampleRate);
        bool isPrepared() const noexcept          { return sampleRate > 0.0; }
        double getSampleRate() const noexcept     { return sampleRate; }
        int getNumMembers() const noexcept        { return (int) members.size(); }
        int getResyncCount() const noexcept       { return resyncs; }

        /** Feeds a chunk of one member (1 or 2 channels) with its timeline segments. */
        void ingest (int member, const float* const* data, int numChannels, int numFrames,
                     const std::vector<TimelineSegment>& segments);

        /** Mixes as much as is aligned and available (at most 1 s). present[i] = false
            excludes a member whose relay is gone. Returns the number of frames. */
        int produce (std::vector<float>& outL, std::vector<float>& outR, const std::vector<bool>& present);

        /** Timeline position of the last produced block, if every contributing member was
            on the host timeline (false while aligned on arrival). */
        bool lastOutputHasTimeline() const noexcept    { return lastHasTimeline; }
        juce::int64 lastOutputTimeline() const noexcept { return lastOutputStart; }

        /** Per-member, gain-applied, aligned mono of the last produced block (for phase
            analysis between members). Empty for members without data in that block. */
        const std::vector<float>& lastMemberMono (int member) const { return memberMono[(size_t) member]; }

    private:
        struct Member
        {
            std::vector<float> l, r;
            int capacity = 0, start = 0, fill = 0;
            juce::int64 headT = 0;              // timeline position of the oldest buffered frame
            int mode = -1;                      // -1 unknown (since resync), 0 arrival-aligned, 1 timeline
            juce::int64 pseudoCounter = 0, pseudoOffset = 0;
            bool pseudoAnchored = false;
            float gain = 1.0f;

            juce::int64 endT() const noexcept   { return headT + fill; }
            void dropFront (int n) noexcept;
            void append (const float* left, const float* right, int n);
        };

        void resync();

        std::vector<Member> members;
        double sampleRate = 0.0;
        juce::int64 position = 0;               // next output timeline position
        bool positionValid = false;
        bool lastHasTimeline = false;
        juce::int64 lastOutputStart = 0;
        std::vector<std::vector<float>> memberMono;
        int resyncs = 0;
    };
}
