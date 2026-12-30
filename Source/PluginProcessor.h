/*
  ==============================================================================
    PluginProcessor.h
    Step Sequencer - follows the host's own clock and sends notes
  ==============================================================================
*/

#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>

struct Step
{
    bool active = false;
    bool tied = false;      // carries on the note before it instead of starting a new one
    int note = 60;
    int velocity = 100;
    float gate = 0.5f;      // how much of the step the note lasts
    float chance = 1.0f;
};

struct Pattern
{
    std::array<Step, 32> steps {};
    int repeat = 1;         // times round before the next pattern
    bool enabled = true;
};

struct Song
{
    static constexpr int maxPatterns = 8;
    std::array<Pattern, maxPatterns> patterns {};
    int count = 1;
    int viewed = 0;         // the one on screen, which need not be the one playing

    Pattern& view() { return patterns[(size_t) viewed]; }
    const Pattern& view() const { return patterns[(size_t) viewed]; }
};

class StepSequencerAudioProcessor : public juce::AudioProcessor
{
public:
    StepSequencerAudioProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Step Sequencer"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;

    //==============================================================================
    // Every change to the notes goes through here. The audio thread works from its
    // own copy and picks up the new one when it can, so it never has to wait.
    template <typename Change>
    void edit (Change&& change)
    {
        {
            const juce::ScopedLock sl (songLock);
            change (song);
            const juce::SpinLock::ScopedLockType hold (handover);
            waiting = song;
            changed = true;
        }
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
    }
    Song getSong() const { const juce::ScopedLock sl (songLock); return song; }

    void randomise (float amount);
    void mutate (float amount);
    void clear();
    void invert();
    void reverse();
    void euclid (int hits, int length);
    void addPattern (bool copyViewed);
    void removePattern();

    int numSteps() const { return juce::jlimit (1, 32, juce::roundToInt (value ("numSteps"))); }
    static bool isInScale (int note, int key, int scale);
    int nearestInScale (int note) const;

    // For the window
    std::atomic<bool> playing { false };
    std::atomic<float> head { 0.0f };           // position within the pattern, in steps
    std::atomic<int> playingPattern { 0 };
    std::array<std::atomic<int>, 32> strikes {};

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    float value (const char* id) const { return apvts.getRawParameterValue (id)->load(); }
    void silence (juce::MidiBuffer&, int sample);

    juce::CriticalSection songLock;
    Song song;

    juce::SpinLock handover;
    Song waiting;
    bool changed = false;

    // Audio thread only
    struct Place { int pattern, step; };
    bool locate (juce::int64 stepNumber, int length, Place&) const;
    Song live;
    double rate = 44100.0, ownBeat = 0.0, expected = 0.0;
    bool running = false;
    int ringing = -1;
    double ringUntil = 0.0;
    juce::Random random;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StepSequencerAudioProcessor)
};
