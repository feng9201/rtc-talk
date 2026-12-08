#pragma once

#ifdef MUXPLAYER_BUILD_DLL
#define MUXPLAYER_API __declspec(dllexport)
#else
#define MUXPLAYER_API __declspec(dllimport)
#endif
