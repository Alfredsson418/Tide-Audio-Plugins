// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginEditor.h"
#include "Presets.h"
#include "ui/EchoView.h"
#include "ui/PanelDisplays.h"

#include <array>

namespace tide::echo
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

    /** The input level over the last seconds, at a fixed rate, so the editor can tell how loud
        the signal was when each repeat now sounding went into the delay. */
    class LevelHistory
    {
    public:
        static constexpr float kRate = 200.0f;

        void push (float db, float dt)
        {
            pending += dt * kRate;
            for (; pending >= 1.0f; pending -= 1.0f)
            {
                head = (head + 1) % (int) ring.size();
                ring[(size_t) head] = db;
            }
        }

        /** Loudest level within a few milliseconds of `secondsAgo`. */
        float at (float secondsAgo) const
        {
            const int back = juce::jlimit (0, (int) ring.size() - 3, juce::roundToInt (secondsAgo * kRate));
            float db = -120.0f;
            for (int i = back - 1; i <= back + 1; ++i)
                db = juce::jmax (db, ring[(size_t) ((head - juce::jmax (0, i) + (int) ring.size()) % (int) ring.size())]);
            return db;
        }

    private:
        std::array<float, (size_t) (kRate * 13.0f)> ring = [] { std::array<float, (size_t) (kRate * 13.0f)> a {}; a.fill (-120.0f); return a; }();
        int head = 0;
        float pending = 0.0f;
    };
} // namespace

//==============================================================================
class TideEchoEditor::Content final : public juce::Component
{
public:
    explicit Content (TideEchoProcessor& p)
        : processor (p),
          state (p.state),
          reader (p.state),
          view (state),
          headerGlass (backdrop, {}, style (18.0f)),
          timeGlass (backdrop, "Time", style (18.0f)),
          feedbackGlass (backdrop, "Feedback", style (18.0f)),
          duckGlass (backdrop, "Ducking", style (18.0f)),
          outputGlass (backdrop, "Out", style (18.0f)),
          sync (param (state, ids::sync), "Sync"),
          time (param (state, ids::time), "Time"),
          note (param (state, ids::note), "Note"),
          offset (param (state, ids::offset), "Offset"),
          mode (param (state, ids::mode), { "Stereo", "Ping-Pong" }),
          feedback (param (state, ids::feedback), "Feedback"),
          lowCutOn (param (state, ids::lowCutOn), "Low Cut"),
          lowCut (param (state, ids::lowCut), "Low Cut"),
          highCutOn (param (state, ids::highCutOn), "High Cut"),
          highCut (param (state, ids::highCut), "High Cut"),
          duck (param (state, ids::duck), "Duck", colours::reduction),
          duckThreshold (param (state, ids::duckThreshold), "Threshold", colours::reduction),
          duckRelease (param (state, ids::duckRelease), "Release", colours::reduction),
          keySource (param (state, ids::keySource), { "Input", "Side Chain" }, colours::sidechain),
          duckHistory (param (state, ids::duckThreshold)),
          width (param (state, ids::width), "Width"),
          mix (param (state, ids::mix), "Mix")
    {
        // Z-order: the display at the back, glass over it, controls on the glass.
        addAndMakeVisible (view);
        for (auto* glass : { &headerGlass, &timeGlass, &feedbackGlass, &duckGlass, &outputGlass })
            addAndMakeVisible (glass);

        const std::initializer_list<juce::Component*> controls { &presets, &keySource, &sync, &time, &note, &offset, &mode,
                                                                 &curve, &feedback, &lowCutOn, &lowCut, &highCutOn, &highCut,
                                                                 &duck, &duckThreshold, &duckRelease, &duckHistory, &width, &mix };
        for (auto* c : controls)
            addAndMakeVisible (c);

        // The glass under the controls redraws every frame; cache the controls themselves so only
        // the ones that changed are re-rendered.
        for (auto* c : controls)
            if (c != &duckHistory)
                c->setBufferedToImage (true);

        for (auto* k : { &lowCut, &highCut })
            k->setCaptionVisible (false);

        sync.setTooltip ("Follow the song's tempo with a note value, or set the time freely in ms.");
        offset.getSlider().setTooltip ("Moves the right channel's repeats later (+) or earlier (-) than the left's.");
        mode.setTooltip ("Stereo: each side repeats on its own. Ping-Pong: the repeats bounce from left to right.");
        feedback.getSlider().setTooltip ("How much of each repeat comes back as the next one.");
        lowCutOn.setTooltip ("Thins every repeat a little more than the last.");
        highCutOn.setTooltip ("Darkens every repeat a little more than the last.");
        duck.getSlider().setTooltip ("How far the repeats drop while the key is playing, so they fill the gaps instead of the phrase.");
        duckThreshold.getSlider().setTooltip ("Key level where ducking starts; full depth is reached 12 dB above it.");
        duckRelease.getSlider().setTooltip ("How quickly the repeats come back once the key stops.");
        keySource.setTooltip ("Duck under this plug-in's own input, or under the track routed to its side chain.");
        width.getSlider().setTooltip ("Stereo width of the repeats: 0 % puts them in the middle.");
        mix.getSlider().setTooltip ("Dry stays at full level up to 50 %, the repeats are at full level from 50 %.");

        const auto& factory = getFactoryPresets();
        for (int i = 0; i < (int) factory.size(); ++i)
            presets.addItem (factory[(size_t) i].name, i + 1);
        presets.setTitle ("Factory presets");
        presets.setTooltip ("Factory presets. Save your own with the host's preset menu.");
        presets.onChange = [this] {
            const int index = presets.getSelectedId() - 1;
            if (index >= 0 && index != processor.getCurrentProgram())
                processor.setCurrentProgram (index);
        };
        syncPresetMenu();
    }

