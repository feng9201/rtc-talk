// Copyright (c) 2026 rtc-rk-win contributors.
/** @file receiver_options_test.cpp
 *  @brief Media admission bounds before any SDK or device effects.
 */
#include "rtc_client/media/receiver.h"

#include <limits>
#include <string>

#include "test.h"

int main() {
  return TestMain([] {
    rtc_client::media::ReceiverOptions options;
    CHECK(!rtc_client::media::ValidReceiverOptions(options));
    options.output.identity = "explicit-output-identity";
    CHECK(rtc_client::media::ValidReceiverOptions(options));
    options.capture = rtc_client::media::CaptureProfile{};
    CHECK(!rtc_client::media::ValidReceiverOptions(options));
    options.capture->identity = "default";
    CHECK(!rtc_client::media::ValidReceiverOptions(options));
    options.capture->identity = "hw:CARD=test,DEV=0";
    CHECK(rtc_client::media::ValidReceiverOptions(options));
    options.capture->channels = 2;
    CHECK(!rtc_client::media::ValidReceiverOptions(options));
    options.capture->channels = 1;
    options.capture.reset();
    options.output.gain = std::numeric_limits<double>::quiet_NaN();
    CHECK(!rtc_client::media::ValidReceiverOptions(options));
    options.output.gain = 0.25;
    options.output.channels = 1;
    CHECK(!rtc_client::media::ValidReceiverOptions(options));
    options.output.channels = 3;
    CHECK(!rtc_client::media::ValidReceiverOptions(options));
    options.output.channels = 2;
    options.ice_servers.push_back({{"turn:example.com:3478?transport=udp"},
                                   "short-lived-user",
                                   "short-lived-secret"});
    CHECK(rtc_client::media::ValidReceiverOptions(options));
    options.ice_servers[0].urls[0] = "https://not-ice.example";
    CHECK(!rtc_client::media::ValidReceiverOptions(options));
    options.ice_servers[0].urls[0] = "turn:bad\nheader";
    CHECK(!rtc_client::media::ValidReceiverOptions(options));
    options.ice_servers[0].urls[0] = "stun:example.com";
    options.ice_servers.resize(17);
    CHECK(!rtc_client::media::ValidReceiverOptions(options));
  });
}
