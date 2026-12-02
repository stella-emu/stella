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

#ifndef SPEAKJET_SCP_HXX
#define SPEAKJET_SCP_HXX

#include "bspf.hxx"

/**
  The SpeakJet's Serial Control Protocol, which sees every byte before the
  input buffer does.  '\' and the node '0' enter control mode, where every
  byte is taken by the SCP and none reaches the buffer; 'X', or '\' and
  anything else, leaves it.  Of the commands only R, Clear Buffer, does
  anything here; the rest are taken and ignored, since no ROM sends them.

  Outside control mode, '\' followed by anything but '0' is passed on with
  that byte, so a 92 sent as a value reaches the buffer as before.

  Reference: Magnevation SpeakJet User's Manual rev 1.1, SCP section.

  @author  Stephen Anthony
*/
class SpeakJetSCP
{
  public:
    /**
      What a byte does: up to two bytes passed on to the input buffer (an
      escape held back, then this byte), or the buffer cleared.
    */
    struct Result
    {
      std::array<uInt8, 2> pass{};
      uInt8 count{0};
      bool clear{false};
    };

    /**
      Take one byte from the serial port.
    */
    Result receive(uInt8 code)
    {
      Result result;
      if(myEscape)
      {
        myEscape = false;
        if(code == NODE)
          myControl = true;
        else if(myControl)
          myControl = false;
        else
        {
          result.pass = {ESCAPE, code};
          result.count = 2;
        }
      }
      else if(code == ESCAPE)
        myEscape = true;
      else if(!myControl)
      {
        result.pass[0] = code;
        result.count = 1;
      }
      else if(code == 'R')
        result.clear = true;
      else if(code == 'X')
        myControl = false;

      return result;
    }

    /**
      Leave control mode, as at power on.
    */
    void reset() { myControl = myEscape = false; }

    /**
      The bytes that bring a fresh SCP to this state, for a saved state.
    */
    ByteArray replay() const
    {
      ByteArray bytes;
      if(myControl)
        bytes.insert(bytes.end(), {ESCAPE, NODE});
      if(myEscape)
        bytes.push_back(ESCAPE);
      return bytes;
    }

  private:
    // The escape character, and the node that answers it (the factory's 0)
    static constexpr uInt8 ESCAPE = '\\';
    static constexpr uInt8 NODE = '0';

    // In control mode, and an escape waiting for the byte after it
    bool myControl{false};
    bool myEscape{false};
};

#endif  // SPEAKJET_SCP_HXX
