if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "The bundled muxPlayer SDK requires MSVC x64")
endif()

add_library(muxplayer_render SHARED IMPORTED GLOBAL)
set_target_properties(muxplayer_render PROPERTIES
  IMPORTED_CONFIGURATIONS "Debug;Release"
  MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release
  MAP_IMPORTED_CONFIG_MINSIZEREL Release
  INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_LIST_DIR}/include;${CMAKE_CURRENT_LIST_DIR}/include/render;${FFMPEG_INCLUDE_DIRS}"
  INTERFACE_COMPILE_DEFINITIONS "ENABLE_WGL_INTEROP=0"
)
foreach(config Debug Release)
  string(TOUPPER "${config}" upper)
  set(dll "${CMAKE_CURRENT_LIST_DIR}/bin/x64/${config}/muxplayer_render.dll")
  set(implib "${CMAKE_CURRENT_LIST_DIR}/lib/x64/${config}/muxplayer_render.lib")
  if(NOT EXISTS "${dll}" OR NOT EXISTS "${implib}")
    message(FATAL_ERROR "muxPlayer ${config} SDK is incomplete; see third_party/muxplayer_sdk/README.md")
  endif()
  set_target_properties(muxplayer_render PROPERTIES
    IMPORTED_LOCATION_${upper} "${dll}"
    IMPORTED_IMPLIB_${upper} "${implib}")
endforeach()
target_link_libraries(muxplayer_render INTERFACE
  Qt5::Core Qt5::Gui Qt5::Widgets Qt5::OpenGL OpenGL::GL
  ${FFMPEG_libavutil_LIBRARY})

# Copy on every build, including builds that only request a UI test target.
add_custom_target(rtcwin_muxplayer_runtime
  COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_LIST_DIR}/bin/x64/$<IF:$<CONFIG:Debug>,Debug,Release>/muxplayer_render.dll"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>"
  VERBATIM)
add_dependencies(muxplayer_render rtcwin_muxplayer_runtime)
