// Tide suite palette: dark graphite with a single sea-glass accent.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace tide::colours
{
// Surfaces, darkest to lightest.
inline const juce::Colour window      { 0xff18191c };
inline const juce::Colour well        { 0xff111214 }; // displays and recessed areas
inline const juce::Colour panelTop    { 0xff2c2d31 };
inline const juce::Colour panelBottom { 0xff232427 };
inline const juce::Colour panelEdge   { 0xff3a3c41 };
inline const juce::Colour headerTop   { 0xff313236 };
inline const juce::Colour headerBottom{ 0xff26272a };
inline const juce::Colour control     { 0xff3d3f44 };
inline const juce::Colour controlHi   { 0xff4c4e54 };
inline const juce::Colour track       { 0xff35373c };

// Text.
inline const juce::Colour text        { 0xffe4e5e9 };
inline const juce::Colour textDim     { 0xff9a9ca3 };
inline const juce::Colour textFaint   { 0xff62656c };

// Signal colours.
inline const juce::Colour accent      { 0xff52c7d8 }; // Tide sea-glass: active values, band selection
inline const juce::Colour accentSoft  { 0xff2c7581 };
inline const juce::Colour reduction   { 0xfff2a83b }; // gain reduction, everywhere in the suite
inline const juce::Colour sidechain   { 0xffb18cf0 }; // sidechain / key signal
inline const juce::Colour warning     { 0xffe8664f };

inline const juce::Colour grid        { 0x12ffffff };
inline const juce::Colour gridStrong  { 0x22ffffff };
} // namespace tide::colours
