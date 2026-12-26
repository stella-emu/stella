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

#import <Foundation/Foundation.h>

#include "HttpsClientMACOS.hxx"

namespace {
  // The first limits a stalled request, the second the request as a whole
  constexpr NSTimeInterval IDLE_TIMEOUT_SEC = 5, TIMEOUT_SEC = 10;
  constexpr size_t MAX_REPLY_SIZE = 1024_KB;
}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string HttpsClientMACOS::get(const string& url) const
{
  @autoreleasepool {
    // Ephemeral, so no cookies or cached replies are kept
    NSURLSessionConfiguration* config =
      [NSURLSessionConfiguration ephemeralSessionConfiguration];
    config.timeoutIntervalForRequest = IDLE_TIMEOUT_SEC;
    config.timeoutIntervalForResource = TIMEOUT_SEC;
    config.HTTPAdditionalHeaders = @{ @"User-Agent": @"Stella" };

    NSURLSession* session = [NSURLSession sessionWithConfiguration:config];
    NSURL* address = [NSURL URLWithString:[NSString stringWithUTF8String:url.c_str()]];

    __block string body;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);

    // The handler always runs, if only to report a timeout
    [[session dataTaskWithURL:address
            completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
      if(error == nil && [response isKindOfClass:[NSHTTPURLResponse class]] &&
         ((NSHTTPURLResponse*)response).statusCode == 200 &&
         data.length > 0 && data.length <= MAX_REPLY_SIZE)
        body.assign(static_cast<const char*>(data.bytes), data.length);

      dispatch_semaphore_signal(done);
    }] resume];

    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    [session finishTasksAndInvalidate];

    return body;
  }
}
