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

#include <regex>
#include <atomic>
#include <thread>

#include "bspf.hxx"
#include "PlusROM.hxx"
#include "Logger.hxx"
#include "Version.hxx"
#include "CartDetector.hxx"

#ifdef HTTP_LIB_SUPPORT
  #include "httplib/http_lib.hxx"

  namespace {
    constexpr int CONNECTION_TIMEOUT_MSEC = 3000;
    constexpr int READ_TIMEOUT_MSEC       = 3000;
    constexpr int WRITE_TIMEOUT_MSEC      = 3000;

    constexpr uInt16 WRITE_TO_BUFFER      = 0x1FF0;
    constexpr uInt16 WRITE_SEND_BUFFER    = 0x1FF1;
    constexpr uInt16 RECEIVE_BUFFER       = 0x1FF2;
    constexpr uInt16 RECEIVE_BUFFER_SIZE  = 0x1FF3;
} // namespace
#endif

using std::chrono::milliseconds;

class PlusROMRequest {
  public:
    struct Destination {
      Destination(string_view _host, string_view _path)
        : host{_host}, path{_path} {}

      string host;
      string path;
    };

    struct PlusStoreId {
      PlusStoreId(string_view _nick, string_view _id)
        : nick{_nick}, id{_id} {}

      string nick;
      string id;
    };

    enum class State : uInt8 {
      created,
      pending,
      done,
      read,
      failed
    };

  public:
    PlusROMRequest(const Destination& destination, const PlusStoreId& id,
                   ByteSpan request)
      : myState{State::created},
        myDestination{destination},
        myId{id},
        myRequestSize{U8(request.size())}
    {
      std::ranges::copy(request, myRequest.begin());
    }
    PlusROMRequest()
      : myDestination{Destination({}, {})},
        myId{PlusStoreId({}, {})}
    {
    }
    ~PlusROMRequest() = default;

  #ifdef HTTP_LIB_SUPPORT
    void execute()
    {
      myState = State::pending;

      httplib::Client client(myDestination.host);
      const httplib::Headers headers = {
        {"PlusROM-Info", std::format("agent=Stella; ver={}; id={}; nick={}",
          STELLA_VERSION, myId.id, myId.nick)}
      };

      client.set_connection_timeout(milliseconds(CONNECTION_TIMEOUT_MSEC));
      client.set_read_timeout(milliseconds(READ_TIMEOUT_MSEC));
      client.set_write_timeout(milliseconds(WRITE_TIMEOUT_MSEC));

      auto response = client.Post(
        myDestination.path,
        headers,
        reinterpret_cast<const char*>(myRequest.data()),
        myRequestSize,
        "application/octet-stream"
      );

      if(!response) {
        Logger::error(std::format("PlusROM: request to {}/{}: failed",
          myDestination.host, myDestination.path));

        myState = State::failed;

        return;
      }

      if(response->status != 200) {
        Logger::error(std::format(
          "PlusROM: request to {}/{}: failed with HTTP status {}",
          myDestination.host, myDestination.path, response->status));

        myState = State::failed;

        return;
      }

      if(response->body.empty() || static_cast<unsigned char>(response->body[0]) != (response->body.size() - 1)) {
        Logger::error(std::format("PlusROM: request to {}/{}: invalid response",
          myDestination.host, myDestination.path));

        myState = State::failed;

        return;
      }

      myResponse = response->body;
      myState = State::done;
    }

    [[nodiscard]] State getState() const
    {
      return myState;
    }

    [[nodiscard]] const Destination& getDestination() const
    {
      return myDestination;
    }

    [[nodiscard]] const PlusStoreId& getPlusStoreId() const
    {
      return myId;
    }

    ByteSpan getResponse()
    {
      if(myState != State::done) throw std::runtime_error("invalid access to response");

      myState = State::read;

      return { reinterpret_cast<const uInt8*>(myResponse.data() + 1), myResponse.size() - 1 };
    }
  #endif

  private:
    std::atomic<State> myState{State::failed};

    Destination myDestination;
    PlusStoreId myId;

    std::array<uInt8, 256> myRequest{};
    uInt8 myRequestSize{0};

    string myResponse;