    void syncPresetMenu() { presets.setSelectedId (processor.getCurrentProgram() + 1, juce::dontSendNotification); }

    void frame (float inputDb, float wetDb, float wetRiseDb, float duckDb, float keyDb, float dt)
    {
        const auto params = reader.read (processor.ui.bpm.load());
        time.setVisible (! params.sync);
        note.setVisible (params.sync);

        history.push (inputDb, dt);
        const auto& taps = view.getTaps();
        tapLights.resize (taps.size());
        tapLevels.resize (taps.size());
        // A repeat sounds as loud as the input was when it went in, minus what the loop has taken off.
        // Its light flashes as the repeat starts (where the input rose then) and fades quickly, so
        // each repeat stands out from the one before; held notes keep only a faint glow.
        float dryGain, wetGain;
        dsp::Engine::mixGains (params.mix, dryGain, wetGain);
        const float outDb = juce::Decibels::gainToDecibels (wetGain, -120.0f) - duckDb;
        for (size_t i = 0; i < taps.size(); ++i)
        {
            const float in = history.at (taps[i].seconds);
            const float rise = in - history.at (taps[i].seconds + kOnsetSeconds);
            const float db = in + juce::Decibels::gainToDecibels (taps[i].gain, -120.0f) + outDb;
            const float level = juce::jmap (juce::jlimit (-60.0f, -12.0f, db), -60.0f, -12.0f, 0.0f, 1.0f);
            const float onset = juce::jlimit (0.0f, 1.0f, rise / kOnsetDb);
            tapLevels[i].follow (level * (kHeldGlow + (1.0f - kHeldGlow) * onset), dt, kTapReleaseSeconds);
            tapLights[i] = tapLevels[i].value;
        }
        view.setFrame (params, tapLights, wetRiseDb, dt);
        curve.setParams (params);

        // Nothing live moves under the glass, so the blurred backdrop only needs taking again
        // when the background behind it changes.
        if (const auto key = view.staticKey(); key != backdropKey)
        {
            backdropKey = key;
            backdrop.capture (view);
            repaint();
        }
        updateLights (params, wetDb, duckDb, keyDb, dt);
        duckHistory.update (duckDb, keyDb, params.external, dt);

        const auto status = [&] {
            if (params.external)
                return ! processor.ui.externalAvailable.load() ? Status::noBus : (keyDb > -60.0f ? Status::keyOk : Status::keySilent);
            return params.duckDb > 0.0f ? Status::input : Status::off;
        }();
        if (status != keyStatus)
        {
            keyStatus = status;
            repaint (statusArea.toNearestInt());
        }
        syncPresetMenu();
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        // Header text sits directly on the header glass.
        const auto headerArea = headerGlass.getGlassBoundsInParent().toFloat();
        paint::wordmark (g, headerArea.withTrimmedLeft (22.0f).withWidth (200.0f).reduced (0.0f, 9.0f), "Echo");

        g.setFont (Fonts::caption (9.5f));
        g.setColour (colours::textDim);
        g.drawText ("DUCK UNDER", sourceCaption, juce::Justification::centredRight, false);

        const auto led = statusArea.withSizeKeepingCentre (7.0f, 7.0f).withX (statusArea.getX());
        const auto [ledColour, label] = [&]() -> std::pair<juce::Colour, const char*> {
            switch (keyStatus)
            {
                case Status::keyOk:     return { colours::sidechain, "Key signal" };
                case Status::keySilent: return { colours::textFaint, "No key signal" };
                case Status::noBus:     return { colours::warning, "Pick a side chain in the host" };
                case Status::input:     return { colours::reduction, "Ducks under the input" };
                case Status::off:       break;
            }
            return { colours::textFaint, "Ducking off" };
        }();
        g.setColour (ledColour.withAlpha (0.35f));
        g.fillEllipse (led.expanded (2.5f));
        g.setColour (ledColour);
        g.fillEllipse (led);
        g.setColour (colours::textDim);
        g.setFont (Fonts::get (11.0f));
        g.drawText (label, statusArea.withTrimmedLeft (13.0f), juce::Justification::centredLeft, false);
    }

