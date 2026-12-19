// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginEditor.h"
#include "Presets.h"
#include "ui/StereoAnalyser.h"
#include "ui/StereoMap.h"

namespace tide::width
{
namespace
{
    const juce::Identifier uiWidthProperty { "uiWidth" };

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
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
} // namespace

//==============================================================================
class TideWidthEditor::Content final : public juce::Component
{
public:
    explicit Content (TideWidthProcessor& p)
        : processor (p),
          state (p.state),
          reader (p.state),
          view (p.state),
          headerGlass (backdrop, {}, style (18.0f)),
          bandsGlass (backdrop, "Bands", style (18.0f)),
          stereoGlass (backdrop, "Stereo", style (18.0f)),
          bandCount (param (state, ids::bands), { "1", "2", "3", "4" }),
          balance (param (state, ids::balance), "Mid / Side"),
          monoFreq (param (state, ids::monoFreq), "Mono Below"),
          output (param (state, ids::output), "Output"),
          mono (param (state, ids::mono), "Bass mono")
    {
        for (int b = 0; b < dsp::kMaxBands; ++b)
        {
            widths[(size_t) b] = std::make_unique<tide::Knob> (param (state, ids::width[b]), "Width");
            pans[(size_t) b] = std::make_unique<tide::Knob> (param (state, ids::pan[b]), "Pan");
            widths[(size_t) b]->setArcOrigin (100.0f);
            pans[(size_t) b]->setArcOrigin (0.0f);
            widths[(size_t) b]->getSlider().setTooltip ("How wide band " + juce::String (b + 1) + " is: 0 % is mono, 100 % unchanged, "
                                                        "200 % twice the side.");
            pans[(size_t) b]->getSlider().setTooltip ("Moves band " + juce::String (b + 1) + " left or right. It moves the sound "
                                                      "across instead of turning one side down, so the mono sum stays the same.");
        }

        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (view);
        for (auto* glass : { &headerGlass, &bandsGlass, &stereoGlass })
            addAndMakeVisible (glass);

        std::vector<juce::Component*> controls { &presets, &bandCount, &balance, &monoFreq, &output, &mono };
        for (int b = 0; b < dsp::kMaxBands; ++b)
        {
            controls.push_back (widths[(size_t) b].get());
            controls.push_back (pans[(size_t) b].get());
        }
        for (auto* c : controls)
        {
            addAndMakeVisible (c);
            // The glass under the controls redraws every frame; cache the controls themselves so
            // only the ones that changed are re-rendered.
            c->setBufferedToImage (true);
        }
        balance.setArcOrigin (0.0f);
        output.setArcOrigin (0.0f);

        bandCount.setTooltip ("How many bands the stereo field is split into. Drag the lines between them on the map.");
        balance.getSlider().setTooltip ("Turns the mid (the centre) or the side (the difference between left and right) down.");
        monoFreq.getSlider().setTooltip ("With bass mono on, everything below this frequency is folded to mono.");
        mono.setTooltip ("Folds the lows to mono, so the bass stays centred and nothing cancels on mono speakers.");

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

    void frame (float dt)
    {
        const auto params = reader.read();
        auto& ui = processor.ui;
        analyser.update (ui.output, ui.sampleRate.load(), dt);
        const bool monoInput = ui.monoInput.load();
        view.setFrame (params, analyser, monoInput);

        // Nothing live moves under the glass, so the blurred backdrop only needs taking again
        // when the background behind it changes.
        if (const auto key = view.staticKey(); key != backdropKey)
        {
            backdropKey = key;
            backdrop.capture (view);
            repaint();
        }
        updateLights (dt);

        // Bands past the count do nothing: their controls step back.
        if (params.numBands != shownBands)
        {
            shownBands = params.numBands;
            for (int b = 0; b < dsp::kMaxBands; ++b)
                for (auto* k : { widths[(size_t) b].get(), pans[(size_t) b].get() })
                {
                    k->setEnabled (b < shownBands);
                    k->setAlpha (b < shownBands ? 1.0f : 0.35f);
                }
        }
        // Band captions (with their ranges) and the header's correlation.
        const auto status = std::make_tuple (params.numBands, analyser.hasSignal (kMinFreq, kMaxFreq),
                                             juce::roundToInt (analyser.correlation (kMinFreq, kMaxFreq) * 50.0f), monoInput,
                                             juce::String (params.crossoverHz[0], 0) + juce::String (params.crossoverHz[1], 0) + juce::String (params.crossoverHz[2], 0));
        if (status != shownStatus)
        {
            shownStatus = status;
            correlation = analyser.correlation (kMinFreq, kMaxFreq);
            hasSignal = analyser.hasSignal (kMinFreq, kMaxFreq);
            monoIn = monoInput;
            shownParams = params;
            repaint (statusArea.toNearestInt());
            repaint (bandsGlass.getContentBounds());
        }
        syncPresetMenu();
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        // Header text sits directly on the header glass.
        const auto headerArea = headerGlass.getGlassBoundsInParent().toFloat();
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (200.0f).reduced (0.0f, 9.0f), "Width");

        // Overall correlation: a small meter and its value, or why there is nothing to widen.
        g.setFont (Fonts::get (11.0f));
        auto area = statusArea;
        if (monoIn)
        {
            g.setColour (colours::textDim);
            g.drawText ("Mono input: nothing to widen, but pan still places each band", area, juce::Justification::centredLeft, false);
        }
        else
        {
            g.setColour (colours::textDim);
            g.drawText ("Correlation", area.removeFromLeft (70.0f), juce::Justification::centredLeft, false);
            auto meter = area.removeFromLeft (120.0f).withSizeKeepingCentre (120.0f, 4.0f);
            g.setColour (colours::track);
            g.fillRoundedRectangle (meter, 2.0f);
            g.setColour (colours::gridStrong.withMultipliedAlpha (2.0f));
            g.fillRect (juce::Rectangle<float> (meter.getCentreX() - 0.5f, meter.getY() - 3.0f, 1.0f, 10.0f));
            if (hasSignal)
            {
                const auto colour = correlation < 0.0f ? colours::warning : colours::accent;
                const float x = juce::jmap (correlation, -1.0f, 1.0f, meter.getX(), meter.getRight());
                g.setColour (colour.withAlpha (0.55f));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (x, meter.getCentreX()), meter.getY(),
                                                                        juce::jmax (x, meter.getCentreX()), meter.getBottom()));
                g.setColour (colour);
                g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ x, meter.getCentreY() }));
                g.drawText ((correlation >= 0.0f ? "+" : "") + juce::String (correlation, 2), area.withTrimmedLeft (10.0f),
                            juce::Justification::centredLeft, false);
                if (correlation < 0.0f)
                {
                    g.setColour (colours::textDim);
                    g.drawText ("cancels in mono", area.withTrimmedLeft (52.0f), juce::Justification::centredLeft, false);
                }
            }
        }

        // Each band's column: its number and range, above its knobs.
        g.setFont (Fonts::get (10.5f, Fonts::Weight::medium));
        for (int b = 0; b < dsp::kMaxBands; ++b)
        {
            const bool used = b < shownParams.numBands;
            const auto [lo, hi] = StereoMap::bandRange (shownParams, juce::jmin (b, shownParams.numBands - 1));
            const auto text = used ? juce::String (b + 1) + "   " + formatFrequency (lo) + " – " + formatFrequency (hi)
                                   : juce::String (b + 1) + "   not in use";
            g.setColour (used ? colours::textDim : colours::textFaint);
            g.drawText (text, bandCaptions[(size_t) b], juce::Justification::centred, false);
        }
    }

    void resized() override
    {
        // Full-bleed display; glass floats over it with a 10 px gutter.
        view.setBounds (getLocalBounds());

        headerGlass.setGlassBounds ({ 10, 10, 980, 44 });
        {
            auto h = headerGlass.getGlassBoundsInParent().reduced (14, 8);
            presets.setBounds (h.withTrimmedLeft (170).withWidth (250).withSizeKeepingCentre (250, 28));
            statusArea = juce::Rectangle<float> ((float) presets.getRight() + 24.0f, (float) h.getY(),
                                                 (float) (h.getRight() - presets.getRight() - 24), (float) h.getHeight());
        }

        // What is left between the header and the lower glass is the clear view of the field.
        view.setClearArea ({ 0.0f, 56.0f, 1000.0f, 362.0f });

        bandsGlass.setGlassBounds ({ 10, 424, 604, 206 });
        stereoGlass.setGlassBounds ({ 622, 424, 368, 206 });
        bandCount.setBounds (bandsGlass.getCaptionBounds().removeFromRight (128).withSizeKeepingCentre (128, 22));
        mono.setBounds (stereoGlass.getCaptionBounds().removeFromRight (100).withSizeKeepingCentre (100, 20));

        auto bands = bandsGlass.getContentBounds();
        const int w = bands.getWidth() / dsp::kMaxBands;
        for (int b = 0; b < dsp::kMaxBands; ++b)
        {
            auto column = bands.removeFromLeft (w);
            bandCaptions[(size_t) b] = column.removeFromTop (16).toFloat();
            row (column, { widths[(size_t) b].get(), pans[(size_t) b].get() }, 0);
        }
        row (stereoGlass.getContentBounds().withTrimmedTop (16), { &balance, &monoFreq, &output }, 4);
    }

