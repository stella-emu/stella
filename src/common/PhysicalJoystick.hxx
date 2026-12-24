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

#ifndef PHYSICAL_JOYSTICK_HXX
#define PHYSICAL_JOYSTICK_HXX

#include "Event.hxx"
#include "EventHandlerConstants.hxx"
#include "JoyMap.hxx"
#include "json/json_lib.hxx"

/**
  An abstraction of a physical (real) joystick in Stella.

  A PhysicalJoystick holds its own event mapping information, space for
  which is dynamically allocated based on the actual number of buttons,
  axes, etc that the device contains.

  Specific backend class(es) will inherit from this class, and implement
  functionality specific to the device.

  @author  Stephen Anthony, Thomas Jentzsch
*/

class PhysicalJoystick
{
  friend class PhysicalJoystickHandler;

  static constexpr char MODE_DELIM = '>'; // must not be '^', '|' or '#'

  public:
    enum class Port: uInt8 {
      AUTO,
      LEFT,
      RIGHT,
      NUM_PORTS
    };

    PhysicalJoystick() = default;
    virtual ~PhysicalJoystick() = default;

    nlohmann::json getMap() const;
    bool setMap(const nlohmann::json& map);
    void setPort(Port _port) { port = _port; }

    static nlohmann::json convertLegacyMapping(string_view mapping,
                                               string_view name);

    void eraseMap(EventMode mode);
    void eraseAllMaps();
    void eraseEvent(Event::Type event, EventMode mode);
    string about() const;

  protected:
    void initialize(int index, string_view desc,
                    int axes, int buttons, int hats, int balls);

    /**
      Resting position of the given axis; triggers and some sticks don't
      rest at 0.
    */
    virtual int axisRestValue(int axis) const { return 0; }

    /**
      Current position of the given axis.
    */
    virtual int axisValue(int axis) const { return 0; }

  private:
    enum class Type: uInt8 {
      REGULAR,
      LEFT_STELLADAPTOR, RIGHT_STELLADAPTOR,
      LEFT_2600DAPTOR, RIGHT_2600DAPTOR
    };

    static bool isAdaptorName(string_view name) {
      return BSPF::containsIgnoreCase(name, "Stelladaptor") ||
             BSPF::containsIgnoreCase(name, "2600-daptor");
    }
    // The button which modifies axis and hat events
    int buttonLast() const {
      return buttonsHeld.empty() ? JOY_CTRL_NONE : buttonsHeld.back();
    }
    bool isAdaptor() const { return type != Type::REGULAR; }
    bool isLeftAdaptor() const {
      return type == Type::LEFT_STELLADAPTOR || type == Type::LEFT_2600DAPTOR;
    }
    // Is a regular joystick mapped to the left port by default?
    // In 'Auto' mode the ports alternate, with two paddles on each
    bool isLeftStick(bool paddles = false) const {
      return port == Port::AUTO ? (slot / (paddles ? 2 : 1)) % 2 == 0
                                : port == Port::LEFT;
    }
    // Set the port an adaptor emulates, and add it to the name
    void setAdaptorPort(bool left);

    Type type{Type::REGULAR};
    int ID{-1};
    // Selects the default port; IDs needn't start at 0 and can have gaps
    int slot{0};
    string name{"None"};
    Port port{Port::AUTO};
    int numAxes{0}, numButtons{0}, numHats{0};
    IntArray axisLastValue;
    // Digital events currently activated by each axis and hat direction
    std::vector<Event::Type> axisEvent;
    using HatEvents = std::array<Event::Type, 4>;
    std::vector<HatEvents> hatEvent;
    // Buttons currently held, in the order they were pressed
    IntArray buttonsHeld;
    // Axis direction currently held in the UI
    int uiAxis{JOY_CTRL_NONE};
    JoyDir uiAxisDir{JoyDir::NONE};
    // Axis positions when remapping started, relative to the resting position
    IntArray axisMapStart;

    // Hashmaps of controller events
    JoyMap joyMap;

  private:
    // Convert from string to Port type and vice versa
    static string getName(const Port _port) {
      static constexpr std::array<string_view,
      U8(PhysicalJoystick::Port::NUM_PORTS)> NAMES = {
        "Auto", "Left", "Right"
      };

      return string{NAMES[std::to_underlying(_port)]};
    }

    static Port getPort(string_view portName) {
      static constexpr std::array<string_view,
      U8(PhysicalJoystick::Port::NUM_PORTS)> NAMES = {
        "Auto", "Left", "Right"
      };

      for(uInt8 i = 0; i < U8(PhysicalJoystick::Port::NUM_PORTS); ++i)
        if(BSPF::equalsIgnoreCase(portName, NAMES[i]))
          return PhysicalJoystick::Port{i};

      return PhysicalJoystick::Port::AUTO;
    }

    friend std::ostream& operator<<(std::ostream& os, const PhysicalJoystick& s) {
      os << "  ID: " << s.ID << ", name: " << s.name << ", numaxis: " << s.numAxes
         << ", numbtns: " << s.numButtons << ", numhats: " << s.numHats;
      return os;
    }

    // Following constructors and assignment operators not supported
    PhysicalJoystick(const PhysicalJoystick&) = delete;
    PhysicalJoystick(PhysicalJoystick&&) = delete;
    PhysicalJoystick& operator=(const PhysicalJoystick&) = delete;
    PhysicalJoystick& operator=(PhysicalJoystick&&) = delete;
};

#endif  // PHYSICAL_JOYSTICK_HXX
