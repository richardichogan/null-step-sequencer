/*
  ==============================================================================
    BlackGlass.h
    The look shared by the Null plug-ins: one black panel, one moving picture made
    of light, and thin sliders underneath. The same file is used in all three.

    Pictures are drawn on their own low-priority thread, never on the audio thread,
    and stop when the window is hidden.
  ==============================================================================
*/

#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <NullFonts.h>
#include <array>
#include <cmath>
#include <functional>
#include <vector>

namespace glass
{
    const juce::Colour bright { 0xffeef2f7 }, dim { 0xff97a1ac }, line { 0x2effffff }, panel { 0xff060709 };

    inline juce::Font font (float height, int weight = 400)
    {
        static const auto light   = juce::Typeface::createSystemTypefaceFor (NullFonts::HankenLight_ttf, NullFonts::HankenLight_ttfSize);
        static const auto regular = juce::Typeface::createSystemTypefaceFor (NullFonts::HankenRegular_ttf, NullFonts::HankenRegular_ttfSize);
        static const auto medium  = juce::Typeface::createSystemTypefaceFor (NullFonts::HankenMedium_ttf, NullFonts::HankenMedium_ttfSize);
        return juce::Font (juce::FontOptions (weight < 400 ? light : weight > 400 ? medium : regular).withHeight (height));
    }

    inline float smoothstep (float a, float b, float x)
    {
        const float t = juce::jlimit (0.0f, 1.0f, (x - a) / (b - a));
        return t * t * (3.0f - 2.0f * t);
    }

    //==============================================================================
    // Light adds up here, white and blue separately, then becomes a picture
    struct Field
    {
        int w = 0, h = 0;
        std::vector<float> white, blue;

        void prepare (int width, int height)
        {
            if (w == width && h == height) return;
            w = width; h = height;
            white.resize ((size_t) (w * h));
            blue.resize ((size_t) (w * h));
        }

        // The glass itself: nearly black, a shade lighter at the top, one faint reflection
        void clear()
        {
            std::fill (blue.begin(), blue.end(), 0.0f);
            for (int y = 0; y < h; ++y)
            {
                const float qy = 0.5f - (float) y / (float) h;
                const float base = 0.0029f + 0.0058f * smoothstep (-0.5f, 0.7f, qy);
                auto* p = white.data() + (size_t) (y * w);
                for (int x = 0; x < w; ++x)
                {
                    const float qx = ((float) x - 0.5f * (float) w) / (float) h;
                    p[x] = base + 0.0022f * smoothstep (0.05f, -0.05f, qx * 0.55f + qy - 0.42f);
                }
            }
        }

        void add (int x, int y, float whiteLight, float blueLight)
        {
            const auto i = (size_t) (y * w + x);
            white[i] += whiteLight;
            blue[i] += blueLight;
        }

        void develop (juce::Image& image) const
        {
            static const auto curve = []
            {
                std::array<float, 4097> c {};
                for (size_t i = 0; i < c.size(); ++i)
                {
                    const float root = (float) i / 4096.0f * 2.45f;
                    c[i] = 255.0f * std::pow (1.0f - std::exp (-root * root * 1.35f), 0.8f);
                }
                return c;
            }();
            static const auto grain = []
            {
                std::array<float, 4096> g {};
                juce::Random r (5);
                for (auto& v : g) v = r.nextFloat() * 1.4f - 0.2f;
                return g;
            }();

            juce::Image::BitmapData bits (image, juce::Image::BitmapData::writeOnly);
            const auto tone = [] (float v, float noise)
            {
                const int i = (int) (std::sqrt (juce::jmin (v, 5.99f)) * (4096.0f / 2.45f));
                return (juce::uint8) juce::jlimit (0.0f, 255.0f, curve[(size_t) i] + noise);
            };

            for (int y = 0; y < h; ++y)
            {
                const auto* a = white.data() + (size_t) (y * w);
                const auto* b = blue.data() + (size_t) (y * w);
                for (int x = 0; x < w; ++x)
                {
                    const float n = grain[(size_t) ((x * 7 + y * 1031 + (x * y) % 61) & 4095)];
                    ((juce::PixelRGB*) bits.getPixelPointer (x, y))->setARGB (255, tone (a[x] * 0.80f + b[x] * 0.16f, n),
                                                                               tone (a[x] * 0.90f + b[x] * 0.40f, n),
                                                                               tone (a[x] + b[x], n));
                }
            }
        }
    };

