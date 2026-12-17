#include "PluginEditor.h"

namespace { constexpr int kWidth = 780, kHeight = 640, kPad = 28; }

void StripView::paint (juce::Graphics& g)
{
    const auto all = getLocalBounds().toFloat();
    g.setColour (look::paper2);
    g.fillRoundedRectangle (all, 6.f);
    const auto m = all.reduced (12.f, 10.f);
    constexpr int cells = 48;
    const float cw = m.getWidth() / (float) cells;
    for (int i = 0; i < cells; ++i)
    {
        const int mode = proc.shownMode (cells - 1 - i);
        const auto r = juce::Rectangle<float> (m.getX() + (float) i * cw + 1.f, m.getY() + 14.f, cw - 2.f, m.getHeight() - 14.f);
        if (mode < 0) { g.setColour (look::rule); g.drawRoundedRectangle (r.reduced (0.5f), 2.f, 1.f); continue; }
        g.setColour (juce::Colour::fromHSV ((float) mode / (float) fr::numModes, 0.55f, 0.82f, 1.f));
        g.fillRoundedRectangle (r, 2.f);
    }
    const int cur = proc.shownMode (0);
    g.setFont (look::caps (9.5f, true, 0.14f));
    g.setColour (cur >= 0 ? look::accent : look::dim);
    g.drawText (cur >= 0 ? juce::String (fr::kModeNames[cur]).toUpperCase() : juce::String ("THE LAST STEPS OF THE GRID  -  A COLOUR IS A BROKEN STEP"), all.reduced (12.f, 6.f), juce::Justification::topLeft, false);
}

void PoomseFractureEditor::makeKnob (juce::OwnedArray<Knob>& into, const juce::String& id, const juce::String& text, const juce::String& help, bool small)
{
    auto* k = into.add (new Knob());
    k->slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, small ? 60 : 78, small ? 16 : 18);
    k->slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    k->name.setText (text.toUpperCase(), juce::dontSendNotification);
    k->name.setJustificationType (juce::Justification::centred);
    k->name.setFont (look::caps (small ? 9.f : 10.5f));
    k->name.setColour (juce::Label::textColourId, look::dim);
    k->name.setInterceptsMouseClicks (false, false);
    k->attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, id, k->slider);
    helps.add (help);
    addAndMakeVisible (k->slider); addAndMakeVisible (k->name);
}

PoomseFractureEditor::Combo* PoomseFractureEditor::makeCombo (const juce::String& id, const juce::StringArray& items)
{
    auto* c = combos.add (new Combo());
    c->box.addItemList (items, 1);
    c->attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, id, c->box);
    addAndMakeVisible (c->box);
    return c;
}

PoomseFractureEditor::PoomseFractureEditor (PoomseFractureProcessor& p) : AudioProcessorEditor (&p), proc (p), strip (p)
{
    setLookAndFeel (&laf);
    addAndMakeVisible (strip);

    juce::StringArray modes { "All the modes" }, grid, corrupt, targets, rates, shapes;
    for (int i = 0; i < fr::numModes; ++i) modes.add (fr::kModeNames[i]);
    for (int i = 0; i < 4; ++i) grid.add (juce::String ("Steps of ") + fr::kGridNames[i]);
    for (int i = 0; i < fr::numCorrupt; ++i) corrupt.add (fr::kCorruptNames[i]);
    for (int i = 0; i < fr::numTargets; ++i) targets.add (i == 0 ? juce::String ("No target") : juce::String ("Moves ") + fr::kTargetNames[i]);
    for (int i = 0; i < 8; ++i) rates.add (juce::String ("Every ") + fr::kLfoRateNames[i]);
    for (int i = 0; i < fr::numShapes; ++i) shapes.add (fr::kShapeNames[i]);

    makeCombo ("mode", modes); makeCombo ("grid", grid); makeCombo ("corrupt", corrupt);          // combos 0, 1, 2
    makeKnob (knobs, "glitch", "Glitch", "How often a step of the grid is broken.");
    makeKnob (knobs, "length", "Length", "How long a glitch lasts: from one step to four.");
    makeKnob (knobs, "chaos", "Chaos", "Left: the modes come one after the other, in order. Right: any mode, any length, any time.");
    makeKnob (knobs, "corruptAmt", "Corrupt", "How damaged the sound is, whatever the glitches do: bits crushed, a disc that skips, packets that are lost...");
    makeKnob (knobs, "mix", "Mix", "Dry sound on the left, everything that goes through the effect on the right.");
    makeKnob (knobs, "tone", "Tone", "A low-pass filter at the end: open on the right.");
    makeKnob (knobs, "level", "Level", "Output level.");
    for (int i = 0; i < 4; ++i)
    {
        makeCombo (juce::String ("lfo") + juce::String (i + 1) + "target", targets);
        makeCombo (juce::String ("lfo") + juce::String (i + 1) + "rate", rates);
        makeCombo (juce::String ("lfo") + juce::String (i + 1) + "shape", shapes);
        makeKnob (lfoKnobs, juce::String ("lfo") + juce::String (i + 1) + "depth", "Depth", "How far this LFO moves what it is aimed at. Choose a target first.", true);
    }
    freezeButton.setComponentID ("toggle"); freezeButton.setClickingTogglesState (true);
    freezeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "freeze", freezeButton);
    randomButton.setComponentID ("ink"); rerollButton.setComponentID ("pill"); resetButton.setComponentID ("pill");
    randomButton.onClick = [this] { proc.randomise(); };
    rerollButton.onClick = [this] { proc.reroll(); };
    resetButton.onClick = [this]
    {
        if (! resetArmed)
        {
            resetArmed = true; resetButton.setButtonText ("Sure?");
            juce::Timer::callAfterDelay (3000, [safe = juce::Component::SafePointer<PoomseFractureEditor> (this)] { if (safe != nullptr) safe->disarmReset(); });
        }
        else { proc.resetToDefaults(); disarmReset(); }
    };
    for (auto* c : { (juce::Component*) &freezeButton, (juce::Component*) &randomButton, (juce::Component*) &rerollButton, (juce::Component*) &resetButton }) addAndMakeVisible (c);
    setSize (kWidth, kHeight);
    startTimerHz (10);
}

