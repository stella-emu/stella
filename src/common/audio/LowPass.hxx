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

#ifndef LOW_PASS_HXX
#define LOW_PASS_HXX

#include <cmath>

#include "bspf.hxx"

/**
  First-order low-pass using the bilinear transform, which removes a tone at
  half the sample rate completely, whatever the cutoff.
*/
class LowPass
{
  public:

    LowPass(float cutOffFrequency, float frequency) {
      // The sample rate follows the emulation speed; stay below half of it
      const float ratio = std::min(cutOffFrequency / frequency, MAX_RATIO);
      const float k = std::tan(BSPF::PI_f * ratio);

      myGain = k / (1.F + k);
      myFeedback = (1.F - k) / (1.F + k);
    }
    LowPass() = delete;

    float apply(float valueIn) {
      const float valueOut = myGain * (valueIn + myLastValueIn) + myFeedback * myLastValueOut;

      myLastValueIn = valueIn;
      myLastValueOut = valueOut;

      return valueOut;
    }

  private:

    static constexpr float MAX_RATIO = 0.4F;

    float myLastValueIn{0.F};

    float myLastValueOut{0.F};

    float myGain{0.F};

    float myFeedback{0.F};
};

#endif  // LOW_PASS_HXX