    // A thin blade of light with a soft glow, as brightness by distance from its centre
    struct BladeProfile
    {
        std::vector<float> values;
        void make (float coreWidth, float coreLight, float glow, float falloff, float unit, float reach)
        {
            values.resize ((size_t) (reach * 4.0f) + 2);
            for (size_t i = 0; i < values.size(); ++i)
            {
                const float d = (float) i * 0.25f / unit;
                const float edge = 1.0f - (float) i / (float) values.size();
                values[i] = (std::exp (-d / coreWidth) * coreLight + glow / (d + 0.012f) * std::exp (-d * falloff)) * juce::jmin (1.0f, edge * 4.0f);
            }
        }
        float at (float pixels) const
        {
            const auto i = (size_t) (std::abs (pixels) * 4.0f);
            return i < values.size() ? values[i] : 0.0f;
        }
    };

    //==============================================================================
    class Picture : public juce::Component, private juce::Thread
    {
    public:
        Picture() : Thread ("Null picture") { setOpaque (true); }
        ~Picture() override { stop(); }

        // Must be called from the destructor of whatever overrides draw()
        void stop() { stopThread (4000); }

        virtual void draw (Field&, double seconds, float elapsed) = 0;

        // Called on the message thread about 30 times a second
        void tick()
        {
            showing = isShowing() || alwaysDraw;
            if (! isThreadRunning() && showing && ! getLocalBounds().isEmpty())
                startThread (Priority::low);
            if (fresh.exchange (false)) repaint();
        }

        void paint (juce::Graphics& g) override
        {
            scale = juce::jlimit (1.0f, maxScale.load(), g.getInternalContext().getPhysicalPixelScaleFactor());
            juce::Image shown;
            { const juce::ScopedLock sl (lock); shown = front; }
            if (shown.isValid()) g.drawImage (shown, getLocalBounds().toFloat());
            else g.fillAll (panel);
        }

        void resized() override { width = getWidth(); height = getHeight(); }

        bool alwaysDraw = false;
        std::atomic<float> maxScale { 1.5f };
        std::atomic<int> framesDrawn { 0 };
        std::atomic<float> milliseconds { 0.0f };

    private:
        void run() override
        {
            double last = juce::Time::getMillisecondCounterHiRes();
            while (! threadShouldExit())
            {
                const double start = juce::Time::getMillisecondCounterHiRes();
                const int w = juce::roundToInt ((float) width.load() * scale.load()), h = juce::roundToInt ((float) height.load() * scale.load());

                if (showing && w > 8 && h > 8)
                {
                    field.prepare (w, h);
                    field.clear();
                    draw (field, start * 0.001, (float) juce::jmin (0.1, (start - last) * 0.001));
                    if (threadShouldExit()) return;

                    juce::Image image (juce::Image::RGB, w, h, false, juce::SoftwareImageType());
                    field.develop (image);
                    { const juce::ScopedLock sl (lock); front = image; }
                    fresh = true;
                    ++framesDrawn;
                    milliseconds = (float) (juce::Time::getMillisecondCounterHiRes() - start);
                }

                last = start;
                wait (juce::jmax (4, 33 - (int) (juce::Time::getMillisecondCounterHiRes() - start)));
            }
        }

        Field field;
        juce::Image front;
        juce::CriticalSection lock;
        std::atomic<bool> fresh { false }, showing { false };
        std::atomic<float> scale { 1.0f };
        std::atomic<int> width { 0 }, height { 0 };
    };

    //==============================================================================
    // Drawn sizes are for a window 960 wide and scale with it
    inline float unit (const juce::Component& c)
    {
        const auto* top = c.findParentComponentOfClass<juce::AudioProcessorEditor>();
        return top != nullptr ? (float) top->getWidth() / 960.0f : 1.0f;
    }

    class Dial : public juce::Slider
    {
    public:
        explicit Dial (const juce::String& labelText) : label (labelText)
        {
            setSliderStyle (juce::Slider::LinearHorizontal);
            setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            setSliderSnapsToMousePosition (false);
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            setTitle (labelText);
        }

