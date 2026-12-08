// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file logging_test.cpp
 * @brief Regression tests for logging behavior.
 */

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include <rtc_log_adapter.h>

#include "rtc_client/logging/logger.h"
#include "rtc_client/logging/video_startup.h"
#include "test.h"
namespace logging = rtc_client::logging;
int main() {
  return TestMain([] {
    std::string pattern = "/tmp/rtc-rk-log-test-XXXXXX";
    const int descriptor = mkstemp(pattern.data());
    CHECK(descriptor >= 0);
    close(descriptor);
    const std::string path = pattern;
    auto fields =
        logging::AllowedFields({{"token", "SECRET"},
                                {"password", "SECRET"},
                                {"sdp", "v=0 SECRET"},
                                {"generation", 7},
                                {"monotonic_us", 123},
                                {"method", "session.hello"},
                                {"reason", "abcdefgh.abcdefgh.abcdefgh"},
                                {"state", "Bearer SECRET"},
                                {"code", 403},
                                {"nested", {{"secret", "SECRET"}}}});
    CHECK(fields.size() == 4 && fields["generation"] == 7 &&
          fields["monotonic_us"] == 123 && fields["code"] == 403);
    {
      logging::Runtime first(path);
      CHECK(first.healthy());
      {
        logging::Runtime second("/unused/log/path.log");
        CHECK(second.healthy());
        logging::Emit(logging::Level::kInfo, "session.ready",
                      {{"generation", 7}, {"token", "SECRET"}});
      }
      CHECK(first.healthy());
      logging::Emit(logging::Level::kWarning, "session.failure",
                    {{"code", 403}, {"sdp", "SECRET"}});
      logging::EmitVideoStage(logging::VideoStage::kFrameReady, 7, 11, 1, "5",
                              17, 42);
    }  // last owner drains asynchronous log records.
    // Initialization in another DSO must not silence this module's formatter.
    const auto native_path = path;
    rtc_log_options shared{};
    shared.struct_size = sizeof(shared);
    shared.abi_version = RTC_LOG_ABI_VERSION;
    shared.file_path = native_path.c_str();
    shared.max_file_bytes = 65536;
    shared.rotated_files = 1;
    shared.queue_size = 128;
    shared.level = RTC_LOG_INFO;
    CHECK(rtc_log_init(&shared) == RTC_LOG_OK);
    logging::Emit(logging::Level::kInfo, "media.shared_sdk_ready",
                  {{"code", 0}});
    rtc_log_shutdown();
    std::ifstream input(path);
    CHECK(input.good());
    std::ostringstream content;
    content << input.rdbuf();
    CHECK(content.str().find("session.ready") != std::string::npos);
    CHECK(content.str().find("session.failure") != std::string::npos);
    CHECK(content.str().find("media.shared_sdk_ready") != std::string::npos);
    CHECK(content.str().find("video.stage") != std::string::npos);
    CHECK(content.str().find("frame-ready") != std::string::npos);
    CHECK(content.str().find("monotonic_us") != std::string::npos);
    CHECK(content.str().find("\"source_id\":17") != std::string::npos);
    CHECK(content.str().find("\"rtp_timestamp\":42") != std::string::npos);
    CHECK(content.str().find("SECRET") == std::string::npos);
    CHECK(content.str().find("token") == std::string::npos);
    input.close();
    CHECK(std::remove(path.c_str()) ==
          0);  // Only this test's generated log file.
  });
}
