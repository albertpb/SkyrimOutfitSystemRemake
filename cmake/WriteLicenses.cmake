# Joins the license of the mod and of everything shipped inside it into one file.
# Usage: cmake -DROOT=<repo> -DVCPKG_SHARE=<share dir> -DOUTPUT=<file> -P WriteLicenses.cmake
set(NPM "${ROOT}/ui/frontend/node_modules")
set(RULE "================================================================================")

set(COMPONENTS
    "Skyrim Outfit System Remake|${ROOT}/LICENSE"
    "CommonLibSSE-NG|${ROOT}/external/CommonLibSSE-NG/LICENSE"
    "Magelight UI (API, SDK and React bindings)|${ROOT}/external/MagelightUI/LICENSE"
    "Phantasm (API)|${ROOT}/external/Phantasm/LICENSE"
    "DirectX Tool Kit|${VCPKG_SHARE}/directxtk/copyright"
    "DirectXMath|${VCPKG_SHARE}/directxmath/copyright"
    "fmt|${VCPKG_SHARE}/fmt/copyright"
    "JSON for Modern C++|${VCPKG_SHARE}/nlohmann-json/copyright"
    "rapidcsv|${VCPKG_SHARE}/rapidcsv/copyright"
    "spdlog|${VCPKG_SHARE}/spdlog/copyright"
    "Xbyak|${VCPKG_SHARE}/xbyak/copyright"
    "React|${NPM}/react/LICENSE"
    "React DOM|${NPM}/react-dom/LICENSE"
    "Scheduler|${NPM}/scheduler/LICENSE"
    "Lucide|${NPM}/lucide-react/LICENSE"
    "Tailwind CSS|${NPM}/tailwindcss/LICENSE"
    "daisyUI|${NPM}/daisyui/LICENSE"
    "Sovngarde font|${ROOT}/ui/frontend/src/assets/Sovngarde-OFL.txt"
)

file(WRITE "${OUTPUT}.tmp" "Skyrim Outfit System Remake is licensed under CC BY-NC-SA 4.0.
Its armor hooks are adapted from SkyrimOutfitSystemSE by MetricExpansion
(https://gitlab.com/metricexpansion/SkyrimOutfitSystemSE), derived from aers's
SSE port of Skyrim Outfit System by DavidJCobb, under the same license.

The components listed after it are included in this mod under their own licenses.
")
foreach(COMPONENT IN LISTS COMPONENTS)
    string(REPLACE "|" ";" COMPONENT "${COMPONENT}")
    list(GET COMPONENT 0 NAME)
    list(GET COMPONENT 1 SOURCE)
    if(NOT EXISTS "${SOURCE}")
        message(FATAL_ERROR "The license of ${NAME} is missing: ${SOURCE}")
    endif()
    file(READ "${SOURCE}" TEXT)
    string(REPLACE "\r" "" TEXT "${TEXT}")
    file(APPEND "${OUTPUT}.tmp" "\n${RULE}\n${NAME}\n${RULE}\n\n${TEXT}\n")
endforeach()
file(RENAME "${OUTPUT}.tmp" "${OUTPUT}")
