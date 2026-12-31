# Skyrim Outfit System Remake

SKSE plugin for Skyrim SE and AE that changes how actors look without changing what they wear.

## Compatibility

One DLL covers Skyrim 1.5.97, 1.6.x and 1.7.x (1.7.99 and 1.7.104), through Address Library. VR is not supported. At startup the plugin checks the game code it is about to change, and changes nothing if it is not what it expects.

CommonLibSSE-NG comes from [MinLL/CommonLibVR](https://github.com/MinLL/CommonLibVR), which reads the Address Library format of Skyrim 1.7.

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

The preview actors' plugin and FaceGen files are kept in `assets/Data`. The build does not deploy them: copy that folder over `dist/Data` for a clean `dist`, and copy the files back after editing them in the Creation Kit. The plugin header is kept at version 1.70, because game versions before 1.6.1130 do not load 1.71 without another mod. The Creation Kit writes 1.71, so set it back after saving, and keep every FormID at 0x800 or above.

## Credits

The armor hooks in `src/OutfitRuntime.cpp` (hook sites, register use and the equip conflict and armor skill fixes) are adapted from [SkyrimOutfitSystemSE](https://gitlab.com/metricexpansion/SkyrimOutfitSystemSE), by MetricExpansion. That project derives from aers's SSE port of Skyrim Outfit System by DavidJCobb, and is licensed under CC BY-NC-SA 4.0.

## License

This project is licensed under [CC BY-NC-SA 4.0](LICENSE), the license of the work it adapts: give credit, no commercial use, and share adaptations under the same license.

Third-party components keep their own licenses. CommonLibSSE-NG, Magelight UI and Phantasm, in `external/`, are MIT. The Sovngarde font, by mjorka, is under the SIL Open Font License 1.1. The packages installed by vcpkg and npm carry their license with each package.

The build joins all these texts into `dist/Data/SKSE/Plugins/SkyrimOutfitSystemRemake-Licenses.txt`; ship it with the mod. When adding a library that ends up in the DLL or the interface, add it to `cmake/WriteLicenses.cmake`.

## Interface

The React, Tailwind and DaisyUI Magelight interface is packaged to `dist/Data/Magelight/SkyrimOutfitSystemRemake/` on every CMake build. Install Magelight UI 1.11.0 or later separately, then press `PageUp` in-game (the Magelight toggle key) and pick Skyrim Outfit System Remake in the mod list to open the Wardrobe prototype.

The previews need Phantasm 1.4.0 or later, installed separately. Older versions draw them on an opaque background.
