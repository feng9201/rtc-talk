// Copyright (c) 2026 rtc-rk-win contributors.
/** @file main.cpp
 *  @brief Thin Qt entry point.
 */
#include "rtc_client/ui/qt_host.h"
int main(int argc, char** argv) {
  return rtc_client::ui::RunQtClient(argc, argv);
}