        void paint (juce::Graphics& g) override
        {
            const float u = unit (*this);
            auto area = getLocalBounds().toFloat().reduced (20.0f * u, 0.0f);
            auto text = area.withHeight (18.0f * u).withY (16.0f * u);
            g.setFont (font (15.0f * u));
            g.setColour (dim);
            g.drawText (label, text, juce::Justification::centredLeft, false);
            g.setColour (isEnabled() ? bright : dim);
            g.drawText (getTextFromValue (getValue()), text, juce::Justification::centredRight, false);

            const float y = 56.0f * u;
            const float x = area.getX() + area.getWidth() * (float) valueToProportionOfLength (getValue());
            g.setColour (line);
            g.fillRect (area.getX(), y - 0.5f * u, area.getWidth(), u);
            g.setColour (juce::Colour (0xffdbe9ff));
            g.fillRect (area.getX(), y - 0.5f * u, x - area.getX(), u);

            const float glow = (isMouseOverOrDragging() ? 19.0f : 14.0f) * u;
            juce::ColourGradient halo (juce::Colour (0x667fb2ff), x, y, juce::Colour (0x007fb2ff), x + glow, y, true);
            g.setGradientFill (halo);
            g.fillEllipse (x - glow, y - glow, glow * 2.0f, glow * 2.0f);
            g.setColour (juce::Colours::white);
            g.fillRoundedRectangle (x - 1.5f * u, y - 8.5f * u, 3.0f * u, 17.0f * u, 1.5f * u);
        }

        void mouseEnter (const juce::MouseEvent& e) override { juce::Slider::mouseEnter (e); repaint(); }
        void mouseExit (const juce::MouseEvent& e) override { juce::Slider::mouseExit (e); repaint(); }

        juce::String label;
    };

    // Plain words you can click. Lit ones have a small light beside them.
    class Word : public juce::Button
    {
    public:
        explicit Word (const juce::String& text, bool toggles = false) : Button (text), lamp (toggles)
        {
            setClickingTogglesState (toggles);
            setButtonText (text);
        }

        float idealWidth (float u) const
        {
            return juce::GlyphArrangement::getStringWidth (font (15.0f * u, 500), getButtonText()) + (lamp ? 42.0f : 28.0f) * u;
        }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            const float u = unit (*this);
            const bool lit = lamp && getToggleState();
            auto area = getLocalBounds().toFloat().reduced (12.0f * u, 0.0f);
            if (lamp)
            {
                const auto spot = area.removeFromLeft (14.0f * u);
                const float cx = spot.getX() + 3.0f * u, cy = spot.getCentreY() + 0.5f * u;
                if (lit)
                {
                    juce::ColourGradient halo (juce::Colour (0xaa7fb2ff), cx, cy, juce::Colour (0x007fb2ff), cx + 11.0f * u, cy, true);
                    g.setGradientFill (halo);
                    g.fillEllipse (cx - 11.0f * u, cy - 11.0f * u, 22.0f * u, 22.0f * u);
                }
                g.setColour (lit ? juce::Colour (0xffe2eeff) : juce::Colour (0x40ffffff));
                g.fillEllipse (cx - 3.0f * u, cy - 3.0f * u, 6.0f * u, 6.0f * u);
            }
            g.setFont (font (15.0f * u, 500));
            g.setColour (lit || over || down ? bright : dim);
            g.drawText (getButtonText(), area, juce::Justification::centredLeft, false);
        }

