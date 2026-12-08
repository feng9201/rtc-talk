// Copyright (c) 2026 rtc-rk-win contributors.
/** @file process_host.h
 *  @brief Process composition and command line, separate from session workflow.
 */
#ifndef RTC_RK_CLIENT_APPLICATION_PROCESS_HOST_H_
#define RTC_RK_CLIENT_APPLICATION_PROCESS_HOST_H_

namespace rtc_client::application {
/** Normal main thread only; blocks until explicit stop or a reported failure.
 * Does not implement the remote protocol or a media workflow in main().
 */
int RunClientProcess(int argc, char** argv) noexcept;
}  // namespace rtc_client::application
#endif  // RTC_RK_CLIENT_APPLICATION_PROCESS_HOST_H_
