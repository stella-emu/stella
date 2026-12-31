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

#ifndef PHYSICAL_JOYSTICK_HANDLER_HXX
#define PHYSICAL_JOYSTICK_HANDLER_HXX

#include <map>

class OSystem;
class EventHandler;
class Event;

#include "bspf.hxx"
#include "Control.hxx"
#include "EventHandlerConstants.hxx"
#include "PhysicalJoystick.hxx"
#include "Props.hxx"
#include "Variant.hxx"
#include "json/json_lib.hxx"

using PhysicalJoystickPtr = shared_ptr<PhysicalJoystick>;

/**
  This class handles all physical joystick-related operations in Stella.

  It is responsible for adding/accessing/removing PhysicalJoystick objects,
  and getting/setting events associated with joystick actions (button presses,
  axis/hat actions, etc).

  Essentially, this class is an extension of the EventHandler class, but
  handling only joystick-specific functionality.

  @author  Stephen Anthony, Thomas Jentzsch
*/
class PhysicalJoystickHandler
{
  public:
    struct MinStickInfo
    {
      string                 name;
      int                    ID;
      int                    slot;
      PhysicalJoystick::Port port;

      explicit MinStickInfo(string_view _name, int _id, int _slot,
                            PhysicalJoystick::Port _port)
        : name{_name}, ID{_id}, slot{_slot}, port{_port} {}
    };
    using MinStickInfoList = std::vector<MinStickInfo>;

  private:
    struct StickInfo
    {
      // NOTE: For all future linting exercises
      //       Make sure to *NEVER* use brace initialization or std::move
      //       on the 'mapping' instance variable; there lay dragons ...
      // https://json.nlohmann.me/home/faq/#brace-initialization-yields-arrays
      explicit StickInfo(nlohmann::json map, PhysicalJoystickPtr stick = nullptr)
        : mapping(map), joy{std::move(stick)} {} // NOLINT(performance-unnecessary-value-param)

      nlohmann::json mapping;
      PhysicalJoystickPtr joy;

      friend std::ostream& operator<<(std::ostream& os, const StickInfo& si) {
        os << "  joy: " << si.joy << "\n  map: " << si.mapping;
        return os;
      }
    };

  public:
    PhysicalJoystickHandler(OSystem& system, EventHandler& handler, Event& event);

    static nlohmann::json convertLegacyMapping(string_view mapping);

    /** Return stick ID on success, -1 on failure. */
    int add(const PhysicalJoystickPtr& stick);
    bool remove(int id);
    bool remove(string_view name);
    /** Set the port, and move the mappings to the matching events. */
    void setPort(string_view name, PhysicalJoystick::Port port);
    void mapStelladaptors(string_view saport);
    bool hasStelladaptors() const;
    /** Stelladaptor/2600-daptor devices always use the default mappings. */
    bool isRemappable(int stick) const;
    void setDefaultMapping(Event::Type event, EventMode mode);

    /** define mappings for current controllers */
    void defineControllerMappings(Controller::Type type, Controller::Jack port,
                                  const Properties& properties,
                                  Controller::Type qtType1 = Controller::Type::Unknown,
                                  Controller::Type qtType2 = Controller::Type::Unknown);
    /** enable mappings for emulation mode */
    void enableEmulationMappings();

    void eraseMapping(Event::Type event, EventMode mode);
    void saveMapping();
    /** Remember the mappings; changes can be undone until they are saved. */
    void backupMapping() { myBackup = getMapping(); }
    void restoreMapping();
    string getMappingDesc(Event::Type, EventMode mode) const;

    /** Bind a physical joystick event to a virtual event/action. */
    bool addJoyMapping(Event::Type event, EventMode mode, int stick,
                       int button, JoyAxis axis, JoyDir adir);
    bool addJoyHatMapping(Event::Type event, EventMode mode, int stick,
                          int button, int hat, JoyHatDir hdir);

  #ifdef GUI_SUPPORT
    /** Start detecting the axis to be remapped. */
    void startAxisMapping();
    /** Finish mapping an axis which doesn't return; call this regularly. */
    void updateAxisMapping();
    /** Stop detecting, even if an axis is still moved. */
    void stopAxisMapping() { finishAxisMapping(false); }
  #endif

