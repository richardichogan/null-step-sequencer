/*
  ==============================================================================
    PluginProcessor.cpp
    Step Sequencer - follows the host's own clock and sends notes
  ==============================================================================
*/

#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    constexpr double stepBeats[] = { 1.0, 0.5, 0.25, 0.125 };

    // One bit for each semitone above the key
    constexpr int bits (std::initializer_list<int> notes) { int b = 0; for (int n : notes) b |= 1 << n; return b; }
    constexpr int scales[] =
    {
        0xfff,                          // Chromatic
        bits ({ 0, 2, 4, 5, 7, 9, 11 }), // Major
        bits ({ 0, 2, 3, 5, 7, 8, 10 }), // Minor
        bits ({ 0, 2, 3, 5, 7, 9, 10 }), // Dorian
        bits ({ 0, 1, 3, 5, 7, 8, 10 }), // Phrygian
        bits ({ 0, 2, 4, 5, 7, 9, 10 }), // Mixolydian
        bits ({ 0, 2, 4, 7, 9 })         // Pentatonic
    };
}

StepSequencerAudioProcessor::StepSequencerAudioProcessor()
    // The silent stereo output is only there because Live expects one
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "Parameters", createLayout())
{
}

juce::AudioProcessorValueTreeState::ParameterLayout StepSequencerAudioProcessor::createLayout()
{
    using juce::ParameterID;
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add (std::make_unique<juce::AudioParameterInt> (ParameterID { "numSteps", 1 }, "Steps", 1, 32, 16));
    layout.add (std::make_unique<juce::AudioParameterChoice> (ParameterID { "rate", 1 }, "Rate", juce::StringArray { "1/4", "1/8", "1/16", "1/32" }, 2));
    layout.add (std::make_unique<juce::AudioParameterFloat> (ParameterID { "swing", 1 }, "Swing", juce::NormalisableRange<float> (0.0f, 100.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v)) + "%"; })));
    layout.add (std::make_unique<juce::AudioParameterChoice> (ParameterID { "key", 1 }, "Key", juce::StringArray { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 0));
    layout.add (std::make_unique<juce::AudioParameterChoice> (ParameterID { "scale", 1 }, "Scale", juce::StringArray { "Chromatic", "Major", "Minor", "Dorian", "Phrygian", "Mixolydian", "Pentatonic" }, 0));
    layout.add (std::make_unique<juce::AudioParameterInt> (ParameterID { "octave", 1 }, "Octave", -3, 3, 0,
        juce::AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int) { return (v > 0 ? "+" : "") + juce::String (v); })));
    return layout;
}

void StepSequencerAudioProcessor::prepareToPlay (double sampleRate, int)
{
    rate = sampleRate > 0.0 ? sampleRate : 44100.0;
    running = false;
    ringing = -1;
}

bool StepSequencerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainInputChannelSet().isDisabled() && ! layouts.getMainOutputChannelSet().isDisabled();
}

void StepSequencerAudioProcessor::silence (juce::MidiBuffer& midi, int sample)
{
    if (ringing >= 0) midi.addEvent (juce::MidiMessage::noteOff (1, ringing), sample);
    ringing = -1;
}

// Which pattern, and which step in it, falls at this point in the song
bool StepSequencerAudioProcessor::locate (juce::int64 stepNumber, int length, Place& place) const
{
    int total = 0;
    for (int i = 0; i < live.count; ++i)
        if (live.patterns[(size_t) i].enabled) total += live.patterns[(size_t) i].repeat;
    if (stepNumber < 0 || total == 0) return false;

    place.step = (int) (stepNumber % length);
    int round = (int) ((stepNumber / length) % total);
    for (int i = 0; i < live.count; ++i)
    {
        const auto& p = live.patterns[(size_t) i];
        if (! p.enabled) continue;
        if (round < p.repeat) { place.pattern = i; return true; }
        round -= p.repeat;
    }
    return false;
}

