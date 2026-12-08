cmake_minimum_required(VERSION 3.24)
project(muxplayer_sdk LANGUAGES CXX)

# This build is only for refreshing the SDK from the locally retained sources.
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(source "${root}/third_party/muxplayer")
if(NOT EXISTS "${source}/render/frame_pump.cpp")
  message(FATAL_ERROR "Local muxPlayer sources are required to rebuild the SDK")
endif()
find_package(Qt5 5.15 REQUIRED COMPONENTS Core Gui Widgets OpenGL)
find_package(OpenGL REQUIRED)
find_package(FFMPEG REQUIRED)

add_subdirectory("${source}" source)

install(TARGETS muxplayer_render
  RUNTIME DESTINATION "bin/x64/$<CONFIG>"
  ARCHIVE DESTINATION "lib/x64/$<CONFIG>")
install(FILES "${source}/include/gl_play_widget.h"
  "${source}/include/muxplayer_export.h" DESTINATION include)
install(FILES "${source}/render/frame_pump.h" DESTINATION include/render)
install(FILES "${source}/pipeline/iframe_consumer.h"
  "${source}/pipeline/frame_types.h" DESTINATION include/pipeline)
