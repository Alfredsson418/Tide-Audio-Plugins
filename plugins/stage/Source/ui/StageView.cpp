// SPDX-License-Identifier: GPL-3.0-or-later
#include "StageView.h"

namespace tide::stage
{
namespace
{
    constexpr float kGrab = 22.0f;
    constexpr float kNearGap = 34.0f; // px from the listener to 1 m

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }

    float follow (float value, float target, float dt, float tau)
    {
        return value + (target - value) * (1.0f - std::exp (-dt / tau));
    }

    float levelOf (float peak) { return juce::jlimit (0.0f, 1.0f, (20.0f * std::log10 (peak + 1.0e-6f) + 48.0f) / 48.0f); }

    const char* placeCaption (dsp::Place p)
    {
        switch (p)
        {
            case dsp::Place::nextRoom: return "HEARD FROM THE NEXT ROOM";
            case dsp::Place::outside: return "HEARD FROM OUTSIDE THE CLUB";
            case dsp::Place::underwater: return "HEARD UNDERWATER";
            case dsp::Place::farAway: return "HEARD FROM FAR AWAY";
            case dsp::Place::speaker: return "PLAYED ON A SMALL SPEAKER";
            case dsp::Place::here: break;
        }
        return "";
    }
} // namespace

StageView::StageView (juce::AudioProcessorValueTreeState& s)
    : pan (param (s, ids::pan)),
      distance (param (s, ids::distance)),
      panAttachment (pan, [] (float) {}),
      distanceAttachment (distance, [] (float) {})
{
    setOpaque (true);
    setTitle ("Stage");
    setTooltip ("The stage from above: you are at the bottom. Drag the light left and right, and back to move the sound "
                "further away (Option-click puts it back). The lines are the first reflections off the room's walls.");
}

void StageView::setFrame (const dsp::EngineParams& p, float dt, float direct, float reflections, float out)
{
    params = p;
    time += dt;
    // Lights rise at once and fall back slowly.
    auto meter = [dt] (float& v, float to) { v = to > v ? to : follow (v, to, dt, 0.25f); };
    meter (level, levelOf (direct));
    meter (roomLevel, levelOf (reflections));
    meter (outLevel, levelOf (out));
    for (int i = 0; i < dsp::kNumPlaces; ++i)
        amount[(size_t) i] = follow (amount[(size_t) i], i == (int) p.place ? p.howFarIn : 0.0f, dt, 0.12f);
    repaint (clear.getSmallestIntegerContainer());
}

void StageView::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

juce::String StageView::staticKey() const
{
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "/" + clear.toString();
}

void StageView::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();
    plan = { clear.getCentreX() - 300.0f, clear.getY() + 40.0f, 600.0f, clear.getHeight() - 52.0f };
    listener = { plan.getCentreX(), plan.getBottom() - 16.0f };
}

//==============================================================================
float StageView::yFor (float metres) const noexcept
{
    const float t = std::log (juce::jlimit (dsp::kMinDistanceM, dsp::kMaxDistanceM, metres)) / std::log (dsp::kMaxDistanceM);
    const float near = listener.y - kNearGap, far = plan.getY() + 14.0f;
    return near + (far - near) * t;
}

float StageView::metresFor (float y) const noexcept
{
    const float near = listener.y - kNearGap, far = plan.getY() + 14.0f;
    const float t = juce::jlimit (0.0f, 1.0f, (y - near) / (far - near));
    return std::exp (t * std::log (dsp::kMaxDistanceM));
}

float StageView::roomHalfWidth() const noexcept
{
    // Rooms from a 3 m booth to a 30 m hall, on a log scale across the plan.
    const auto& shape = dsp::kRooms[juce::jlimit (0, dsp::kNumRooms - 1, (int) params.room)];
    const float t = std::log (shape.widthM / 3.0f) / std::log (10.0f);
    return 0.5f * plan.getWidth() * (0.32f + 0.68f * juce::jlimit (0.0f, 1.0f, t));
}

juce::Point<float> StageView::sourcePoint() const noexcept
{
    return { listener.x + params.pan * (roomHalfWidth() - 26.0f), yFor (params.distanceM) };
}

