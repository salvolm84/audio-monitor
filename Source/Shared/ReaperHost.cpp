#include "ReaperHost.h"

#if (defined (JucePlugin_Build_VST3) && JucePlugin_Build_VST3)
 JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wzero-as-null-pointer-constant", "-Wunused-parameter", "-Wnon-virtual-dtor",
                                      "-Wextra-semi", "-Wshadow-field-in-constructor", "-Wshadow")
 JUCE_BEGIN_IGNORE_WARNINGS_MSVC (4100)
 #include <pluginterfaces/base/funknown.h>
 JUCE_END_IGNORE_WARNINGS_MSVC
 JUCE_END_IGNORE_WARNINGS_GCC_LIKE
 #define AM_HAVE_VST3_SDK 1
#else
 #define AM_HAVE_VST3_SDK 0
#endif

namespace am
{
#if AM_HAVE_VST3_SDK
namespace
{
    /*  REAPER's VST3 host extension (see the REAPER SDK, reaper_vst3_interfaces.h).
        Available from IHostApplication in REAPER v5.02+. */
    class IReaperHostApplication : public Steinberg::FUnknown
    {
    public:
        virtual void* PLUGIN_API getReaperApi (Steinberg::CStringA funcname) = 0;
        virtual void* PLUGIN_API getReaperParent (Steinberg::uint32 w) = 0;   // track=1, take=2, project=3, fxdsp=4, trackchan=5
        virtual void* PLUGIN_API reaperExtended (Steinberg::uint32 call, void* p1, void* p2, void* p3) = 0;
        static const Steinberg::FUID iid;
    };

    JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wzero-as-null-pointer-constant", "-Wold-style-cast")
    DECLARE_CLASS_IID (IReaperHostApplication, 0x79655E36, 0x77EE4267, 0xA573FEF7, 0x4912C27C)
    DEF_CLASS_IID (IReaperHostApplication)
    JUCE_END_IGNORE_WARNINGS_GCC_LIKE
}

void ReaperHost::setIHostApplication (Steinberg::FUnknown* host)
{
    if (host == nullptr)
        return;

    void* obj = nullptr;

    if (host->queryInterface (IReaperHostApplication::iid, &obj) != Steinberg::kResultOk || obj == nullptr)
        return;

    hostApp = obj;
    auto* app = static_cast<IReaperHostApplication*> (obj);

    const auto resolve = [app] (auto& fn, const char* name)
    {
        fn = reinterpret_cast<std::remove_reference_t<decltype (fn)>> (app->getReaperApi (name));
    };

    resolve (getPlayPositionEx, "GetPlayPositionEx");
    resolve (getPlayStateEx, "GetPlayStateEx");
    resolve (getMediaTrackInfoValue, "GetMediaTrackInfo_Value");
    resolve (getSetMediaTrackInfoString, "GetSetMediaTrackInfo_String");
    resolve (trackFxGetCount, "TrackFX_GetCount");
    resolve (trackFxGetRecCount, "TrackFX_GetRecCount");
    resolve (trackFxGetFxName, "TrackFX_GetFXName");
    resolve (trackFxGetNumParams, "TrackFX_GetNumParams");
    resolve (trackFxGetParamName, "TrackFX_GetParamName");
    resolve (trackFxGetParamNormalized, "TrackFX_GetParamNormalized");
    resolve (trackFxShow, "TrackFX_Show");
    resolve (setOnlyTrackSelected, "SetOnlyTrackSelected");
    resolve (countTracks, "CountTracks");
    resolve (getTrackByIndex, "GetTrack");
    resolve (getMasterTrack, "GetMasterTrack");
    resolve (mainOnCommand, "Main_OnCommand");
}

void* ReaperHost::parent (juce::uint32 which) const
{
    return hostApp != nullptr ? static_cast<IReaperHostApplication*> (hostApp)->getReaperParent (which) : nullptr;
}
#else
void ReaperHost::setIHostApplication (Steinberg::FUnknown*) {}
void* ReaperHost::parent (juce::uint32) const { return nullptr; }
#endif

//==============================================================================
ReaperHost::PlayState ReaperHost::getAudiblePosition() const
{
    PlayState s;

    if (getPlayPositionEx == nullptr || getPlayStateEx == nullptr)
        return s;

    auto* proj = getProject();
    s.valid = true;
    s.playing = (getPlayStateEx (proj) & 1) != 0;
    s.seconds = getPlayPositionEx (proj);
    return s;
}

juce::String ReaperHost::getTrackGuid (void* track) const
{
    if (track == nullptr || getSetMediaTrackInfoString == nullptr)
        return {};

    char buf[128] = {};
    return getSetMediaTrackInfoString (track, "GUID", buf, false) ? juce::String (buf) : juce::String();
}

juce::String ReaperHost::getTrackName (void* track) const
{
    if (track == nullptr || getSetMediaTrackInfoString == nullptr)
        return {};

    char buf[512] = {};
    return getSetMediaTrackInfoString (track, "P_NAME", buf, false) ? juce::String::fromUTF8 (buf) : juce::String();
}

void* ReaperHost::findTrackByGuid (const juce::String& guid) const
{
    if (guid.isEmpty() || countTracks == nullptr || getTrackByIndex == nullptr)
        return nullptr;

    auto* proj = getProject();

    if (getMasterTrack != nullptr)
        if (auto* master = getMasterTrack (proj); getTrackGuid (master) == guid)
            return master;

    for (int i = 0; i < countTracks (proj); ++i)
        if (auto* tr = getTrackByIndex (proj, i); getTrackGuid (tr) == guid)
            return tr;

    return nullptr;
}
}