    /** Handle a physical joystick event. */
    void handleAxisEvent(int stick, int axis, int value);
    void handleBtnEvent(int stick, int button, bool pressed);
    void handleHatEvent(int stick, int hat, JoyHatMask value);
    /** Forget all activated events; required when they are cleared. */
    void clearEvents();

    Event::Type eventForAxis(EventMode mode, int stick, JoyAxis axis, JoyDir adir, int button) const {
      const PhysicalJoystickPtr& j = joy(stick);
      return j->joyMap.get(mode, button, axis, adir);
    }
    Event::Type eventForButton(EventMode mode, int stick, int button) const {
      const PhysicalJoystickPtr& j = joy(stick);
      return j->joyMap.get(mode, button);
    }
    Event::Type eventForHat(EventMode mode, int stick, int hat, JoyHatDir hatDir, int button) const {
      const PhysicalJoystickPtr& j = joy(stick);
      return j->joyMap.get(mode, button, hat, hatDir);
    }

    /** Returns a list containing minimal controller info (name, ID, port). */
    MinStickInfoList minStickList() const;

    void changeDigitalDeadZone(int direction = +1);
    void changeAnalogPaddleDeadZone(int direction = +1);
    void changeAnalogPaddleSensitivity(int direction = +1);
    void changeAnalogPaddleLinearity(int direction = +1);
    void changePaddleDejitterAveraging(int direction = +1);
    void changePaddleDejitterReaction(int direction = +1);
    void changeDigitalPaddleSensitivity(int direction = +1);
    void changeMousePaddleSensitivity(int direction = +1);
    void changeMouseTrackballSensitivity(int direction = +1);
    void changeDrivingSensitivity(int direction = +1);

  private:
    using StickDatabase = std::map<string, StickInfo, std::less<>>;
    using StickList = std::map<int, PhysicalJoystickPtr>;

    OSystem& myOSystem;
    EventHandler& myHandler;
    Event& myEvent;

    // Contains all joysticks that Stella knows about, indexed by name
    StickDatabase myDatabase;

    // Contains only joysticks that are currently available, indexed by id
    StickList mySticks;

    // Get joystick corresponding to given id (or nullptr if it doesn't exist)
    // Make this inline so it's as fast as possible
    PhysicalJoystickPtr joy(int id) const {
      const auto& i = mySticks.find(id);
      return i != mySticks.cend() ? i->second : nullptr;
    }

    // The mappings of all known joysticks, in the format they are saved
    nlohmann::json getMapping() const;

    // Add stick to stick database
    void addToDatabase(const PhysicalJoystickPtr& stick);

    // Is a Stelladaptor/2600-daptor assigned to the given port?
    bool hasAdaptor(bool left) const;

    // Set default mapping for given joystick when no mappings already exist
    void setStickDefaultMapping(int stick, Event::Type event, EventMode mode,
                                bool updateDefaults = false);

    friend std::ostream& operator<<(std::ostream& os, const PhysicalJoystickHandler& jh);

    static constexpr JoyDir convertAxisValue(int value) {
      return std::cmp_equal(value, std::to_underlying(JoyDir::NONE))
        ? JoyDir::NONE
        : value > 0 ? JoyDir::POS : JoyDir::NEG;
    }

    // Handle regular axis events (besides special Stelladaptor handling)
    void handleRegularAxisEvent(const PhysicalJoystickPtr& j,
                                int stick, int axis, int value);
    // Activate the event of an axis or hat direction, and release the one it
    // activated before; they differ when a button was pressed or released
    void activateEvent(Event::Type& active, Event::Type event);

  #ifdef GUI_SUPPORT
    // Track the axis direction held in the UI, and tell the UI about changes
    void updateUIAxis(const PhysicalJoystickPtr& j,
                      int stick, int axis, int value, bool notify);

