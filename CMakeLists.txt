cmake_minimum_required(VERSION 3.20)
project(NdiRecorder LANGUAGES CXX)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "NDI-Recorder currently requires 64-bit Windows.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Static MSVC runtime so the exe runs on PCs without the VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(NDI_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/NDI 6 SDK")
set(NDI_LIBRARY "${NDI_SDK_ROOT}/Lib/x64/Processing.NDI.Lib.x64.lib")
set(NDI_RUNTIME "${NDI_SDK_ROOT}/Bin/x64/Processing.NDI.Lib.x64.dll")

file(GLOB_RECURSE APP_REVISION_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.rc"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.in")
list(APPEND APP_REVISION_FILES "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${APP_REVISION_FILES})
list(SORT APP_REVISION_FILES)
set(APP_REVISION_INPUT "")
foreach(file IN LISTS APP_REVISION_FILES)
    file(RELATIVE_PATH relative_path "${CMAKE_CURRENT_SOURCE_DIR}" "${file}")
    file(SHA256 "${file}" file_hash)
    string(APPEND APP_REVISION_INPUT "${relative_path}:${file_hash}\n")
endforeach()
string(SHA256 APP_REVISION_HASH "${APP_REVISION_INPUT}")
string(SUBSTRING "${APP_REVISION_HASH}" 0 12 APP_REVISION)

# The build number is kept in the source tree so clean rebuilds keep it; it
# increments only when the source fingerprint changes.
set(APP_BUILD_NUMBER_FILE "${CMAKE_CURRENT_SOURCE_DIR}/build-number.txt")
set(APP_BUILD_NUMBER 0)
set(APP_BUILD_REVISION "")
if(EXISTS "${APP_BUILD_NUMBER_FILE}")
    file(STRINGS "${APP_BUILD_NUMBER_FILE}" APP_BUILD_NUMBER_LINE LIMIT_COUNT 1)
    if(APP_BUILD_NUMBER_LINE MATCHES "^([0-9]+) ([0-9a-f]+)$")
        set(APP_BUILD_NUMBER "${CMAKE_MATCH_1}")
        set(APP_BUILD_REVISION "${CMAKE_MATCH_2}")
    endif()
endif()
if(NOT APP_BUILD_REVISION STREQUAL APP_REVISION)
    math(EXPR APP_BUILD_NUMBER "${APP_BUILD_NUMBER} + 1")
    file(WRITE "${APP_BUILD_NUMBER_FILE}" "${APP_BUILD_NUMBER} ${APP_REVISION}\n")
endif()
configure_file(src/app_version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/app_version.h" @ONLY)

if(NOT EXISTS "${NDI_LIBRARY}" OR NOT EXISTS "${NDI_RUNTIME}")
    message(FATAL_ERROR "NDI 6 SDK files were not found in '${NDI_SDK_ROOT}'.")
endif()

function(configure_recorder target)
    target_include_directories(${target} PRIVATE "${NDI_SDK_ROOT}/Include" "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE)
    target_link_libraries(${target} PRIVATE
        "${NDI_LIBRARY}" advapi32 comctl32 comdlg32 dwmapi gdiplus iphlpapi mf mfplat mfreadwrite mfuuid ole32 pdh shell32 vfw32 ws2_32)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${NDI_RUNTIME}" "$<TARGET_FILE_DIR:${target}>/Processing.NDI.Lib.x64.dll")
endfunction()

# Output: <build>/<config>/NDI-Recorder/NDI-Recorder.exe with the NDI runtime and user guide.
add_executable(ndi-recorder WIN32 src/main.cpp src/app.rc)
set_target_properties(ndi-recorder PROPERTIES
    OUTPUT_NAME "NDI-Recorder"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/NDI-Recorder")
configure_recorder(ndi-recorder)
# Runs on every build so guide edits reach the app folder without relinking.
add_custom_target(ndi-recorder-user-guide ALL
    COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_FILE_DIR:ndi-recorder>/user-guide"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/docs/user-guide" "$<TARGET_FILE_DIR:ndi-recorder>/user-guide"
    COMMENT "Copying the NDI-Recorder user guide")
add_dependencies(ndi-recorder-user-guide ndi-recorder)

# Development tool that renders the user-guide screenshots from the real window
# code. Not part of the default build:
#   cmake --build build --config Release --target guide-screenshots
add_executable(guide-screenshots EXCLUDE_FROM_ALL tools/guide_screenshots.cpp)
configure_recorder(guide-screenshots)

include(CTest)
if(BUILD_TESTING)
    add_executable(ndi-recorder-tests tests/recording_test.cpp)
    configure_recorder(ndi-recorder-tests)
    add_dependencies(ndi-recorder-tests ndi-recorder-user-guide)

    add_test(NAME recording-orientation COMMAND ndi-recorder-tests)
    add_test(NAME hevc-compression COMMAND ndi-recorder-tests --hevc)
    set_tests_properties(hevc-compression PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME lagarith-compression COMMAND ndi-recorder-tests --lagarith)
    set_tests_properties(lagarith-compression PROPERTIES SKIP_RETURN_CODE 77)
    add_test(NAME mp4-bitrate COMMAND ndi-recorder-tests --bitrate)
    add_test(NAME recording-frame-rate COMMAND ndi-recorder-tests --frame-rate)
    add_test(NAME recording-monochrome COMMAND ndi-recorder-tests --monochrome)
    add_test(NAME recording-privacy-masks COMMAND ndi-recorder-tests --privacy-masks)
    add_test(NAME ndi-settings COMMAND ndi-recorder-tests --ndi-settings)
    add_test(NAME user-interface COMMAND ndi-recorder-tests --ui)
    add_test(NAME user-guide COMMAND ndi-recorder-tests --user-guide
        "$<TARGET_FILE_DIR:ndi-recorder>/user-guide/index.html")
endif()
