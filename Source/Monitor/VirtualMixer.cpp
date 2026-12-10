#include "VirtualMixer.h"

namespace am
{
void VirtualMixer::prepare (const std::vector<float>& linearGains, double newSampleRate)
{
    sampleRate = newSampleRate;
    members.clear();
    members.resize (linearGains.size());
    memberMono.assign (linearGains.size(), {});

    const int capacity = juce::jmax (1, juce::roundToInt (kFifoSeconds * sampleRate));

    for (size_t i = 0; i < members.size(); ++i)
    {
        auto& m = members[i];
        m.capacity = capacity;
        m.l.assign ((size_t) capacity, 0.0f);
        m.r.assign ((size_t) capacity, 0.0f);
        m.gain = linearGains[i];
    }

    resync();
    resyncs = 0;
}

void VirtualMixer::resync()
{
    for (auto& m : members)
    {
        m.start = m.fill = 0;
        m.mode = -1;
        m.pseudoAnchored = false;
    }

    positionValid = false;
    ++resyncs;
}

//==============================================================================
void VirtualMixer::Member::dropFront (int n) noexcept
{
    n = juce::jmin (n, fill);
    start = (start + n) % capacity;
    fill -= n;
    headT += n;
}

void VirtualMixer::Member::append (const float* left, const float* right, int n)
{
    if (n > capacity)
    {
        const int skip = n - capacity;
        left += skip;
        right += skip;
        headT += skip;
        n = capacity;
    }

    if (fill + n > capacity)
        dropFront (fill + n - capacity);

    for (int i = 0; i < n; ++i)
    {
        const auto idx = (size_t) ((start + fill + i) % capacity);
        l[idx] = left[i];
        r[idx] = right[i];
    }

    fill += n;
}

//==============================================================================
void VirtualMixer::ingest (int memberIndex, const float* const* data, int numChannels, int numFrames,
                           const std::vector<TimelineSegment>& segments)
{
    if (! isPrepared() || ! juce::isPositiveAndBelow (memberIndex, (int) members.size()) || numFrames <= 0 || numChannels <= 0)
        return;

    const float* left = data[0];
    const float* right = numChannels > 1 ? data[1] : data[0];

    for (const auto& seg : segments)
    {
        auto& m = members[(size_t) memberIndex];
        const int mode = seg.hasTimeline ? 1 : 0;

        // switching between timeline and arrival alignment invalidates every alignment
        if (m.mode != -1 && m.mode != mode)
            resync();

        juce::int64 t;

        if (mode == 1)
        {
            t = seg.timeline;

            if (m.mode == 1 && t != m.endT())   // seek / loop
                resync();
        }
        else
        {
            if (! m.pseudoAnchored)
            {
                // align on arrival: what arrives now ends where the other members' newest data ends
                bool found = false;
                juce::int64 target = positionValid ? position : 0;

                for (const auto& o : members)
                {
                    if (&o == &m || o.mode == -1)
                        continue;

                    target = found ? juce::jmax (target, o.endT()) : o.endT();
                    found = true;
                }

                const auto segmentStart = found ? target - seg.length : target;
                m.pseudoOffset = segmentStart - m.pseudoCounter;
                m.pseudoAnchored = true;
            }

            t = m.pseudoCounter + m.pseudoOffset;
        }

        if (m.mode == -1)
        {
            m.headT = t;
            m.start = m.fill = 0;
        }

        m.mode = mode;
        m.pseudoCounter += seg.length;
        m.append (left + seg.offset, right + seg.offset, seg.length);
    }
}

//==============================================================================
int VirtualMixer::produce (std::vector<float>& outL, std::vector<float>& outR, const std::vector<bool>& present)
{
    outL.clear();
    outR.clear();

    if (! isPrepared())
        return 0;

    const auto maxLead = (juce::int64) (kMaxLeadSeconds * sampleRate);

    // (Re)start where every present member has data, so the mix never begins with one
    // member alone. Waiting for a silent member is bounded by kMaxLeadSeconds.
    if (! positionValid)
    {
        bool any = false, allReady = true;
        juce::int64 latestHead = 0;
        int maxFill = 0;

        for (size_t i = 0; i < members.size(); ++i)
        {
            const auto& m = members[i];

            if (m.mode != -1 && m.fill > 0)
            {
                latestHead = any ? juce::jmax (latestHead, m.headT) : m.headT;
                maxFill = juce::jmax (maxFill, m.fill);
                any = true;
            }
            else if (i < present.size() && present[i])
            {
                allReady = false;
            }
        }

        if (! any || (! allReady && maxFill < maxLead))
            return 0;

        position = latestHead;
        positionValid = true;
    }

    // discard anything older than the output position
    for (auto& m : members)
        if (m.mode != -1 && m.fill > 0 && m.headT < position)
            m.dropFront ((int) juce::jmin<juce::int64> (m.fill, position - m.headT));

    // the mix can only advance as far as every present member has delivered
    juce::int64 target = std::numeric_limits<juce::int64>::max();
    juce::int64 maxEnd = position;
    bool anyPresent = false;

    for (size_t i = 0; i < members.size(); ++i)
    {
        const auto& m = members[i];

        if (m.mode != -1)
            maxEnd = juce::jmax (maxEnd, m.endT());

        if (i >= present.size() || ! present[i])
            continue;

        anyPresent = true;
        target = juce::jmin (target, m.mode == -1 ? position : m.endT());
    }

    if (! anyPresent)
        target = maxEnd;

    // a lagging member must not stall the mix forever
    if (maxEnd - target > maxLead)
        target = maxEnd - maxLead / 2;

    const auto n = (int) juce::jmin<juce::int64> (target - position, (juce::int64) sampleRate);

    if (n <= 0)
        return 0;

    outL.assign ((size_t) n, 0.0f);
    outR.assign ((size_t) n, 0.0f);

    const auto end = position + n;
    lastHasTimeline = true;
    lastOutputStart = position;

    for (size_t mi = 0; mi < members.size(); ++mi)
    {
        auto& m = members[mi];
        auto& mono = memberMono[mi];
        mono.clear();

        if (m.mode == -1 || m.fill == 0)
            continue;

        lastHasTimeline = lastHasTimeline && m.mode == 1;
        mono.assign ((size_t) n, 0.0f);

        const auto from = juce::jmax (position, m.headT);
        const auto until = juce::jmin (end, m.endT());

        for (auto t = from; t < until; ++t)
        {
            const auto idx = (size_t) ((m.start + (int) (t - m.headT)) % m.capacity);
            const auto o = (size_t) (t - position);
            const float l = m.gain * m.l[idx], r = m.gain * m.r[idx];
            outL[o] += l;
            outR[o] += r;
            mono[o] = 0.5f * (l + r);
        }

        if (end > m.headT)
            m.dropFront ((int) juce::jmin<juce::int64> (m.fill, end - m.headT));
    }

    position = end;
    return n;
}
}