juce::Rectangle<float> StageView::roomRect() const noexcept
{
    // The room grows deeper to hold a sound further back than it is deep, as in the engine.
    const auto& shape = dsp::kRooms[juce::jlimit (0, dsp::kNumRooms - 1, (int) params.room)];
    const float back = juce::jmax (plan.getY() + 4.0f, yFor (juce::jmax (shape.depthM, params.distanceM + dsp::kListenerFromFrontM + 1.0f)));
    const float half = roomHalfWidth();
    return juce::Rectangle<float>::leftTopRightBottom (listener.x - half, back, listener.x + half, plan.getBottom());
}

bool StageView::overSource (juce::Point<float> p) const noexcept { return p.getDistanceFrom (sourcePoint()) <= kGrab; }

//==============================================================================
void StageView::mouseMove (const juce::MouseEvent& e)
{
    const bool over = overSource (e.position);
    if (over != hover)
    {
        hover = over;
        setMouseCursor (over ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
        repaint (clear.getSmallestIntegerContainer());
    }
}

void StageView::mouseDown (const juce::MouseEvent& e)
{
    if (! overSource (e.position))
        return;
    if (e.mods.isAltDown())
    {
        panAttachment.setValueAsCompleteGesture (pan.convertFrom0to1 (pan.getDefaultValue()));
        distanceAttachment.setValueAsCompleteGesture (distance.convertFrom0to1 (distance.getDefaultValue()));
        return;
    }
    dragging = true;
    panAttachment.beginGesture();
    distanceAttachment.beginGesture();
}

void StageView::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    const float across = (e.position.x - listener.x) / juce::jmax (1.0f, roomHalfWidth() - 26.0f);
    panAttachment.setValueAsPartOfGesture (pan.convertFrom0to1 (pan.convertTo0to1 (juce::jlimit (-100.0f, 100.0f, 100.0f * across))));
    distanceAttachment.setValueAsPartOfGesture (distance.convertFrom0to1 (distance.convertTo0to1 (metresFor (e.position.y))));
}

void StageView::mouseUp (const juce::MouseEvent&)
{
    if (dragging)
    {
        panAttachment.endGesture();
        distanceAttachment.endGesture();
    }
    dragging = false;
}

//==============================================================================
void StageView::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (clear.getSmallestIntegerContainer());
    paintRoom (g);
    paintPlace (g);
    paintSource (g);
    paintReadout (g);
}

void StageView::drawStaticLayer (juce::Graphics& g)
{
    // The background and the distance marks change only with the size: cache them once per render
    // scale, as the screen and the quarter-size backdrop capture both paint this view.
    const float scale = juce::jmax (0.1f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto staticId = staticKey();

    auto* layer = std::find_if (std::begin (staticLayers), std::end (staticLayers),
                                [&] (const StaticLayer& l) { return juce::approximatelyEqual (l.scale, scale); });
    if (layer == std::end (staticLayers))
    {
        layer = &staticLayers[nextStaticLayer];
        nextStaticLayer = (nextStaticLayer + 1) % (int) std::size (staticLayers);
        layer->key.clear();
    }

    if (layer->key != staticId || ! layer->image.isValid())
    {
        layer->image = juce::Image (juce::Image::RGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)),
                                    juce::jmax (1, juce::roundToInt ((float) getHeight() * scale)), false);
        juce::Graphics lg (layer->image);
        lg.addTransform (juce::AffineTransform::scale (scale));
        paintBackground (lg);
        paintGrid (lg);
        layer->key = staticId;
        layer->scale = scale;
    }
    g.drawImage (layer->image, getLocalBounds().toFloat());
}

void StageView::paintBackground (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff09090b), 0.0f, 0.0f, juce::Colours::black, 0.0f, b.getBottom(), false));
    g.fillAll();

    // Ambient steel from below, for the glass to pick up.
    auto ambient = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    ambient ({ b.getWidth() * 0.5f, b.getBottom() }, b.getWidth() * 0.55f, colours::accent.withAlpha (0.08f));
    ambient ({ b.getWidth() * 0.5f, clear.getY() + 60.0f }, b.getWidth() * 0.3f, colours::accent.withAlpha (0.03f));
}