void StepSequencerAudioProcessor::processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi)
{
    audio.clear();

    if (const juce::SpinLock::ScopedTryLockType hold (handover); hold.isLocked() && changed)
    {
        live = waiting;
        changed = false;
    }

    bool hostPlaying = false;
    double bpm = 120.0;
    juce::Optional<double> hostBeat;
    if (auto* playHead = getPlayHead())
        if (const auto where = playHead->getPosition())
        {
            hostPlaying = where->getIsPlaying();
            if (const auto b = where->getBpm(); b && *b > 1.0) bpm = *b;
            hostBeat = where->getPpqPosition();
        }

    if (! hostPlaying)
    {
        if (running)
        {
            silence (midi, 0);
            midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
        }
        running = false;
        playing = false;
        head = 0.0f;
        return;
    }

    const int samples = audio.getNumSamples();
    const double perSample = bpm / (60.0 * rate);
    const double beat = hostBeat ? *hostBeat : (running ? ownBeat : 0.0);
    double from = expected;

    // Just started, or the song jumped somewhere else
    if (! running || std::abs (beat - expected) > juce::jmax (0.002, perSample * 8.0))
    {
        silence (midi, 0);
        from = beat - 1.0e-6;
    }
    const double to = beat + samples * perSample;
    running = true;
    expected = ownBeat = to;
    if (samples == 0) return;

    const int length = numSteps();
    const double size = stepBeats[juce::jlimit (0, 3, juce::roundToInt (value ("rate")))];
    const double late = value ("swing") * 0.005;   // full swing puts every second step halfway to the next
    const int shift = juce::roundToInt (value ("octave")) * 12;
    const auto sampleAt = [&] (double t) { return juce::jlimit (0, samples - 1, juce::roundToInt ((t - beat) / perSample)); };

    const auto last = (juce::int64) std::floor (to / size);
    for (auto n = (juce::int64) std::floor (from / size) - 1; n <= last; ++n)
    {
        Place place {};
        if (! locate (n, length, place)) continue;
        const double when = ((double) n + (place.step % 2 == 1 ? late : 0.0)) * size;
        if (when < from || when >= to) continue;

        const auto& steps = live.patterns[(size_t) place.pattern].steps;
        const auto& step = steps[(size_t) place.step];
        if (ringing >= 0 && ringUntil <= when) silence (midi, sampleAt (ringUntil));
        if (! step.active) continue;
        if (step.tied && ringing >= 0) continue;
        if (random.nextFloat() >= step.chance) continue;

        // A tied step keeps the note going, so find where the last of them ends
        double lasts = step.gate;
        for (int k = 1; place.step + k < length; ++k)
        {
            const auto& next = steps[(size_t) (place.step + k)];
            if (! next.active || ! next.tied) break;
            lasts = k + ((place.step + k) % 2 == 1 ? late : 0.0) - (place.step % 2 == 1 ? late : 0.0) + next.gate;
        }

        const int at = sampleAt (when);
        silence (midi, at);
        ringing = juce::jlimit (0, 127, step.note + shift);
        ringUntil = when + juce::jmax (0.02, lasts) * size;
        midi.addEvent (juce::MidiMessage::noteOn (1, ringing, (juce::uint8) juce::jlimit (1, 127, step.velocity)), at);
        ++strikes[(size_t) place.step];
        playingPattern = place.pattern;
    }
    if (ringing >= 0 && ringUntil < to) silence (midi, sampleAt (ringUntil));

    if (Place place {}; locate ((juce::int64) std::floor (beat / size), length, place))
    {
        playingPattern = place.pattern;
        head = (float) (place.step + beat / size - std::floor (beat / size));
        playing = true;
    }
    else playing = false;
}

juce::AudioProcessorEditor* StepSequencerAudioProcessor::createEditor() { return new StepSequencerAudioProcessorEditor (*this); }

//==============================================================================
void StepSequencerAudioProcessor::getStateInformation (juce::MemoryBlock& data)
{
    const auto now = getSong();
    juce::ValueTree tracks ("TRACKS");
    tracks.setProperty ("viewed", now.viewed, nullptr);
    for (int t = 0; t < now.count; ++t)
    {
        const auto& p = now.patterns[(size_t) t];
        juce::ValueTree track ("TRACK"), steps ("STEPS");
        track.setProperty ("repeat", p.repeat, nullptr);
        track.setProperty ("enabled", p.enabled, nullptr);
        for (int i = 0; i < 32; ++i)
        {
            const auto& s = p.steps[(size_t) i];
            steps.appendChild ({ "STEP", { { "i", i }, { "n", s.note }, { "v", s.velocity }, { "g", s.gate }, { "p", s.chance }, { "a", s.active }, { "t", s.tied } } }, nullptr);
        }
        track.appendChild (steps, nullptr);
        tracks.appendChild (track, nullptr);
    }

    auto state = apvts.copyState();
    state.removeChild (state.getChildWithName ("TRACKS"), nullptr);
    state.appendChild (tracks, nullptr);
    if (const auto xml = state.createXml()) copyXmlToBinary (*xml, data);
}

