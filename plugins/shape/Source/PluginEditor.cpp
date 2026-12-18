// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginEditor.h"
#include "Presets.h"
#include "ui/BandColumn.h"
#include "ui/EqDisplay.h"

namespace tide::shape
{
namespace
{
    const juce::Identifier uiWidthProperty { "uiWidth" };
    const juce::Identifier displayRangeProperty { "displayRange" };
    const juce::Identifier analyzerProperty { "analyzer" };
    const juce::Identifier stripPageProperty { "stripPage" };

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const juce::String& id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }

    glass::SurfaceStyle style (float cornerRadius)
    {
        glass::SurfaceStyle s;
        s.cornerRadius = cornerRadius;
        return s;
    }

    /** Keeps a view setting (not a parameter: it doesn't change the sound) in the plug-in state, so
        it is saved with the session. */
    struct PropertySync : juce::Value::Listener
    {
        PropertySync (juce::ValueTree& t, const juce::Identifier& id, int fallback) : tree (t), property (id)
        {
            value = (int) tree.getProperty (property, fallback);
            value.addListener (this);
        }
        ~PropertySync() override { value.removeListener (this); }
        void valueChanged (juce::Value&) override { tree.setProperty (property, value.getValue(), nullptr); }

        juce::ValueTree& tree;
        juce::Identifier property;
        juce::Value value;
    };
} // namespace

//==============================================================================
class TideShapeEditor::Content final : public juce::Component
{
public:
    explicit Content (TideShapeProcessor& p)
        : processor (p),
          state (p.state),
          displayRange (state.state, displayRangeProperty, 2),
          analyzerMode (state.state, analyzerProperty, 0),
          stripPageSetting (state.state, stripPageProperty, 0),
          display (state),
          headerGlass (backdrop, {}, style (18.0f)),
          stripGlass (backdrop, {}, style (18.0f)),
          outputGlass (backdrop, "Output", style (18.0f)),
          phase (param (state, ids::phase), { "Minimum", "Matched", "Linear" }),
          channels (param (state, ids::channels), { "Stereo", "L / R", "M / S" }),
          output (param (state, ids::output), "Output"),
          analyzer (analyzerMode.value, { "Pre", "Post", "Off" }, colours::accent),
          stripPage (stripPageSetting.value, { "EQ", "Dynamics" }, colours::accent)
    {
        display.range.referTo (displayRange.value);

        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (display);
        for (auto* glass : { &headerGlass, &stripGlass, &outputGlass })
            addAndMakeVisible (glass);

        for (int b = 0; b < dsp::kNumBands; ++b)
        {
            auto column = std::make_unique<BandColumn> (state, b);
            column->onSelect = [this] (int band) { display.setSelectedBand (band); };
            addAndMakeVisible (*column);
            // The glass under the controls redraws every frame; cache the controls themselves so
            // only the ones that changed are re-rendered.
            column->setBufferedToImage (true);
            columns.push_back (std::move (column));
        }
        for (juce::Component* c : { (juce::Component*) &presets, (juce::Component*) &phase, (juce::Component*) &channels,
                                    (juce::Component*) &output, (juce::Component*) &analyzer, (juce::Component*) &stripPage })
        {
            addAndMakeVisible (c);
            c->setBufferedToImage (true);
        }

        output.setArcOrigin (0.0f);
        output.setCaptionVisible (false);
        phase.setTooltip ("Minimum: no latency, the classic analog-style EQ. Matched: no latency, and bells and shelves "
                          "keep their analog shape near the top of the range. Linear: no phase shift, at the cost of about 90 ms latency.");
        channels.setTooltip ("Stereo treats both channels alike. In L / R or M / S each band can work on one channel or both.");
        analyzer.setTooltip ("Analyser: input and output (Pre), output only (Post), or off.");
        stripPage.setTooltip ("The band strip shows each band's EQ settings, or its dynamics: a bell or shelf can move "
                              "its gain with the level in its band.");

        const auto& factory = getFactoryPresets();
        for (int i = 0; i < (int) factory.size(); ++i)
            presets.addItem (factory[(size_t) i].name, i + 1);
        presets.setTitle ("Factory presets");
        presets.setTooltip ("Factory presets. Save your own with Logic's plug-in settings menu.");
        presets.onChange = [this] {
            const int index = presets.getSelectedId() - 1;
            if (index >= 0 && index != processor.getCurrentProgram())
                processor.setCurrentProgram (index);
        };
        syncPresetMenu();
    }

    void syncPresetMenu() { presets.setSelectedId (processor.getCurrentProgram() + 1, juce::dontSendNotification); }