void StageView::paintGrid (juce::Graphics& g)
{
    // Distance marks across the plan, and the listener at the front.
    g.setFont (Fonts::get (10.5f));
    for (float m : { 1.0f, 2.0f, 5.0f, 10.0f, 20.0f, 40.0f })
    {
        const float y = std::round (yFor (m));
        g.setColour (colours::grid);
        g.fillRect (juce::Rectangle<float> (plan.getX() - 10.0f, y, plan.getWidth() + 20.0f, 1.0f));
        g.setColour (colours::textFaint);
        g.drawText (formatMetres (m), juce::Rectangle<float> (plan.getX() - 64.0f, y - 7.0f, 48.0f, 14.0f), juce::Justification::centredRight, false);
    }

    // The listener, from above: a head with two ears, facing the stage.
    const auto head = juce::Rectangle<float> (18.0f, 18.0f).withCentre (listener);
    g.setColour (colours::text.withAlpha (0.55f));
    g.drawEllipse (head, 1.4f);
    g.fillEllipse (juce::Rectangle<float> (4.0f, 6.0f).withCentre (head.getCentre().translated (-10.0f, 0.0f)));
    g.fillEllipse (juce::Rectangle<float> (4.0f, 6.0f).withCentre (head.getCentre().translated (10.0f, 0.0f)));
    juce::Path nose;
    nose.addTriangle (listener.x - 3.0f, head.getY() + 1.0f, listener.x + 3.0f, head.getY() + 1.0f, listener.x, head.getY() - 4.0f);
    g.fillPath (nose);

    g.setFont (Fonts::caption());
    g.setColour (colours::textDim);
    g.drawText ("STAGE", juce::Rectangle<float> (clear.getX() + 24.0f, clear.getY() + 12.0f, 200.0f, 14.0f), juce::Justification::centredLeft, false);
}

void StageView::paintRoom (juce::Graphics& g)
{
    // Far away there are no walls: the room fades out with the place coming in.
    const float walls = 1.0f - amount[(size_t) dsp::Place::farAway];
    const auto room = roomRect();
    if (walls > 0.01f)
    {
        g.setColour (colours::accent.withAlpha (0.035f * walls));
        g.fillRect (room);
        g.setColour (colours::text.withAlpha (0.28f * walls));
        juce::Path outline;
        outline.addRectangle (room);
        g.strokePath (outline, juce::PathStrokeType (1.4f));
    }

    // The first reflections: from the sound to each wall and on to the listener, lit with the room's level.
    const auto src = sourcePoint();
    const float alpha = walls * juce::jmin (1.0f, params.reflections * 1.5f) * (0.12f + 0.5f * roomLevel);
    if (alpha > 0.01f)
    {
        g.setColour (colours::accent.withAlpha (alpha));
        auto bounce = [&] (juce::Point<float> image, bool vertical, float wall)
        {
            // Where the line from the image source to the listener crosses the wall.
            const float t = vertical ? (wall - image.x) / (listener.x - image.x) : (wall - image.y) / (listener.y - image.y);
            if (! std::isfinite (t) || t < 0.0f || t > 1.0f)
                return;
            const auto hit = image + (listener - image) * t;
            const float dashes[] = { 3.0f, 4.0f };
            g.drawDashedLine ({ src, hit }, dashes, 2, 1.0f);
            g.drawDashedLine ({ hit, listener }, dashes, 2, 1.0f);
            g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre (hit));
        };
        bounce ({ 2.0f * room.getX() - src.x, src.y }, true, room.getX());
        bounce ({ 2.0f * room.getRight() - src.x, src.y }, true, room.getRight());
        bounce ({ src.x, 2.0f * room.getY() - src.y }, false, room.getY());
    }

    // The room's name and size, at its top left.
    if (walls > 0.01f)
    {
        const auto& shape = dsp::kRooms[juce::jlimit (0, dsp::kNumRooms - 1, (int) params.room)];
        g.setFont (Fonts::get (11.0f));
        g.setColour (colours::textDim.withMultipliedAlpha (walls));
        auto size = [] (float m) { return m < 10.0f ? juce::String (std::round (m * 2.0f) * 0.5f, std::fmod (m * 2.0f, 2.0f) >= 0.5f ? 1 : 0) : juce::String (juce::roundToInt (m)); };
        const float depth = juce::jmax (shape.depthM, params.distanceM + dsp::kListenerFromFrontM + 1.0f);
        const auto text = roomNames[(int) params.room] + "  " + size (shape.widthM) + " x " + size (depth) + " m";
        g.drawText (text, juce::Rectangle<float> (room.getX() + 8.0f, room.getY() + 4.0f, 200.0f, 14.0f), juce::Justification::centredLeft, false);
    }
}