void StepSequencerAudioProcessor::setStateInformation (const void* data, int size)
{
    const auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;

    auto state = juce::ValueTree::fromXml (*xml);
    const auto tracks = state.getChildWithName ("TRACKS");
    if (tracks.isValid())
    {
        Song loaded;
        loaded.count = juce::jlimit (1, Song::maxPatterns, tracks.getNumChildren());
        loaded.viewed = juce::jlimit (0, loaded.count - 1, (int) tracks.getProperty ("viewed", 0));
        for (int t = 0; t < juce::jmin (loaded.count, tracks.getNumChildren()); ++t)
        {
            const auto track = tracks.getChild (t);
            auto& p = loaded.patterns[(size_t) t];
            p.repeat = juce::jlimit (1, 16, (int) track.getProperty ("repeat", 1));
            p.enabled = track.getProperty ("enabled", true);
            for (const auto node : track.getChildWithName ("STEPS"))
                if (const int i = node.getProperty ("i", -1); i >= 0 && i < 32)
                    p.steps[(size_t) i] = { (bool) node.getProperty ("a", false), (bool) node.getProperty ("t", false),
                                            juce::jlimit (0, 127, (int) node.getProperty ("n", 60)), juce::jlimit (1, 127, (int) node.getProperty ("v", 100)),
                                            juce::jlimit (0.05f, 1.0f, (float) node.getProperty ("g", 0.5f)), juce::jlimit (0.0f, 1.0f, (float) node.getProperty ("p", 1.0f)) };
        }
        edit ([&] (Song& s) { s = loaded; });
        state.removeChild (tracks, nullptr);
    }
    apvts.replaceState (state);
}

//==============================================================================
bool StepSequencerAudioProcessor::isInScale (int note, int key, int scale)
{
    return (scales[juce::jlimit (0, 6, scale)] >> ((note - key + 132) % 12)) & 1;
}

int StepSequencerAudioProcessor::nearestInScale (int note) const
{
    const int key = juce::roundToInt (value ("key")), scale = juce::roundToInt (value ("scale"));
    for (int away = 0; away < 12; ++away)
        for (int n : { note + away, note - away })
            if (n >= 0 && n < 128 && isInScale (n, key, scale)) return n;
    return note;
}

void StepSequencerAudioProcessor::randomise (float amount)
{
    edit ([&] (Song& s)
    {
        auto& r = juce::Random::getSystemRandom();
        for (auto& step : s.view().steps)
            if (r.nextFloat() < amount)
                step = { r.nextFloat() > 0.3f, false, nearestInScale (48 + r.nextInt (25)), 60 + r.nextInt (60), 0.2f + 0.75f * r.nextFloat(), 0.7f + 0.3f * r.nextFloat() };
    });
}

void StepSequencerAudioProcessor::mutate (float amount)
{
    edit ([&] (Song& s)
    {
        auto& r = juce::Random::getSystemRandom();
        const auto nudge = [&r] (float by) { return (r.nextFloat() * 2.0f - 1.0f) * by; };
        for (auto& step : s.view().steps)
        {
            if (! step.active)
            {
                // Now and then a silent step wakes up
                if (r.nextFloat() < amount * 0.1f) { step.active = true; step.velocity = 80; }
                continue;
            }
            if (r.nextFloat() >= amount) continue;
            switch (r.nextInt (4))
            {
                case 0:
                {
                    const int way = r.nextBool() ? 1 : -1;
                    int n = step.note + way;
                    while (n > 0 && n < 127 && nearestInScale (n) != n) n += way;
                    step.note = juce::jlimit (0, 127, n);
                    break;
                }
                case 1: step.velocity = juce::jlimit (1, 127, step.velocity + juce::roundToInt (nudge (18.0f))); break;
                case 2: step.gate = juce::jlimit (0.1f, 1.0f, step.gate + nudge (0.15f)); break;
                default: step.chance = juce::jlimit (0.1f, 1.0f, step.chance + nudge (0.15f)); break;
            }
        }
    });
}

void StepSequencerAudioProcessor::clear()   { edit ([] (Song& s) { s.view().steps = {}; }); }
void StepSequencerAudioProcessor::invert()  { edit ([] (Song& s) { for (auto& step : s.view().steps) { step.active = ! step.active; step.tied = false; } }); }
void StepSequencerAudioProcessor::reverse() { edit ([n = numSteps()] (Song& s) { auto& steps = s.view().steps; std::reverse (steps.begin(), steps.begin() + n); }); }

void StepSequencerAudioProcessor::euclid (int hits, int length)
{
    // Spreads the hits as evenly as they will go, starting on step 1 and repeating to fill the pattern
    edit ([&] (Song& s)
    {
        for (int i = 0; i < 32; ++i)
        {
            auto& step = s.view().steps[(size_t) i];
            step.active = (i % length) * hits % length < hits;
            step.tied = false;
        }
    });
}

void StepSequencerAudioProcessor::addPattern (bool copyViewed)
{
    edit ([&] (Song& s)
    {
        if (s.count == Song::maxPatterns) return;
        s.patterns[(size_t) s.count] = copyViewed ? s.view() : Pattern();
        s.viewed = s.count++;
    });
}

void StepSequencerAudioProcessor::removePattern()
{
    edit ([] (Song& s)
    {
        if (s.count == 1) return;
        for (int i = s.viewed; i < s.count - 1; ++i) s.patterns[(size_t) i] = s.patterns[(size_t) i + 1];
        s.viewed = juce::jmin (s.viewed, --s.count - 1);
    });
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new StepSequencerAudioProcessor(); }
