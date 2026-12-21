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

#ifndef POINTING_DEVICE_HXX
#define POINTING_DEVICE_HXX

class Event;

#include <climits>

#include "Control.hxx"
#include "bspf.hxx"

/**
  Common controller class for pointing devices (Atari Mouse, Amiga Mouse, Trak-Ball)
  This code was heavily borrowed from z26.

  @author  Stephen Anthony, Thomas Jentzsch & z26 team
*/
class PointingDevice : public Controller
{
  friend class PointingDeviceWidget;

  public:
    PointingDevice(Jack jack, const Event& event,
                   const System& system, Controller::Type type,
                   float sensitivity);
    ~PointingDevice() override = default;

    static constexpr int MIN_SENSE = 1;
    static constexpr int MAX_SENSE = 20;

    using Controller::read;

    /**
      Read the entire state of all digital pins for this controller.
      Note that this method must use the lower 4 bits, and zero the upper bits.

      @return The state of all digital pins
    */
    uInt8 read() override;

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
      Trackballs/mice are driven by the mouse (digital gray code internally).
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
    bool setMouseControl(Controller::Type xtype, int xid,
                         Controller::Type ytype, int yid) override;

    /**
      Sets the sensitivity for analog emulation of trackball movement
      using a mouse.

      @param sensitivity  Value from 1 to 20, with larger values causing
                          more movement (10 represents the baseline)
    */
    static void setSensitivity(int sensitivity);

  protected:
    // Each derived class must implement this, to determine how its
    // IOPortA values are calculated
    virtual uInt8 ioPortA(uInt8 countH, uInt8 countV, uInt8 left, uInt8 down) = 0;

  private:
    void updateDirection(int counter, uInt64 cyclesLastWindow,
                         float& counterRemainder, bool& trackBallDir,
                         int& trackBallCycles, int& cycleCount, int& firstOffset);

  private:
    // Mouse input to sensitivity emulation
    float mySensitivity{0.F}, myHCounterRemainder{0.F}, myVCounterRemainder{0.F};

    // How many CPU cycles to wait between sending new horz and vert values
    int myTrackBallCyclesH{1}, myTrackBallCyclesV{1};

    // Was TrackBall moved left or moved right instead
    bool myTrackBallLeft{false};

    // Was TrackBall moved down or moved up instead
    bool myTrackBallDown{false};

    // Counter to iterate through the gray codes
    uInt8 myCountH{0}, myCountV{0};

    // Elapsed-cycle offset (from window start) of the next gray code change.
    // INT_MAX means "no pending change", so a plugged-but-unmapped controller
    // never steps its counters
    int myCycleCountH{INT_MAX}, myCycleCountV{INT_MAX};

    // System cycle at the start of the current input window.  A real
    // quadrature encoder's output depends only on elapsed time.
    uInt64 myWindowStartCycle{0};

    // Offset factor for first change, 0..(1 << 12) - 1
    int myFirstOffsetH{0}, myFirstOffsetV{0};

    // Whether to use the mouse to emulate this controller
    bool myMouseEnabled{false};

    // User-defined sensitivity; adjustable since end-users may have different
    // mouse speeds
    static inline float TB_SENSITIVITY = 1.F;

  private:
    // Following constructors and assignment operators not supported
    PointingDevice() = delete;
    PointingDevice(const PointingDevice&) = delete;
    PointingDevice(PointingDevice&&) = delete;
    PointingDevice& operator=(const PointingDevice&) = delete;
    PointingDevice& operator=(PointingDevice&&) = delete;
};

#endif  // POINTING_DEVICE_HXX
