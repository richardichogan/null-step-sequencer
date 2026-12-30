/*
  ==============================================================================
    PluginEditor.h
    Step Sequencer - the window
  ==============================================================================
*/

#pragma once
#include "PluginProcessor.h"
#include "look/BlackGlass.h"

class Ring;
class PatternList;

class StepSequencerAudioProcessorEditor : public glass::Editor
{
public:
    explicit StepSequencerAudioProcessorEditor (StepSequencerAudioProcessor&);
    ~StepSequencerAudioProcessorEditor() override;

    // The steps being edited. None chosen means all of them.
    juce::uint32 chosen = 0;
    bool isChosen (int step) const { return chosen == 0 || ((chosen >> step) & 1u) != 0; }

private:
    void refresh() override;
    void layoutExtras (float unit) override;
    void paintOverChildren (juce::Graphics&) override;
    void change (std::function<void (Step&)>);
    void showSteps();

    StepSequencerAudioProcessor& processor;
    std::unique_ptr<PatternList> patterns;
    glass::Dial note { "Note" }, velocity { "Velocity" }, length { "Length" }, chance { "Chance" };
    glass::Word tie { "Tie to the step before", true }, all { "All steps" };
    glass::Word add { "Add" }, copy { "Copy" }, removeOne { "Remove" };
    juce::String heading;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StepSequencerAudioProcessorEditor)
};
