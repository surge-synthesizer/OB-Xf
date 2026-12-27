cmake_minimum_required(VERSION 3.15)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    message(STATUS "Configuring OB-Xf for iOS")
else()
    set(CMAKE_OSX_DEPLOYMENT_TARGET 10.14 CACHE STRING "Build for 10.14")
endif()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(BUILD_SHARED_LIBS)
    message(WARNING "Overriding BUILD_SHARED_LIBS=ON: OB-Xf always links its libraries statically")
    set(BUILD_SHARED_LIBS OFF)
endif()

string(TIMESTAMP DAY_OF_YEAR "%j")
string(TIMESTAMP YEAR "%Y")
math(EXPR PART3 "(${YEAR}-2025)*366 + ${DAY_OF_YEAR}")

project(OB-Xf VERSION 1.1.2.${PART3} LANGUAGES C CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/cmake")

message(STATUS "OB-Xf CMake Build: Version=${PROJECT_VERSION} BuildType=${CMAKE_BUILD_TYPE}")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

if (CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang"
        AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 21)
    message(STATUS "Silencing #warning on AppleClang ${CMAKE_CXX_COMPILER_VERSION}")
    string(APPEND CMAKE_CXX_FLAGS " -Wno-#warnings")
    string(APPEND CMAKE_OBJCXX_FLAGS " -Wno-#warnings")
endif ()

# gcc can use mm0 as scratch without emms, leaving x87 broken for the next plugin (#777)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    message(STATUS "Disabling MMX on x86-64 gcc")
    add_compile_options(-mno-mmx)
endif()

option(ENABLE_ASAN "Enable Address Sanitizer" OFF)
option(ENABLE_TSAN "Enable Thread Sanitizer" OFF)
option(COPY_PLUGIN_AFTER_BUILD "Copy plugin after build is complete" OFF)
option(OBXF_IOS_DISABLE_CODESIGN "Disable Xcode code signing for iOS targets" ON)
option(OBXF_BUILD_PYTHON_BINDINGS "Build OB-Xf Python bindings" OFF)

set(OBXF_IOS_DEVELOPMENT_TEAM "" CACHE STRING "Apple Developer Team ID for iOS signing")

include(libs/sst/sst-plugininfra/cmake/git-version-functions.cmake)
version_from_versionfile_or_git()
message(STATUS "DISPLAY_VERSION=${GIT_IMPLIED_DISPLAY_VERSION}; COMMIT_HASH=${GIT_COMMIT_HASH}; BRANCH=${GIT_BRANCH}")

add_subdirectory(libs)
message(STATUS "After libs, MODULE_PATH is ${CMAKE_MODULE_PATH}")
version_from_versionfile_or_git()

if(ENABLE_ASAN AND ENABLE_TSAN)
    message(FATAL_ERROR "Cannot enable both AddressSanitizer and ThreadSanitizer at the same time")
endif()

if(ENABLE_ASAN)
    message(STATUS "Building with AddressSanitizer enabled")

    if(MSVC)
        add_compile_options(/fsanitize=address)
        message(STATUS "Note: For MSVC, you may need to set _NO_DEBUG_HEAP=1 environment variable")
    else()
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address)
    endif()
endif()

if(ENABLE_TSAN)
    if(WIN32)
        message(WARNING "ThreadSanitizer is not supported on Windows. Disabling TSAN.")
        set(ENABLE_TSAN OFF)
    else()
        message(STATUS "Building with ThreadSanitizer enabled")
        add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
        add_link_options(-fsanitize=thread)

        if(CMAKE_BUILD_TYPE STREQUAL "Debug")
            message(STATUS "Setting optimization level for ThreadSanitizer")
            add_compile_options(-O1)
        endif()
    endif()
endif()

set(ENABLE_ASIO OFF)
set(SSTPI_ASIOSDK "${CMAKE_SOURCE_DIR}/libs/sst/sst-plugininfra/libs/asiosdk")

if(EXISTS "${CMAKE_SOURCE_DIR}/libs/sst/sst-plugininfra/libs/asiosdk")
    if(WIN32)
        message(STATUS "ASIO SDK located in sst-plugininfra. Enabling!")
        add_compile_definitions(JUCE_ASIO=1)
        set(ENABLE_ASIO ON)
    else()
        message(STATUS "ASIO is only available on Windows!")
        add_compile_definitions(JUCE_ASIO=0)
    endif()
else()
    message(STATUS "ASIO SDK not found! Disabling ASIO support.")