    // Detect the axis to be remapped, which is the one that moved furthest
    void handleMappingAxis(const PhysicalJoystickPtr& j,
                           int stick, int axis, int value);
    // Map the detected axis, or drop it and tell the UI to forget it
    void finishAxisMapping(bool map);
  #endif

    // Structures used for action menu items
    struct EventMapping {
      Event::Type event{Event::NoType};
      int button{0};
      JoyAxis axis{JoyAxis::NONE};
      JoyDir adir{JoyDir::NONE};
      int hat{JOY_CTRL_NONE};
      JoyHatDir hdir{JoyHatDir::CENTER};
    };
    using EventMappingArray = std::vector<EventMapping>;
    using EventMappingSpan  = std::span<const EventMapping>;

    void setDefaultAction(int stick,
                          EventMapping map, Event::Type event = Event::NoType,
                          EventMode mode = EventMode::kEmulationMode,
                          bool updateDefaults = false);

    void applyDefaultActions(int stick, EventMappingSpan mappings,
      Event::Type event, EventMode mode, bool updateDefaults);

    /** return event mode for given property */
    static EventMode getMode(const Properties& properties, PropType propType);
    /** return event mode for given controller type */
    static EventMode getMode(Controller::Type type);

    /** returns the event's controller mode */
    static EventMode getEventMode(Event::Type event, EventMode mode);
    /** Checks event type. */
    static bool isJoystickEvent(Event::Type event);
    static bool isPaddleEvent(Event::Type event);
    static bool isKeyboardEvent(Event::Type event);
    static bool isDrivingEvent(Event::Type event);
    static bool isCommonEvent(Event::Type event);

    void enableCommonMappings();

    void enableMappings(const Event::EventSet& events, EventMode mode);
    void enableMapping(Event::Type event, EventMode mode);

  private:
  #ifdef GUI_SUPPORT
    // The axis detected while remapping, with positions relative to its start
    struct AxisMapping {
      int stick{-1};
      int axis{0};
      JoyDir dir{JoyDir::NONE};
      int peak{0};
      int last{0};
      uInt64 time{0};
    };
    AxisMapping myAxisMapping;
    // The stick with a button pressed while remapping, or -1
    int myMappingButtonStick{-1};

    // 10% ignores drift and noise, but still detects slowly turned spinners
    static constexpr int AXIS_MOVED = 3277;
    // An axis moved this far was pushed intentionally
    static constexpr int AXIS_PUSHED = 16384;
  #endif

    // The mappings to restore when changes are cancelled, or null
    nlohmann::json myBackup;

    EventMode myLeftMode{EventMode::kEmulationMode};
    EventMode myRightMode{EventMode::kEmulationMode};
    // Additional modes for QuadTari controller
    EventMode myLeft2ndMode{EventMode::kEmulationMode};
    EventMode myRight2ndMode{EventMode::kEmulationMode};

    // Controller menu and common emulation mappings
    static EventMappingArray DefaultMenuMapping;
    static EventMappingArray DefaultCommonMapping;
    // Controller specific mappings
    static EventMappingArray DefaultLeftJoystickMapping;
    static EventMappingArray DefaultRightJoystickMapping;
    static EventMappingArray DefaultLeftPaddlesMapping;
    static EventMappingArray DefaultRightPaddlesMapping;
    static EventMappingArray DefaultLeftAPaddlesMapping;
    static EventMappingArray DefaultLeftBPaddlesMapping;
    static EventMappingArray DefaultRightAPaddlesMapping;
    static EventMappingArray DefaultRightBPaddlesMapping;
    static EventMappingArray DefaultLeftKeyboardMapping;
    static EventMappingArray DefaultRightKeyboardMapping;
    static EventMappingArray DefaultLeftDrivingMapping;
    static EventMappingArray DefaultRightDrivingMapping;

    static constexpr BSPF::array2D<Event::Type, 2, 2> SA_Axis = {{
      { Event::SALeftAxis0Value,  Event::SALeftAxis1Value  },
      { Event::SARightAxis0Value, Event::SARightAxis1Value }
    }};
};

#endif  // PHYSICAL_JOYSTICK_HANDLER_HXX
