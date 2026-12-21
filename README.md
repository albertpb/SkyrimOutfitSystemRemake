# Skyrim Outfit System Remake

SKSE plugin for Skyrim SE and AE that changes how actors look without changing what they wear.

## Build

Install Visual Studio 2022 with Desktop development with C++, CMake, Ninja, and vcpkg. Set `VCPKG_ROOT` to the vcpkg checkout; the manifest installs `spdlog` and `rapidcsv` automatically. Configure and build with:

```powershell
cmake --preset release
cmake --build --preset release
```

The DLL is written to `dist/Data/SKSE/Plugins/`.

The preview actor's plugin and FaceGen files are kept in `assets/Data`. The build does not deploy them: copy that folder over `dist/Data` for a clean `dist`, and copy the files back after editing them in the Creation Kit.

## Credits

The armor hooks in `src/OutfitRuntime.cpp` (hook sites, register use and the equip conflict and armor skill fixes) are adapted from [SkyrimOutfitSystemSE](https://gitlab.com/metricexpansion/SkyrimOutfitSystemSE), which is licensed under CC BY-NC-SA 4.0.

## Interface

The React, Tailwind and DaisyUI Magelight interface is packaged to `dist/Data/Magelight/SkyrimOutfitSystemRemake/` on every CMake build. Install Magelight UI separately, then press `F8` in-game to open the Wardrobe prototype.