endif()

add_compile_definitions(JUCE_WEB_BROWSER=0)
add_compile_definitions(JUCE_USE_CURL=0)

set(OBXF_IS_IOS FALSE)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(OBXF_IS_IOS TRUE)
endif()

if(OBXF_IS_IOS)
    list(APPEND OBXF_JUCE_FORMATS AUv3 Standalone)
    list(APPEND OBXF_IOS_PLUGIN_ARGS
        TARGETED_DEVICE_FAMILY "2"
        REQUIRES_FULL_SCREEN FALSE
        IPHONE_SCREEN_ORIENTATIONS
            UIInterfaceOrientationPortrait
            UIInterfaceOrientationPortraitUpsideDown
            UIInterfaceOrientationLandscapeLeft
            UIInterfaceOrientationLandscapeRight
        IPAD_SCREEN_ORIENTATIONS
            UIInterfaceOrientationPortrait
            UIInterfaceOrientationPortraitUpsideDown
            UIInterfaceOrientationLandscapeLeft
            UIInterfaceOrientationLandscapeRight)
else()
    list(APPEND OBXF_JUCE_FORMATS VST3 Standalone)

    if(APPLE)
        list(APPEND OBXF_JUCE_FORMATS AU)
    endif()

    if(UNIX AND NOT APPLE)
        list(APPEND OBXF_JUCE_FORMATS LV2)
    endif()
endif()

juce_add_plugin(OB-Xf
    COMPANY_NAME "Surge Synth Team"
    BUNDLE_ID "org.surge-synth-team.OB-Xf"
    LV2URI "urn:org.surge-synth-team.OB-Xf"
    PLUGIN_MANUFACTURER_CODE SSTx
    PLUGIN_CODE OBXF
    FORMATS ${OBXF_JUCE_FORMATS}
    ICON_BIG "assets/binary/icon.svg"
    PRODUCT_NAME "OB-Xf"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD ${COPY_PLUGIN_AFTER_BUILD}
    JUCE_VST3_CAN_REPLACE_VST2 FALSE
    VST3_AUTO_MANIFEST FALSE
    ${OBXF_IOS_PLUGIN_ARGS}
)

