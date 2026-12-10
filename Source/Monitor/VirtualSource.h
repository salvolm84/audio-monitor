#pragma once

#include <juce_core/juce_core.h>
#include <vector>

namespace am
{
    /** A virtual track: the sum of two or more relays, analysed like any other source. */
    struct VirtualSourceDef
    {
        struct Member
        {
            juce::String instanceId;   // relay instance id
            float gainDb = 0.0f;

            bool operator== (const Member& o) const { return instanceId == o.instanceId && juce::approximatelyEqual (gainDb, o.gainDb); }
        };

        juce::String id;               // "virtual-<uuid>", also its instance id in the monitor
        juce::String name;
        juce::uint32 colourArgb = 0;
        std::vector<Member> members;

        bool sameMembers (const VirtualSourceDef& o) const
        {
            if (members.size() != o.members.size())
                return false;

            for (size_t i = 0; i < members.size(); ++i)
                if (members[i].instanceId != o.members[i].instanceId)
                    return false;

            return true;
        }

        bool sameMix (const VirtualSourceDef& o) const   { return members == o.members; }

        static juce::String makeId()                     { return "virtual-" + juce::Uuid().toDashedString(); }
        static bool isVirtualId (const juce::String& id) { return id.startsWith ("virtual-"); }
    };
}