private:
    static void row (juce::Rectangle<int> area, std::initializer_list<tide::Knob*> knobs, int gap)
    {
        const int w = area.getWidth() / (int) knobs.size();
        for (auto* k : knobs)
            k->setBounds (area.removeFromLeft (w).reduced (gap, 0));
    }

    //==============================================================================
    // Light behind the glass follows the stereo spread: lights across the window at the positions
    // the sound comes from, brightest where most of the energy sits, so a narrow mix lights the
    // middle and a wide one the whole width. Drawn into the small blurred backdrop, so it costs a
    // couple of dozen gradients on a quarter-size image, not a recapture.
    struct Light
    {
        float value = 0.0f;
        void follow (float target, float dt)
        {
            const float tau = target > value ? 0.04f : 0.25f; // quick to light, slower to fade
            value += (target - value) * (1.0f - std::exp (-dt / tau));
        }
    };
    static constexpr int kNumLights = 17;

    void updateLights (float dt)
    {
        constexpr int perLight = StereoAnalyser::kColumns / (kNumLights - 1);
        for (int i = 0; i < kNumLights; ++i)
        {
            const int centre = juce::jmin (StereoAnalyser::kColumns - 1, i * perLight);
            float level = 0.0f;
            for (int c = juce::jmax (0, centre - perLight / 2); c <= juce::jmin (StereoAnalyser::kColumns - 1, centre + perLight / 2); ++c)
                level = juce::jmax (level, analyser.columnLevel (c));
            lights[(size_t) i].follow (level * level, dt);
        }

        if (glass::prefersReducedTransparency())
            return; // solid panels: nothing would show

        const float top = (float) bandsGlass.getGlassBoundsInParent().getY() + 14.0f;
        const float bottom = (float) bandsGlass.getGlassBoundsInParent().getBottom() - 16.0f;
        backdrop.relight ([&] (juce::Graphics& g)
        {
            auto light = [&] (juce::Point<float> c, float radius, float amount)
            {
                if (amount < 0.004f)
                    return;
                juce::ColourGradient grad (colours::accent.withAlpha (amount), c.x, c.y, colours::accent.withAlpha (0.0f), c.x + radius, c.y, true);
                grad.addColour (0.45, colours::accent.withAlpha (amount * 0.45f)); // soft shoulder, no hard core
                g.setGradientFill (grad);
                g.fillEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c));
            };
            for (int i = 0; i < kNumLights; ++i)
            {
                const float pos = -1.0f + 2.0f * (float) i / (float) (kNumLights - 1);
                const float x = view.xForPosition (pos);
                light ({ x, top }, 80.0f, 0.50f * lights[(size_t) i].value);
                light ({ x, bottom }, 70.0f, 0.25f * lights[(size_t) i].value);
            }
        });

        for (auto* glass : { &bandsGlass, &stereoGlass })
            glass->repaint();
    }

    TideWidthProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    ParameterReader reader;
    StereoAnalyser analyser;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    StereoMap view;
    tide::GlassPanel headerGlass, bandsGlass, stereoGlass;

    juce::ComboBox presets;
    tide::Segmented bandCount;
    std::array<std::unique_ptr<tide::Knob>, dsp::kMaxBands> widths, pans;
    tide::Knob balance, monoFreq, output;
    tide::PowerButton mono;
    std::array<juce::Rectangle<float>, dsp::kMaxBands> bandCaptions;

    std::array<Light, kNumLights> lights;
    juce::Rectangle<float> statusArea;
    int shownBands = -1;
    std::tuple<int, bool, int, bool, juce::String> shownStatus { -1, false, 0, false, {} };
    dsp::EngineParams shownParams;
    float correlation = 1.0f;
    bool hasSignal = false, monoIn = false;
};

