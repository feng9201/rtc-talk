// Copyright (c) 2026 rtc-rk-win contributors.
/** @file diagnostics.h
 *  @brief Allowlisted cached diagnostics; no identifiers or credentials.
 */
#ifndef RTC_RK_CLIENT_FRONTEND_DIAGNOSTICS_H_
#define RTC_RK_CLIENT_FRONTEND_DIAGNOSTICS_H_
#include <string>
#include "rtc_client/frontend/session_host.h"
namespace rtc_client::frontend {
std::string DiagnosticVersion();
std::string BuildDiagnosticReport(const FrontendSnapshot& state);
enum class DiagnosticExportError { kNone, kInvalid, kExists, kWrite };
// Worker-only, atomically publish a new 0600 file; never overwrite.
DiagnosticExportError ExportDiagnosticReport(const std::string& filename,
                                             const std::string& report);
}  // namespace rtc_client::frontend
#endif  // RTC_RK_CLIENT_FRONTEND_DIAGNOSTICS_H_
