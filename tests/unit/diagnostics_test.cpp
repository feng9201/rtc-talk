// Copyright (c) 2026 rtc-rk-win contributors.
/** @file diagnostics_test.cpp
 *  @brief Missing statistics, redaction and atomic no-overwrite publication.
 */
#include "rtc_client/frontend/diagnostics.h"
#include <sys/stat.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <nlohmann/json.hpp>
#include "test.h"
namespace frontend = rtc_client::frontend;
int main() {
  return TestMain([] {
    frontend::FrontendSnapshot state;
    state.output_identity = "secret-device";
    state.capture_identity = "secret-input";
    const auto initial =
        nlohmann::json::parse(frontend::BuildDiagnosticReport(state));
    CHECK(initial["audio"]["packets"].is_null());
    CHECK(initial["video"]["inbound_packets"].is_null());
    CHECK(initial["members"].is_null());
    CHECK(initial["capture"]["blocks"].is_null());
    state.audio.enabled = 1;
    state.audio.generation = 9;
    state.statistics.generation = 9;
    state.statistics.sample_id = 1;
    state.statistics.available =
        RTC_CLIENT_AUDIO_PACKETS_AVAILABLE | RTC_CLIENT_AUDIO_JITTER_AVAILABLE;
    state.statistics.max_jitter_seconds =
        std::numeric_limits<double>::quiet_NaN();
    state.video.route_count = RTC_CLIENT_VIDEO_ROUTE_CAPACITY + 1;
    std::strcpy(state.video.routes[0].uid, "secret-user");
    std::strcpy(state.video.routes[0].mid, "secret-mid");
    std::strcpy(state.video.routes[0].producer_id, "secret-producer");
    auto report = frontend::BuildDiagnosticReport(state);
    auto json = nlohmann::json::parse(report);
    CHECK(json["audio"]["packets"] == 0);
    CHECK(json["audio"]["jitter_ms"].is_null());
    CHECK(report.find("secret-") == std::string::npos);
    CHECK(json["video"]["routes"].size() == RTC_CLIENT_VIDEO_ROUTE_CAPACITY);
    state.statistics.generation = 8;
    CHECK(nlohmann::json::parse(
              frontend::BuildDiagnosticReport(state))["audio"]["packets"]
              .is_null());
    char directory[] = "/tmp/rtc-diagnostics-test-XXXXXX";
    CHECK(mkdtemp(directory));
    const std::string target = std::string(directory) + "/report.json";
    using Error = frontend::DiagnosticExportError;
    CHECK(frontend::ExportDiagnosticReport(target, report) == Error::kNone);
    struct stat info {};
    CHECK(stat(target.c_str(), &info) == 0);
    CHECK((info.st_mode & 0777) == 0600);
    CHECK(frontend::ExportDiagnosticReport(target, "different") ==
          Error::kExists);
    std::ifstream input(target);
    const std::string contents((std::istreambuf_iterator<char>(input)), {});
    CHECK(contents == report);
    const auto link = std::string(directory) + "/link.json";
    CHECK(symlink(target.c_str(), link.c_str()) == 0);
    CHECK(frontend::ExportDiagnosticReport(link, report) == Error::kExists);
    CHECK(frontend::ExportDiagnosticReport(target, std::string(65537, 'x')) ==
          Error::kInvalid);
    CHECK(unlink(link.c_str()) == 0);
    CHECK(unlink(target.c_str()) == 0);
    CHECK(rmdir(directory) == 0);
  });
}
