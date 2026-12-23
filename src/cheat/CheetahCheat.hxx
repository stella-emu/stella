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

#ifndef CHEETAH_CHEAT_HXX
#define CHEETAH_CHEAT_HXX

#include "BankRomCheat.hxx"

/**
  A cheat that patches ROM bytes at a fixed address in the current bank,
  decoded from a 6-digit Cheetah-style cheatcode.

  @author  Stephen Anthony
*/
class CheetahCheat : public BankRomCheat
{
  public:
    // Decodes a 6-digit ROM cheat
    CheetahCheat(OSystem& os, string_view name, string_view code);
    ~CheetahCheat() override = default;

    // Applies the patch to the current bank if not already enabled
    void evaluate() override;

  private:
    // Following constructors and assignment operators not supported
    CheetahCheat() = delete;
    CheetahCheat(const CheetahCheat&) = delete;
    CheetahCheat(CheetahCheat&&) = delete;
    CheetahCheat& operator=(const CheetahCheat&) = delete;
    CheetahCheat& operator=(CheetahCheat&&) = delete;
};

#endif  // CHEETAH_CHEAT_HXX
