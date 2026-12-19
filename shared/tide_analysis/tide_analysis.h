/*******************************************************************************
 The block below describes the properties of this module, and is read by
 the JUCE CMake/Projucer tooling.

 BEGIN_JUCE_MODULE_DECLARATION

  ID:                 tide_analysis
  vendor:             Tide
  version:            1.0.0
  name:               Tide spectrum analysis
  description:        The audio-to-UI sample FIFO and the FFT spectrum analyser shared by the Tide plug-ins that draw a spectrum.
  license:            GPL-3.0-or-later
  minimumCppStandard: 17

  dependencies:       juce_core, juce_dsp

 END_JUCE_MODULE_DECLARATION

*******************************************************************************/
#pragma once
#define TIDE_ANALYSIS_H_INCLUDED

#include <juce_core/juce_core.h>
#include <juce_dsp/juce_dsp.h>

#include "analysis/AnalyzerFifo.h"
#include "analysis/SpectrumAnalyser.h"