  private:
    PlusROMRequest(const PlusROMRequest&) = delete;
    PlusROMRequest(PlusROMRequest&&) = delete;
    PlusROMRequest& operator=(const PlusROMRequest&) = delete;
    PlusROMRequest& operator=(PlusROMRequest&&) = delete;
};

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PlusROM::PlusROM(const Settings& settings)
  : mySettings{settings}
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
PlusROM::~PlusROM()
{
  // A request may still be running, but there's nothing left to show messages
  setMessageCallback(nullptr);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PlusROM::setMessageCallback(const Cartridge::messageCallback& callback)
{
  const std::scoped_lock lock(myMessages->mutex);
  myMessages->callback = callback;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PlusROM::initialize(ByteSpan image)
{
#ifdef HTTP_LIB_SUPPORT
  const size_t size = image.size();

  // The NMI vector is read from the last 6 bytes below; guard against an
  // undersized image, which would otherwise underflow the index calculation
  // and read out of bounds.
  if(size < 6)
    return myIsPlusROM = false;

  // Host and path are stored at the NMI vector
  size_t i = ((U64(image[size - 5]) - 16) << 8U) | image[size - 6];  // NMI @ $FFFA
  if(i >= size)
    return myIsPlusROM = false;  // Invalid NMI

  // Path stored first, 0-terminated
  const auto pathNull = std::ranges::find(image.subspan(i), uInt8{0});
  const size_t pathLen = SZT(pathNull - (image.begin() + i));
  const string path(reinterpret_cast<const char*>(image.data() + i), pathLen);
  i += pathLen;

  // Did we get a valid, 0-terminated path?
  if(i >= size || image[i] != 0 || !isValidPath(path))
    return myIsPlusROM = false;  // Invalid path

  ++i;  // advance past 0 terminator

  // Host stored next, 0-terminated
  const auto hostNull = std::ranges::find(image.subspan(i), uInt8{0});
  const size_t hostLen = SZT(hostNull - (image.begin() + i));
  const string host(reinterpret_cast<const char*>(image.data() + i), hostLen);
  i += hostLen;

  // Did we get a valid, 0-terminated host?
  if(i >= size || image[i] != 0 || !isValidHost(host))
    return myIsPlusROM = false;  // Invalid host

  myHost = host;
  myPath = path;
  myRequestPath = '/' + path;

  reset();

  myIsEnabled = mySettings.getBool("dev.settings") ? mySettings.getBool("dev.plusroms.on") : true;
  return myIsPlusROM = CartDetector::isProbablyPlusROM(image);
#else
  return myIsPlusROM = false;
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PlusROM::peekHotspot(uInt16 address, uInt8& value)
{
#ifdef HTTP_LIB_SUPPORT
  switch(address & 0x1FFFU)
  {
    // invalid reads from write addresses
    case WRITE_TO_BUFFER:     // Write byte to Tx buffer
      myTxBuffer[myTxPos++] = address & 0xffU; // TODO: value is undetermined
      break;

    case WRITE_SEND_BUFFER:   // Write byte to Tx buffer and send to backend
                              // (and receive into Rx buffer)
      myTxBuffer[myTxPos++] = address & 0xffU; // TODO: value is undetermined
      send();
      break;

    // valid reads
    case RECEIVE_BUFFER:      // Read next byte from Rx buffer
      receive();
      value = myRxBuffer[myRxReadPos];
      if (myRxReadPos != myRxWritePos) myRxReadPos++;
      return true;

    case RECEIVE_BUFFER_SIZE: // Get number of unread bytes in Rx buffer
      receive();
      value = myRxWritePos - myRxReadPos;
      return true;

    default:  // satisfy compiler
      break;
  }
#endif
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PlusROM::pokeHotspot(uInt16 address, uInt8 value)
{
#ifdef HTTP_LIB_SUPPORT
  switch(address & 0x1FFFU)
  {
    // valid writes
    case WRITE_TO_BUFFER:     // Write byte to Tx buffer
      myTxBuffer[myTxPos++] = value;
      return true;

    case WRITE_SEND_BUFFER:   // Write byte to Tx buffer and send to backend
                              // (and receive into Rx buffer)
      myTxBuffer[myTxPos++] = value;
      send();
      return true;

    // invalid writes to read addresses
    case RECEIVE_BUFFER:      // Read next byte from Rx buffer
      receive();
      if(myRxReadPos != myRxWritePos) myRxReadPos++;
      break;

    case RECEIVE_BUFFER_SIZE: // Get number of unread bytes in Rx buffer
      receive();
      break;

    default:  // satisfy compiler
      break;
  }
#endif
  return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PlusROM::save(Serializer& out) const
{
  try
  {
    out.putByteArray(myRxBuffer);
    out.putByteArray(myTxBuffer);
    out.putByte(myRxReadPos);
    out.putByte(myRxWritePos);
    out.putByte(myTxPos);
  }
  catch(...)
  {
    cerr << "ERROR: PlusROM::save\n";
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PlusROM::load(Serializer& in)
{
  myRequest = std::make_shared<PlusROMRequest>();

  try
  {
    in.getByteArray(myRxBuffer);
    in.getByteArray(myTxBuffer);
    myRxReadPos = in.getByte();
    myRxWritePos = in.getByte();
    myTxPos = in.getByte();
  }
  catch(...)
  {
    cerr << "ERROR: PlusROM::load\n";
    return false;
  }

  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PlusROM::reset()
{
  myRxReadPos = myRxWritePos = myTxPos = myLastRxReadPos = myLastTxPos = 0;
  myRequest = std::make_shared<PlusROMRequest>();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PlusROM::isValidHost(string_view host)
{
  // RFC 1035: a hostname is at most 253 characters.  Reject longer strings up
  // front so an over-long, ROM-supplied host cannot drive the regex below with
  // an unbounded input.
  if(host.size() > 253)
    return false;

  static const std::regex rgx(R"(^(([a-z0-9]|[a-z0-9][a-z0-9\-]*[a-z0-9])\.)*([a-z0-9]|[a-z0-9][a-z0-9\-]*[a-z0-9])$)", std::regex_constants::icase);

  if(!std::regex_match(host.cbegin(), host.cend(), rgx))
    return false;

  // Each dot-separated label must be 1..63 characters (RFC 1035)
  auto start = 0UZ;
  for(auto i = 0UZ; i <= host.size(); ++i)
  {
    if(i == host.size() || host[i] == '.')
    {
      const size_t len = i - start;
      if(len < 1 || len > 63)
        return false;
      start = i + 1;
    }
  }
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool PlusROM::isValidPath(string_view path)
{
  return std::ranges::all_of(path, [](unsigned char c) {
    return (c > ',' && c < ':') || (c > '@' && c < '[') ||
           (c > '`' && c <= 'z') || c == '_' || c == '~';
  });
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PlusROM::send()
{
#ifdef HTTP_LIB_SUPPORT
  switch(myRequest->getState())
  {
    case PlusROMRequest::State::pending:
      myMessages->show("Ignoring new PlusROM request made while another is pending");
      return;

    case PlusROMRequest::State::created:
      myMessages->show("Ignoring new PlusROM request made while another is ready to be sent");
      return;

    case PlusROMRequest::State::done:
      // Try to make room by consuming any requests that have completed.
      receive();
      break;

    default:
      break;
  }

  string id = mySettings.getString("plusroms.id");

  if(id.empty())
    id = mySettings.getString("plusroms.fixedid");

  if(!id.empty())
  {
    const string nick = mySettings.getString("plusroms.nick");
    myRequest = std::make_shared<PlusROMRequest>(
      PlusROMRequest::Destination(myHost, myRequestPath),
      PlusROMRequest::PlusStoreId(nick, id),
      ByteSpan{myTxBuffer.data(), myTxPos}
    );

    myLastTxPos = myTxPos;
    myTxPos = 0;

    // The lambda will retain a copy of the shared_ptr that is alive as long
    // as the thread is running. Thus, the request can only be destructed once
    // the thread has finished, and we can safely evict it from the class at
    // any time. The same goes for the message callback, so the thread doesn't
    // depend on 'this' remaining alive.
    std::thread thread([messages = myMessages](const shared_ptr<PlusROMRequest>& request)
    {
      request->execute();
      switch(request->getState())
      {
        case PlusROMRequest::State::failed:
          messages->show("PlusROM data sending failed!");
          break;

        case PlusROMRequest::State::done:
          messages->show("PlusROM data sent successfully");
          break;

        default:
          break;
      }
    }, myRequest);

    thread.detach();
  }
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void PlusROM::receive()
{
#ifdef HTTP_LIB_SUPPORT
  switch(myRequest->getState())
  {
    case PlusROMRequest::State::failed:
      myMessages->show("PlusROM data receiving failed!");
      break;
    case PlusROMRequest::State::done:
    {
      myMessages->show("PlusROM data received successfully");
      // Request has finished successfully; consume the response.
      const ByteSpan response = myRequest->getResponse();

      myLastRxReadPos = myRxReadPos;
      // myRxWritePos is uInt8; wrapping past 255 back to 0 is intentional
      for (const uInt8 byte : response)
        myRxBuffer[myRxWritePos++] = byte;

      break;
    }
    default:
      break;
  }
#endif
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
ByteArray PlusROM::getSend() const
{
  const uInt8 txPos = myTxPos != 0 ? myTxPos : myLastTxPos;
  return {myTxBuffer.begin(), myTxBuffer.begin() + txPos};
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
ByteArray PlusROM::getReceive() const
{
  const uInt8 rxReadPos = myRxReadPos != myRxWritePos ? myRxReadPos : myLastRxReadPos;
  ByteArray arr;
  arr.reserve(U8(myRxWritePos - rxReadPos));  // wrapping subtraction gives correct count

  // uInt8 index wraps past 255 back to 0 intentionally
  for(uInt8 i = rxReadPos; i != myRxWritePos; ++i)
    arr.push_back(myRxBuffer[i]);

  return arr;
}
