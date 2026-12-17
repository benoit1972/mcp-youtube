#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
using Range = juce::NormalisableRange<float>;
juce::String lfoId (int i, const char* what) { return "lfo" + juce::String (i + 1) + what; }
}

juce::AudioProcessorValueTreeState::ParameterLayout PoomseFractureProcessor::createLayout()
{
    using F = juce::AudioParameterFloat;
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    auto id = [] (const juce::String& n) { return juce::ParameterID { n, 1 }; };
    auto attr = [] (auto fn) { return juce::AudioParameterFloatAttributes().withStringFromValueFunction (fn); };
    auto pct = [] (float x, int) { return juce::String (juce::roundToInt (x * 100.f)) + " %"; };
    auto names = [] (const char* const* a, int n, const char* first = nullptr) { juce::StringArray s; if (first) s.add (first); for (int i = 0; i < n; ++i) s.add (a[i]); return s; };

    l.add (std::make_unique<F> (id ("glitch"), "Glitch", Range (0.f, 1.f, 0.001f), 0.5f, attr (pct)));
    l.add (std::make_unique<juce::AudioParameterChoice> (id ("mode"), "Mode", names (fr::kModeNames, fr::numModes, "All"), 0));
    l.add (std::make_unique<juce::AudioParameterChoice> (id ("grid"), "Rate", names (fr::kGridNames, 4), 1));
    l.add (std::make_unique<F> (id ("length"), "Length", Range (0.f, 1.f, 0.001f), 0.4f, attr (pct)));
    l.add (std::make_unique<F> (id ("chaos"), "Chaos", Range (0.f, 1.f, 0.001f), 0.3f, attr (pct)));
    l.add (std::make_unique<juce::AudioParameterInt> (id ("seed"), "Version (0 = new each time)", 0, 9999, 1));
    l.add (std::make_unique<juce::AudioParameterChoice> (id ("corrupt"), "Corruption", names (fr::kCorruptNames, fr::numCorrupt), 0));
    l.add (std::make_unique<F> (id ("corruptAmt"), "Corrupt", Range (0.f, 1.f, 0.001f), 0.f, attr (pct)));
    l.add (std::make_unique<juce::AudioParameterBool> (id ("freeze"), "Freeze", false));
    l.add (std::make_unique<F> (id ("mix"), "Mix", Range (0.f, 1.f, 0.001f), 1.f, attr (pct)));
    l.add (std::make_unique<F> (id ("tone"), "Tone", Range (0.f, 1.f, 0.001f), 1.f, attr (pct)));
    l.add (std::make_unique<F> (id ("level"), "Level", Range (-48.f, 6.f, 0.1f), 0.f, attr ([] (float x, int) { return juce::String (x, 1) + " dB"; })));
    for (int i = 0; i < 4; ++i)
    {
        const juce::String n = "LFO " + juce::String (i + 1);
        l.add (std::make_unique<juce::AudioParameterChoice> (id (lfoId (i, "target")), n + " target", names (fr::kTargetNames, fr::numTargets), 0));
        l.add (std::make_unique<juce::AudioParameterChoice> (id (lfoId (i, "rate")), n + " rate", names (fr::kLfoRateNames, 8), 3));
        l.add (std::make_unique<juce::AudioParameterChoice> (id (lfoId (i, "shape")), n + " shape", names (fr::kShapeNames, fr::numShapes), 0));
        l.add (std::make_unique<F> (id (lfoId (i, "depth")), n + " depth", Range (0.f, 1.f, 0.001f), 0.f, attr (pct)));
    }
    return l;
}

PoomseFractureProcessor::PoomseFractureProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true).withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
}

fr::Params PoomseFractureProcessor::readParams() const
{
    auto v = [this] (const juce::String& id) { return apvts.getRawParameterValue (id)->load(); };
    fr::Params p;
    p.glitch = v ("glitch"); p.mode = (int) v ("mode"); p.grid = (int) v ("grid"); p.length = v ("length"); p.chaos = v ("chaos");
    p.seed = std::max (1, (int) v ("seed")); p.corrupt = (int) v ("corrupt"); p.corruptAmt = v ("corruptAmt");
    p.freeze = v ("freeze") > 0.5f; p.mix = v ("mix"); p.tone = v ("tone");
    for (int i = 0; i < 4; ++i)
        p.lfo[(size_t) i] = { (int) v (lfoId (i, "rate")), (int) v (lfoId (i, "shape")), v (lfoId (i, "depth")), (int) v (lfoId (i, "target")) };
    return p;
}

void PoomseFractureProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    engine.prepare (sampleRate);
    inL.assign ((size_t) std::max (samplesPerBlock, 8192), 0.f); inR = inL;
    internalBeat = 0.0;
    levelS.reset (sampleRate, 0.05);
}

void PoomseFractureProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    if (buffer.getNumChannels() < 2) return;
    if ((int) inL.size() < n) { inL.assign ((size_t) n, 0.f); inR = inL; }
    std::copy (buffer.getReadPointer (0), buffer.getReadPointer (0) + n, inL.begin());
    std::copy (buffer.getReadPointer (1), buffer.getReadPointer (1) + n, inR.begin());
    if (clearRequest.exchange (false)) engine.reset();

    double bpm = 120.0, hostBeat = -1.0;
    if (auto* head = getPlayHead())
        if (auto pos = head->getPosition())
        {
            if (auto b = pos->getBpm()) bpm = *b;
            if (auto ppq = pos->getPpqPosition()) if (pos->getIsPlaying()) hostBeat = *ppq;
        }
    const double spb = currentSampleRate * 60.0 / std::max (20.0, bpm);
    const double beatStart = hostBeat >= 0.0 ? hostBeat : internalBeat;
    internalBeat = beatStart + (double) n / spb;

    engine.process (n, readParams(), beatStart, bpm, inL.data(), inR.data(), buffer.getWritePointer (0), buffer.getWritePointer (1));

    levelS.setTargetValue (juce::Decibels::decibelsToGain (apvts.getRawParameterValue ("level")->load()));
    float* L = buffer.getWritePointer (0);
    float* R = buffer.getWritePointer (1);
    for (int i = 0; i < n; ++i) { const float g = levelS.getNextValue(); L[i] = std::clamp (L[i] * g, -2.f, 2.f); R[i] = std::clamp (R[i] * g, -2.f, 2.f); }
}

void PoomseFractureProcessor::reroll()
{
    if (auto* p = apvts.getParameter ("seed"))
    { p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 ((float) (1 + juce::Random::getSystemRandom().nextInt (9999)))); p->endChangeGesture(); }
}

void PoomseFractureProcessor::freeVersion()
{
    // 0 would mean "a new one each time": here a version is always a number, so this picks another one the moment you ask
    reroll();
}

void PoomseFractureProcessor::randomise()
{
    juce::Random rng;
    auto set = [this] (const juce::String& id, float v) { if (auto* q = apvts.getParameter (id)) { q->beginChangeGesture(); q->setValueNotifyingHost (q->convertTo0to1 (v)); q->endChangeGesture(); } };
    auto between = [&] (float a, float b) { return a + (b - a) * rng.nextFloat(); };
    set ("glitch", between (0.35f, 0.9f)); set ("mode", 0.f); set ("grid", (float) rng.nextInt (4)); set ("length", between (0.1f, 0.9f)); set ("chaos", between (0.1f, 0.9f));
    set ("corrupt", (float) rng.nextInt (fr::numCorrupt)); set ("corruptAmt", rng.nextFloat() < 0.4f ? 0.f : between (0.15f, 0.7f));
    for (int i = 0; i < 4; ++i)
    {
        const bool on = i < 2 || rng.nextFloat() < 0.5f;
        set (lfoId (i, "target"), on ? (float) (1 + rng.nextInt (fr::numTargets - 1)) : 0.f); set (lfoId (i, "rate"), (float) (1 + rng.nextInt (6)));
        set (lfoId (i, "shape"), (float) rng.nextInt (fr::numShapes)); set (lfoId (i, "depth"), on ? between (0.25f, 0.8f) : 0.f);
    }
    reroll();
}

void PoomseFractureProcessor::resetToDefaults()
{
    for (auto* q : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (q))
        { rp->beginChangeGesture(); rp->setValueNotifyingHost (rp->getDefaultValue()); rp->endChangeGesture(); }
    clearRequest.store (true);
}

juce::AudioProcessorEditor* PoomseFractureProcessor::createEditor() { return new PoomseFractureEditor (*this); }

void PoomseFractureProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, dest);
}

void PoomseFractureProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType())) apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new PoomseFractureProcessor(); }
