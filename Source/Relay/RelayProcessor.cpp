#include "RelayProcessor.h"
#include "RelayEditor.h"
#include "Shared/Theme.h"

RelayProcessor::RelayProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      instanceId (juce::Uuid().toDashedString())
{
    syncBus();
    startTimerHz (4);
}

RelayProcessor::~RelayProcessor()
{
    stopTimer();
    writer.disconnect();
}

//==============================================================================
bool RelayProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& in  = layouts.getMainInputChannelSet();
    const auto& out = layouts.getMainOutputChannelSet();

    if (in != out)
        return false;

    return in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo();
}

void RelayProcessor::prepareToPlay (double sampleRate, int)
{
    const int channels = juce::jmax (1, getTotalNumInputChannels());
    publishedChannels = juce::jmin (channels, am::bus::kMaxChannels);
    writer.setFormat (sampleRate, channels);
}

void RelayProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numIn = getTotalNumInputChannels();
    const int numSamples = buffer.getNumSamples();

    for (int ch = numIn; ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, numSamples);

    if (numIn <= 0 || numSamples <= 0)
        return;

    // where this block sits on the project timeline (lets the monitor align / mix relays)
    juce::int64 timeline = 0;
    juce::uint32 flags = 0;

    if (auto* playHead = getPlayHead())
    {
        if (const auto position = playHead->getPosition())
        {
            if (const auto samples = position->getTimeInSamples())
            {
                timeline = *samples;
                flags |= am::bus::blockHasTimeline;
            }

            if (position->getIsPlaying())
                flags |= am::bus::blockPlaying;
        }
    }

    // audio passes through untouched; just publish a copy
    writer.write (buffer.getArrayOfReadPointers(), numIn, numSamples, timeline, flags);

    float blockPeak = 0.0f;

    for (int ch = 0; ch < juce::jmin (numIn, am::bus::kMaxChannels); ++ch)
        blockPeak = juce::jmax (blockPeak, buffer.getMagnitude (ch, 0, numSamples));

    auto prev = peak.load (std::memory_order_relaxed);

    while (blockPeak > prev && ! peak.compare_exchange_weak (prev, blockPeak, std::memory_order_relaxed)) {}
}

//==============================================================================
am::SlotMeta RelayProcessor::buildMeta() const
{
    return { getEffectiveLabel(), getInstanceId(), getEffectiveColour().getARGB() };
}

void RelayProcessor::syncBus()
{
    if (! writer.isConnected())
    {
        if (writer.connect (buildMeta()))
            metaDirty = false;

        return;
    }

    writer.heartbeat();

    if (metaDirty.exchange (false))
        writer.setMeta (buildMeta());
}

void RelayProcessor::timerCallback()
{
    syncBus();
}

//==============================================================================
juce::String RelayProcessor::getCustomLabel() const
{
    const juce::ScopedLock sl (metaLock);
    return customLabel;
}

void RelayProcessor::setCustomLabel (const juce::String& newLabel)
{
    {
        const juce::ScopedLock sl (metaLock);

        if (customLabel == newLabel)
            return;

        customLabel = newLabel;
    }

    metaDirty = true;
    syncBus();
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

juce::String RelayProcessor::getTrackName() const
{
    const juce::ScopedLock sl (metaLock);
    return trackName;
}

juce::String RelayProcessor::getEffectiveLabel() const
{
    const juce::ScopedLock sl (metaLock);

    if (customLabel.trim().isNotEmpty())
        return customLabel.trim();

    if (trackName.isNotEmpty())
        return trackName;

    return "Relay";
}

juce::Colour RelayProcessor::getEffectiveColour() const
{
    const juce::ScopedLock sl (metaLock);

    if (trackColour != 0 && juce::Colour (trackColour).getAlpha() != 0)
        return juce::Colour (trackColour).withAlpha (1.0f);

    return am::theme::paletteColour (instanceId.hashCode());
}

juce::String RelayProcessor::getInstanceId() const
{
    const juce::ScopedLock sl (metaLock);
    return instanceId;
}

void RelayProcessor::updateTrackProperties (const TrackProperties& props)
{
    {
        const juce::ScopedLock sl (metaLock);
        trackName = props.name.value_or (juce::String()).trim();
        trackColour = props.colourARGB.value_or (0u);
    }

    metaDirty = true;
    syncBus();   // called on the message thread
}

//==============================================================================
void RelayProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::ValueTree state ("AMRelay");

    {
        const juce::ScopedLock sl (metaLock);
        state.setProperty ("version", 1, nullptr);
        state.setProperty ("instanceId", instanceId, nullptr);
        state.setProperty ("label", customLabel, nullptr);
    }

    juce::MemoryOutputStream out (dest, false);
    state.writeToStream (out);
}

void RelayProcessor::setStateInformation (const void* data, int size)
{
    const auto state = juce::ValueTree::readFromData (data, (size_t) size);

    if (! state.hasType ("AMRelay"))
        return;

    const auto savedId = state.getProperty ("instanceId").toString();

    {
        const juce::ScopedLock sl (metaLock);
        customLabel = state.getProperty ("label").toString();

        // A duplicated track/FX carries the same id: keep our fresh one in that case.
        if (savedId.isNotEmpty() && ! writer.isInstanceIdUsedElsewhere (savedId))
            instanceId = savedId;
    }

    metaDirty = true;
}

//==============================================================================
juce::AudioProcessorEditor* RelayProcessor::createEditor()
{
    return new RelayEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new RelayProcessor();
}
