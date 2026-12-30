/*
  ==============================================================================
    PluginEditor.cpp
    Step Sequencer - the window

    The pattern goes round a ring. Each lit blade is a note: taller is louder, and
    the bright arc at its foot is how long it lasts. Swing leans every second step.
  ==============================================================================
*/

#include "PluginEditor.h"

namespace
{
    constexpr float footRadius = 0.245f, twoPi = juce::MathConstants<float>::twoPi;

    juce::String noteName (int note) { return juce::MidiMessage::getMidiNoteName (note, true, true, 3); }
    float bladeLength (const Step& s) { return 0.045f + 0.13f * (float) s.velocity / 127.0f; }
}

//==============================================================================
class Ring : public glass::Picture
{
public:
    Ring (StepSequencerAudioProcessor& p, StepSequencerAudioProcessorEditor& e) : processor (p), editor (e)
    {
        swing = p.apvts.getRawParameterValue ("swing");
    }
    ~Ring() override { stop(); }

    // Click a silent step to add a note, click a note to choose it, click it again to take it away.
    // Drag a note towards or away from the middle for velocity. Shift adds to the choice.
    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = -1;
        moved = false;
        const int step = stepAt (e.position);
        if (step < 0) { editor.chosen = 0; return; }

        const auto bit = 1u << step;
        const bool lit = processor.getSong().view().steps[(size_t) step].active;
        clearOnRelease = lit && editor.chosen == bit && ! e.mods.isShiftDown();
        if (! lit)
            processor.edit ([&] (Song& s)
            {
                auto& target = s.view().steps[(size_t) step];
                target.active = true;
                target.note = processor.nearestInScale (target.note);
            });
        if (e.mods.isShiftDown()) editor.chosen ^= bit;
        else if (editor.chosen == 0 || (editor.chosen & bit) == 0) editor.chosen = bit;
        dragging = step;
        startVelocity = processor.getSong().view().steps[(size_t) step].velocity;
        startRadius = e.position.getDistanceFrom (middle());
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const float out = e.position.getDistanceFrom (middle()) - startRadius;
        if (dragging < 0 || (! moved && std::abs (out) < 4.0f)) return;
        moved = true;
        const int now = juce::jlimit (1, 127, startVelocity + juce::roundToInt (out / (float) getHeight() / 0.13f * 127.0f));
        processor.edit ([&] (Song& s)
        {
            const int by = now - s.view().steps[(size_t) dragging].velocity;
            for (int i = 0; i < 32; ++i)
                if (i == dragging || ((editor.chosen >> i) & 1u) != 0)
                {
                    auto& v = s.view().steps[(size_t) i].velocity;
                    v = juce::jlimit (1, 127, v + by);
                }
        });
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging >= 0 && ! moved && clearOnRelease)
            processor.edit ([this] (Song& s) { s.view().steps[(size_t) dragging].active = false; });
        clearOnRelease = false;
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        hover = stepAt (e.position);
        setMouseCursor (hover >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }
    void mouseExit (const juce::MouseEvent&) override { hover = -1; }

    juce::Point<float> middle() const { return { (float) getWidth() * 0.5f, (float) getHeight() * 0.515f }; }
    float angle (int step, int count) const { return ((float) step + (step % 2 == 1 ? swing->load() * 0.005f : 0.0f)) / (float) count * twoPi; }

    void draw (glass::Field& f, double now, float dt) override
    {
        const float H = (float) f.h, cx = 0.5f * (float) f.w, cy = 0.515f * H;
        if (f.w != mapW || f.h != mapH) map (f, cx, cy);

        const int count = processor.numSteps();
        const auto song = processor.getSong();
        const auto& steps = song.view().steps;
        const bool live = processor.playing.load() && processor.playingPattern.load() == song.viewed;
        for (size_t i = 0; i < 32; ++i)
        {
            const int s = processor.strikes[i].load();
            if (s != heard[i]) { heard[i] = s; if (live) flash[i] = 1.0f; }
            flash[i] *= std::exp (-dt * 5.0f);
            const float target = steps[i].active && ! steps[i].tied ? bladeLength (steps[i]) : 0.0f;
            tall[i] += (target - tall[i]) * (now > 0.0 && started ? juce::jmin (1.0f, dt * 14.0f) : 1.0f);
        }
        started = true;
        beam += ((live ? 1.0f : 0.0f) - beam) * juce::jmin (1.0f, dt * 8.0f);
        const float headTurn = processor.head.load() / (float) count;

        // Light along the ring, and the beam that sweeps round inside it
        std::fill (arcWhite.begin(), arcWhite.end(), 0.0f);
        std::fill (arcBlue.begin(), arcBlue.end(), 0.0f);
        for (int i = 0; i < count; ++i)
        {
            const auto& s = steps[(size_t) i];
            if (! s.active) continue;
            const bool carriesOn = i + 1 < count && steps[(size_t) i + 1].active && steps[(size_t) i + 1].tied;
            const float light = brightness (i, s), start = angle (i, count) / twoPi * turns;
            const float size = (float) turns / (float) count * (carriesOn ? 1.02f : juce::jmin (0.94f, s.gate));
            for (int k = 0; k < (int) size; ++k)
            {
                const float edge = carriesOn ? 1.0f : glass::smoothstep (0.0f, 0.12f, 1.0f - (float) k / size);
                const auto at = (size_t) (((int) start + k) % turns);
                arcWhite[at] = juce::jmax (arcWhite[at], light * edge * 0.55f);
                arcBlue[at] = juce::jmax (arcBlue[at], light * edge * 0.45f);
            }
        }
        for (int k = 0; k < turns; ++k)
        {
            float behind = headTurn - (float) k / turns;
            behind -= std::floor (behind);
            sweep[(size_t) k] = beam * 0.16f * (std::exp (-behind * 12.0f) + std::exp (-(1.0f - behind) * 160.0f));
        }
        // The glow spreads a little past the ends of each arc
        const int spread = turns / 40;
        float sum = 0.0f;
        for (int k = -spread; k <= spread; ++k) sum += arcWhite[(size_t) ((k + turns) % turns)];
        for (int k = 0; k < turns; ++k)
        {
            glow[(size_t) k] = sum / (float) (2 * spread + 1);
            sum += arcWhite[(size_t) ((k + spread + 1) % turns)] - arcWhite[(size_t) ((k - spread + turns) % turns)];
        }
        for (const auto& p : band)
        {
            f.white[p.at] += p.ring * arcWhite[p.turn] + p.halo * glow[p.turn] + p.floor * 0.05f;
            f.blue[p.at] += p.ring * arcBlue[p.turn] + p.halo * glow[p.turn] * 0.82f + p.floor * 0.06f + p.inside * sweep[p.turn];
        }

        // The blades
        const float reach = 0.13f * H;
        note.make (0.0018f, 1.5f, 0.0040f, 12.0f, H, reach);
        tick.make (0.0012f, 1.0f, 0.0f, 12.0f, H, reach);
        for (int i = 0; i < count; ++i)
        {
            const auto& s = steps[(size_t) i];
            const float th = angle (i, count), dx = std::sin (th), dy = -std::cos (th), len = tall[(size_t) i];
            const bool blade = len > 0.004f;
            const float extent = blade ? len * 1.75f : 0.018f, side = blade ? reach : 5.0f;
            const float light = blade ? brightness (i, s) : (i == hover.load() ? 0.7f : i % 4 == 0 ? 0.34f : 0.17f);
            const float blue = blade ? 0.45f - 0.4f * juce::jmin (1.0f, flash[(size_t) i]) : 0.1f;
            const float ax = cx + dx * (footRadius - 0.02f) * H, ay = cy + dy * (footRadius - 0.02f) * H;
            const float bx = cx + dx * (footRadius + extent) * H, by = cy + dy * (footRadius + extent) * H;
            const float padX = std::abs (dy) * side + 1.0f, padY = std::abs (dx) * side + 1.0f;
            const int x0 = juce::jmax (0, (int) (juce::jmin (ax, bx) - padX)), x1 = juce::jmin (f.w - 1, (int) (juce::jmax (ax, bx) + padX));
            const int y0 = juce::jmax (0, (int) (juce::jmin (ay, by) - padY)), y1 = juce::jmin (f.h - 1, (int) (juce::jmax (ay, by) + padY));

            for (size_t k = 0; k < body.size(); ++k)
            {
                const float up = ((float) k / (float) (body.size() - 1)) * extent, e = up / juce::jmax (0.001f, len);
                body[k] = blade ? std::exp (-e * e * e * 1.1f) * light : glass::smoothstep (0.018f, 0.012f, up) * light;
            }
            const float perStep = (float) (body.size() - 1) / extent;
            const auto& shape = blade ? note : tick;

            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                {
                    const float px = (float) x + 0.5f - cx, py = (float) y + 0.5f - cy;
                    const float up = (px * dx + py * dy) / H - footRadius;
                    if (up >= extent || up < -0.02f) continue;
                    const float across = shape.at (px * dy - py * dx);
                    if (across <= 0.0f) continue;
                    const float v = up >= 0.0f ? body[(size_t) (up * perStep)] * across : body[0] * across * glass::smoothstep (-0.02f, 0.0f, up) * (blade ? 0.35f : 0.0f);
                    f.add (x, y, v * (1.0f - blue) * 1.2f, v * blue * 1.25f);
                }
        }
    }

