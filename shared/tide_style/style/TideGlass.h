// Tide glass: frosted, lit glass surfaces drawn over live content, in the spirit of macOS's
// Liquid Glass but rendered by the plug-in itself, so it works in every host and macOS version.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace tide::glass
{
/** A blurred, low-resolution copy of the content behind the glass (e.g. a full-window display).
    Capture it once per frame after that content has updated; glass surfaces then sample it. */
class Backdrop
{
public:
    /** Renders `source` (and its children) at `downscale` and blurs it. Message thread. */
    void capture (juce::Component& source);

    /** Lays moving light over the last capture without capturing again, so the glass can react to
        something every frame for almost nothing. `paintLights` draws in the source's coordinates
        onto the small captured image; it is not blurred, so use soft shapes such as radial
        gradients. Each call starts again from the plain capture. Message thread. */
    void relight (const std::function<void (juce::Graphics&)>& paintLights);

    /** Draws the part of the backdrop that lies behind `area` (given in `surface`'s coordinates),
        magnified by `magnify` around the area's centre, which reads as the lens of thick glass. */
    void draw (juce::Graphics&, const juce::Component& surface, juce::Rectangle<float> area, float magnify) const;

    bool isValid() const noexcept { return image.isValid() && source != nullptr; }

    float downscale = 0.25f; // capture resolution relative to the source
    int blurRadius = 5;      // in captured pixels; three box passes approximate a Gaussian

private:
    juce::Image base, image; // the blurred capture; the capture with the lights on it
    juce::Component::SafePointer<juce::Component> source;
};

/** In-place blur of an ARGB or RGB image: three box-blur passes in each direction. */
void blur (juce::Image&, int radius);

struct SurfaceStyle
{
    float cornerRadius = 14.0f;
    float tint = 0.38f;     // dark graphite laid over the backdrop, for legibility
    float frost = 0.035f;   // milky white, makes the glass read as a material
    float magnify = 1.04f;  // lens effect on the backdrop
    float shadow = 0.45f;   // drop-shadow opacity, 0 for none
};

/** True when the user has turned on Reduce Transparency (System Settings → Accessibility → Display).
    Glass then falls back to solid surfaces. Cheap: the system setting is polled at most once a second. */
bool prefersReducedTransparency();

/** For tests and tools: force the answer of prefersReducedTransparency() (true/false), or
    pass std::nullopt to follow the system setting again. */
void overrideReducedTransparency (std::optional<bool>);

/** A glass panel filling `area` of `surface`. With no backdrop, or with Reduce Transparency on,
    it paints a solid surface instead. */
void paintSurface (juce::Graphics&, const juce::Component& surface, juce::Rectangle<float> area,
                   const Backdrop*, const SurfaceStyle& = {});

/** The parts of a surface that don't depend on the backdrop (shadow excluded), split out so
    components can cache them: tint, frost, sheen and lit rim. */
void paintSurfaceLighting (juce::Graphics&, juce::Rectangle<float> area, const SurfaceStyle&);

/** A raised glass bead (knob body, power button). `hot` brightens it while hovered or dragged. */
void paintBead (juce::Graphics&, juce::Rectangle<float> circle, bool hot, float alpha = 1.0f);

/** A glass capsule or rounded rectangle: raised (a selected segment, a button) or recessed (a track). */
void paintCapsule (juce::Graphics&, juce::Rectangle<float> area, float cornerRadius, bool raised, bool hot = false);
} // namespace tide::glass