    void selectBand (int band) { display.setSelectedBand (band); }

    EqDisplay::Analyzer analyzerSetting() const { return (EqDisplay::Analyzer) juce::jlimit (0, 2, (int) analyzerMode.value.getValue()); }

    void frame (const std::vector<float>& pre, const std::vector<float>& post, double sampleRate, float dt,
                BandEnergy<dsp::kNumBands>& energy)
    {
        updateEnergy (energy, sampleRate, dt);
        display.setFrame (pre, post, sampleRate, analyzerSetting());
        // Nothing live moves under the glass, so the blurred backdrop only needs taking again
        // when the background behind it changes.
        if (const auto key = display.staticKey(); key != backdropKey)
        {
            backdropKey = key;
            backdrop.capture (display);
            repaint();
        }

        const int channelMode = juce::roundToInt (param (state, ids::channels).convertFrom0to1 (param (state, ids::channels).getValue()));
        const bool linear = juce::roundToInt (param (state, ids::phase).convertFrom0to1 (param (state, ids::phase).getValue())) == 2;
        const auto page = (int) stripPageSetting.value.getValue() == 1 ? BandColumn::Page::dynamics : BandColumn::Page::eq;
        for (int b = 0; b < dsp::kNumBands; ++b)
            columns[(size_t) b]->update (page, channelMode, linear, b == display.getSelectedBand());

        // The side-chain note under the strip's page switch, redrawn only when it changes.
        const auto note = sideChainNote();
        if (note != sideChainText)
        {
            sideChainText = note;
            repaint (sideChainArea.getSmallestIntegerContainer());
        }

        updateLights();
        syncPresetMenu();
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        // Header text sits directly on the header glass.
        const auto headerArea = headerGlass.getGlassBoundsInParent().toFloat();
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (160.0f).reduced (0.0f, 9.0f), "Shape");

        g.setFont (Fonts::caption (9.5f));
        g.setColour (colours::textDim);
        g.drawText ("PHASE", phaseCaption, juce::Justification::centredRight, false);
        g.drawText ("CHANNELS", channelsCaption, juce::Justification::centredRight, false);
        g.drawText ("ANALYZER", analyzerCaption, juce::Justification::centred, false);

        if (sideChainText.isNotEmpty())
        {
            g.setFont (Fonts::get (10.5f, Fonts::Weight::medium));
            g.setColour (processor.ui.sideChainActive.load() ? colours::sidechain : colours::textDim);
            g.drawText (sideChainText, sideChainArea, juce::Justification::centredRight, false);
        }
    }

    void resized() override
    {
        // Full-bleed display; glass floats over it with a 10 px gutter.
        display.setBounds (getLocalBounds());

        headerGlass.setGlassBounds ({ 10, 10, 980, 44 });
        {
            auto h = headerGlass.getGlassBoundsInParent().reduced (14, 8);
            h.removeFromLeft (160);
            presets.setBounds (h.removeFromLeft (220).withSizeKeepingCentre (220, 28));
            phase.setBounds (h.removeFromRight (250).withSizeKeepingCentre (250, 26));
            phaseCaption = h.removeFromRight (56).toFloat().withTrimmedRight (10.0f);
            h.removeFromRight (8);
            channels.setBounds (h.removeFromRight (180).withSizeKeepingCentre (180, 26));
            channelsCaption = h.removeFromRight (84).toFloat().withTrimmedRight (10.0f);
        }

        // What is left between the header and the lower glass is the clear view of the display.
        display.setClearArea ({ 0.0f, 56.0f, 1000.0f, 352.0f });

        stripGlass.setGlassBounds ({ 10, 414, 868, 216 });
        {
            auto r = stripGlass.getGlassBoundsInParent().reduced (10, 6);
            auto top = r.removeFromTop (20);
            stripPage.setBounds (top.removeFromLeft (150).reduced (4, 0));
            sideChainArea = top.reduced (8, 0).toFloat();
            r.removeFromTop (2);
            const int w = r.getWidth() / dsp::kNumBands;
            for (auto& c : columns)
                c->setBounds (r.removeFromLeft (w));
        }

        outputGlass.setGlassBounds ({ 886, 414, 104, 216 });
        {
            auto r = outputGlass.getContentBounds();
            analyzer.setBounds (r.removeFromBottom (22).expanded (6, 0));
            analyzerCaption = r.removeFromBottom (18).toFloat();
            output.setBounds (r.reduced (0, 4));
        }
    }