if(OBXF_IS_IOS)
    foreach(iosTarget OB-Xf_Standalone OB-Xf_AUv3)
        if(TARGET ${iosTarget})
            if(OBXF_IOS_DISABLE_CODESIGN)
                set_target_properties(${iosTarget} PROPERTIES
                    XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
                    XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED "NO")
            endif()

            if(OBXF_IOS_DEVELOPMENT_TEAM)
                set_target_properties(${iosTarget} PROPERTIES
                    XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${OBXF_IOS_DEVELOPMENT_TEAM}")
            endif()


            add_custom_command(TARGET ${iosTarget} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_directory
                    "${CMAKE_SOURCE_DIR}/assets/installer/Surge Synth Team/OB-Xf/Patches"
                    "$<TARGET_FILE_DIR:${iosTarget}>/Patches"
                COMMAND ${CMAKE_COMMAND} -E copy_directory
                    "${CMAKE_SOURCE_DIR}/assets/installer/Surge Synth Team/OB-Xf/Themes"
                    "$<TARGET_FILE_DIR:${iosTarget}>/Themes")
        endif()
    endforeach()
endif()

set(OBXF_ENGINE_SOURCES
    ${CMAKE_SOURCE_DIR}/src/ObxfProcessor.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp
    ${CMAKE_SOURCE_DIR}/src/state/StateManager.cpp
    ${CMAKE_SOURCE_DIR}/src/state/ObxdImporter.cpp
    ${CMAKE_SOURCE_DIR}/src/midi/MidiHandler.cpp
    ${CMAKE_SOURCE_DIR}/src/parameter/ParameterUpdateHandler.cpp
    ${CMAKE_SOURCE_DIR}/src/parameter/ParameterCoordinator.cpp
    ${CMAKE_SOURCE_DIR}/src/utilities/KeyCommandHandler.cpp
    ${CMAKE_SOURCE_DIR}/src/components/ScalingImageCache.cpp
)

set(OBXF_EDITOR_SOURCES
    ${CMAKE_SOURCE_DIR}/src/editor/ObxfEditorLayout.cpp
    ${CMAKE_SOURCE_DIR}/src/editor/ObxfEditorMenus.cpp
    ${CMAKE_SOURCE_DIR}/src/editor/ObxfEditorMidiLearn.cpp
    ${CMAKE_SOURCE_DIR}/src/editor/ObxfEditorProgrammer.cpp
    ${CMAKE_SOURCE_DIR}/src/editor/ObxfEditorTheme.cpp
    ${CMAKE_SOURCE_DIR}/src/ObxfEditor.cpp
    ${CMAKE_SOURCE_DIR}/src/gui/LookAndFeel.cpp
)

target_sources(OB-Xf PRIVATE
    ${OBXF_ENGINE_SOURCES}
    ${OBXF_EDITOR_SOURCES}
)

target_include_directories(OB-Xf PRIVATE
    src
    src/components
    src/editor
    src/engine
    src/gui
    src/MTS
    src/interface
    src/core
    src/midi
    src/utilities
    src/parameter
    src/state
    $<$<BOOL:${ENABLE_ASIO}>:${SSTPI_ASIOSDK}/common>
)

set(OBXF_INSPECTOR_LINK_LIB "")
if(NOT OBXF_IS_IOS)
    set(OBXF_INSPECTOR_LINK_LIB $<$<CONFIG:Debug>:melatonin_inspector>)
endif()

add_library(obxf-engine-deps INTERFACE)

target_link_libraries(obxf-engine-deps INTERFACE
    ${OBXF_INSPECTOR_LINK_LIB}
    juce::juce_audio_basics
    juce::juce_audio_processors
    juce::juce_core
    juce::juce_gui_basics
    juce::juce_audio_utils
    juce::juce_audio_devices
    juce::juce_dsp
    BinaryData

    mts-client

    version_information

    simde
    fmt
    sst-cpputils
    sst-basic-blocks

    sst-plugininfra::filesystem
    sst-plugininfra
)

target_link_libraries(OB-Xf PRIVATE obxf-engine-deps)

target_compile_definitions(OB-Xf PRIVATE JUCE_VST3_CAN_REPLACE_VST2=0 OBXF_VERSION_STR="${PROJECT_VERSION}")

if(MSVC)
    target_compile_options(OB-Xf PRIVATE /W2)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(OB-Xf PRIVATE
        -Wall
        # -Wextra
        # -Wpedantic
        -Werror
        -Wno-language-extension-token
        -Wno-macro-redefined
        -Wno-unused-function
    )
else()
    target_compile_options(OB-Xf PRIVATE
            -Wall -Werror -Wno-unused-function
            $<$<COMPILE_LANGUAGE:C,OBJC>:-Wno-maybe-uninitialized> # for juce
    )
    if(${CMAKE_CXX_COMPILER_VERSION} LESS 13)
        target_compile_options(OB-Xf PRIVATE
               -Wno-use-after-free # gcc12.2 just gets this wrong
               -Wno-restrict # gcc12 false positive inside std::string at -O3
        )
    endif()
        if(${CMAKE_CXX_COMPILER_VERSION} GREATER 13)
        target_compile_options(OB-Xf PRIVATE
                -Wno-maybe-uninitialized # gcc14 complains about juce_Var semi-correctly
        )
    endif()
endif()

if(OBXF_IS_IOS AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(OB-Xf PRIVATE
        -Wno-error=deprecated-declarations
        -Wno-error=shorten-64-to-32)
endif()

if(NOT OBXF_IS_IOS)
    clap_juce_extensions_plugin(TARGET OB-Xf
        CLAP_ID "org.surge-synth-team.OB-Xf"
        CLAP_SUPPORTS_CUSTOM_FACTORY 1
        CLAP_FEATURES instrument synthesizer "virtual analog" analog)
    target_sources(OB-Xf PRIVATE ${CMAKE_SOURCE_DIR}/src/state/ClapPresetDiscovery.cpp)
endif()

target_compile_definitions(OB-Xf PRIVATE)

if(OBXF_BUILD_PYTHON_BINDINGS OR SKBUILD)
    add_subdirectory(src/obxf-python)
endif()

add_subdirectory(assets)

if(NOT OBXF_IS_IOS)
    include(basic_installer)
endif()

option(OBXF_BUILD_TESTS "Build OB-Xf test suite" OFF)
if(OBXF_BUILD_TESTS)
    add_subdirectory(src/tests)
endif()


# a handy rule to install the assets on linux systems
if (UNIX AND NOT APPLE AND NOT OBXF_IS_IOS)
    install(DIRECTORY "${CMAKE_SOURCE_DIR}/assets/installer/Surge Synth Team"
            DESTINATION ${CMAKE_INSTALL_PREFIX}/share)
endif()
