# muxPlayer renderer SDK

Normal application builds use this SDK and do not read `../muxplayer`.
The complete muxPlayer sources remain at `third_party/muxplayer` locally and
are ignored by Git. Only the existing raw-I420 software OpenGL renderer is
built; full player demuxing/decoding is not part of this SDK.

- `include/`: public headers and their required interface headers.
- `bin/x64/{Debug,Release}/muxplayer_render.dll`: runtime library.
- `lib/x64/{Debug,Release}/muxplayer_render.lib`: MSVC import library, required
  for linking (it does not contain the player implementation).
- Built with VS 2022 MSVC x64, Qt 5.15.2, FFmpeg 7.1.4 (avutil-59), C++17,
  `/MDd` for Debug and `/MD` for Release. Match the configuration and CRT when
  consuming these C++/Qt interfaces. Distribute the matching Qt, FFmpeg and VC
  runtimes with the DLL; the application packaging script handles this.
- Source baseline: `4c3da7bf8ec92c0826e143918403cba5d61ab1db` plus the local
  rtc-talk-win rendering patches. Changes to DLL interfaces require rebuilding
  both configurations and their consumers together.

## Refresh the SDK locally

Requires the retained local sources and the project's vcpkg dependencies
already installed by `build.bat`. From the repository root in PowerShell:

```powershell
cmake -S cmake/muxplayer -B build/muxplayer-sdk -G "Visual Studio 17 2022" -A x64 `
  "-DCMAKE_PREFIX_PATH=$env:QTDIR" `
  "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  "-DVCPKG_INSTALLED_DIR=$PWD/build/vcpkg_installed" `
  -DVCPKG_MANIFEST_MODE=OFF -DVCPKG_TARGET_TRIPLET=x64-windows
foreach ($config in 'Debug', 'Release') {
  cmake --build build/muxplayer-sdk --config $config --parallel
  if ($LASTEXITCODE -ne 0) { throw "SDK build failed: $config" }
  cmake --install build/muxplayer-sdk --config $config --prefix "$PWD/third_party/muxplayer_sdk"
  if ($LASTEXITCODE -ne 0) { throw "SDK install failed: $config" }
}
```

Commit the updated DLLs, import libraries and headers together. Source changes
remain local; this layout does not remove sources from older Git history.