private:
    //==============================================================================
    // Light that follows the music. Each band's colour glows under its column and, from the
    // display, up under the header at the band's frequency; its node and curve pulse with it. The
    // accent follows the output level under the output panel. Glass light is drawn into the small
    // blurred backdrop, so it costs a few gradients, not a recapture.
    struct Light
    {
        float value = 0.0f, average = 0.0f;

        /** `level` is 0..1. Hits stand out from the steady level: a sustained pad gives a soft glow,
            a kick or a snare a flash. Instant attack, a quarter-second fade, so it pulses with the beat. */
        void follow (float level, float dt)
        {
            average += (level - average) * (1.0f - std::exp (-dt / 0.6f));
            const float target = juce::jlimit (0.0f, 1.0f, 0.35f * level + 1.6f * juce::jmax (0.0f, level - average));
            value = target > value ? target : value + (target - value) * (1.0f - std::exp (-dt / 0.25f));
        }
    };

    static float levelOf (float peak, float floorDb, float topDb)
    {
        const float db = juce::Decibels::gainToDecibels (peak, -120.0f);
        return juce::jmap (juce::jlimit (floorDb, topDb, db), floorDb, topDb, 0.0f, 1.0f);
    }

    void updateEnergy (BandEnergy<dsp::kNumBands>& energy, double sampleRate, float dt)
    {
        using F = ids::Field;
        for (int b = 0; b < dsp::kNumBands; ++b)
        {
            auto& on = *state.getParameter (ids::band (b, F::on));
            auto& type = *state.getParameter (ids::band (b, F::type));
            auto& freq = *state.getParameter (ids::band (b, F::freq));
            energy.setBand (b, (dsp::FilterType) juce::roundToInt (type.convertFrom0to1 (type.getValue())),
                            freq.convertFrom0to1 (freq.getValue()), sampleRate);
            const float peak = energy.takePeak (b);
            bandLights[(size_t) b].follow (on.getValue() >= 0.5f ? levelOf (peak, -54.0f, -12.0f) : 0.0f, dt);
            energies[(size_t) b] = bandLights[(size_t) b].value;
        }
        outputLight.follow (levelOf (energy.takeFullPeak(), -48.0f, -6.0f), dt);

        // The display's own pulse works with solid panels too.
        std::array<float, dsp::kNumBands> moves {};
        for (int b = 0; b < dsp::kNumBands; ++b)
            moves[(size_t) b] = processor.ui.dynamicDb[(size_t) b].load (std::memory_order_relaxed);
        display.setDynamics (moves);
        display.setBandEnergy (energies);
        display.setOutputEnergy (outputLight.value);
    }

    /** A word about the side chain, for when a band listens to it. */
    juce::String sideChainNote() const
    {
        const auto mode = (dsp::PhaseMode) juce::roundToInt (param (state, ids::phase).convertFrom0to1 (param (state, ids::phase).getValue()));
        for (int b = 0; b < dsp::kNumBands; ++b)
        {
            auto plain = [&] (ids::Field f) { auto& p = param (state, ids::band (b, f)); return p.convertFrom0to1 (p.getValue()); };
            if (plain (ids::Field::on) >= 0.5f && plain (ids::Field::dynamic) >= 0.5f && juce::roundToInt (plain (ids::Field::key)) == 1
                && dsp::typeUsesGain ((dsp::FilterType) juce::roundToInt (plain (ids::Field::type))) && mode != dsp::PhaseMode::linear)
                // Logic sends silence until a source is chosen, so this can't tell whether one is.
                return processor.ui.sideChainActive.load() ? "Keyed by the side chain: pick its source in the plug-in header"
                                                           : "No side-chain input: the band listens to silence";
        }
        return {};
    }

    void updateLights()
    {
        using F = ids::Field;

        if (glass::prefersReducedTransparency())
            return; // solid panels: no light shows through them

        const auto out = outputGlass.getGlassBoundsInParent().toFloat();
        const auto header = headerGlass.getGlassBoundsInParent().toFloat();
        backdrop.relight ([&] (juce::Graphics& g)
        {
            auto light = [&] (juce::Point<float> c, float radius, juce::Colour colour, float amount)
            {
                if (amount < 0.004f)
                    return;
                juce::ColourGradient grad (colour.withAlpha (amount), c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true);
                grad.addColour (0.45, colour.withAlpha (amount * 0.45f)); // soft shoulder, no hard core
                g.setGradientFill (grad);
                g.fillEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c));
            };
            for (int b = 0; b < dsp::kNumBands; ++b)
            {
                // A dynamic band that is cutting turns amber, the suite's colour for gain reduction,
                // and glows with how deep it cuts as well as with the music.
                const float cut = juce::jlimit (0.0f, 1.0f, -processor.ui.dynamicDb[(size_t) b].load (std::memory_order_relaxed) / 6.0f);
                const auto colour = bandColour (b).interpolatedWith (colours::reduction, cut);
                const float energy = juce::jmax (bandLights[(size_t) b].value, 0.7f * cut);
                const auto col = columns[(size_t) b]->getBounds().toFloat();
                light ({ col.getCentreX(), col.getBottom() - 10.0f }, 135.0f, colour, 0.58f * energy);

                // Rising from the band's place on the display into the header.
                auto& freq = *state.getParameter (ids::band (b, F::freq));
                const float x = juce::jlimit (header.getX() + 20.0f, header.getRight() - 20.0f,
                                              (float) display.getX() + display.xForFreq (freq.convertFrom0to1 (freq.getValue())));
                light ({ x, header.getBottom() + 4.0f }, 100.0f, colour, 0.54f * energy);
            }
            light ({ out.getCentreX(), out.getBottom() - 20.0f }, 145.0f, colours::accent, 0.58f * outputLight.value);
        });

        for (auto* glass : { &headerGlass, &stripGlass, &outputGlass })
            glass->repaint();
    }

    TideShapeProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    PropertySync displayRange, analyzerMode, stripPageSetting;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    EqDisplay display;
    tide::GlassPanel headerGlass, stripGlass, outputGlass;

    juce::ComboBox presets;
    tide::Segmented phase, channels;
    tide::Knob output;
    ViewSwitch analyzer, stripPage;
    std::vector<std::unique_ptr<BandColumn>> columns;

    juce::Rectangle<float> phaseCaption, channelsCaption, analyzerCaption, sideChainArea;
    juce::String sideChainText;
    std::array<Light, dsp::kNumBands> bandLights;
    std::array<float, dsp::kNumBands> energies {};
    Light outputLight;
};