//==============================================================================
TideWidthEditor::TideWidthEditor (TideWidthProcessor& p)
    : juce::AudioProcessorEditor (p),
      widthProcessor (p),
      vblank (this, [this] { advanceFrame (juce::Time::getMillisecondCounterHiRes() * 0.001); })
{
    // Read the saved size first: applying the resize limits below calls resized(), which stores the width.
    const int savedWidth = (int) widthProcessor.state.state.getProperty (uiWidthProperty, kBaseWidth);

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

    lastFrameTime = juce::Time::getMillisecondCounterHiRes() * 0.001;
}

TideWidthEditor::~TideWidthEditor() { setLookAndFeel (nullptr); }

void TideWidthEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colours::black); }

void TideWidthEditor::resized()
{
    const float scale = (float) getWidth() / (float) kBaseWidth;
    content->setBounds (0, 0, kBaseWidth, kBaseHeight);
    content->setTransform (juce::AffineTransform::scale (scale));
    widthProcessor.state.state.setProperty (uiWidthProperty, getWidth(), nullptr);
}

void TideWidthEditor::advanceFrame (double now)
{
    if (content == nullptr)
        return;

    const auto dt = (float) juce::jlimit (0.0, 0.1, now - lastFrameTime);
    lastFrameTime = now;
    content->frame (dt);
}
} // namespace tide::width
