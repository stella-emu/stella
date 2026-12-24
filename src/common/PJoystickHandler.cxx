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

#include "OSystem.hxx"
#include "Console.hxx"
#include "Paddles.hxx"
#include "PointingDevice.hxx"
#include "Driving.hxx"
#include "Settings.hxx"
#include "EventHandler.hxx"
#include "PJoystickHandler.hxx"
#include "Logger.hxx"

#ifdef GUI_SUPPORT
  #include "DialogContainer.hxx"
#endif

using nlohmann::json;

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::PhysicalJoystickHandler(
      OSystem& system, EventHandler& handler, Event& event)
  : myOSystem{system},
    myHandler{handler},
    myEvent{event}
{
  if(myOSystem.settings().getInt("event_ver") != Event::VERSION) {
    Logger::info("event version mismatch; dropping previous joystick mappings");

    return;
  }

  json mappings;
  const string_view serializedMapping = myOSystem.settings().getString("joymap");

  try {
    mappings = json::parse(serializedMapping);
  } catch (const json::exception&) {
    Logger::info("converting legacy joystick mappings");

    mappings = convertLegacyMapping(serializedMapping);
  }

  for (const json& mapping: mappings) {
    if (!mapping.contains("name") || !mapping.at("name").is_string()) {
      Logger::error("ignoring bad joystick mapping");
      continue;
    }

    // Stelladaptor/2600-daptor devices always use the default mappings
    const string name = mapping.at("name").get<string>();
    if(!PhysicalJoystick::isAdaptorName(name))
      myDatabase.emplace(name, StickInfo(mapping));
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
json PhysicalJoystickHandler::convertLegacyMapping(string_view mapping)
{
  constexpr char CTRL_DELIM = '^';

  json convertedMapping = json::array();

  // Skip the first segment (event list size)
  auto pos = mapping.find(CTRL_DELIM);
  if(pos == string_view::npos)
    return convertedMapping;

  mapping = mapping.substr(pos + 1);

  while(!mapping.empty())
  {
    pos = mapping.find(CTRL_DELIM);
    const string_view joymap = mapping.substr(0, pos);

    const auto nameEnd = joymap.find(PhysicalJoystick::MODE_DELIM);
    const string_view joyname = joymap.substr(0, nameEnd);

    convertedMapping.push_back(
      PhysicalJoystick::convertLegacyMapping(joymap, joyname));

    if(pos == string_view::npos) break;
    mapping = mapping.substr(pos + 1);
  }

  return convertedMapping;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
int PhysicalJoystickHandler::add(const PhysicalJoystickPtr& stick)
{
  // Skip if we couldn't open it for any reason
  if(stick->ID < 0)
    return -1;

  // Figure out what type of joystick this is
  if(PhysicalJoystick::isAdaptorName(stick->name))
  {
    // Use the first free port in 'saport' order; adaptors already plugged in
    // keep theirs
    const bool leftFirst =
      !BSPF::equalsIgnoreCase(myOSystem.settings().getString("saport"), "rl");
    if(!hasAdaptor(leftFirst))
      stick->setAdaptorPort(leftFirst);
    else if(!hasAdaptor(!leftFirst))
      stick->setAdaptorPort(!leftFirst);
    else
    {
      Logger::info(std::format("Ignored joystick {}, both ports are in use:\n  {}\n",
                               stick->ID, stick->about()));
      return -1;
    }
  }
  else
  {
    // We need unique names for mappable devices
    // If a name is already in use, we append the first free ' #x'
    const auto inUse = [&](string_view name) {
      const auto it = myDatabase.find(name);
      return it != myDatabase.end() && it->second.joy;
    };
    const string baseName = stick->name;
    for(int i = 2; inUse(stick->name); ++i)
      stick->name = std::format("{} #{}", baseName, i);

    stick->type = PhysicalJoystick::Type::REGULAR;
  }

  // Use the lowest free slot
  const auto slotInUse = [&](int slot) {
    return std::ranges::any_of(mySticks,
      [slot](const auto& s) { return s.second->slot == slot; });
  };
  stick->slot = 0;
  while(slotInUse(stick->slot))
    ++stick->slot;

  mySticks[stick->ID] = stick;
  addToDatabase(stick);

  // We're potentially swapping out an input device behind the back of
  // the Event system, so we make sure all Stelladaptor-generated events
  // are reset
  for(const auto& axisList: SA_Axis)
    for(const auto axis: axisList)
      myEvent.set(axis, 0);

  return stick->ID;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::addToDatabase(const PhysicalJoystickPtr& stick)
{
  // Add stick to database
  const auto it = myDatabase.find(stick->name);
  bool hasMappings = false;
  if(it != myDatabase.end()) // already present
  {
    it->second.joy = stick;
    hasMappings = stick->setMap(it->second.mapping) && stick->joyMap.size() > 0;
  }
  else // adding for the first time
  {
    const StickInfo info("", stick);
    myDatabase.emplace(stick->name, info);
  }

  if(hasMappings)
    enableEmulationMappings();
  else
  {
    // New stick, or its saved mappings are invalid or completely empty
    stick->eraseAllMaps();
    setStickDefaultMapping(stick->ID, Event::NoType, EventMode::kMenuMode);
    setStickDefaultMapping(stick->ID, Event::NoType, EventMode::kEmulationMode);
  }

  Logger::info(std::format("Added joystick {}:\n  {}\n",
                           stick->ID, stick->about()));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PhysicalJoystickHandler::remove(int id)
{
  // When a joystick is removed, we delete the actual joystick object but
  // remember its mapping, since it will eventually be saved to settings

  // Sticks that are removed must have initially been added
  // So we use the 'active' joystick list to access them
  try
  {
    const PhysicalJoystickPtr stick = mySticks.at(id);

    const auto it = myDatabase.find(stick->name);
    if(it != myDatabase.end() && it->second.joy == stick)
    {
      Logger::info(std::format("Removed joystick {}:\n  {}\n",
        mySticks[id]->ID, mySticks[id]->about()));

      // Remove joystick, but remember mapping (adaptors have none to remember)
      if(stick->isAdaptor())
        myDatabase.erase(it);
      else
      {
        it->second.mapping = stick->getMap();
        it->second.joy = nullptr;
      }
      mySticks.erase(id);

      return true;
    }
  }
  catch(const std::out_of_range&)
  {
    return false;
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PhysicalJoystickHandler::remove(string_view name)
{
  const auto it = myDatabase.find(name);
  if(it != myDatabase.end() && it->second.joy == nullptr)
  {
    myDatabase.erase(it);
    return true;
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::setPort(string_view name, PhysicalJoystick::Port port)
{
  const auto it = myDatabase.find(name);
  if(it != myDatabase.end() && it->second.joy != nullptr)
  {
    it->second.joy->setPort(port);
    // TODO: update mappings
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::mapStelladaptors(string_view saport)
{
  // saport will have two values:
  //   'lr' means treat first valid adaptor as left port, second as right port
  //   'rl' means treat first valid adaptor as right port, second as left port
  const bool swapPorts = BSPF::equalsIgnoreCase(saport, "rl") !=
    BSPF::equalsIgnoreCase(myOSystem.settings().getString("saport"), "rl");

  myOSystem.settings().setValue("saport", saport);
  if(!swapPorts)
    return;

  // Remove all entries first, since two adaptors can trade names
  for(const auto& [_id, _stick]: mySticks)
    if(_stick->isAdaptor())
      myDatabase.erase(_stick->name);

  for(const auto& [_id, _stick]: mySticks)
    if(_stick->isAdaptor())
    {
      _stick->setAdaptorPort(!_stick->isLeftAdaptor());
      _stick->eraseAllMaps();
      addToDatabase(_stick);
    }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PhysicalJoystickHandler::hasStelladaptors() const
{
  return hasAdaptor(true) || hasAdaptor(false);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PhysicalJoystickHandler::hasAdaptor(bool left) const
{
  return std::ranges::any_of(mySticks, [left](const auto& stick) {
    const auto& [_id, _joyptr] = stick;
    return _joyptr->isAdaptor() && _joyptr->isLeftAdaptor() == left;
  });
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PhysicalJoystickHandler::isRemappable(int stick) const
{
  const PhysicalJoystickPtr j = joy(stick);
  return j && !j->isAdaptor();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
// Depending on parameters, this method does the following:
// 1. update all events with default (event == Event::NoType, updateDefault == true)
// 2. reset all events to default    (event == Event::NoType, updateDefault == false)
// 3. reset one event to default     (event != Event::NoType)
void PhysicalJoystickHandler::setDefaultAction(int stick,
    EventMapping map, Event::Type event, EventMode mode, bool updateDefaults)
{
  const PhysicalJoystickPtr j = joy(stick);

  // If event is 'NoType', erase and reset all mappings
  // Otherwise, only reset the given event
  const bool eraseAll = !updateDefaults && (event == Event::NoType);

  if(updateDefaults)
  {
    // if there is no existing mapping for the event and
    //  the default mapping for the event is unused, set default key for event
    if(j->joyMap.getEventMapping(map.event, mode).empty() &&
       !j->joyMap.check(mode, map.button, map.axis, map.adir, map.hat, map.hdir))
    {
      if (map.hat == JOY_CTRL_NONE)
        addJoyMapping(map.event, mode, stick, map.button, map.axis, map.adir);
      else
        addJoyHatMapping(map.event, mode, stick, map.button, map.hat, map.hdir);
    }
  }
  else if(eraseAll || map.event == event)
  {
    // TODO: allow for multiple defaults
    //j->joyMap.eraseEvent(map.event, mode);
    if (map.hat == JOY_CTRL_NONE)
      addJoyMapping(map.event, mode, stick, map.button, map.axis, map.adir);
    else
      addJoyHatMapping(map.event, mode, stick, map.button, map.hat, map.hdir);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::applyDefaultActions(int stick, EventMappingSpan mappings,
  Event::Type event, EventMode mode, bool updateDefaults)
{
  for(const auto& item: mappings)
    setDefaultAction(stick, item, event, mode, updateDefaults);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::setStickDefaultMapping(
    int stick, Event::Type event, EventMode mode, bool updateDefaults)
{
  const PhysicalJoystickPtr j = joy(stick);

  if(j)
  {
    switch(mode)
    {
      case EventMode::kEmulationMode:
      {
        // A regular joystick defaults to left or right based on
        // the defined port or slot number being even or odd;
        // 'daptor' joysticks request a specific port
        bool useLeftMappings = true;
        if(j->type == PhysicalJoystick::Type::REGULAR)
        {
          useLeftMappings = j->port == PhysicalJoystick::Port::LEFT
            || (j->port == PhysicalJoystick::Port::AUTO && (j->slot % 2) == 0);
        }
        else
          useLeftMappings =
            j->type == PhysicalJoystick::Type::LEFT_STELLADAPTOR ||
            j->type == PhysicalJoystick::Type::LEFT_2600DAPTOR;

        if(useLeftMappings)
        {
          // put all controller events into their own mode's mappings
          applyDefaultActions(stick, DefaultLeftJoystickMapping, event,
                              EventMode::kJoystickMode, updateDefaults);
          applyDefaultActions(stick, DefaultLeftKeyboardMapping, event,
                              EventMode::kKeyboardMode, updateDefaults);
          applyDefaultActions(stick, DefaultLeftDrivingMapping, event,
                              EventMode::kDrivingMode,  updateDefaults);
        }
        else
        {
          // put all controller events into their own mode's mappings
          applyDefaultActions(stick, DefaultRightJoystickMapping, event,
                              EventMode::kJoystickMode, updateDefaults);
          applyDefaultActions(stick, DefaultRightKeyboardMapping, event,
                              EventMode::kKeyboardMode, updateDefaults);
          applyDefaultActions(stick, DefaultRightDrivingMapping, event,
                              EventMode::kDrivingMode,  updateDefaults);
        }

        // Regular joysticks can only be used by one player at a time,
        // so we need to separate the paddles onto different
        // devices. The Stelladaptor and 2600-daptor controllers support
        // two players each when used as paddles, so are different.
        const int paddlesPerJoystick = (j->type == PhysicalJoystick::Type::REGULAR) ? 1 : 2;

        if(paddlesPerJoystick == 2)
        {
          const EventMappingSpan paddleMappings = useLeftMappings
            ? EventMappingSpan{DefaultLeftPaddlesMapping}
            : EventMappingSpan{DefaultRightPaddlesMapping};
          applyDefaultActions(stick, paddleMappings, event, EventMode::kPaddlesMode, updateDefaults);
        }
        else
        {
          // One paddle per joystick means we need different defaults,
          // such that each player gets the same mapping.

          // This mapping is:
          // - slot 0: left paddle A
          // - slot 1: left paddle B
          // - slot 2: right paddle A
          // - slot 3: right paddle B
          // A defined port overrides left/right
          const bool useLeftPaddleMappings = j->port == PhysicalJoystick::Port::AUTO
            ? (j->slot % 4) < 2
            : j->port == PhysicalJoystick::Port::LEFT;
          const bool useAPaddleMappings = (j->slot % 2) == 0;

          const EventMappingSpan paddleMappings =
            useLeftPaddleMappings
              ? (useAPaddleMappings
                  ? EventMappingSpan{DefaultLeftAPaddlesMapping}
                  : EventMappingSpan{DefaultLeftBPaddlesMapping})
              : (useAPaddleMappings
                  ? EventMappingSpan{DefaultRightAPaddlesMapping}
                  : EventMappingSpan{DefaultRightBPaddlesMapping});

          applyDefaultActions(stick, paddleMappings, event,
                              EventMode::kPaddlesMode, updateDefaults);
        }

        applyDefaultActions(stick, DefaultCommonMapping, event,
                            EventMode::kCommonMode, updateDefaults);
        // update running emulation mapping too
        enableEmulationMappings();
        break;
      }

      case EventMode::kMenuMode:
        applyDefaultActions(stick, DefaultMenuMapping, event,
                            EventMode::kMenuMode, updateDefaults);
        break;

      default:
        break;
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::setDefaultMapping(Event::Type event, EventMode mode)
{
  eraseMapping(event, mode);
  for (const auto& [_id, _joyptr]: mySticks)
    setStickDefaultMapping(_id, event, mode);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::defineControllerMappings(
  Controller::Type type, Controller::Jack port, const Properties& properties,
  Controller::Type qtType1, Controller::Type qtType2)
{
  // Determine controller events to use
  if(type == Controller::Type::QuadTari)
  {
    if(port == Controller::Jack::Left)
    {
      myLeftMode = getMode(qtType1);
      myLeft2ndMode = getMode(qtType2);
    }
    else
    {
      myRightMode = getMode(qtType1);
      myRight2ndMode = getMode(qtType2);
    }
  }
  else
  {
    const EventMode mode = getMode(type);

    // No QuadTari here, so no second controller mappings either
    if(port == Controller::Jack::Left)
    {
      myLeftMode = mode;
      myLeft2ndMode = EventMode::kEmulationMode;
    }
    else
    {
      myRightMode = mode;
      myRight2ndMode = EventMode::kEmulationMode;
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
EventMode PhysicalJoystickHandler::getMode(const Properties& properties,
                                           PropType propType)
{
  string_view propName = properties.get(propType);

  if(!propName.empty())
    return getMode(Controller::getType(propName));

  return EventMode::kJoystickMode;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
EventMode PhysicalJoystickHandler::getMode(Controller::Type type)
{
  switch(type)
  {
    using enum Controller::Type;
    case Keyboard:
    case KidVid:
      return EventMode::kKeyboardMode;

    case Paddles:
    case PaddlesIAxDr:
    case PaddlesIAxis:
      return EventMode::kPaddlesMode;

    case CompuMate:
      return EventMode::kCompuMateMode;

    case Driving:
      return EventMode::kDrivingMode;

    default:
      // let's use joystick then
      return EventMode::kJoystickMode;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::enableEmulationMappings()
{
  for(const auto& stick: mySticks)
  {
    const PhysicalJoystickPtr j = stick.second;

    // start from scratch and enable common mappings
    j->joyMap.eraseMode(EventMode::kEmulationMode);
  }

  enableCommonMappings();

  // Process in increasing priority order, so that in case of mapping clashes
  //  the higher priority controller has preference
  switch(myRight2ndMode)
  {
    case EventMode::kPaddlesMode:
      enableMappings(QTPaddles4Events, EventMode::kPaddlesMode);
      break;

    case EventMode::kEmulationMode: // no QuadTari
      break;

    default:
      enableMappings(QTJoystick4Events, EventMode::kJoystickMode);
      break;
  }

  switch(myLeft2ndMode)
  {
    case EventMode::kPaddlesMode:
      enableMappings(QTPaddles3Events, EventMode::kPaddlesMode);
      break;

    case EventMode::kEmulationMode: // no QuadTari
      break;

    default:
      enableMappings(QTJoystick3Events, EventMode::kJoystickMode);
      break;
  }

  // enable right mode first, so that in case of mapping clashes the left controller has preference
  switch(myRightMode)
  {
    case EventMode::kPaddlesMode:
      enableMappings(RightPaddlesEvents, EventMode::kPaddlesMode);
      break;

    case EventMode::kKeyboardMode:
      enableMappings(RightKeyboardEvents, EventMode::kKeyboardMode);
      break;

    case EventMode::kDrivingMode:
      enableMappings(RightDrivingEvents, EventMode::kDrivingMode);
      break;

    default:
      enableMappings(RightJoystickEvents, EventMode::kJoystickMode);
      break;
  }

  switch(myLeftMode)
  {
    case EventMode::kPaddlesMode:
      enableMappings(LeftPaddlesEvents, EventMode::kPaddlesMode);
      break;

    case EventMode::kKeyboardMode:
      enableMappings(LeftKeyboardEvents, EventMode::kKeyboardMode);
      break;

    case EventMode::kDrivingMode:
      enableMappings(LeftDrivingEvents, EventMode::kDrivingMode);
      break;

    default:
      enableMappings(LeftJoystickEvents, EventMode::kJoystickMode);
      break;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::enableCommonMappings()
{
  for (int i = Event::NoType + 1; i < Event::LastType; i++)
  {
    const auto event = static_cast<Event::Type>(i);

    if(isCommonEvent(event))
      enableMapping(event, EventMode::kCommonMode);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::enableMappings(const Event::EventSet& events, EventMode mode)
{
  for (const auto& event: events)
    enableMapping(event, mode);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::enableMapping(Event::Type event, EventMode mode)
{
  // copy from controller mode into emulation mode
  for(const auto& stick: mySticks)
  {
    const PhysicalJoystickPtr j = stick.second;

    const JoyMap::JoyMappingArray joyMappings = j->joyMap.getEventMapping(event, mode);

    for (const auto& mapping: joyMappings)
      j->joyMap.add(event, EventMode::kEmulationMode, mapping.button,
                    mapping.axis, mapping.adir, mapping.hat, mapping.hdir);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
EventMode PhysicalJoystickHandler::getEventMode(Event::Type event, EventMode mode)
{
  if(mode == EventMode::kEmulationMode)
  {
    if(isJoystickEvent(event))
      return EventMode::kJoystickMode;

    if(isPaddleEvent(event))
      return EventMode::kPaddlesMode;

    if(isKeyboardEvent(event))
      return EventMode::kKeyboardMode;

    if(isDrivingEvent(event))
      return EventMode::kDrivingMode;

    if(isCommonEvent(event))
      return EventMode::kCommonMode;
  }

  return mode;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PhysicalJoystickHandler::isJoystickEvent(Event::Type event)
{
  return LeftJoystickEvents.contains(event)
    || QTJoystick3Events.contains(event)
    || RightJoystickEvents.contains(event)
    || QTJoystick4Events.contains(event);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PhysicalJoystickHandler::isPaddleEvent(Event::Type event)
{
  return LeftPaddlesEvents.contains(event)
    || QTPaddles3Events.contains(event)
    || RightPaddlesEvents.contains(event)
    || QTPaddles4Events.contains(event);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PhysicalJoystickHandler::isKeyboardEvent(Event::Type event)
{
  return LeftKeyboardEvents.contains(event)
    || RightKeyboardEvents.contains(event);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PhysicalJoystickHandler::isDrivingEvent(Event::Type event)
{
  return LeftDrivingEvents.contains(event)
    || RightDrivingEvents.contains(event);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PhysicalJoystickHandler::isCommonEvent(Event::Type event)
{
  return !(isJoystickEvent(event) || isPaddleEvent(event)
    || isKeyboardEvent(event) || isDrivingEvent(event));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::eraseMapping(Event::Type event, EventMode mode)
{
  // If event is 'NoType', erase and reset all mappings
  // Otherwise, only reset the given event
  if(event == Event::NoType)
  {
    for(const auto& [_id, _joyptr]: mySticks)
    {
      if(_joyptr->isAdaptor())
        continue;

      _joyptr->eraseMap(mode);          // erase all events
      if(mode == EventMode::kEmulationMode)
      {
        _joyptr->eraseMap(EventMode::kCommonMode);
        _joyptr->eraseMap(EventMode::kJoystickMode);
        _joyptr->eraseMap(EventMode::kPaddlesMode);
        _joyptr->eraseMap(EventMode::kDrivingMode);
        _joyptr->eraseMap(EventMode::kKeyboardMode);
      }
    }
  }
  else
  {
    for(const auto& [_id, _joyptr]: mySticks)
    {
      if(_joyptr->isAdaptor())
        continue;

      _joyptr->eraseEvent(event, mode); // only reset the specific event
      _joyptr->eraseEvent(event, getEventMode(event, mode));
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::saveMapping()
{
  // Save the joystick mapping hash table, making sure to update it with
  // any changes that have been made during the program run
  json mapping = json::array();

  for(const auto& [_name, _info]: myDatabase)
  {
    if(_info.joy && _info.joy->isAdaptor())
      continue;

    const json map = _info.joy ? _info.joy->getMap() : _info.mapping;

    if (!map.is_null()) mapping.emplace_back(map);
  }

  myOSystem.settings().setValue("joymap", mapping.dump(2, ' ', false,
                                                 json::error_handler_t::replace));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string PhysicalJoystickHandler::getMappingDesc(Event::Type event, EventMode mode) const
{
  const EventMode evMode = getEventMode(event, mode);
  string desc;
  desc.reserve(100);

  for(const auto& [_id, _joyptr]: mySticks)
  {
    if(_joyptr && !_joyptr->joyMap.getEventMapping(event, evMode).empty())
    {
      if(!desc.empty())
        desc += ", ";
      desc += _joyptr->joyMap.getEventMappingDesc(_joyptr->slot, event, evMode);
    }
  }
  return desc;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PhysicalJoystickHandler::addJoyMapping(Event::Type event, EventMode mode,
    int stick, int button, JoyAxis axis, JoyDir adir)
{
  const PhysicalJoystickPtr j = joy(stick);

  if(j && event < Event::LastType &&
      (button == JOY_CTRL_NONE || (button >= 0 && button < j->numButtons)) &&
      (axis == JoyAxis::NONE || I32(axis) < j->numAxes))
  {
    const EventMode evMode = getEventMode(event, mode);

    // This confusing code is because each axis has two associated values,
    // but analog events only affect one of the axis.
    if (Event::isAnalog(event))
      adir = JoyDir::ANALOG;

    // avoid double mapping in common and controller modes
    if (evMode == EventMode::kCommonMode)
    {
      // erase identical mappings for all controller modes
      j->joyMap.erase(EventMode::kJoystickMode, button, axis, adir);
      j->joyMap.erase(EventMode::kPaddlesMode, button, axis, adir);
      //j->joyMap.erase(EventMode::kKeyboardMode, button, axis, adir); // no common buttons in keyboard mode!
      j->joyMap.erase(EventMode::kCompuMateMode, button, axis, adir);
      j->joyMap.erase(EventMode::kDrivingMode, button, axis, adir);
    }
    else if (evMode != EventMode::kMenuMode && evMode != EventMode::kKeyboardMode)
    {
      // erase identical mapping for kCommonMode; keyboard mode may share buttons
      j->joyMap.erase(EventMode::kCommonMode, button, axis, adir);
    }

    j->joyMap.add(event, evMode, button, axis, adir);
    return true;
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PhysicalJoystickHandler::addJoyHatMapping(Event::Type event, EventMode mode,
    int stick, int button, int hat, JoyHatDir hdir)
{
  const PhysicalJoystickPtr j = joy(stick);

  if(j && event < Event::LastType &&
     (button == JOY_CTRL_NONE || (button >= 0 && button < j->numButtons)) &&
     hat >= 0 && hat < j->numHats && hdir != JoyHatDir::CENTER)
  {
    const EventMode evMode = getEventMode(event, mode);

    // avoid double mapping in common and controller modes
    if (evMode == EventMode::kCommonMode)
    {
      // erase identical mappings for all controller modes
      j->joyMap.erase(EventMode::kJoystickMode, button, hat, hdir);
      j->joyMap.erase(EventMode::kPaddlesMode, button, hat, hdir);
      j->joyMap.erase(EventMode::kKeyboardMode, button, hat, hdir);
      j->joyMap.erase(EventMode::kDrivingMode, button, hat, hdir);
      j->joyMap.erase(EventMode::kCompuMateMode, button, hat, hdir);
    }
    else if (evMode != EventMode::kMenuMode)
    {
      // erase identical mapping for kCommonMode
      j->joyMap.erase(EventMode::kCommonMode, button, hat, hdir);
    }

    j->joyMap.add(event, evMode, button, hat, hdir);
    return true;
  }
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::handleAxisEvent(int stick, int axis, int value)
{
  const PhysicalJoystickPtr& j = joy(stick);

  if(j)
  {
    switch(j->type)
    {
      using enum PhysicalJoystick::Type;
      // Since the various controller classes deal with Stelladaptor
      // devices differently, we send the raw X and Y axis data directly,
      // and let the controller handle it
      // These events don't have to pass through handleEvent, since
      // they can never be remapped
      case LEFT_STELLADAPTOR:
      case LEFT_2600DAPTOR:
      case RIGHT_STELLADAPTOR:
      case RIGHT_2600DAPTOR:
      {
        const bool isLeft = (j->type == LEFT_STELLADAPTOR ||
                             j->type == LEFT_2600DAPTOR);
        const auto port = isLeft ? 0UZ : 1UZ;
        // There's no console in the launcher
        const auto isDriving = [&] {
          const auto& ctrl = isLeft ? myOSystem.console().leftController()
                                    : myOSystem.console().rightController();
          return ctrl.type() == Controller::Type::Driving;
        };
        if(myOSystem.hasConsole() && isDriving())
        {
          if(std::cmp_less(axis, SA_Axis[port].size()))
            myEvent.set(SA_Axis[port][axis], value);
        }
        else
          handleRegularAxisEvent(j, stick, axis, value);
        break;
      }
      default:  // PhysicalJoystick::Type::REGULAR
        handleRegularAxisEvent(j, stick, axis, value);
    }
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::handleRegularAxisEvent(const PhysicalJoystickPtr& j,
                                                     int stick, int axis, int value)
{
  const int button = j->buttonLast;

#ifdef GUI_SUPPORT
  // Always track the axis, but only tell the UI when it isn't remapping
  const bool isUI = myHandler.state() != EventHandlerState::EMULATION
    && myHandler.hasOverlay() && myHandler.overlay().repeatEnabled();
  updateUIAxis(j, stick, axis, value, isUI);
#endif

  if(myHandler.state() == EventHandlerState::EMULATION)
  {
    // Check for analog events, which are handled differently
    // A value change lower than ~90% indicates analog input
    const Event::Type eventAxisAnalog =
      (abs(j->axisLastValue[axis] - value) < 30000)
        ? j->joyMap.get(EventMode::kEmulationMode, button,
            static_cast<JoyAxis>(axis), JoyDir::ANALOG)
        : Event::Type::NoType;

    if(eventAxisAnalog != Event::Type::NoType)
      myHandler.handleEvent(eventAxisAnalog, value);
    else
    {
      // Otherwise, we assume the event is digital
      // Every axis event has two associated values, negative and positive
      const Event::Type eventAxisNeg = j->joyMap.get(EventMode::kEmulationMode, button,
                                                     static_cast<JoyAxis>(axis), JoyDir::NEG);
      const Event::Type eventAxisPos = j->joyMap.get(EventMode::kEmulationMode, button,
                                                     static_cast<JoyAxis>(axis), JoyDir::POS);

      if(value > Controller::digitalDeadZone())
        myHandler.handleEvent(eventAxisPos);
      else if(value < -Controller::digitalDeadZone())
        myHandler.handleEvent(eventAxisNeg);
      else
      {
        // Treat any dead zone value as zero
        value = 0;

        // Now filter out consecutive, similar values
        // (only pass on the event if the state has changed)
        if(j->axisLastValue[axis] != value)
        {
          // Turn off both events, since we don't know exactly which one
          // was previously activated.
          myHandler.handleEvent(eventAxisNeg, 0);
          myHandler.handleEvent(eventAxisPos, 0);
        }
      }
    }
    j->axisLastValue[axis] = value;
  }
#ifdef GUI_SUPPORT
  else if(isUI)
    j->axisLastValue[axis] = value - j->axisRestValue(axis);
  else if(myHandler.hasOverlay())
  {
    // Fixed floor, not digitalDeadZone(), so incremental encoders (spinners) aren't silently blocked.
    constexpr int OVERLAY_AXIS_THRESHOLD = 200;
    // Measure deflection from rest, so off-centre axes don't block remapping
    value -= j->axisRestValue(axis);
    if((abs(j->axisLastValue[axis] - value) > OVERLAY_AXIS_THRESHOLD))
    {
      // Clamp to simulate digital input (the only thing the underlying code understands)
      if(value > OVERLAY_AXIS_THRESHOLD)
        value = 32000;
      else if(value < -OVERLAY_AXIS_THRESHOLD)
        value = -32000;
      else
        value = 0;

      // Only pass on the event if the state has changed
      if(value != j->axisLastValue[axis])
        myHandler.overlay().handleJoyAxisEvent(stick, static_cast<JoyAxis>(axis),
                                               convertAxisValue(value), button);
    }
    else
      myHandler.overlay().handleJoyAxisEvent(stick, static_cast<JoyAxis>(axis), JoyDir::NONE, button);
    j->axisLastValue[axis] = value;
  }
#endif
}

#ifdef GUI_SUPPORT
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::updateUIAxis(const PhysicalJoystickPtr& j,
                                           int stick, int axis, int value,
                                           bool notify)
{
  // Fixed, since the dead zone settings are meant for emulated controllers;
  // releasing later than pressing prevents jitter from repeating the event
  static constexpr int PRESS = 16384, RELEASE = 12288;

  const auto send = [&](JoyDir dir) {
    if(notify)
      myHandler.overlay().handleJoyAxisEvent(stick, static_cast<JoyAxis>(axis),
                                             dir, j->buttonLast);
  };
  value -= j->axisRestValue(axis);

  if(j->uiAxis == axis && (j->uiAxisDir == JoyDir::POS ? value : -value) < RELEASE)
  {
    j->uiAxis = JOY_CTRL_NONE;
    send(JoyDir::NONE);
  }

  // Adaptor joysticks are digital; slower changes come from a paddle
  const bool isPaddle = j->isAdaptor() &&
    abs(value - j->axisLastValue[axis]) < PRESS;

  // Only one direction at a time, so diagonals don't navigate twice
  if(j->uiAxis == JOY_CTRL_NONE && abs(value) > PRESS && !isPaddle)
  {
    j->uiAxis = axis;
    j->uiAxisDir = convertAxisValue(value);
    send(j->uiAxisDir);
  }
}
#endif

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::handleBtnEvent(int stick, int button, bool pressed)
{
  const PhysicalJoystickPtr j = joy(stick);

  if(j)
  {
    j->buttonLast = pressed ? button : JOY_CTRL_NONE;

    // Handle buttons which switch eventhandler state
    if(!pressed && myHandler.changeStateByEvent(j->joyMap.get(EventMode::kEmulationMode, button)))
      return;

    // Determine which mode we're in, then send the event to the appropriate place
    if(myHandler.state() == EventHandlerState::EMULATION)
      myHandler.handleEvent(j->joyMap.get(EventMode::kEmulationMode, button), pressed);
#ifdef GUI_SUPPORT
    else if(myHandler.hasOverlay())
      myHandler.overlay().handleJoyBtnEvent(stick, button, pressed);
#endif
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::handleHatEvent(int stick, int hat, JoyHatMask value)
{
  // Preprocess all hat events, converting to Stella JoyHatDir type
  // Generate multiple equivalent hat events representing combined direction
  // when we get a diagonal hat event

  const PhysicalJoystickPtr j = joy(stick);

  if(j)
  {
    const int button = j->buttonLast;
    const Bitmask::Enum hat_value{value};

    if(myHandler.state() == EventHandlerState::EMULATION)
    {
      myHandler.handleEvent(j->joyMap.get(EventMode::kEmulationMode,
                                          button, hat, JoyHatDir::UP),
                                          hat_value.any_of(JoyHatMask::UP));
      myHandler.handleEvent(j->joyMap.get(EventMode::kEmulationMode,
                                          button, hat, JoyHatDir::RIGHT),
                                          hat_value.any_of(JoyHatMask::RIGHT));
      myHandler.handleEvent(j->joyMap.get(EventMode::kEmulationMode,
                                          button, hat, JoyHatDir::DOWN),
                                          hat_value.any_of(JoyHatMask::DOWN));
      myHandler.handleEvent(j->joyMap.get(EventMode::kEmulationMode,
                                          button, hat, JoyHatDir::LEFT),
                                          hat_value.any_of(JoyHatMask::LEFT));
    }
#ifdef GUI_SUPPORT
    else if(myHandler.hasOverlay())
    {
      if(value == JoyHatMask::CENTER)
        myHandler.overlay().handleJoyHatEvent(stick, hat, JoyHatDir::CENTER, button);
      else
      {
        if(hat_value.any_of(JoyHatMask::UP))
          myHandler.overlay().handleJoyHatEvent(stick, hat, JoyHatDir::UP, button);
        if(hat_value.any_of(JoyHatMask::RIGHT))
          myHandler.overlay().handleJoyHatEvent(stick, hat, JoyHatDir::RIGHT, button);
        if(hat_value.any_of(JoyHatMask::DOWN))
          myHandler.overlay().handleJoyHatEvent(stick, hat, JoyHatDir::DOWN, button);
        if(hat_value.any_of(JoyHatMask::LEFT))
          myHandler.overlay().handleJoyHatEvent(stick, hat, JoyHatDir::LEFT, button);
      }
    }
#endif
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::MinStickInfoList PhysicalJoystickHandler::minStickList() const
{
  MinStickInfoList list;
  list.reserve(myDatabase.size());

  std::ranges::transform(myDatabase, std::back_inserter(list),
    [](const auto& entry) {
      const auto& [_name, _info] = entry;
      return MinStickInfo(_name,
        _info.joy ? _info.joy->ID : -1,
        _info.joy ? _info.joy->slot : -1,
        _info.joy ? _info.joy->port : PhysicalJoystick::Port::AUTO);
    });
  return list;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
std::ostream& operator<<(std::ostream& os, const PhysicalJoystickHandler& jh)
{
  os << "---------------------------------------------------------\n"
     << "joy database:\n";
  for(const auto& [_name, _info]: jh.myDatabase)
    os << _name << '\n' << _info << "\n\n";

  os << "---------------------\n"
     << "joy active:\n";
  for(const auto& [_id, _joyptr]: jh.mySticks)
    os << _id << ": " << *_joyptr << '\n';
  os << "---------------------------------------------------------"
     << "\n\n\n";

  return os;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::changeDigitalDeadZone(int direction)
{
  const int deadZone =
    BSPF::clamp(myOSystem.settings().getInt("joydeadzone") + direction,
                Controller::MIN_DIGITAL_DEADZONE, Controller::MAX_DIGITAL_DEADZONE);
  myOSystem.settings().setValue("joydeadzone", deadZone);

  Controller::setDigitalDeadZone(deadZone);

  myOSystem.frameBuffer().showGaugeMessage(
    "Joystick dead zone",
    std::format("{}%", I32(
      std::round(Controller::digitalDeadZoneValue(deadZone) * 100.F / 32768))),
    deadZone,
    Controller::MIN_DIGITAL_DEADZONE, Controller::MAX_DIGITAL_DEADZONE);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::changeAnalogPaddleDeadZone(int direction)
{
  const int deadZone =
    BSPF::clamp(myOSystem.settings().getInt("paddledeadzone") + direction,
                Controller::MIN_ANALOG_DEADZONE, Controller::MAX_ANALOG_DEADZONE);
  myOSystem.settings().setValue("paddledeadzone", deadZone);

  Controller::setAnalogDeadZone(deadZone);

  myOSystem.frameBuffer().showGaugeMessage(
    "Paddle/driving dead zone",
    std::format("{}%", I32(
      std::round(Controller::analogDeadZoneValue(deadZone) * 100.F / 32768))),
    deadZone,
    Controller::MIN_ANALOG_DEADZONE, Controller::MAX_ANALOG_DEADZONE);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::changeAnalogPaddleSensitivity(int direction)
{
  const int sense =
    BSPF::clamp(myOSystem.settings().getInt("psense") + direction,
                Paddles::MIN_ANALOG_SENSE, Paddles::MAX_ANALOG_SENSE);
  myOSystem.settings().setValue("psense", sense);

  Paddles::setAnalogSensitivity(sense);

  myOSystem.frameBuffer().showGaugeMessage(
    "Analog paddle sensitivity",
    std::format("{}%", I32(
      std::round(Paddles::analogSensitivityValue(sense) * 100.F))),
    sense,
    Paddles::MIN_ANALOG_SENSE, Paddles::MAX_ANALOG_SENSE);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::changeAnalogPaddleLinearity(int direction)
{
  const int linear =
    BSPF::clamp(myOSystem.settings().getInt("plinear") + direction * 5,
                Paddles::MIN_ANALOG_LINEARITY, Paddles::MAX_ANALOG_LINEARITY);
  myOSystem.settings().setValue("plinear", linear);

  Paddles::setAnalogLinearity(linear);

  myOSystem.frameBuffer().showGaugeMessage(
    "Analog paddle linearity",
    linear ? std::format("{}%", linear) : "Off",
    linear,
    Paddles::MIN_ANALOG_LINEARITY, Paddles::MAX_ANALOG_LINEARITY);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::changePaddleDejitterAveraging(int direction)
{
  const int dejitter =
    BSPF::clamp(myOSystem.settings().getInt("dejitter.base") + direction,
                Paddles::MIN_DEJITTER, Paddles::MAX_DEJITTER);
  myOSystem.settings().setValue("dejitter.base", dejitter);

  Paddles::setDejitterBase(dejitter);

  myOSystem.frameBuffer().showGaugeMessage(
    "Analog paddle dejitter averaging",
    dejitter ? std::to_string(dejitter) : "Off",
    dejitter,
    Paddles::MIN_DEJITTER, Paddles::MAX_DEJITTER);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::changePaddleDejitterReaction(int direction)
{
  const int dejitter =
    BSPF::clamp(myOSystem.settings().getInt("dejitter.diff") + direction,
                Paddles::MIN_DEJITTER, Paddles::MAX_DEJITTER);
  myOSystem.settings().setValue("dejitter.diff", dejitter);

  Paddles::setDejitterDiff(dejitter);

  myOSystem.frameBuffer().showGaugeMessage(
    "Analog paddle dejitter reaction",
    dejitter ? std::to_string(dejitter) : "Off",
    dejitter,
    Paddles::MIN_DEJITTER, Paddles::MAX_DEJITTER);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::changeDigitalPaddleSensitivity(int direction)
{
  const int sense =
    BSPF::clamp(myOSystem.settings().getInt("dsense") + direction,
                Paddles::MIN_DIGITAL_SENSE, Paddles::MAX_DIGITAL_SENSE);
  myOSystem.settings().setValue("dsense", sense);

  Paddles::setDigitalSensitivity(sense);

  myOSystem.frameBuffer().showGaugeMessage(
    "Digital sensitivity",
    sense ? std::format("{}%", sense * 10) : "Off",
    sense,
    Paddles::MIN_DIGITAL_SENSE, Paddles::MAX_DIGITAL_SENSE);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::changeMousePaddleSensitivity(int direction)
{
  const int sense =
    BSPF::clamp(myOSystem.settings().getInt("msense") + direction,
                Controller::MIN_MOUSE_SENSE, Controller::MAX_MOUSE_SENSE);
  myOSystem.settings().setValue("msense", sense);

  Controller::setMouseSensitivity(sense);

  myOSystem.frameBuffer().showGaugeMessage(
    "Mouse paddle sensitivity",
    std::format("{}%", sense * 10),
    sense,
    Controller::MIN_MOUSE_SENSE, Controller::MAX_MOUSE_SENSE);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::changeMouseTrackballSensitivity(int direction)
{
  const int sense =
    BSPF::clamp(myOSystem.settings().getInt("tsense") + direction,
                PointingDevice::MIN_SENSE, PointingDevice::MAX_SENSE);
  myOSystem.settings().setValue("tsense", sense);

  PointingDevice::setSensitivity(sense);

  myOSystem.frameBuffer().showGaugeMessage(
    "Mouse trackball sensitivity",
    std::format("{}%", sense * 10),
    sense,
    PointingDevice::MIN_SENSE, PointingDevice::MAX_SENSE);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PhysicalJoystickHandler::changeDrivingSensitivity(int direction)
{
  const int sense =
    BSPF::clamp(myOSystem.settings().getInt("dcsense") + direction,
                Driving::MIN_SENSE, Driving::MAX_SENSE);
  myOSystem.settings().setValue("dcsense", sense);

  Driving::setSensitivity(sense);

  myOSystem.frameBuffer().showGaugeMessage(
    "Driving controller sensitivity",
    std::format("{}%", sense * 10),
    sense,
    Driving::MIN_SENSE, Driving::MAX_SENSE);
}

// NOLINTBEGIN(bugprone-throwing-static-initialization)
// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultLeftJoystickMapping = {
  // Left joystick (assume buttons zero..two)
  {Event::LeftJoystickFire,   0},
  {Event::LeftJoystickFire9,  1},
  {Event::LeftJoystickFire5,  2},
  // Left joystick left/right directions
  {Event::LeftJoystickLeft,   JOY_CTRL_NONE, JoyAxis::X, JoyDir::NEG},
  {Event::LeftJoystickRight,  JOY_CTRL_NONE, JoyAxis::X, JoyDir::POS},
  // Left joystick up/down directions
  {Event::LeftJoystickUp,     JOY_CTRL_NONE, JoyAxis::Y, JoyDir::NEG},
  {Event::LeftJoystickDown,   JOY_CTRL_NONE, JoyAxis::Y, JoyDir::POS},
  // Left joystick left/right directions (assume hat 0)
  {Event::LeftJoystickLeft,   JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::LEFT},
  {Event::LeftJoystickRight,  JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::RIGHT},
  // Left joystick up/down directions (assume hat 0)
  {Event::LeftJoystickUp,     JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::UP},
  {Event::LeftJoystickDown,   JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::DOWN},
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultRightJoystickMapping = {
  // Right joystick (assume buttons zero..two)
  {Event::RightJoystickFire,    0},
  {Event::RightJoystickFire9,   1},
  {Event::RightJoystickFire5,   2},
  // Right joystick left/right directions
  {Event::RightJoystickLeft,    JOY_CTRL_NONE, JoyAxis::X, JoyDir::NEG},
  {Event::RightJoystickRight,   JOY_CTRL_NONE, JoyAxis::X, JoyDir::POS},
  // Right joystick up/down directions
  {Event::RightJoystickUp,      JOY_CTRL_NONE, JoyAxis::Y, JoyDir::NEG},
  {Event::RightJoystickDown,    JOY_CTRL_NONE, JoyAxis::Y, JoyDir::POS},
  // Right joystick left/right directions (assume hat 0)
  {Event::RightJoystickLeft,    JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::LEFT},
  {Event::RightJoystickRight,   JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::RIGHT},
  // Right joystick up/down directions (assume hat 0)
  {Event::RightJoystickUp,      JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::UP},
  {Event::RightJoystickDown,    JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::DOWN},
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultLeftPaddlesMapping = {
  {Event::LeftPaddleAAnalog,   JOY_CTRL_NONE, JoyAxis::X, JoyDir::ANALOG},
  // Current code does NOT allow digital and anlog events on the same axis at the same time
  //{Event::LeftPaddleADecrease, JOY_CTRL_NONE, JoyAxis::X, JoyDir::POS},
  //{Event::LeftPaddleAIncrease, JOY_CTRL_NONE, JoyAxis::X, JoyDir::NEG},
  {Event::LeftPaddleAFire,     0},
  {Event::LeftPaddleBAnalog,    JOY_CTRL_NONE, JoyAxis::Y, JoyDir::ANALOG},
  // Current code does NOT allow digital and anlog events on the same axis at the same
  //{Event::LeftPaddleBDecrease,  JOY_CTRL_NONE, JoyAxis::Y, JoyDir::POS},
  //{Event::LeftPaddleBIncrease,  JOY_CTRL_NONE, JoyAxis::Y, JoyDir::NEG},
  {Event::LeftPaddleBFire,      1},
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultRightPaddlesMapping = {
  {Event::RightPaddleAAnalog,    JOY_CTRL_NONE, JoyAxis::X, JoyDir::ANALOG},
  // Current code does NOT allow digital and anlog events on the same axis at the same
  //{Event::RightPaddleADecrease,  JOY_CTRL_NONE, JoyAxis::X, JoyDir::POS},
  //{Event::RightPaddleAIncrease,  JOY_CTRL_NONE, JoyAxis::X, JoyDir::NEG},
  {Event::RightPaddleAFire,      0},
  {Event::RightPaddleBAnalog,  JOY_CTRL_NONE, JoyAxis::Y, JoyDir::ANALOG},
  // Current code does NOT allow digital and anlog events on the same axis at the same
  //{Event::RightPaddleBDecrease,JOY_CTRL_NONE, JoyAxis::Y, JoyDir::POS},
  //{Event::RightPaddleBIncrease,JOY_CTRL_NONE, JoyAxis::Y, JoyDir::NEG},
  {Event::RightPaddleBFire,    1},
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultLeftAPaddlesMapping = {
  {Event::LeftPaddleAAnalog, JOY_CTRL_NONE, JoyAxis::X, JoyDir::ANALOG},
  // Current code does NOT allow digital and anlog events on the same axis at the same time
  //{Event::LeftPaddleADecrease, JOY_CTRL_NONE, JoyAxis::X, JoyDir::POS},
  //{Event::LeftPaddleAIncrease, JOY_CTRL_NONE, JoyAxis::X, JoyDir::NEG},
  {Event::LeftPaddleAFire,   0},
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultLeftBPaddlesMapping = {
  {Event::LeftPaddleBAnalog, JOY_CTRL_NONE, JoyAxis::X, JoyDir::ANALOG},
  // Current code does NOT allow digital and anlog events on the same axis at the same
  //{Event::LeftPaddleBDecrease,  JOY_CTRL_NONE, JoyAxis::X, JoyDir::POS},
  //{Event::LeftPaddleBIncrease,  JOY_CTRL_NONE, JoyAxis::X, JoyDir::NEG},
  {Event::LeftPaddleBFire,   0},
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultRightAPaddlesMapping = {
  {Event::RightPaddleAAnalog, JOY_CTRL_NONE, JoyAxis::X, JoyDir::ANALOG},
  // Current code does NOT allow digital and anlog events on the same axis at the same
  //{Event::RightPaddleADecrease,  JOY_CTRL_NONE, JoyAxis::X, JoyDir::POS},
  //{Event::RightPaddleAIncrease,  JOY_CTRL_NONE, JoyAxis::X, JoyDir::NEG},
  {Event::RightPaddleAFire,   0},
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultRightBPaddlesMapping = {
  {Event::RightPaddleBAnalog, JOY_CTRL_NONE, JoyAxis::X, JoyDir::ANALOG},
  // Current code does NOT allow digital and anlog events on the same axis at the same
  //{Event::RightPaddleBDecrease,JOY_CTRL_NONE, JoyAxis::X, JoyDir::POS},
  //{Event::RightPaddleBIncrease,JOY_CTRL_NONE, JoyAxis::X, JoyDir::NEG},
  {Event::RightPaddleBFire,   0},
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultLeftKeyboardMapping = {
  {Event::LeftKeyboard1,      0},
  {Event::LeftKeyboard2,      1},
  {Event::LeftKeyboard3,      2},
  {Event::LeftKeyboard4,      3},
  {Event::LeftKeyboard5,      4},
  {Event::LeftKeyboard6,      5},
  {Event::LeftKeyboard7,      6},
  {Event::LeftKeyboard8,      7},
  {Event::LeftKeyboard9,      8},
  {Event::LeftKeyboardStar,   9},
  {Event::LeftKeyboard0,      10},
  {Event::LeftKeyboardPound,  11},
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultRightKeyboardMapping = {
  {Event::RightKeyboard1,       0},
  {Event::RightKeyboard2,       1},
  {Event::RightKeyboard3,       2},
  {Event::RightKeyboard4,       3},
  {Event::RightKeyboard5,       4},
  {Event::RightKeyboard6,       5},
  {Event::RightKeyboard7,       6},
  {Event::RightKeyboard8,       7},
  {Event::RightKeyboard9,       8},
  {Event::RightKeyboardStar,    9},
  {Event::RightKeyboard0,       10},
  {Event::RightKeyboardPound,   11},
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultLeftDrivingMapping = {
  // Left joystick (assume buttons zero..two)
  {Event::LeftDrivingFire,   0},
  // Left joystick left/right directions
  {Event::LeftDrivingAnalog, JOY_CTRL_NONE, JoyAxis::X, JoyDir::ANALOG},
  // Left joystick left/right directions (assume hat 0)
  {Event::LeftDrivingCCW,    JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::LEFT},
  {Event::LeftDrivingCW,     JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::RIGHT},
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultRightDrivingMapping = {
  // Right joystick (assume buttons zero..two)
  {Event::RightDrivingFire,   0},
  // Right joystick left/right directions
  {Event::RightDrivingAnalog, JOY_CTRL_NONE, JoyAxis::X, JoyDir::ANALOG},
  // Right joystick left/right directions (assume hat 0)
  {Event::RightDrivingCCW,    JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::LEFT},
  {Event::RightDrivingCW,     JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::RIGHT},
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultCommonMapping = {
  // valid for all joysticks
  // Note: buttons 0..2 are used by controllers!
  {Event::ConsoleSelect,          8}, // Button "Select"
  {Event::ConsoleReset,           9}, // Button "Start"
  {Event::ConsoleColorToggle,     3}, // Button "Y" / "4"
  {Event::ConsoleLeftDiffToggle,  4}, // Left Shoulder Button
  {Event::ConsoleRightDiffToggle, 5}, // Right Shoulder Button
  {Event::CmdMenuMode,            6}, // Left Trigger Button
  {Event::OptionsMenuMode,        7}, // Right Trigger Button
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PhysicalJoystickHandler::EventMappingArray
PhysicalJoystickHandler::DefaultMenuMapping = {
  // valid for all joysticks
  {Event::UISelect,           0},
  {Event::UIOK,               1},
  {Event::UITabNext,          2},
  {Event::UITabPrev,          3},
  {Event::UICancel,           5},

  {Event::UINavPrev,          JOY_CTRL_NONE, JoyAxis::X, JoyDir::NEG},
  {Event::UITabPrev,          0,             JoyAxis::X, JoyDir::NEG},
  {Event::UINavNext,          JOY_CTRL_NONE, JoyAxis::X, JoyDir::POS},
  {Event::UITabNext,          0,             JoyAxis::X, JoyDir::POS},
  {Event::UIUp,               JOY_CTRL_NONE, JoyAxis::Y, JoyDir::NEG},
  {Event::UIOK,               0            , JoyAxis::Y, JoyDir::NEG},
  {Event::UIDown,             JOY_CTRL_NONE, JoyAxis::Y, JoyDir::POS},
  {Event::UICancel,           0            , JoyAxis::Y, JoyDir::POS},

  {Event::UINavPrev,          JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::LEFT},
  {Event::UINavNext,          JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::RIGHT},
  {Event::UIUp,               JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::UP},
  {Event::UIDown,             JOY_CTRL_NONE, JoyAxis::NONE, JoyDir::NONE, 0, JoyHatDir::DOWN},
};
// NOLINTEND(bugprone-throwing-static-initialization)