    void resized() override
    {
        // Full-bleed display; glass floats over it with a 10 px gutter.
        view.setBounds (getLocalBounds());

        headerGlass.setGlassBounds ({ 10, 10, 980, 44 });
        {
            auto h = headerGlass.getGlassBoundsInParent().reduced (14, 8);
            // Presets sit next to the wordmark, leaving the status line room for its longest message.
            presets.setBounds (h.withTrimmedLeft (170).withWidth (250).withSizeKeepingCentre (250, 28));
            keySource.setBounds (h.removeFromRight (176).withSizeKeepingCentre (176, 26));
            sourceCaption = h.removeFromRight (86).toFloat().withTrimmedRight (10.0f);
            statusArea = juce::Rectangle<float> ((float) presets.getRight() + 24.0f, (float) h.getY(), sourceCaption.getX() - (float) presets.getRight() - 24.0f, (float) h.getHeight());
        }

        // What is left between the header and the lower glass is the clear view of the repeats.
        view.setClearArea ({ 0.0f, 56.0f, 1000.0f, 360.0f });

        timeGlass.setGlassBounds ({ 10, 424, 280, 206 });
        feedbackGlass.setGlassBounds ({ 298, 424, 330, 206 });
        duckGlass.setGlassBounds ({ 636, 424, 268, 206 });
        outputGlass.setGlassBounds ({ 912, 424, 78, 206 });
        layoutTime (timeGlass.getContentBounds());
        layoutFeedback (feedbackGlass.getContentBounds());
        layoutDucking (duckGlass.getContentBounds());
        layoutOutput (outputGlass.getContentBounds());
    }

private:
    enum class Status { off, input, keyOk, keySilent, noBus };

    static glass::SurfaceStyle style (float cornerRadius)
    {
        glass::SurfaceStyle s;
        s.cornerRadius = cornerRadius;
        return s;
    }

    void layoutTime (juce::Rectangle<int> area)
    {
        sync.setBounds (timeGlass.getCaptionBounds().removeFromRight (64).withSizeKeepingCentre (64, 20));
        mode.setBounds (area.removeFromBottom (26).reduced (12, 0));
        area.removeFromBottom (8);
        const int w = area.getWidth() / 2;
        const auto left = area.removeFromLeft (w).reduced (4, 0);
        time.setBounds (left);
        note.setBounds (left);
        offset.setBounds (area.reduced (4, 0));
    }

