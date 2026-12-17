#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Dsp/Engine.h"

class PoomseFractureProcessor : public juce::AudioProcessor
{
public:
    PoomseFractureProcessor();
    ~PoomseFractureProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo() && l.getMainInputChannelSet() == juce::AudioChannelSet::stereo(); }
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Poomse Fracture"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.5; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    void randomise();
    void reroll();
    void freeVersion();
    void resetToDefaults();
    int getSeed() const { return (int) apvts.getRawParameterValue ("seed")->load(); }
    int shownMode (int back) const { return engine.shownMode (back); }
    int stepsSeen() const { return engine.stepsSeen(); }

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    fr::Params readParams() const;

    fr::Engine engine;
    juce::SmoothedValue<float> levelS;
    double currentSampleRate = 48000.0, internalBeat = 0.0;
    std::vector<float> inL, inR;
    std::atomic<bool> clearRequest { false };
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PoomseFractureProcessor)
};