void StageView::paintPlace (juce::Graphics& g)
{
    const auto room = roomRect();
    const float wallY = listener.y - 22.0f; // between the listener and the stage

    // The next room: a wall in front of the listener, as thick as set, with a door that opens. The
    // wall glows with what gets through it.
    if (const float t = amount[(size_t) dsp::Place::nextRoom]; t > 0.01f)
    {
        const float th = 3.0f + 0.22f * params.thicknessCm;
        const auto band = juce::Rectangle<float> (room.getX(), wallY - 0.5f * th, room.getWidth(), th);
        const float doorW = 70.0f * params.door;
        const auto doorGap = juce::Rectangle<float> (listener.x + 40.0f, band.getY(), doorW, th);
        juce::RectangleList<float> wall (band);
        wall.subtract (doorGap);
        g.setColour (colours::text.withAlpha (0.25f * t));
        g.fillRectList (wall);
        g.setColour (colours::accent.withAlpha (t * (0.1f + 0.55f * outLevel)));
        for (const auto& r : wall)
            g.fillRect (r.reduced (0.0f, th * 0.25f));
        if (doorW > 1.0f)
        {
            // The door, swung open on its hinge.
            const float angle = params.door * 1.4f;
            const juce::Point<float> hinge (doorGap.getX(), wallY);
            g.setColour (colours::text.withAlpha (0.45f * t));
            g.drawLine ({ hinge, hinge + juce::Point<float> (std::cos (angle), std::sin (angle)) * doorW }, 2.0f);
        }
        g.setFont (Fonts::get (11.0f));
        g.setColour (colours::textDim.withMultipliedAlpha (t));
        g.drawText (wallNames[(int) params.wall] + "  " + formatCm (params.thicknessCm),
                    juce::Rectangle<float> (room.getX() + 8.0f, band.getBottom() + 2.0f, 200.0f, 14.0f), juce::Justification::centredLeft, false);
    }

    // Outside the club: thick brick between, rows of it, glowing with the bass that gets through.
    if (const float t = amount[(size_t) dsp::Place::outside]; t > 0.01f)
    {
        const auto band = juce::Rectangle<float> (room.getX() - 30.0f, wallY - 9.0f, room.getWidth() + 60.0f, 18.0f);
        g.setColour (juce::Colour (0xff141518).withAlpha (0.9f * t));
        g.fillRect (band);
        g.setColour (colours::accent.withAlpha (t * (0.12f + 0.6f * outLevel)));
        g.fillRect (band.reduced (0.0f, 6.0f));
        g.setColour (colours::text.withAlpha (0.22f * t));
        for (int row = 0; row < 3; ++row)
        {
            const float y = band.getY() + 6.0f * (float) row;
            g.fillRect (juce::Rectangle<float> (band.getX(), y, band.getWidth(), 1.0f));
            for (float x = band.getX() + (row % 2 == 0 ? 0.0f : 12.0f); x < band.getRight(); x += 24.0f)
                g.fillRect (juce::Rectangle<float> (x, y, 1.0f, 6.0f));
        }
    }

    // Underwater: the surface's waves across the stage, the water lit with what comes through.
    if (const float t = amount[(size_t) dsp::Place::underwater]; t > 0.01f)
    {
        const auto water = room.withTrimmedTop (6.0f);
        g.setColour (colours::accent.withAlpha (t * (0.05f + 0.12f * outLevel)));
        g.fillRect (water);
        const float phase = tide::kLiteBuild ? 0.0f : time * 0.6f; // the waves drift, except in a lite build
        for (int i = 0; i < 4; ++i)
        {
            juce::Path wave;
            const float y0 = water.getY() + 18.0f + 26.0f * (float) i;
            for (float x = water.getX(); x <= water.getRight(); x += 6.0f)
            {
                const float y = y0 + 3.0f * std::sin (x * 0.04f + phase + (float) i);
                if (x == water.getX())
                    wave.startNewSubPath (x, y);
                else
                    wave.lineTo (x, y);
            }
            g.setColour (colours::text.withAlpha (t * (0.16f - 0.03f * (float) i)));
            g.strokePath (wave, juce::PathStrokeType (1.0f));
        }
    }

    // Far away: open country, with the buildings behind that answer late.
    if (const float t = amount[(size_t) dsp::Place::farAway]; t > 0.01f)
    {
        const float horizon = plan.getY() + 8.0f;
        g.setColour (colours::text.withAlpha (0.2f * t));
        g.fillRect (juce::Rectangle<float> (plan.getX(), horizon + 22.0f, plan.getWidth(), 1.0f));
        const float heights[] = { 14.0f, 22.0f, 10.0f, 18.0f, 12.0f };
        float x = plan.getCentreX() - 70.0f;
        for (float h : heights)
        {
            g.setColour (colours::text.withAlpha (0.12f * t));
            g.fillRect (juce::Rectangle<float> (x, horizon + 22.0f - h, 22.0f, h));
            x += 28.0f;
        }
        g.setColour (colours::accent.withAlpha (t * params.slap * (0.1f + 0.4f * outLevel)));
        g.drawLine ({ { plan.getCentreX(), horizon + 24.0f }, listener }, 1.0f);
    }
}