private:
    static constexpr int turns = 4096;
    struct Spot { size_t at, turn; float ring, halo, inside, floor; };

    float brightness (int i, const Step& s) const
    {
        const bool picked = ((editor.chosen >> i) & 1u) != 0 || i == hover.load();
        return ((picked ? 0.62f : 0.34f) + flash[(size_t) i] * 1.9f) * (0.35f + 0.65f * s.chance);
    }

    int stepAt (juce::Point<float> p) const
    {
        const auto from = p - middle();
        const float r = from.getDistanceFromOrigin() / (float) getHeight();
        if (r < footRadius - 0.075f || r > 0.5f) return -1;
        const int count = processor.numSteps();
        const float at = std::atan2 (from.x, -from.y);
        int best = 0;
        float nearest = 100.0f;
        for (int i = 0; i < count; ++i)
            if (const float d = std::abs (std::remainder (at - angle (i, count), twoPi)); d < nearest) { nearest = d; best = i; }
        return best;
    }

    void map (const glass::Field& f, float cx, float cy)
    {
        mapW = f.w; mapH = f.h;
        band.clear();
        const float H = (float) f.h;
        for (int y = 0; y < f.h; ++y)
            for (int x = 0; x < f.w; ++x)
            {
                const float px = (float) x + 0.5f - cx, py = (float) y + 0.5f - cy, r = std::sqrt (px * px + py * py) / H, d = std::abs (r - footRadius);
                if (r > footRadius + 0.1f) continue;
                float turn = std::atan2 (px, -py) / twoPi;
                turn -= std::floor (turn);
                const float taper = glass::smoothstep (0.1f, 0.05f, d);
                band.push_back ({ (size_t) (y * f.w + x), (size_t) (turn * turns) % (size_t) turns,
                                  std::exp (-d / 0.0016f) * 1.3f, 0.0022f / (d + 0.010f) * std::exp (-d * 22.0f) * taper,
                                  r < footRadius ? glass::smoothstep (0.09f, footRadius, r) : 0.0f, std::exp (-d * H * 0.8f) });
            }
    }

    StepSequencerAudioProcessor& processor;
    StepSequencerAudioProcessorEditor& editor;
    std::atomic<float>* swing = nullptr;
    std::vector<Spot> band;
    std::array<float, turns> arcWhite {}, arcBlue {}, glow {}, sweep {};
    std::array<float, 32> flash {}, tall {};
    std::array<float, 128> body {};
    std::array<int, 32> heard {};
    glass::BladeProfile note, tick;
    std::atomic<int> hover { -1 };
    int mapW = 0, mapH = 0, dragging = -1, startVelocity = 0;
    float beam = 0.0f, startRadius = 0.0f;
    bool moved = false, clearOnRelease = false, started = false;
};

