// SPDX-License-Identifier: GPL-3.0-or-later
// The lite build (cmake -DTIDE_LITE=ON): the same plug-ins, with the same identifiers and sound,
// drawn without the parts that are only there for looks, for slower Macs.
#pragma once

#ifndef TIDE_LITE
 #define TIDE_LITE 0
#endif

namespace tide
{
/** True in a lite build: no glass blur, no reactive lights, no character touches and live
    displays at 30 fps. Every control and every display that shows what the audio does stays. */
inline constexpr bool kLiteBuild = TIDE_LITE != 0;

/** A juce::VBlankAttachment that, in a lite build, calls back at most 30 times a second.
    Editors work out their time step from the clock, so skipped frames change nothing but the rate. */
class FrameClock
{
public:
    FrameClock (juce::Component* component, std::function<void()> onFrame)
        : callback (std::move (onFrame)), attachment (component, [this] { tick(); })
    {
    }

private:
    void tick()
    {
        if constexpr (kLiteBuild)
        {
            // A little short of 1/30 s, so a 60 Hz display passes every second frame, not every third.
            const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
            if (now - last < 1.0 / 30.0 - 0.004)
                return;
            last = now;
        }
        callback();
    }

    std::function<void()> callback;
    double last = 0.0;
    juce::VBlankAttachment attachment; // last, so it can't call back before the rest is set up
};
} // namespace tide
