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

#include <cmath>
#include <numeric>

#include "LanczosResampler.hxx"

namespace {

  constexpr float CLIPPING_FACTOR = 0.75;
  constexpr float HIGH_PASS_CUT_OFF = 10;
  constexpr float SAMPLE_SCALE = 1.F / FLT(0x7FFF);

  constexpr uInt32 reducedDenominator(uInt32 n, uInt32 d) {
    return d / std::gcd(n, d);
  }

  float sinc(float x) {
    // We calculate the sinc with double precision in order to compensate
    // for precision loss around zero
    return x == 0.F ? 1 : FLT(sin(BSPF::PI_d * DBL(x)) / BSPF::PI_d / DBL(x)
    );
  }

  float lanczosKernel(float x, uInt32 a) {
    return sinc(x) * sinc(x / FLT(a));
  }

}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
LanczosResampler::LanczosResampler(
    Resampler::Format formatFrom,
    Resampler::Format formatTo,
    const Resampler::NextFragmentCallback& nextFragmentCallback,
    uInt32 kernelParameter,
    bool lowPassEnabled)
  : Resampler(formatFrom, formatTo, nextFragmentCallback, lowPassEnabled),
    // In order to find the number of kernels we need to precompute, we need to
    // find N minimal such that
    //
    // N / formatTo.sampleRate = M / formatFrom.sampleRate
    //
    // with integral N and M. Equivalently, we have
    //
    // formatFrom.sampleRate / formatTo.sampleRate = M / N
    //
    // -> we find N from fully reducing the fraction.
    myPrecomputedKernelCount{reducedDenominator(formatFrom.sampleRate, formatTo.sampleRate)},
    myKernelSize{2 * kernelParameter},
    myKernelParameter{kernelParameter},
    myHighPassL{HIGH_PASS_CUT_OFF, FLT(formatFrom.sampleRate)},
    myHighPassR{HIGH_PASS_CUT_OFF, FLT(formatFrom.sampleRate)},
    myHighPass{HIGH_PASS_CUT_OFF, FLT(formatFrom.sampleRate)}
{
  myPrecomputedKernels = std::make_unique<float[]>(
      SZT(myPrecomputedKernelCount) * myKernelSize);

  if (myFormatFrom.stereo)
  {
    myBufferL = std::make_unique<ConvolutionBuffer>(myKernelSize);
    myBufferR = std::make_unique<ConvolutionBuffer>(myKernelSize);
  }
  else
    myBuffer = std::make_unique<ConvolutionBuffer>(myKernelSize);

  precomputeKernels();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void LanczosResampler::precomputeKernels()
{
  // timeIndex = time * formatFrom.sampleRate * formatTo.sampleRAte
  uInt32 timeIndex = 0;

  for (uInt32 i = 0; i < myPrecomputedKernelCount; ++i) {
    float* kernel = myPrecomputedKernels.get() + SZT(myKernelSize) * i;
    // The kernel is normalized such to be evaluate on time * formatFrom.sampleRate
    const float center = FLT(timeIndex) / FLT(myFormatTo.sampleRate);

    for (uInt32 j = 0; j < 2 * myKernelParameter; ++j) {
      kernel[j] = lanczosKernel(
          center - FLT(j) + FLT(myKernelParameter) - 1.F, myKernelParameter
        ) * CLIPPING_FACTOR;
    }

    // Next step: time += 1 / formatTo.sampleRate
    //
    // By construction, we limit the argument during kernel evaluation to 0 .. 1, which
    // corresponds to 0 .. 1 / formatFrom.sampleRate for time. To implement this, we decompose
    // time as follows:
    //
    // time = N / formatFrom.sampleRate + delta
    // timeIndex = N * formatTo.sampleRate + delta * formatTo.sampleRate * formatFrom.sampleRate
    //
    // with N integral and delta < 0. From this, it follows that we replace
    // time with delta, i.e. take the modulus of timeIndex.
    timeIndex = (timeIndex + myFormatFrom.sampleRate) % myFormatTo.sampleRate;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void LanczosResampler::fillFragment(float* fragment, uInt32 length)
{
  if (myIsUnderrun) {
    Int16* nextFragment = myNextFragmentCallback();

    if (nextFragment) {
      myCurrentFragment = nextFragment;
      myFragmentIndex = 0;
      myIsUnderrun = false;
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
void LanczosResampler::resample(float* fragment, uInt32 length)
{
  const bool stereoIn  = myFormatFrom.stereo;
  const bool stereoOut = myFormatTo.stereo;
  const size_t outputSamples = stereoOut ? (length >> 1U) : length;

  for (auto i = 0UZ; i < outputSamples; ++i) {
    const float* kernel = myPrecomputedKernels.get() +
        SZT(myCurrentKernelIndex) * myKernelSize;
    if (++myCurrentKernelIndex == myPrecomputedKernelCount)
      myCurrentKernelIndex = 0;

    if (stereoIn) {
      const float sampleL = myBufferL->convoluteWith(kernel);
      const float sampleR = myBufferR->convoluteWith(kernel);

      if (stereoOut) {
        fragment[2*i] = sampleL;
        fragment[2*i + 1] = sampleR;
      }
      else
        fragment[i] = (sampleL + sampleR) / 2.F;
    } else {
      const float sample = myBuffer->convoluteWith(kernel);

      if (stereoOut)
        fragment[2*i] = fragment[2*i + 1] = sample;
      else
        fragment[i] = sample;
    }

    myTimeIndex += myFormatFrom.sampleRate;

    const uInt32 samplesToShift = myTimeIndex / myFormatTo.sampleRate;
    if (samplesToShift == 0) continue;

    myTimeIndex %= myFormatTo.sampleRate;
    shiftSamples<lowPass>(samplesToShift);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
template<bool lowPass>
FORCE_INLINE void LanczosResampler::shiftSamples(uInt32 samplesToShift)
{
  const bool stereoIn  = myFormatFrom.stereo;

  const auto input = [](LowPass& filter, Int16 value) -> float {
    const float sample = value * SAMPLE_SCALE;

    if constexpr (lowPass)
      return filter.apply(sample);
    else
      return sample;
  };

  while (samplesToShift-- > 0) {
    if (stereoIn) {
      myBufferL->shift(myHighPassL.apply(
        input(myLowPassL, myCurrentFragment[2 * SZT(myFragmentIndex)])));
      myBufferR->shift(myHighPassR.apply(
        input(myLowPassR, myCurrentFragment[2 * SZT(myFragmentIndex) + 1])));
    }
    else
      myBuffer->shift(myHighPass.apply(
        input(myLowPassL, myCurrentFragment[myFragmentIndex])));

    ++myFragmentIndex;

    if (myFragmentIndex >= myFormatFrom.fragmentSize) {
      myFragmentIndex %= myFormatFrom.fragmentSize;

      Int16* nextFragment = myNextFragmentCallback();
      if (nextFragment) {
        myCurrentFragment = nextFragment;
        myIsUnderrun = false;
      } else {
        myUnderrunLogger.log();
        myIsUnderrun = true;
      }
    }
  }
}