//==============================================================================
// Down the left: which patterns there are, which are switched on, and how many times each plays
class PatternList : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit PatternList (StepSequencerAudioProcessor& p) : processor (p) {}

    void paint (juce::Graphics& g) override
    {
        const float u = glass::unit (*this);
        const auto song = processor.getSong();
        const int playing = processor.playing.load() ? processor.playingPattern.load() : -1;
        for (int i = 0; i < song.count; ++i)
        {
            const auto& p = song.patterns[(size_t) i];
            auto row = juce::Rectangle<float> (0.0f, (float) i * rowHeight * u, (float) getWidth(), rowHeight * u);
            const float cx = 16.0f * u, cy = row.getCentreY();
            if (i == playing)
            {
                juce::ColourGradient halo (juce::Colour (0xcc7fb2ff), cx, cy, juce::Colour (0x007fb2ff), cx + 12.0f * u, cy, true);
                g.setGradientFill (halo);
                g.fillEllipse (juce::Rectangle<float> (24.0f * u, 24.0f * u).withCentre ({ cx, cy }));
            }
            g.setColour (p.enabled ? juce::Colour (0xffe2eeff) : juce::Colour (0x38ffffff));
            g.fillEllipse (juce::Rectangle<float> (6.0f * u, 6.0f * u).withCentre ({ cx, cy }));
            g.setFont (glass::font (15.0f * u, i == song.viewed ? 500 : 400));
            g.setColour (i == song.viewed ? glass::bright : glass::dim);
            g.drawText ("Pattern " + juce::String (i + 1), row.withTrimmedLeft (30.0f * u), juce::Justification::centredLeft, false);
            g.setColour (glass::dim);
            g.drawText (juce::String (juce::CharPointer_UTF8 ("\xc3\x97")) + juce::String (p.repeat), row, juce::Justification::centredRight, false);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const float u = glass::unit (*this);
        const int i = (int) (e.position.y / (rowHeight * u));
        const auto song = processor.getSong();
        if (i >= song.count) return;
        if (e.position.x < 28.0f * u)
            processor.edit ([i] (Song& s) { auto& p = s.patterns[(size_t) i]; p.enabled = ! p.enabled; });
        else if (e.position.x > (float) getWidth() - 34.0f * u)
        {
            juce::PopupMenu menu;
            for (int n : { 1, 2, 3, 4, 6, 8, 12, 16 })
                menu.addItem (n == 1 ? juce::String ("Play once") : "Play " + juce::String (n) + " times", true, song.patterns[(size_t) i].repeat == n,
                              [&pr = processor, i, n] { pr.edit ([i, n] (Song& s) { s.patterns[(size_t) i].repeat = n; }); });
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
        }
        else processor.edit ([i] (Song& s) { s.viewed = i; });
        repaint();
    }

    static constexpr float rowHeight = 32.0f;

private:
    StepSequencerAudioProcessor& processor;
};

