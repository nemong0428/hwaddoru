# Keep the standalone plug-in's class ID for projects saved before bundling.
juce_add_plugin(Monginst
    VERSION 1.0.0 COMPANY_NAME "nemong" BUNDLE_ID studio.nemong.monginst
    IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    PLUGIN_MANUFACTURER_CODE Nmon PLUGIN_CODE Mngi
    FORMATS VST3 VST3_CATEGORIES Instrument Piano VST3_AUTO_MANIFEST FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE PRODUCT_NAME "Monginst")
juce_generate_juce_header(Monginst)
target_sources(Monginst PRIVATE Source/Processor.cpp Source/Editor.cpp)
target_include_directories(Monginst PRIVATE Source ThirdParty)
target_compile_definitions(Monginst PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_STRICT_REFCOUNTEDPOINTER=1 JUCE_MODAL_LOOPS_PERMITTED=0)
target_link_libraries(Monginst PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
# The bank is one SoundFont with every sound. It is stored compressed because GitHub refuses
# files over 100 MB. The tar keeps an old time stamp, so touch the result.
set(packed "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Monginst.bank.tar.xz")
set(bank "${CMAKE_CURRENT_BINARY_DIR}/Monginst.bank")
add_custom_command(OUTPUT "${bank}"
    COMMAND "${CMAKE_COMMAND}" -E tar xf "${packed}"
    COMMAND "${CMAKE_COMMAND}" -E touch "${bank}"
    DEPENDS "${packed}" WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" VERBATIM)
get_filename_component(fonts "${CMAKE_CURRENT_SOURCE_DIR}/../Assets/Fonts" ABSOLUTE)
if(APPLE)
    configure_file(Source/Data.cpp.in Data.cpp @ONLY)
    set(data "${CMAKE_CURRENT_BINARY_DIR}/Data.cpp")
    target_sources(Monginst PRIVATE "${data}" "${bank}")
    add_custom_command(TARGET Monginst_VST3 POST_BUILD
        COMMAND codesign --force --sign - --timestamp=none "$<TARGET_BUNDLE_DIR:Monginst_VST3>"
        COMMAND codesign --verify --deep --strict "$<TARGET_BUNDLE_DIR:Monginst_VST3>" VERBATIM)
elseif(WIN32)
    configure_file(Source/Data.rc.in Data.rc @ONLY)
    set(data "${CMAKE_CURRENT_BINARY_DIR}/Data.rc")
    target_sources(Monginst_VST3 PRIVATE "${data}" "${bank}")
endif()
set_property(SOURCE "${data}" PROPERTY OBJECT_DEPENDS
    "${bank};${fonts}/Galmuri11.ttf;${fonts}/Galmuri11-Bold.ttf")
