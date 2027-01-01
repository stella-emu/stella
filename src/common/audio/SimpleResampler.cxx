//============================================================================
//
//   SSSS    tt          lll  lll
//  SS  SS   tt           ll   ll
//  SS     tttttt  eeee   ll   ll   aaaa
//   SSSS    tt   ee  ee  ll   ll      aa
//      SS   tt   eeeeee  ll   ll   aaaaa  --  "An Atari 2600 VCS Emulator"
//  SS  SS   tt   ee      ll   ll  aa  aa
//   SSSS     ttt  eeeee llll llll  aaaaa
//
// Copyright (c) 1995-2026 by Bradford W. Mott, Stephen Anthony
// and the Stella Team
//
// See the file "License.txt" for information on usage and redistribution of
// this file, and for a DISCLAIMER OF ALL WARRANTIES.
//============================================================================

#include "SimpleResampler.hxx"

namespace {
  constexpr float SAMPLE_SCALE = 1.F / FLT(0x7FFF);
}  //namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
SimpleResampler::SimpleResampler(
  Resampler::Format formatFrom,
  Resampler::Format formatTo,
  const Resampler::NextFragmentCallback& nextFragmentCallback,
  bool lowPassEnabled)
  : Resampler(formatFrom, formatTo, nextFragmentCallback, lowPassEnabled)
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SimpleResampler::fillFragment(float* fragment, uInt32 length)
{
  if (myIsUnderrun) {
    Int16* nextFragment = myNextFragmentCallback();

    if (nextFragment) {
      myCurrentFragment = nextFragment;
      myFragmentIndex = 0;
      myIsUnderrun = false;

      if (myLowPassEnabled) filterCurrentSample();
    }
  }

  if (!myCurrentFragment) {
    std::fill_n(fragment, length, 0.F);
    return;
  }

  if (myLowPassEnabled)
    resample<true>(fragment, length);
  else
    resample<false>(fragment, length);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool lowPass>
void SimpleResampler::resample(float* fragment, uInt32 length)
{
  const bool stereoIn  = myFormatFrom.stereo;
  const bool stereoOut = myFormatTo.stereo;
  const size_t outputSamples = stereoOut ? (length >> 1U) : length;

  const auto input = [&](float filtered, size_t index) -> float {
    if constexpr (lowPass)
      return filtered;
    else
      return FLT(myCurrentFragment[index]) * SAMPLE_SCALE;
  };

  // For the following math, remember that myTimeIndex = time * myFormatFrom.sampleRate * myFormatTo.sampleRate
  for (auto i = 0UZ; i < outputSamples; ++i) {
    if (stereoIn) {
      const float sampleL = input(myFilteredL, 2*SZT(myFragmentIndex));
      const float sampleR = input(myFilteredR, 2*SZT(myFragmentIndex) + 1);

      if (stereoOut) {
        fragment[2*i] = sampleL;
        fragment[2*i + 1] = sampleR;
      }
      else
        fragment[i] = (sampleL + sampleR) / 2.F;
    } else {
      const float sample = input(myFilteredL, myFragmentIndex);

      if (stereoOut)
        fragment[2*i] = fragment[2*i + 1] = sample;
      else
        fragment[i] = sample;
    }

    // time += 1 / myFormatTo.sampleRate
    myTimeIndex += myFormatFrom.sampleRate;

    // time >= 1 / myFormatFrom.sampleRate
    if (myTimeIndex >= myFormatTo.sampleRate) {
      const uInt32 samplesToShift = myTimeIndex / myFormatTo.sampleRate;
      myTimeIndex %= myFormatTo.sampleRate;

      if constexpr (lowPass) {
        // The filter has to see every sample, including any skipped ones
        for (uInt32 s = 0; s < samplesToShift; ++s) {
          if (++myFragmentIndex >= myFormatFrom.fragmentSize)
            loadNextFragment();
          filterCurrentSample();
        }
      } else {
        // myFragmentIndex += time * myFormatFrom.sampleRate
        myFragmentIndex += samplesToShift;
        if (myFragmentIndex >= myFormatFrom.fragmentSize)
          loadNextFragment();
      }
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SimpleResampler::loadNextFragment()
{
  myFragmentIndex %= myFormatFrom.fragmentSize;

  Int16* nextFragment = myNextFragmentCallback();
  if (nextFragment)
    myCurrentFragment = nextFragment;
  else {
    myUnderrunLogger.log();
    myIsUnderrun = true;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SimpleResampler::filterCurrentSample()
{
  if (myFormatFrom.stereo) {
    myFilteredL = myLowPassL.apply(
        myCurrentFragment[2*SZT(myFragmentIndex)] * SAMPLE_SCALE);
    myFilteredR = myLowPassR.apply(
        myCurrentFragment[2*SZT(myFragmentIndex) + 1] * SAMPLE_SCALE);
  }
  else
    myFilteredL = myLowPassL.apply(
        myCurrentFragment[myFragmentIndex] * SAMPLE_SCALE);
}