//==============================================================================
StepSequencerAudioProcessorEditor::StepSequencerAudioProcessorEditor (StepSequencerAudioProcessor& p)
    : glass::Editor (p, p.apvts, "Step Sequencer", 660.0f), processor (p)
{
    setPicture (std::make_unique<Ring> (p, *this));

    addDial ("numSteps", "Steps");
    addDial ("rate", "Rate");
    addDial ("swing", "Swing");
    addDial ("key", "Key");
    addDial ("scale", "Scale");
    addDial ("octave", "Octave");

    const auto menuUnder = [] (juce::Component& c, juce::PopupMenu menu) { menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&c)); };
    const auto amounts = [this, menuUnder] (glass::Word& w, void (StepSequencerAudioProcessor::*action) (float))
    {
        w.onClick = [this, &w, menuUnder, action]
        {
            juce::PopupMenu menu;
            for (auto& [text, amount] : std::initializer_list<std::pair<const char*, float>> { { "A few steps", 0.2f }, { "Half of them", 0.5f }, { "Everything", 1.0f } })
                menu.addItem (text, [this, action, amount = amount] { (processor.*action) (amount); });
            menuUnder (w, menu);
        };
    };
    amounts (addWord ("Randomise"), &StepSequencerAudioProcessor::randomise);
    amounts (addWord ("Mutate"), &StepSequencerAudioProcessor::mutate);
    auto& euclid = addWord ("Euclid");
    euclid.onClick = [this, &euclid, menuUnder]
    {
        juce::PopupMenu menu;
        for (auto [hits, length] : { std::pair<int, int> { 3, 8 }, { 5, 8 }, { 5, 16 }, { 7, 16 }, { 9, 16 } })
            menu.addItem (juce::String (hits) + " in " + juce::String (length), [this, h = hits, l = length] { processor.euclid (h, l); });
        menuUnder (euclid, menu);
    };
    addWord ("Reverse").onClick = [this] { processor.reverse(); };
    addWord ("Invert").onClick = [this] { processor.invert(); };
    addWord ("Clear").onClick = [this] { chosen = 0; processor.clear(); };

    patterns = std::make_unique<PatternList> (p);
    addAndMakeVisible (*patterns);
    for (auto* w : { &add, &copy, &removeOne, &tie, &all }) addAndMakeVisible (*w);
    add.onClick = [this] { processor.addPattern (false); };
    copy.onClick = [this] { processor.addPattern (true); };
    removeOne.onClick = [this] { processor.removePattern(); };
    all.onClick = [this] { chosen = 0; };

    // The dials on the right belong to the steps, not to the host's automation list
    const auto percent = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + "%"; };
    note.setRange (24, 96, 1);
    note.textFromValueFunction = [] (double v) { return noteName (juce::roundToInt (v)); };
    velocity.setRange (1, 127, 1);
    length.setRange (0.05, 1.0, 0.01);
    chance.setRange (0.0, 1.0, 0.01);
    length.textFromValueFunction = chance.textFromValueFunction = percent;
    note.onValueChange = [this] { const int n = processor.nearestInScale (juce::roundToInt (note.getValue())); change ([n] (Step& s) { s.note = n; }); };
    velocity.onValueChange = [this] { const int v = juce::roundToInt (velocity.getValue()); change ([v] (Step& s) { s.velocity = v; }); };
    length.onValueChange = [this] { const auto v = (float) length.getValue(); change ([v] (Step& s) { s.gate = v; }); };
    chance.onValueChange = [this] { const auto v = (float) chance.getValue(); change ([v] (Step& s) { s.chance = v; }); };
    tie.onClick = [this] { const bool on = tie.getToggleState(); change ([on] (Step& s) { s.tied = on; }); };
    for (auto* d : { &note, &velocity, &length, &chance }) addAndMakeVisible (*d);

    open();
    showSteps();
}