void StageView::paintSource (juce::Graphics& g)
{
    if (! glow.isValid())
    {
        constexpr int size = 128;
        glow = juce::Image (juce::Image::ARGB, size, size, true);
        juce::Graphics ig (glow);
        const auto c = colours::accent.interpolatedWith (juce::Colours::white, 0.45f);
        juce::ColourGradient grad (c, size * 0.5f, size * 0.5f, c.withAlpha (0.0f), size, size * 0.5f, true);
        grad.addColour (0.3, c.withAlpha (0.45f));
        ig.setGradientFill (grad);
        ig.fillEllipse (0.0f, 0.0f, (float) size, (float) size);
    }

    // Bright and sharp up front, softer and wider at the back, swelling with the level.
    const auto p = sourcePoint();
    const float far = std::log (params.distanceM) / std::log (dsp::kMaxDistanceM);
    const float radius = 22.0f + 46.0f * far + 18.0f * level;
    g.setOpacity (juce::jlimit (0.0f, 1.0f, (0.35f + 0.65f * level) * (1.0f - 0.45f * far)));
    g.drawImage (glow, juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (p), juce::RectanglePlacement::stretchToFit);
    g.setOpacity (1.0f);

    const float core = 4.0f + 3.0f * (1.0f - far) + ((hover || dragging) ? 2.0f : 0.0f);
    g.setColour (colours::text.withAlpha (0.6f + 0.4f * (1.0f - far)));
    g.fillEllipse (juce::Rectangle<float> (core * 2.0f, core * 2.0f).withCentre (p));
    if (hover || dragging)
    {
        g.setColour (colours::accent);
        g.drawEllipse (juce::Rectangle<float> (core * 2.0f + 8.0f, core * 2.0f + 8.0f).withCentre (p), 1.2f);
    }

    // A small speaker stands where the sound is.
    if (const float t = amount[(size_t) dsp::Place::speaker]; t > 0.01f)
    {
        const auto box = juce::Rectangle<float> (22.0f, 30.0f).withCentre (p);
        g.setColour (juce::Colour (0xff15171a).withAlpha (0.9f * t));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (colours::text.withAlpha (0.5f * t));
        g.drawRoundedRectangle (box, 4.0f, 1.2f);
        g.drawEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre (box.getCentre().translated (0.0f, 4.0f)), 1.0f);
        g.fillEllipse (juce::Rectangle<float> (3.0f, 3.0f).withCentre (box.getCentre().translated (0.0f, -8.0f)));
    }
}

void StageView::paintReadout (juce::Graphics& g)
{
    // Where the sound is, and how soon the room answers it.
    const auto geometry = dsp::StageGeometry::of (params, 48000.0);
    float first = 1.0e9f;
    for (const auto& r : geometry.reflections)
        first = juce::jmin (first, r.delaySamples);
    const auto where = formatMetres (params.distanceM) + "  " + formatPan (params.pan * 100.0f);
    const auto gap = params.place == dsp::Place::farAway ? juce::String ("no walls")
                                                         : "first reflection after " + juce::String (juce::roundToInt (first / 48.0f)) + " ms";
    const auto area = juce::Rectangle<float> (clear.getRight() - 384.0f, clear.getY() + 9.0f, 360.0f, 20.0f);
    g.setFont (Fonts::get (13.0f, Fonts::Weight::semibold));
    g.setColour (colours::text);
    g.drawText (where + "  ·  " + gap, area, juce::Justification::centredRight, false);

    if (params.place != dsp::Place::here)
    {
        g.setFont (Fonts::caption());
        g.setColour (colours::accent.withAlpha (0.4f + 0.6f * amount[(size_t) params.place]));
        g.drawText (placeCaption (params.place), juce::Rectangle<float> (clear.getX() + 90.0f, clear.getY() + 12.0f, 300.0f, 14.0f),
                    juce::Justification::centredLeft, false);
    }
}
} // namespace tide::stage