PoomseFractureEditor::~PoomseFractureEditor() { stopTimer(); setLookAndFeel (nullptr); }

void PoomseFractureEditor::timerCallback()
{
    int h = -1;
    for (int i = 0; i < knobs.size(); ++i) if (knobs[i]->slider.isMouseOverOrDragging()) h = i;
    for (int i = 0; i < lfoKnobs.size(); ++i) if (lfoKnobs[i]->slider.isMouseOverOrDragging()) h = knobs.size() + i;
    if (h != hovered) { hovered = h; repaint(); }
    if (proc.getSeed() != shownSeed) { shownSeed = proc.getSeed(); repaint(); }
}

void PoomseFractureEditor::disarmReset() { resetArmed = false; resetButton.setButtonText ("Reset"); }

void PoomseFractureEditor::paint (juce::Graphics& g)
{
    g.fillAll (look::paper);
    const auto word = look::caps (21.f, true, 0.28f);
    g.setFont (word);
    const int w1 = (int) std::ceil (word.getStringWidthFloat ("POOMSE"));
    g.setColour (look::ink);
    g.drawText ("POOMSE", kPad, 16, w1 + 4, 30, juce::Justification::centredLeft, false);
    g.setColour (look::accent);
    g.drawText ("FRACTURE", kPad + w1 - 4, 16, 220, 30, juce::Justification::centredLeft, false);
    g.setFont (look::caps (9.5f, true, 0.14f));
    g.setColour (look::dim);
    g.drawText ("VERSION " + juce::String (shownSeed), rerollButton.getX() - 60, 50, rerollButton.getWidth() + 120, 12, juce::Justification::centred, false);
    g.drawText ("GLITCH  -  ON THE GRID OF THE SONG", kPad, 164, 380, 12, juce::Justification::centredLeft, false);
    g.drawText ("DAMAGE", combos[2]->box.getX(), 164, 200, 12, juce::Justification::centredLeft, false);
    g.drawText ("FOUR LFOS  -  EACH ONE MOVES ONE SETTING, IN TIME", kPad, 366, 460, 12, juce::Justification::centredLeft, false);
    g.setColour (look::ink);
    g.setFont (juce::Font (juce::FontOptions (12.5f)));
    g.drawText (hovered >= 0 && hovered < helps.size() ? helps[hovered] : juce::String ("Put it on any track: it breaks the sound on the grid of the song. Freeze holds the last moment as long as you keep it on. Random and Reroll write new glitches."),
                kPad, getHeight() - 34, getWidth() - 2 * kPad, 20, juce::Justification::centredLeft, false);
}

void PoomseFractureEditor::resized()
{
    resetButton.setBounds (getWidth() - kPad - 74, 18, 74, 30);
    rerollButton.setBounds (resetButton.getX() - 8 - 82, 18, 82, 30);
    randomButton.setBounds (rerollButton.getX() - 8 - 82, 18, 82, 30);
    const int contentW = getWidth() - 2 * kPad;
    strip.setBounds (kPad, 76, contentW, 74);
    // glitch and damage: combos on top, the seven knobs in one row
    combos[0]->box.setBounds (kPad, 182, 170, 26);
    combos[1]->box.setBounds (kPad + 178, 182, 130, 26);
    freezeButton.setBounds (kPad + 316, 182, 90, 26);
    combos[2]->box.setBounds (kPad + 420, 182, 170, 26);
    const int kw = contentW / 7;
    for (int i = 0; i < knobs.size(); ++i)
    {
        juce::Rectangle<int> cell (kPad + i * kw, 216, kw, 132);
        knobs[i]->name.setBounds (cell.removeFromTop (16));
        knobs[i]->slider.setBounds (cell);
    }
    // the four LFOs
    const int lw = contentW / 4;
    for (int i = 0; i < 4; ++i)
    {
        juce::Rectangle<int> cell (kPad + i * lw, 384, lw - 10, 230);
        combos[3 + i * 3]->box.setBounds (cell.removeFromTop (26)); cell.removeFromTop (4);
        combos[4 + i * 3]->box.setBounds (cell.removeFromTop (26)); cell.removeFromTop (4);
        combos[5 + i * 3]->box.setBounds (cell.removeFromTop (26)); cell.removeFromTop (6);
        lfoKnobs[i]->name.setBounds (cell.removeFromTop (14));
        lfoKnobs[i]->slider.setBounds (cell.withHeight (86));
    }
}