StepSequencerAudioProcessorEditor::~StepSequencerAudioProcessorEditor() = default;

void StepSequencerAudioProcessorEditor::change (std::function<void (Step&)> apply)
{
    processor.edit ([&] (Song& s)
    {
        for (int i = 0; i < processor.numSteps(); ++i)
            if (auto& step = s.view().steps[(size_t) i]; isChosen (i) && (chosen != 0 || step.active)) apply (step);
    });
}

void StepSequencerAudioProcessorEditor::showSteps()
{
    const auto song = processor.getSong();
    const int count = processor.numSteps();
    if (count < 32) chosen &= (1u << count) - 1u;

    int first = -1, many = 0;
    for (int i = 0; i < count; ++i)
        if (((chosen >> i) & 1u) != 0) { ++many; if (first < 0) first = i; }
    const juce::String text = many == 0 ? "All steps" : many == 1 ? "Step " + juce::String (first + 1) : juce::String (many) + " steps";

    // With everything chosen, show the first note there is
    if (first < 0)
        for (int i = 0; i < count && first < 0; ++i)
            if (song.view().steps[(size_t) i].active) first = i;
    const Step shown = first < 0 ? Step() : song.view().steps[(size_t) first];

    if (! note.isMouseButtonDown()) note.setValue (shown.note, juce::dontSendNotification);
    if (! velocity.isMouseButtonDown()) velocity.setValue (shown.velocity, juce::dontSendNotification);
    if (! length.isMouseButtonDown()) length.setValue (shown.gate, juce::dontSendNotification);
    if (! chance.isMouseButtonDown()) chance.setValue (shown.chance, juce::dontSendNotification);
    tie.setToggleState (shown.tied && chosen != 0, juce::dontSendNotification);
    tie.setVisible (chosen != 0);
    all.setVisible (chosen != 0);
    add.setEnabled (song.count < Song::maxPatterns);
    copy.setEnabled (song.count < Song::maxPatterns);
    removeOne.setVisible (song.count > 1);

    if (text != heading) { heading = text; repaint(); }
    const float u = glass::unit (note);
    const int footer = juce::roundToInt ((92.0f + PatternList::rowHeight * (float) song.count + 6.0f) * u);
    if (add.getY() != footer) layoutExtras (u);
}

