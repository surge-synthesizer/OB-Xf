
juce_add_console_app(obxf-tests PRODUCT_NAME "OB-Xf Tests")

target_sources(obxf-tests PRIVATE
    main.cpp
    osc.cpp
    filt.cpp
    env.cpp
    noise.cpp
    mpe.cpp
    tuning.cpp
    smoother.cpp
    engine.cpp
    obxd_import.cpp
    state.cpp
    ${OBXF_ENGINE_SOURCES}
)

target_include_directories(obxf-tests PRIVATE
    $<TARGET_PROPERTY:OB-Xf,INCLUDE_DIRECTORIES>
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/engine
    ${CMAKE_SOURCE_DIR}/src/core
    ${CMAKE_SOURCE_DIR}/src/midi
    ${CMAKE_SOURCE_DIR}/src/MTS
    ${CMAKE_SOURCE_DIR}/src/interface
    ${CMAKE_SOURCE_DIR}/src/utilities
    ${CMAKE_SOURCE_DIR}/src/parameter
    ${CMAKE_SOURCE_DIR}/src/state
    ${CMAKE_SOURCE_DIR}/src/components
    ${CMAKE_SOURCE_DIR}/src/gui
)

target_compile_definitions(obxf-tests PRIVATE
    $<TARGET_PROPERTY:OB-Xf,COMPILE_DEFINITIONS>
    JUCE_HEADLESS_PLUGIN_CLIENT=1
    JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=0
    OBXF_HEADLESS
    OBXF_FACTORY_PATCH_DIR="${CMAKE_SOURCE_DIR}/assets/installer/Surge Synth Team/OB-Xf/Patches"
)

target_link_libraries(obxf-tests PRIVATE
    catch2
    obxf-engine-deps
)

if(MSVC)
    target_compile_options(obxf-tests PRIVATE /W2)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(obxf-tests PRIVATE
        -Wall
        -Wno-language-extension-token
        -Wno-macro-redefined
    )
else()
    target_compile_options(obxf-tests PRIVATE -Wall)
endif()
