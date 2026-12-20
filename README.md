# Skyrim Outfit System Remake

Clean-room SKSE plugin foundation for Skyrim SE and AE. The original project is included in the parent VS Code workspace only as a technical reference.

## Build

Install Visual Studio 2022 with Desktop development with C++, CMake, Ninja, and vcpkg. Set `VCPKG_ROOT` to the vcpkg checkout; the manifest installs `spdlog` and `rapidcsv` automatically. Configure and build with:

```powershell
cmake --preset release
cmake --build --preset release
```

The DLL is written to `dist/Data/SKSE/Plugins/`.

## Interface

The React, Tailwind and DaisyUI Magelight interface is packaged to `dist/Data/Magelight/SkyrimOutfitSystemRemake/` on every CMake build. Install Magelight UI separately, then press `F8` in-game to open the Wardrobe prototype.