void StepSequencerAudioProcessorEditor::refresh()
{
    showSteps();
    patterns->repaint();
}

void StepSequencerAudioProcessorEditor::layoutExtras (float u)
{
    if (patterns == nullptr) return;
    const auto place = [u] (juce::Component& c, float x, float y, float w, float h) { c.setBounds (juce::Rectangle<float> (x * u, y * u, w * u, h * u).toNearestInt()); };
    const int count = processor.getSong().count;

    place (*patterns, 13.0f, 92.0f, 177.0f, PatternList::rowHeight * (float) count);
    float x = 14.0f;
    for (auto* w : { &add, &copy, &removeOne })
    {
        const float width = w->idealWidth (u) / u;
        place (*w, x, 92.0f + PatternList::rowHeight * (float) count + 6.0f, width, 32.0f);
        x += width - 8.0f;
    }

    float y = 112.0f;
    for (auto* d : { &note, &velocity, &length, &chance }) { place (*d, 742.0f, y, 212.0f, 78.0f); y += 74.0f; }
    place (tie, 750.0f, y + 8.0f, 204.0f, 32.0f);
    place (all, 750.0f, y + 40.0f, 120.0f, 32.0f);
}

void StepSequencerAudioProcessorEditor::paintOverChildren (juce::Graphics& g)
{
    glass::Editor::paintOverChildren (g);
    const float u = (float) getWidth() / 960.0f;
    const auto& ring = static_cast<const Ring&> (*picture);
    const auto song = processor.getSong();
    const int count = processor.numSteps();
    const auto middle = ring.middle();
    const float height = (float) ring.getHeight();

    // Note names just inside the ring
    for (int i = 0; i < count; ++i)
    {
        const auto& s = song.view().steps[(size_t) i];
        if (! s.active || s.tied) continue;
        const float th = ring.angle (i, count), r = (footRadius - 0.042f) * height;
        const bool picked = ((chosen >> i) & 1u) != 0;
        g.setFont (glass::font ((count > 24 ? 11.0f : 13.0f) * u, picked ? 500 : 400));
        g.setColour (picked ? glass::bright : glass::dim);
        g.drawText (noteName (s.note), juce::Rectangle<float> (40.0f * u, 16.0f * u).withCentre ({ middle.x + std::sin (th) * r, middle.y - std::cos (th) * r }), juce::Justification::centred, false);
    }

    // Where we are, in the middle
    const bool playing = processor.playing.load();
    const auto rate = processor.apvts.getParameter ("rate")->getCurrentValueAsText();
    g.setColour (glass::bright);
    g.setFont (glass::font (54.0f * u, 300));
    g.drawText (juce::String (playing ? (int) processor.head.load() + 1 : count), juce::Rectangle<float> (160.0f * u, 56.0f * u).withCentre ({ middle.x, middle.y - 10.0f * u }), juce::Justification::centred, false);
    g.setColour (glass::dim);
    g.setFont (glass::font (15.0f * u));
    g.drawText (playing ? "Pattern " + juce::String (processor.playingPattern.load() + 1) : rate + " steps", juce::Rectangle<float> (160.0f * u, 20.0f * u).withCentre ({ middle.x, middle.y + 28.0f * u }), juce::Justification::centred, false);

    g.setColour (glass::bright);
    g.setFont (glass::font (15.0f * u, 500));
    g.drawText (heading, juce::Rectangle<float> (762.0f, 88.0f, 180.0f, 20.0f) * u, juce::Justification::centredLeft, false);
    g.drawText ("Patterns", juce::Rectangle<float> (26.0f, 66.0f, 160.0f, 20.0f) * u, juce::Justification::centredLeft, false);
}
