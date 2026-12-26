# Third-party notices

Crimson Shift uses or downloads the following third-party projects during local
setup and build. Their own licenses apply; they are not relicensed by this
repository.

- [ShiftGlue SDK](https://github.com/arcanite24/shiftglue-sdk) (BSD 3-Clause License;
  fork of [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk))
- [LLVM](https://github.com/llvm/llvm-project) (Apache License 2.0 with LLVM Exception)
- [CMake](https://cmake.org/) (BSD 3-Clause License)
- [Ninja](https://ninja-build.org/) (Apache License 2.0)
- [Git for Windows](https://github.com/git-for-windows/git) (GNU General Public License v2)
- [Python](https://www.python.org/) (Python Software Foundation License)
- [Microsoft Visual Studio Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/)

Exact versions, source URLs, and archive hashes are recorded in
`config/release-toolchain.json`. ShiftGlue SDK's transitive dependencies are
fetched by its pinned source tree and retain their upstream notices.

The native Vulkan renderer (`shift_forzatech_render.dll`) and audio engine
(`shift_forzatech_audio.dll`) are optionally loaded from a sibling
`shift-engine` build tree and retain their own licenses and third-party
notices.

Selected host utilities in `src/` (`utility_drive.cpp`, `lzx.cpp`,
`disc2_content.cpp`) incorporate clean-room adaptations of MIT-licensed
Xbox 360 utility-drive mounting, XMem LZX method-21 decompression, and
DLC database-patch unpacking helpers originally shared with Cobalt Shift,
Lavender Shift, Pinyon Shift, and `forza3-recomp` / `FM3-ReGPU` (MIT /
BSD 3-Clause). Zero GPL-3.0 or proprietary third-party code is used.
