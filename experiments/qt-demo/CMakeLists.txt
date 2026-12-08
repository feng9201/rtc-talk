cmake_minimum_required(VERSION 3.20)
project(rtc_qt_room_demo LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(BUILD_TESTING OFF CACHE BOOL "Demo builds without product test targets" FORCE)
set(RTC_WITH_SIGNALING ON CACHE BOOL "Real signaling" FORCE)
set(RTC_WITH_QT_UI ON CACHE BOOL "Real Qt view" FORCE)
# Independent build may consume product components. The product never imports us.
add_subdirectory(../.. "${CMAKE_CURRENT_BINARY_DIR}/client" EXCLUDE_FROM_ALL)
find_package(Qt5 5.12 REQUIRED COMPONENTS Widgets Test)
add_executable(rtc_qt_room_demo main.cpp)
target_link_libraries(rtc_qt_room_demo PRIVATE rtc_qt_host rtc_frontend
  rtc_development_identity rtc_process_lifecycle rtc_logging Qt5::Widgets Qt5::Test)
target_compile_options(rtc_qt_room_demo PRIVATE -Wall -Wextra -Wpedantic -Werror)
