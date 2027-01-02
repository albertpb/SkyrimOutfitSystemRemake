cmake_minimum_required(VERSION 3.19)

project(SkyrimOutfitSystemRemake VERSION 0.3.1 LANGUAGES CXX)

# Match the static vcpkg triplet so the plugin remains a single DLL.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(SKSE_SUPPORT_XBYAK ON CACHE BOOL "Enable CommonLib trampoline support" FORCE)
set(ENABLE_SKYRIM_SE ON CACHE BOOL "Support Skyrim Special Edition")
set(ENABLE_SKYRIM_AE ON CACHE BOOL "Support Skyrim Anniversary Edition")
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "Do not support Skyrim VR")
set(BUILD_TESTS OFF CACHE BOOL "Do not build CommonLib tests")

foreach(DEPENDENCY CommonLibSSE-NG/CMakeLists.txt MagelightUI/api Phantasm/api)
    if(NOT EXISTS "${CMAKE_SOURCE_DIR}/external/${DEPENDENCY}")
        message(FATAL_ERROR "external/${DEPENDENCY} is missing. Run: git submodule update --init")
    endif()
endforeach()

add_subdirectory(external/CommonLibSSE-NG)

add_library(${PROJECT_NAME} SHARED src/main.cpp src/OutfitRuntime.cpp src/LegacyImport.cpp src/RingModel.cpp src/RingAddons.cpp)

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_compile_options(${PROJECT_NAME} PRIVATE /EHsc)
target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX)
target_include_directories(${PROJECT_NAME} PRIVATE
    external/MagelightUI/api
    external/Phantasm/api
)
target_link_libraries(${PROJECT_NAME} PRIVATE CommonLibSSE::CommonLibSSE)
find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE nlohmann_json::nlohmann_json)

find_program(NPM_EXECUTABLE npm REQUIRED)

# npm writes this file last, so it marks a finished install of the locked packages.
set(UI_PACKAGES "${CMAKE_SOURCE_DIR}/ui/frontend/node_modules/.package-lock.json")
add_custom_command(OUTPUT "${UI_PACKAGES}"
    COMMAND ${NPM_EXECUTABLE} ci
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/ui/frontend"
    DEPENDS "${CMAKE_SOURCE_DIR}/ui/frontend/package-lock.json"
    COMMENT "Installing interface packages"
)

add_custom_target(BuildWardrobeUI
    COMMAND ${NPM_EXECUTABLE} run build
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/ui/frontend"
    DEPENDS "${UI_PACKAGES}"
    COMMENT "Building Magelight React interface"
)

add_custom_target(DeployWardrobeUI ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "${CMAKE_SOURCE_DIR}/dist/Data/Magelight/SkyrimOutfitSystemRemake"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/ui/manifest.json"
        "${CMAKE_SOURCE_DIR}/dist/Data/Magelight/SkyrimOutfitSystemRemake/manifest.json"
    COMMAND ${CMAKE_COMMAND} -E remove_directory
        "${CMAKE_SOURCE_DIR}/dist/Data/Magelight/SkyrimOutfitSystemRemake/views"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/ui/frontend/views"
        "${CMAKE_SOURCE_DIR}/dist/Data/Magelight/SkyrimOutfitSystemRemake/views"
    DEPENDS BuildWardrobeUI
    COMMENT "Deploying Magelight React interface"
)

add_dependencies(${PROJECT_NAME} BuildWardrobeUI)

set_target_properties(${PROJECT_NAME} PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/dist/Data/SKSE/Plugins"
)

# The game only finds the models that are there when it starts. These stand in for the ring models that the plugin makes
# while the game runs: see RingAddons.cpp, which has the same count.
set(RING_FOLDER "${CMAKE_SOURCE_DIR}/dist/Data/Meshes/SkyrimOutfitSystemRemake/Rings")
foreach(INDEX RANGE 0 199)
    string(LENGTH "${INDEX}" DIGITS)
    math(EXPR MISSING "3 - ${DIGITS}")
    string(REPEAT "0" ${MISSING} ZEROS)
    foreach(WEIGHT 0 1)
        file(CONFIGURE OUTPUT "${RING_FOLDER}/ring${ZEROS}${INDEX}_${WEIGHT}.nif"
            CONTENT "Placeholder for a ring model\n" @ONLY NEWLINE_STYLE LF)
    endforeach()
endforeach()

# Redistributing these components requires shipping their license texts.
add_custom_target(DeployLicenses ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/dist/Data/SKSE/Plugins"
    COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_SOURCE_DIR}"
        "-DVCPKG_SHARE=${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share"
        "-DOUTPUT=${CMAKE_SOURCE_DIR}/dist/Data/SKSE/Plugins/${PROJECT_NAME}-Licenses.txt"
        -P "${CMAKE_SOURCE_DIR}/cmake/WriteLicenses.cmake"
    DEPENDS "${UI_PACKAGES}"
    COMMENT "Collecting license texts"
)
