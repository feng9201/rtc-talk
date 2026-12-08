// Copyright (c) 2026 rtc-rk-win contributors.
/** @file main.cpp
 *  @brief Thin native application entry; no session or signaling logic.
 */
#include "rtc_client/application/process_host.h"

int main(int argc, char** argv) {
  return rtc_client::application::RunClientProcess(argc, argv);
}
