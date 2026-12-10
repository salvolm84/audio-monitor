#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace am
{
    /** Access to the REAPER extension API from inside a VST3 plug-in.

        REAPER exposes IReaperHostApplication through the VST3 host context; JUCE hands
        that context to VST3ClientExtensions::setIHostApplication(). Every function
        pointer stays null in other hosts (and in AU/standalone builds), so callers must
        check isAvailable() or the individual pointers.

        REAPER API calls are made from the message thread only.
    */
    class ReaperHost final : public juce::VST3ClientExtensions
    {
    public:
        // VST3ClientExtensions
        void setIHostApplication (Steinberg::FUnknown*) override;

        bool isAvailable() const noexcept      { return getPlayPositionEx != nullptr; }

        void* getTrack() const noexcept        { return parent (1); }   // MediaTrack* (master for master FX)
        void* getTake() const noexcept         { return parent (2); }   // MediaItem_Take* for take FX
        void* getProject() const noexcept      { return parent (3); }   // ReaProject*

        /** Audible (latency-compensated) play position of this plug-in's project. */
        struct PlayState { bool valid = false, playing = false; double seconds = 0.0; };
        PlayState getAudiblePosition() const;

        //==============================================================================
        double (*getPlayPositionEx) (void* proj) = nullptr;
        int    (*getPlayStateEx) (void* proj) = nullptr;
        double (*getMediaTrackInfoValue) (void* track, const char* parm) = nullptr;
        bool   (*getSetMediaTrackInfoString) (void* track, const char* parm, char* buf, bool set) = nullptr;
        int    (*trackFxGetCount) (void* track) = nullptr;
        int    (*trackFxGetRecCount) (void* track) = nullptr;
        bool   (*trackFxGetFxName) (void* track, int fx, char* buf, int size) = nullptr;
        int    (*trackFxGetNumParams) (void* track, int fx) = nullptr;
        bool   (*trackFxGetParamName) (void* track, int fx, int param, char* buf, int size) = nullptr;
        double (*trackFxGetParamNormalized) (void* track, int fx, int param) = nullptr;
        void   (*trackFxShow) (void* track, int index, int showFlag) = nullptr;
        void   (*setOnlyTrackSelected) (void* track) = nullptr;
        int    (*countTracks) (void* proj) = nullptr;
        void*  (*getTrackByIndex) (void* proj, int index) = nullptr;
        void*  (*getMasterTrack) (void* proj) = nullptr;
        void   (*mainOnCommand) (int command, int flag) = nullptr;

        //==============================================================================
        /** Finds a track of this project by GUID string ("{...}"), including the master. */
        void* findTrackByGuid (const juce::String& guid) const;
        juce::String getTrackGuid (void* track) const;
        juce::String getTrackName (void* track) const;

    private:
        void* parent (juce::uint32 which) const;

        void* hostApp = nullptr;   // IReaperHostApplication*
    };
}
