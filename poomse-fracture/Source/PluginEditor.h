#pragma once
#include "Look.h"
#include "PluginProcessor.h"

// The last steps of the grid: a cell is empty when nothing happened on that step, coloured when the sound was broken (the colour is the mode).
class StripView : public juce::Component, private juce::Timer
{
public:
    explicit StripView (PoomseFractureProcessor& p) : proc (p) { startTimerHz (30); }
    void paint (juce::Graphics&) override;
private:
    void timerCallback() override { repaint(); }
    PoomseFractureProcessor& proc;
};

class PoomseFractureEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit PoomseFractureEditor (PoomseFractureProcessor&);
    ~PoomseFractureEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Knob
    {
        juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::Label name;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };
    struct Combo
    {
        juce::ComboBox box;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachment;
    };
    void makeKnob (juce::OwnedArray<Knob>& into, const juce::String& id, const juce::String& text, const juce::String& help, bool small = false);
    Combo* makeCombo (const juce::String& id, const juce::StringArray& items);
    void disarmReset();
    void timerCallback() override;

    PaperLookAndFeel laf;
    PoomseFractureProcessor& proc;
    StripView strip;
    juce::OwnedArray<Knob> knobs, lfoKnobs;
    juce::OwnedArray<Combo> combos;
    juce::StringArray helps;
    juce::TextButton resetButton { "Reset" }, rerollButton { "Reroll" }, randomButton { "Random" }, freezeButton { "Freeze" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> freezeAttachment;
    juce::String helpText;
    int hovered = -1, shownSeed = -1;
    bool resetArmed = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PoomseFractureEditor)
};
