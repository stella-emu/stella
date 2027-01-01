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

#include <dlfcn.h>

#include "HttpsClientUNIX.hxx"

// These values are part of the stable ABI of libcurl (see curl/curl.h)
namespace {
  // NOLINTNEXTLINE(google-runtime-int): libcurl really uses this type
  using CurlLong = long;

  constexpr CurlLong CURL_GLOBAL_DEFAULT = 3;
  constexpr int CURLOPT_TIMEOUT_MS        = 155,
                CURLOPT_CONNECTTIMEOUT_MS = 156,
                CURLOPT_NOSIGNAL          = 99,
                CURLOPT_WRITEDATA         = 10001,
                CURLOPT_URL               = 10002,
                CURLOPT_USERAGENT         = 10018,
                CURLOPT_WRITEFUNCTION     = 20011,
                CURLINFO_RESPONSE_CODE    = 0x200002;

  constexpr CurlLong CONNECT_TIMEOUT_MSEC = 5000, TIMEOUT_MSEC = 10000;
  constexpr size_t MAX_REPLY_SIZE = 1024_KB;

  struct Curl {
    int   (*globalInit)(CurlLong){nullptr};
    void* (*init)(){nullptr};
    int   (*setopt)(void*, int, ...){nullptr};
    int   (*perform)(void*){nullptr};
    int   (*getinfo)(void*, int, ...){nullptr};
    void  (*cleanup)(void*){nullptr};
    bool  loaded{false};

    Curl()
    {
      void* lib = nullptr;
      for(const char* name: {"libcurl.so.4", "libcurl-gnutls.so.4"})
        if(lib = dlopen(name, RTLD_NOW | RTLD_LOCAL); lib != nullptr)
          break;
      if(lib == nullptr)
        return;

      const auto load = [lib](auto& func, const char* name) {
        func = reinterpret_cast<std::remove_reference_t<decltype(func)>>(dlsym(lib, name));
        return func != nullptr;
      };
      loaded = load(globalInit, "curl_global_init") &&
               load(init, "curl_easy_init") &&
               load(setopt, "curl_easy_setopt") &&
               load(perform, "curl_easy_perform") &&
               load(getinfo, "curl_easy_getinfo") &&
               load(cleanup, "curl_easy_cleanup") &&
               globalInit(CURL_GLOBAL_DEFAULT) == 0;
    }
  };

  const Curl& curl()
  {
    static const Curl instance;
    return instance;
  }

  // Returning less than was offered makes libcurl abort the transfer
  size_t appendReply(const char* data, size_t size, size_t count, void* reply)
  {
    auto& body = *static_cast<string*>(reply);
    const size_t bytes = size * count;
    if(body.size() + bytes > MAX_REPLY_SIZE)
      return 0;

    body.append(data, bytes);
    return bytes;
  }
}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool HttpsClientUNIX::isSupported() const
{
  return curl().loaded;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string HttpsClientUNIX::get(const string& url) const
{
  if(!isSupported())
    return {};

  void* handle = curl().init();
  if(handle == nullptr)
    return {};

  string body;
  curl().setopt(handle, CURLOPT_URL, url.c_str());
  curl().setopt(handle, CURLOPT_USERAGENT, "Stella");
  curl().setopt(handle, CURLOPT_NOSIGNAL, 1L);
  curl().setopt(handle, CURLOPT_CONNECTTIMEOUT_MS, CONNECT_TIMEOUT_MSEC);
  curl().setopt(handle, CURLOPT_TIMEOUT_MS, TIMEOUT_MSEC);
  curl().setopt(handle, CURLOPT_WRITEFUNCTION, &appendReply);
  curl().setopt(handle, CURLOPT_WRITEDATA, static_cast<void*>(&body));

  CurlLong status = 0;
  const bool ok = curl().perform(handle) == 0 &&
                  curl().getinfo(handle, CURLINFO_RESPONSE_CODE, &status) == 0 &&
                  status == 200;
  curl().cleanup(handle);

  return ok ? body : string{};
}