    void layoutFeedback (juce::Rectangle<int> area)
    {
        curve.setBounds (area.removeFromTop (54).reduced (4, 0));
        area.removeFromTop (6);
        const int w = area.getWidth() / 3;
        // Line the Feedback dial up with the filter dials: their 22 px switch row vs. its 15 px caption.
        feedback.setBounds (area.removeFromLeft (w).withTrimmedTop (22 - 15));
        auto column = [] (juce::Rectangle<int> col, tide::PowerButton& on, tide::Knob& knob)
        {
            on.setBounds (col.removeFromTop (22).reduced (6, 0));
            knob.setBounds (col);
        };
        column (area.removeFromLeft (w), lowCutOn, lowCut);
        column (area, highCutOn, highCut);
    }

    void layoutDucking (juce::Rectangle<int> area)
    {
        // Like the Feedback panel: its display on top, the dials lined up with Feedback's.
        duckHistory.setBounds (area.removeFromTop (54).reduced (4, 0));
        area.removeFromTop (6);
        area.removeFromTop (22 - 15);
        const int w = area.getWidth() / 3;
        duck.setBounds (area.removeFromLeft (w).reduced (2, 0));
        duckThreshold.setBounds (area.removeFromLeft (w).reduced (2, 0));
        duckRelease.setBounds (area.reduced (2, 0));
    }

    void layoutOutput (juce::Rectangle<int> area)
    {
        width.setBounds (area.removeFromTop (area.getHeight() / 2));
        mix.setBounds (area);
    }

    //==============================================================================
    // Light behind the glass: each repeat lights the glass below its place on the timeline as it
    // sounds, in the accent, fading with the feedback; amber swells with the ducking under the
    // Ducking panel, violet with the key when the side chain is the key. Drawn into the small
    // blurred backdrop, so it costs a few gradients on a quarter-size image, not a recapture.
    static constexpr float kOnsetSeconds = 0.06f;      // a repeat's rise is measured over this
    static constexpr float kOnsetDb = 9.0f;            // a rise this big lights it fully
    static constexpr float kHeldGlow = 0.2f;           // what a held note keeps
    static constexpr float kTapReleaseSeconds = 0.12f;

    struct Light
    {
        float value = 0.0f;
        void follow (float target, float dt, float releaseSeconds = 0.30f)
        {
            const float tau = target > value ? 0.025f : releaseSeconds; // flash on, fade like a breath
            value += (target - value) * (1.0f - std::exp (-dt / tau));
        }
    };

