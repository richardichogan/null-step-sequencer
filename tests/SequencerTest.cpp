// Plays the sequencer against a pretend host and checks every note it sends
#include "../Source/PluginProcessor.h"
#include <cstdio>

static int failures = 0;
static void check (bool ok, const char* what, double a = 0, double b = 0) { std::printf ("%s  %s (%.6g, %.6g)\n", ok ? "PASS" : "FAIL", what, a, b); failures += ! ok; }

struct Host : juce::AudioPlayHead
{
    double beat = 0, bpm = 120; bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override { PositionInfo i; i.setBpm (bpm); i.setPpqPosition (beat); i.setIsPlaying (playing); return i; }
};
struct Event { double beat; bool on; int note, velocity; };
struct Rig
{
    StepSequencerAudioProcessor p; Host host; std::vector<Event> events; juce::Random r { 4 };
    Rig() { p.setPlayHead (&host); p.setPlayConfigDetails (0, 2, 48000, 1024); p.prepareToPlay (48000, 1024); }
    void set (const char* id, float v) { auto* q = p.apvts.getParameter (id); q->setValueNotifyingHost (q->convertTo0to1 (v)); }
    void block (int n)
    {
        juce::AudioBuffer<float> a (2, n); juce::MidiBuffer m; p.processBlock (a, m);
        const double each = host.bpm / 60 / 48000;
        for (const auto e : m) { const auto x = e.getMessage(); if (x.isNoteOnOrOff()) events.push_back ({ host.beat + e.samplePosition * each, x.isNoteOn(), x.getNoteNumber(), x.getVelocity() }); }
        if (host.playing) host.beat += n * each;
    }
    void play (double beats) { const double end = host.beat + beats; while (host.beat < end - 1e-9) block (juce::jmin (1 + r.nextInt (900), juce::jmax (1, juce::roundToInt ((end - host.beat) * 48000 * 60 / host.bpm)))); }
    std::vector<Event> ons() const { std::vector<Event> v; for (auto& e : events) if (e.on) v.push_back (e); return v; }
};

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    const double close = 1.5 * 2.0 / 48000;   // a sample and a half, in beats at 120
    {
        Rig g; g.p.edit ([] (Song& s) { for (int i = 0; i < 32; ++i) { s.view().steps[(size_t) i].active = true; s.view().steps[(size_t) i].note = 40 + i; } });
        g.play (16); const auto n = g.ons();
        double worst = 0; bool order = true;
        for (size_t i = 0; i < n.size(); ++i) { worst = juce::jmax (worst, std::abs (n[i].beat - (double) i * 0.25)); order &= n[i].note == 40 + (int) i % 16; }
        check (! n.empty() && n[0].beat < close && n[0].note == 40, "step 1 plays the moment you press play", n.empty() ? -1 : n[0].beat);
        check (n.size() == 64 && order, "64 notes in 4 bars, in order, none doubled or missed", (double) n.size());
        check (worst < close, "every note on the grid (worst error in beats)", worst);
        int held = 0; bool one = true; for (auto& e : g.events) { held += e.on ? 1 : -1; one &= held >= 0 && held <= 1; }
        check (one, "never two notes at once, every note let go", held);
    }
    {
        Rig g; g.set ("swing", 66.6667f); g.p.edit ([] (Song& s) { for (auto& x : s.view().steps) x.active = true; });
        g.play (4); const auto n = g.ons(); double worst = 0;
        for (size_t i = 0; i < n.size(); ++i) worst = juce::jmax (worst, std::abs (n[i].beat - ((double) i + (i % 2 ? 1.0 / 3 : 0)) * 0.25));
        check (n.size() == 16 && worst < close, "Swing moves every second step, 67% is a triplet feel", (double) n.size(), worst);
    }
    {
        Rig g; g.host.beat = 41.5; g.p.edit ([] (Song& s) { for (int i = 0; i < 16; ++i) { s.view().steps[(size_t) i].active = true; s.view().steps[(size_t) i].note = 40 + i; } });
        g.play (0.6); auto n = g.ons();
        check (n[0].note == 46 && std::abs (n[0].beat - 41.5) < close, "starting mid-song lands on the right step", n[0].note);
        g.events.clear(); g.host.beat = 8.0; g.play (0.2); n = g.ons();
        check (n.size() == 1 && n[0].note == 40, "jumping back (a loop) restarts in the right place", (double) n.size(), n[0].note);
    }
    {
        Rig g; g.set ("numSteps", 4); g.set ("rate", 0);
        g.p.edit ([] (Song& s) { s.count = 3; for (int k = 0; k < 3; ++k) { s.patterns[(size_t) k].steps[0].active = true; s.patterns[(size_t) k].steps[0].note = 50 + k; } s.patterns[0].repeat = 2; s.patterns[1].enabled = false; });
        g.play (23.9); juce::String order; for (auto& e : g.ons()) order << e.note << " ";
        check (order == "50 50 52 50 50 52 ", "patterns play in turn, with repeats, skipping the one switched off"); std::printf ("      %s\n", order.toRawUTF8());
    }
    {
        Rig g; g.p.edit ([] (Song& s) { for (int i = 0; i < 4; ++i) { s.view().steps[(size_t) i].active = true; s.view().steps[(size_t) i].tied = i > 0; } });
        g.play (3); const auto n = g.events;
        check (n.size() == 2 && std::abs (n[1].beat - 0.875) < close, "tied steps make one long note", (double) n.size(), n.size() > 1 ? n[1].beat : -1);
    }
    {
        Rig g; g.set ("octave", 1); g.p.edit ([] (Song& s) { auto& a = s.view().steps; a[0].active = a[4].active = true; a[4].chance = 0; a[0].velocity = 33; a[0].gate = 1.0f; });
        g.play (15.9); const auto n = g.ons();
        check (n.size() == 4 && n[0].note == 72 && n[0].velocity == 33, "octave, velocity and a chance of nothing all work", (double) n.size(), n[0].note);
        g.events.clear(); g.play (0.15); g.host.playing = false; g.block (64);
        check (g.events.size() == 2 && ! g.events[1].on, "stopping lets go of the note", (double) g.events.size());
        int hits = 0; Rig h; h.p.edit ([] (Song& s) { for (auto& x : s.view().steps) { x.active = true; x.chance = 0.5f; } }); h.play (512); hits = (int) h.ons().size();
        check (std::abs (hits / 2048.0 - 0.5) < 0.04, "a 50% chance plays about half the time", hits / 2048.0);
    }
    {
        Rig g; g.set ("scale", 6); g.set ("key", 2); g.p.randomise (1.0f); g.p.addPattern (true); g.p.mutate (0.5f); g.p.edit ([] (Song& s) { s.patterns[1].repeat = 3; s.patterns[0].enabled = false; });
        bool in = true; const auto a = g.p.getSong(); for (int k = 0; k < 2; ++k) for (auto& s : a.patterns[(size_t) k].steps) in &= StepSequencerAudioProcessor::isInScale (s.note, 2, 6) || ! s.active || s.note == 60;
        check (in, "Randomise and Mutate stay in the scale");
        juce::MemoryBlock m; g.p.getStateInformation (m); Rig h; h.p.setStateInformation (m.getData(), (int) m.getSize()); const auto b = h.p.getSong();
        bool same = a.count == b.count && a.viewed == b.viewed; for (int k = 0; k < 2; ++k) { same &= a.patterns[(size_t) k].repeat == b.patterns[(size_t) k].repeat && a.patterns[(size_t) k].enabled == b.patterns[(size_t) k].enabled; for (size_t i = 0; i < 32; ++i) { auto &x = a.patterns[(size_t) k].steps[i], &y = b.patterns[(size_t) k].steps[i]; same &= x.active == y.active && x.note == y.note && x.velocity == y.velocity && std::abs (x.gate - y.gate) < 1e-4f && std::abs (x.chance - y.chance) < 1e-4f; } }
        check (same && h.p.apvts.getRawParameterValue ("scale")->load() == 6, "saving and reopening a song brings everything back");
        g.p.removePattern(); check (g.p.getSong().count == 1, "removing a pattern");
        g.p.euclid (3, 8); juce::String e; for (int i = 0; i < 16; ++i) e << (g.p.getSong().view().steps[(size_t) i].active ? "x" : "."); check (e == "x..x..x.x..x..x.", "Euclid 3 in 8 is the pattern it should be");
    }
    std::printf ("%d failed\n", failures);
    return failures;
}
