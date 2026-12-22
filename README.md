# Skyrim Outfit System Remake

SKSE plugin for Skyrim SE and AE that changes how actors look without changing what they wear.

## Build

Install Visual Studio 2022 with Desktop development with C++ (it includes CMake and Ninja), Node.js 20.19 or later, and [vcpkg](https://github.com/microsoft/vcpkg). The C++ and interface packages are installed by the build, in fixed versions.

CommonLibSSE-NG, Magelight UI and Phantasm are Git submodules. Clone with `--recurse-submodules`, or run `git submodule update --init` in an existing clone.

Open an x64 Native Tools Command Prompt for VS 2022. It points `VCPKG_ROOT` at Visual Studio's own copy, so set it to your vcpkg checkout there, then configure and build:

```bat
set VCPKG_ROOT=C:\vcpkg
cmake --preset release
cmake --build --preset release
```

The DLL is written to `dist/Data/SKSE/Plugins/`.

The preview actor's plugin and FaceGen files are kept in `assets/Data`. The build does not deploy them: copy that folder over `dist/Data` for a clean `dist`, and copy the files back after editing them in the Creation Kit.

## Credits

The armor hooks in `src/OutfitRuntime.cpp` (hook sites, register use and the equip conflict and armor skill fixes) are adapted from [SkyrimOutfitSystemSE](https://gitlab.com/metricexpansion/SkyrimOutfitSystemSE), which is licensed under CC BY-NC-SA 4.0.

## Interface

The React, Tailwind and DaisyUI Magelight interface is packaged to `dist/Data/Magelight/SkyrimOutfitSystemRemake/` on every CMake build. Install Magelight UI separately, then press `F8` in-game to open the Wardrobe prototype.