    void updateLights (const dsp::EngineParams& params, float wetDb, float duckDb, float keyDb, float dt)
    {
        if (glass::prefersReducedTransparency())
            return; // solid panels: nothing would show

        duckLight.follow (std::pow (juce::jlimit (0.0f, 1.0f, duckDb / 18.0f), 0.7f), dt);
        keyLight.follow (params.external ? juce::jmap (juce::jlimit (-54.0f, -6.0f, keyDb), -54.0f, -6.0f, 0.0f, 1.0f) : 0.0f, dt);
        wetLight.follow (juce::jmap (juce::jlimit (-60.0f, -12.0f, wetDb), -60.0f, -12.0f, 0.0f, 1.0f), dt);

        const auto dk = duckGlass.getGlassBoundsInParent().toFloat();
        const auto out = outputGlass.getGlassBoundsInParent().toFloat();
        const float panelTop = (float) timeGlass.getGlassBoundsInParent().getY();
        const auto& taps = view.getTaps();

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
            // The repeats, below their place on the timeline; the right channel's sit a little lower.
            for (size_t i = 0; i < taps.size() && i < tapLights.size(); ++i)
                if (const float x = (float) view.getX() + view.xForSeconds (taps[i].seconds); x < (float) getWidth() + 60.0f)
                    light ({ x, panelTop + (taps[i].channel == 0 ? 40.0f : 90.0f) }, 120.0f, colours::accent, 0.65f * tapLights[i]);
            light ({ out.getCentreX(), out.getCentreY() + 20.0f }, 110.0f, colours::accent, 0.40f * wetLight.value);
            light ({ dk.getCentreX() - 50.0f, dk.getCentreY() + 30.0f }, 200.0f, colours::sidechain, 0.50f * keyLight.value);
            light ({ dk.getCentreX() + 20.0f, dk.getCentreY() + 10.0f }, 220.0f, colours::reduction, 0.60f * duckLight.value);
        });

        for (auto* glass : { &timeGlass, &feedbackGlass, &duckGlass, &outputGlass })
            glass->repaint();
    }

    TideEchoProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    ParameterReader reader;

    glass::Backdrop backdrop; // before the panels, which hold a reference to it
    juce::String backdropKey;
    EchoView view;
    tide::GlassPanel headerGlass, timeGlass, feedbackGlass, duckGlass, outputGlass;

    juce::ComboBox presets;
    tide::PowerButton sync;
    tide::Knob time, note, offset;
    tide::Segmented mode;
    FilterCurve curve;
    tide::Knob feedback;
    tide::PowerButton lowCutOn;
    tide::Knob lowCut;
    tide::PowerButton highCutOn;
    tide::Knob highCut;
    tide::Knob duck, duckThreshold, duckRelease;
    tide::Segmented keySource;
    DuckHistory duckHistory;
    tide::Knob width, mix;

    LevelHistory history;
    std::vector<Light> tapLevels;
    std::vector<float> tapLights;
    Light duckLight, keyLight, wetLight;

    juce::Rectangle<float> sourceCaption, statusArea;
    Status keyStatus = Status::off;
};

//==============================================================================
TideEchoEditor::TideEchoEditor (TideEchoProcessor& p)
    : juce::AudioProcessorEditor (p),
      echoProcessor (p),
      vblank (this, [this] { advanceFrame (juce::Time::getMillisecondCounterHiRes() * 0.001); })
{
    // Read the saved size first: applying the resize limits below calls resized(), which stores the width.
    const int savedWidth = (int) echoProcessor.state.state.getProperty (uiWidthProperty, kBaseWidth);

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

TideEchoEditor::~TideEchoEditor() { setLookAndFeel (nullptr); }

void TideEchoEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colours::black); }

void TideEchoEditor::resized()
{
    const float scale = (float) getWidth() / (float) kBaseWidth;
    content->setBounds (0, 0, kBaseWidth, kBaseHeight);
    content->setTransform (juce::AffineTransform::scale (scale));
    echoProcessor.state.state.setProperty (uiWidthProperty, getWidth(), nullptr);
}

void TideEchoEditor::advanceFrame (double now)
{
    if (content == nullptr)
        return;

    const auto dt = (float) juce::jlimit (0.0, 0.1, now - lastFrameTime);
    lastFrameTime = now;

    // Read the maxima since the last frame. If no block has been processed since then they are
    // just the reset values, not real silence, so keep showing the previous frame's values.
    auto& ui = echoProcessor.ui;
    const auto blocks = ui.blocksProcessed.load (std::memory_order_acquire);
    const float duck = ui.duckDb.exchange (0.0f);
    const float key = ui.keyDb.exchange (-120.0f);
    const float input = ui.inputDb.exchange (-120.0f);
    const float wet = ui.wetDb.exchange (-120.0f);
    const float wetRise = ui.wetRiseDb.exchange (0.0f); // an event, not a level: never held over
    const bool fresh = blocks != lastBlockCount || duck > 0.0f || key > -120.0f || input > -120.0f || wet > -120.0f;
    lastBlockCount = blocks;

    if (fresh)
    {
        heldDuck = duck;
        heldKey = key;
        heldInput = input;
        heldWet = wet;
        secondsWithoutAudio = 0.0f;
    }
    else if ((secondsWithoutAudio += dt) > 0.25f)
    {
        // The host has stopped calling us (e.g. transport stopped): let the displays fall.
        heldDuck = 0.0f;
        heldKey = heldInput = heldWet = -120.0f;
    }

    content->frame (heldInput, heldWet, wetRise, heldDuck, heldKey, dt);
}
} // namespace tide::echo