//==============================================================================
TideShapeEditor::TideShapeEditor (TideShapeProcessor& p)
    : juce::AudioProcessorEditor (p),
      shapeProcessor (p),
      vblank (this, [this] { advanceFrame (juce::Time::getMillisecondCounterHiRes() * 0.001); })
{
    postAnalyser.onSamples = [this] (const float* samples, int n) { bandEnergy.process (samples, n); };
    // Read the saved size first: applying the resize limits below calls resized(), which stores the width.
    const int savedWidth = (int) shapeProcessor.state.state.getProperty (uiWidthProperty, kBaseWidth);

    setLookAndFeel (&lookAndFeel);
    content = std::make_unique<Content> (p);
    addAndMakeVisible (*content);

    constexpr double aspect = (double) kBaseWidth / (double) kBaseHeight;
    setResizable (true, true);
    setResizeLimits (kBaseWidth * 3 / 4, kBaseHeight * 3 / 4, kBaseWidth * 2, kBaseHeight * 2);
    if (auto* constrainer = getConstrainer())
        constrainer->setFixedAspectRatio (aspect);

    const int width = juce::jlimit (kBaseWidth * 3 / 4, kBaseWidth * 2, savedWidth);
    setSize (width, juce::roundToInt (width / aspect));

    shapeProcessor.ui.enabled = true;
    lastFrameTime = juce::Time::getMillisecondCounterHiRes() * 0.001;
}

TideShapeEditor::~TideShapeEditor()
{
    shapeProcessor.ui.enabled = false;
    setLookAndFeel (nullptr);
}

void TideShapeEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colours::black); }

void TideShapeEditor::resized()
{
    const float scale = (float) getWidth() / (float) kBaseWidth;
    content->setBounds (0, 0, kBaseWidth, kBaseHeight);
    content->setTransform (juce::AffineTransform::scale (scale));
    shapeProcessor.state.state.setProperty (uiWidthProperty, getWidth(), nullptr);
}

void TideShapeEditor::selectBand (int band)
{
    if (content != nullptr)
        content->selectBand (band);
}

void TideShapeEditor::advanceFrame (double now)
{
    if (content == nullptr)
        return;

    const auto dt = (float) juce::jlimit (0.0, 0.1, now - lastFrameTime);
    lastFrameTime = now;

    const double sr = shapeProcessor.ui.sampleRate.load();
    preAnalyser.update (shapeProcessor.ui.pre, sr, dt);
    postAnalyser.update (shapeProcessor.ui.post, sr, dt);
    content->frame (preAnalyser.getLevels(), postAnalyser.getLevels(), sr, dt, bandEnergy);
}
} // namespace tide::shape
