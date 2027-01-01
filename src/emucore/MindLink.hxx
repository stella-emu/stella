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
// Copyright (c) 1995-2027 by Bradford W. Mott, Stephen Anthony
// and the Stella Team
//
// See the file "License.txt" for information on usage and redistribution of
// this file, and for a DISCLAIMER OF ALL WARRANTIES.
//============================================================================

#ifndef MIND_LINK_HXX
#define MIND_LINK_HXX

#include "bspf.hxx"
#include "Control.hxx"
#include "Event.hxx"

/**
  The Atari Mindlink was an unreleased video game controller intended for
  release in 1984.  The Mindlink was unique in that one had to move the
  muscles in one's head to control the game. These movements would be read by
  infrared sensors and transferred as movement in the game.  For more
  information, see the following link:

    http://www.atarimuseum.com/videogames/consoles/2600/mindlink.html

  This code was heavily borrowed from z26, and uses conventions defined
  there.  Specifically, IOPortA is treated as a complete uInt8, whereas
  the Stella core actually stores this information in boolean arrays
  addressable by DigitalPin number.

  @author  Stephen Anthony, Thomas Jentzsch & z26 team
*/
class MindLink : public Controller
{
  public:
    /**
      Create a new MindLink controller plugged into the specified jack

      @param jack   The jack the controller is plugged into
      @param event  The event object to use for events
      @param system The system using this controller
    */
    MindLink(Jack jack, const Event& event, const System& system);
    ~MindLink() override = default;

  public:
    /**
      Write the given value to the specified digital pin for this
      controller.  Writing is only allowed to the pins associated
      with the PIA.  Therefore you cannot write to pin six.

      @param pin The pin of the controller jack to write to
      @param value The value to write to the pin
    */
    void write(DigitalPin pin, bool value) override { setPin(pin, value); }

    /**
      Called after *all* digital pins have been written on Port A.
    */
    void controlWrite(uInt8) override { nextMindlinkBit(); }

    /**
      Update the entire digital and analog pin state according to the
      events currently set.
    */
    void update() override;

    /**
      Saves the current state of this controller to the given Serializer.

      @param out The serializer device to save to.
      @return The result of the save.  True on success, false on failure.
    */
    bool save(Serializer& out) const override;

    /**
      Loads the current state of this controller from the given Serializer.

      @param in The serializer device to load from.
      @return The result of the load.  True on success, false on failure.
    */
    bool load(Serializer& in) override;

    /**
      Returns the name of this controller.
    */
    string name() const override { return "MindLink"; }

    /**
      MindLink can be driven by the mouse.
    */
    bool usesMouse() const override { return true; }

    /**
      Determines how this controller will treat values received from the
      X/Y axis and left/right buttons of the mouse.  Since not all controllers
      use the mouse the same way (or at all), it's up to the specific class to
      decide how to use this data.

      In the current implementation, the left button is tied to the X axis,
      and the right one tied to the Y axis.

      @param xtype  The controller to use for x-axis data
      @param xid    The controller ID to use for x-axis data (-1 for no id)
      @param ytype  The controller to use for y-axis data
      @param yid    The controller ID to use for y-axis data (-1 for no id)

      @return  Whether the controller supports using the mouse
    */
    bool setMouseControl(
      Controller::Type xtype, int xid, Controller::Type ytype, int yid) override;

  private:
    void nextMindlinkBit();

    // Values accepted by the games (high byte, from their code):
    //                        Player 1           Player 2
    //                     position trigger   position trigger
    // Telepathy:           27-64    65-FF       -        -
    // Bionic Breakthrough:
    //   06-22-84:          27-4E    61-FF     0F-1F    04-0B
    //   other:             27-4D    4E-9D     10-26    03-05
    static constexpr uInt32 P1_BASE    = 0x2700;
    static constexpr uInt32 P1_TRIGGER = 0x8000;
    static constexpr uInt32 P2_BASE    = 0x1000;
    static constexpr uInt32 P2_TRIGGER = 0x0500;

    // Highest position above the base; full speed in Telepathy
    static constexpr int MAX_POS = 0x0d00;
    // Position change per frame for digital input
    static constexpr int DIGITAL_STEP = 0x40;

  private:
    // Value sent by the Mindlink controller
    // Gets transferred bitwise (16 bits)
    uInt32 myMindlinkPos{P1_BASE};

    // Which bit to transfer next
    uInt32 myMindlinkShift{1};

    // Whether to use the mouse to emulate this controller
    bool myMouseEnabled{false};

    // Joystick events of the port the controller is plugged into
    Event::Type myLeftEvent, myRightEvent, myFireEvent;

  private:
    // Following constructors and assignment operators not supported
    MindLink() = delete;
    MindLink(const MindLink&) = delete;
    MindLink(MindLink&&) = delete;
    MindLink& operator=(const MindLink&) = delete;
    MindLink& operator=(MindLink&&) = delete;
};

#endif  // MIND_LINK_HXX