    private:
        bool lamp;
    };

    class Look : public juce::LookAndFeel_V4
    {
    public:
        Look()
        {
            setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff101317));
            setColour (juce::PopupMenu::textColourId, bright);
            setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xff24303f));
            setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
        }
        juce::Font getPopupMenuFont() override { return font (16.0f); }
        void drawCornerResizer (juce::Graphics& g, int w, int h, bool over, bool dragging) override
        {
            g.setColour (over || dragging ? bright : juce::Colour (0x45ffffff));
            for (float i : { 0.45f, 0.7f })
                g.drawLine ((float) w * i, (float) h - 4.0f, (float) w - 4.0f, (float) h * i, 1.0f);
        }
    };

    //==============================================================================
    class Editor : public juce::AudioProcessorEditor, private juce::Timer
    {
    public:
        Editor (juce::AudioProcessor& p, juce::AudioProcessorValueTreeState& s, const juce::String& productName, float heightFor960)
            : AudioProcessorEditor (p), state (s), name (productName), aspect (960.0f / heightFor960)
        {
            setLookAndFeel (&look);
            setOpaque (true);
        }

        ~Editor() override { stopTimer(); setLookAndFeel (nullptr); }

        void paint (juce::Graphics& g) override
        {
            const float u = (float) getWidth() / 960.0f;
            g.fillAll (panel);
            const float top = (float) dialTop();
            g.setColour (juce::Colour (0x18ffffff));
            g.fillRect (0.0f, top, (float) getWidth(), u);
            g.setColour (juce::Colour (0x0dffffff));
            for (size_t i = 1; i < dials.size(); ++i)
                if (dials[i]->isVisible() && dials[i]->getX() > 0)
                    g.fillRect ((float) dials[i]->getX(), top, u, (float) getHeight() - top);
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            const float u = (float) getWidth() / 960.0f;
            g.setColour (bright);
            g.setFont (font (18.0f * u, 500));
            g.drawText (name, juce::Rectangle<float> (26.0f, 18.0f, 260.0f, 24.0f) * u, juce::Justification::centredLeft, false);
            if (! reading) return;
            const auto [big, small] = reading();
            auto area = juce::Rectangle<float> (560.0f * u, (float) dialTop() - 92.0f * u, 374.0f * u, 76.0f * u);
            g.setFont (font (54.0f * u, 300));
            g.drawText (big, area.removeFromTop (54.0f * u), juce::Justification::centredRight, false);
            g.setColour (dim);
            g.setFont (font (15.0f * u));
            g.drawText (small, area, juce::Justification::centredRight, false);
        }

        void resized() override
        {
            const float u = (float) getWidth() / 960.0f;
            if (picture != nullptr) picture->setBounds (0, 0, getWidth(), dialTop());

            float x = 948.0f * u;
            for (auto i = words.size(); i-- > 0;)
            {
                const float w = words[i]->idealWidth (u);
                x -= w;
                words[i]->setBounds (juce::Rectangle<float> (x, 12.0f * u, w, 36.0f * u).toNearestInt());
            }

            int shown = 0;
            for (auto& d : dials) shown += d->isVisible() ? 1 : 0;
            const float each = (float) getWidth() / (float) juce::jmax (1, shown);
            int n = 0;
            for (auto& d : dials)
                if (d->isVisible())
                {
                    d->setBounds (juce::Rectangle<float> ((float) n * each, (float) dialTop(), each, (float) (getHeight() - dialTop())).toNearestInt());
                    ++n;
                }
            layoutExtras (u);
        }

        // Moves a control from a drag on the picture, so the host records it
        void nudge (const char* id, float amount)
        {
            if (auto* p = state.getParameter (id))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, p->getValue() + amount));
                p->endChangeGesture();
            }
        }

        float value (const char* id) const { return state.getRawParameterValue (id)->load(); }

        std::function<std::pair<juce::String, juce::String>()> reading;
        std::unique_ptr<Picture> picture;

    protected:
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

        virtual void layoutExtras (float) {}
        virtual void refresh() {}
        int dialTop() const { return juce::roundToInt ((float) getHeight() - 92.0f * (float) getWidth() / 960.0f); }

        void setPicture (std::unique_ptr<Picture> p)
        {
            picture = std::move (p);
            addAndMakeVisible (*picture);
            picture->toBack();
        }

        Dial& addDial (const char* id, const juce::String& label)
        {
            dials.push_back (std::make_unique<Dial> (label));
            auto& d = *dials.back();
            addAndMakeVisible (d);
            sliderLinks.push_back (std::make_unique<SliderAttachment> (state, id, d));
            if (auto* p = state.getParameter (id))
                d.setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
            return d;
        }

        Word& addWord (const juce::String& text, const char* toggleId = nullptr)
        {
            words.push_back (std::make_unique<Word> (text, toggleId != nullptr));
            auto& w = *words.back();
            addAndMakeVisible (w);
            if (toggleId != nullptr) buttonLinks.push_back (std::make_unique<ButtonAttachment> (state, toggleId, w));
            return w;
        }

        // Call last in the constructor
        void open()
        {
            setResizable (true, true);
            getConstrainer()->setFixedAspectRatio (aspect);
            setResizeLimits (720, juce::roundToInt (720.0f / aspect), 1600, juce::roundToInt (1600.0f / aspect));
            setSize (960, juce::roundToInt (960.0f / aspect));
            startTimerHz (30);
        }

        juce::AudioProcessorValueTreeState& state;
        std::vector<std::unique_ptr<Dial>> dials;
        std::vector<std::unique_ptr<Word>> words;

    private:
        void timerCallback() override
        {
            refresh();
            if (picture != nullptr) picture->tick();
            if (reading)
            {
                const auto now = reading();
                if (now != lastReading) { lastReading = now; repaint(); }
            }
        }

        Look look;
        juce::String name;
        float aspect;
        std::pair<juce::String, juce::String> lastReading;
        std::vector<std::unique_ptr<SliderAttachment>> sliderLinks;
        std::vector<std::unique_ptr<ButtonAttachment>> buttonLinks;
    };
}
