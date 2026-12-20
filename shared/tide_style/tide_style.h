/*******************************************************************************
 The block below describes the properties of this module, and is read by
 the JUCE CMake/Projucer tooling.

 BEGIN_JUCE_MODULE_DECLARATION

  ID:                 tide_style
  vendor:             Tide
  version:            1.0.0
  name:               Tide shared visual style
  description:        Colours, fonts, look-and-feel and vector controls shared by the Tide plug-in suite (Tide Press, Tide Shape, ...).
  license:            GPL-3.0-or-later
  minimumCppStandard: 17

  dependencies:       juce_gui_basics, juce_audio_processors

 END_JUCE_MODULE_DECLARATION

*******************************************************************************/
#pragma once
#define TIDE_STYLE_H_INCLUDED

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <optional>

#include "style/TideLite.h"
#include "style/TideColours.h"
#include "style/TideFonts.h"
#include "style/TideGlass.h"
#include "style/TideLookAndFeel.h"
#include "style/TideControls.h"
#include "style/TideMeter.h"
