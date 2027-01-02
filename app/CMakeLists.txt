cmake_minimum_required(VERSION 3.22)
# HWADDORU_RELEASE is the version people see and the packaging scripts read. A test
# release may add -rc.N there while the native package version stays numeric.
project(Hwaddoru VERSION 1.1.0 LANGUAGES C CXX)
set(HWADDORU_RELEASE "1.1.0")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../work/deps/JUCE" CACHE PATH "JUCE source directory")
set(SANA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../work/deps/SANA_8BIT_VST" CACHE PATH "SANA source directory")
add_subdirectory("${JUCE_DIR}" JUCE)
juce_add_gui_app(Hwaddoru
    PRODUCT_NAME "Hwaddoru"
    COMPANY_NAME "nemong"
    BUNDLE_ID "studio.nemong.hwaddoru"
    VERSION "${PROJECT_VERSION}"
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Assets/icon.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/Assets/icon.png"
    PLIST_TO_MERGE "<plist><dict><key>CFBundleDevelopmentRegion</key><string>ko</string><key>CFBundleLocalizations</key><array><string>ko</string></array></dict></plist>"
    DOCUMENT_EXTENSIONS hwaddoru
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "오디오 트랙 녹음을 위해 마이크 입력을 사용합니다.")
juce_generate_juce_header(Hwaddoru)
option(HWADDORU_PRIVATE_FAMI "Include a local FAMISYNTH-II for personal use" OFF)
add_subdirectory(Monginst)
get_target_property(mong_bundle Monginst_VST3 JUCE_PLUGIN_ARTEFACT_FILE)
if(APPLE)
    set(mong_dest "$<TARGET_BUNDLE_DIR:Hwaddoru>/Contents/PlugIns/Monginst.vst3")
else()
    set(mong_dest "$<TARGET_FILE_DIR:Hwaddoru>/Instruments/PlugIns/Monginst.vst3")
endif()
add_custom_target(HwaddoruMonginst
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${mong_bundle}" "${mong_dest}"
    DEPENDS Monginst_VST3 VERBATIM)
add_dependencies(Hwaddoru HwaddoruMonginst)
juce_add_binary_data(HwaddoruFonts HEADER_NAME HwaddoruFonts.h NAMESPACE HwaddoruFonts
    SOURCES Assets/hwaddoru-logo.png Assets/Fonts/Galmuri11.ttf Assets/Fonts/Galmuri11-Bold.ttf)
file(GLOB GUIDE_SHOTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Guide/*.png")
juce_add_binary_data(HwaddoruGuide HEADER_NAME HwaddoruGuide.h NAMESPACE HwaddoruGuide
    SOURCES Guide/learn.json Guide/manual.json Guide/sound.json Guide/lab.json Guide/reference.json
            Guide/figures.json ${GUIDE_SHOTS})
file(GLOB_RECURSE SANA_SOURCES CONFIGURE_DEPENDS "${SANA_DIR}/Source/*.cpp")
target_sources(Hwaddoru PRIVATE Source/Isolated22.cpp Source/SampleLibrary.cpp Source/StudioTools.cpp Source/RenderJobs.cpp Source/Stretch.cpp Source/PluginRack.cpp Source/SoundFont.cpp ThirdParty/libebur128/ebur128/ebur128.c Source/Main.cpp Source/FirstRun.cpp Source/RequiredSetup.cpp Source/Update.cpp Source/SetupScan.cpp Source/PluginCheck.cpp Source/AudioDiagnostics.cpp Source/PluginDiagnostics.cpp Source/Appearance.cpp Source/Language.cpp Source/PresetLibrary.cpp Source/ParametricEq.cpp Source/LayerEngine.cpp Source/MonginstSounds.cpp Source/LayerTests.cpp Source/Layers.cpp Source/Reference.cpp Source/SampleBrowser.cpp Source/Automation.cpp Source/AutomationLane.cpp Source/Model.cpp Source/Midi.cpp Source/Audio.cpp Source/AudioStream19.cpp Source/Fami.cpp Source/Studio.cpp Source/ProjectSearch.cpp Source/AudioEditor.cpp Source/Audition.cpp Source/SessionFiles.cpp Source/TransferCheck.cpp Source/Timeline.cpp Source/ExportDialog.cpp Source/Playlist.cpp Source/Console.cpp Source/Matrix.cpp Source/Memory12.cpp Source/SharedOutputs12.cpp Source/Cues12.cpp Source/Recording.cpp Source/KeyEditor.cpp Source/PianoRoll.cpp Source/ChannelRack.cpp Source/DrumSampler.cpp Source/DrumSamplerEditor.cpp Source/Patterns.cpp Source/Browser.cpp Source/Tests.cpp Source/EditOps.cpp Source/Editors.cpp Source/Help.cpp ${SANA_SOURCES})
target_include_directories(Hwaddoru PRIVATE Source ThirdParty ThirdParty/libebur128/ebur128 ThirdParty/libebur128/ebur128/queue "${SANA_DIR}/Source")
target_compile_definitions(Hwaddoru PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1
    # macOS: draw only what changed. Otherwise every step of the playhead copies the whole window.
    JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=1
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=$<BOOL:${APPLE}> JUCE_ASIO=$<BOOL:${WIN32}> _USE_MATH_DEFINES
    JUCE_APPLICATION_NAME_STRING="Hwaddoru" JUCE_APPLICATION_VERSION_STRING="${HWADDORU_RELEASE}"
    JucePlugin_Name="SANA\ 8bit\ VST" JucePlugin_VersionString="2.0.0"
    JucePlugin_IsSynth=1 JucePlugin_IsMidiEffect=0
    JucePlugin_WantsMidiInput=1 JucePlugin_ProducesMidiOutput=0)
if(MSVC)
    target_compile_options(Hwaddoru PRIVATE /utf-8)
endif()

if(APPLE)
    foreach(script IN ITEMS Kilohearts-mac.sh Installers-mac.sh FAMISYNTH-II-mac.sh)
        set_source_files_properties("tools/${script}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
        target_sources(Hwaddoru PRIVATE "tools/${script}")
    endforeach()
endif()
if(WIN32)
    target_link_libraries(Hwaddoru PRIVATE wintrust crypt32 shell32 ole32)
    # JUCE's resource recipe only tracks the icon. A version bump must
    # invalidate the FileVersion and ProductVersion metadata as well.
    if(TARGET Hwaddoru_rc_lib)
        get_target_property(hw_code Hwaddoru JUCE_GENERATED_SOURCES_DIRECTORY)
        get_target_property(hw_info Hwaddoru JUCE_INFO_FILE)
        add_custom_command(OUTPUT "${hw_code}/Hwaddoru_resources.rc" APPEND DEPENDS "${hw_info}")
    endif()
    add_custom_command(TARGET Hwaddoru POST_BUILD COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Hwaddoru>/Encoders"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Encoders/windows/lame.exe" "$<TARGET_FILE_DIR:Hwaddoru>/Encoders/lame.exe")
    add_custom_command(TARGET Hwaddoru POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GM" "$<TARGET_FILE_DIR:Hwaddoru>/Instruments/GM")
    set(FAMI_WINDOWS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../work/deps/FAMISYNTH-II/windows"
        CACHE PATH "Official FAMISYNTH-II Windows assets for private build")
    if(HWADDORU_PRIVATE_FAMI AND EXISTS "${FAMI_WINDOWS_DIR}/FAMISYNTH-II.vst3")
        add_custom_command(TARGET Hwaddoru POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${FAMI_WINDOWS_DIR}"
                "$<TARGET_FILE_DIR:Hwaddoru>/Instruments/FAMISYNTH-II"
            VERBATIM)
    elseif(HWADDORU_PRIVATE_FAMI)
        message(WARNING "FAMISYNTH-II is not bundled. Run python app/tools/fetch_famisynth.py ARCHIVE --platform windows before configuring.")
    endif()
endif()
target_link_libraries(Hwaddoru PRIVATE
    HwaddoruFonts HwaddoruGuide
    juce::juce_audio_utils juce::juce_audio_processors juce::juce_dsp
    juce::juce_gui_extra juce::juce_cryptography juce::juce_recommended_config_flags)
if(APPLE)
    target_sources(Hwaddoru PRIVATE Source/MicAccess.mm)
    target_link_libraries(Hwaddoru PRIVATE "-framework AVFoundation")
endif()

option(HWADDORU_BUILD_HOST_FIXTURE "Build a local SANA VST3 for host integration checks" OFF)
if(HWADDORU_BUILD_HOST_FIXTURE)
    juce_add_plugin(HwaddoruSanaCheck
        COMPANY_NAME "MasakiMori"
        BUNDLE_ID "studio.nemong.sana-host-check"
        IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE NEEDS_MIDI_OUTPUT FALSE
        PLUGIN_MANUFACTURER_CODE Msmr PLUGIN_CODE Hsck
        FORMATS VST3 VST3_CATEGORIES Instrument Synth
        PRODUCT_NAME "SANA Host Check")
    juce_generate_juce_header(HwaddoruSanaCheck)
    target_sources(HwaddoruSanaCheck PRIVATE ${SANA_SOURCES})
    target_include_directories(HwaddoruSanaCheck PRIVATE "${SANA_DIR}/Source")
    target_compile_definitions(HwaddoruSanaCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
    if(MSVC)
        target_compile_options(HwaddoruSanaCheck PRIVATE /utf-8)
    endif()
    target_link_libraries(HwaddoruSanaCheck PRIVATE juce::juce_audio_utils juce::juce_dsp juce::juce_recommended_config_flags)
    # JUCE writes moduleinfo.json into the original bundle. Copy that whole
    # bundle after signing so an optional output folder retains its manifest.

    if(APPLE)
        add_custom_command(TARGET HwaddoruSanaCheck_VST3 POST_BUILD
            COMMAND codesign --force --deep --sign - "$<TARGET_BUNDLE_DIR:HwaddoruSanaCheck_VST3>")
    endif()
    if(DEFINED HWADDORU_FIXTURE_OUTPUT_DIR)
        get_target_property(hw_test_bundle HwaddoruSanaCheck_VST3 JUCE_PLUGIN_ARTEFACT_FILE)
        add_custom_command(TARGET HwaddoruSanaCheck_VST3 POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_directory "${hw_test_bundle}"
                "${HWADDORU_FIXTURE_OUTPUT_DIR}/SANA Host Check.vst3"
            VERBATIM)
    endif()
endif()

if(APPLE)
    set(FAMI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../work/deps/FAMISYNTH-II/mac" CACHE PATH "Official FAMISYNTH-II macOS assets for private build")
    # The engine helper matches the vendor's component. Without a local copy it is built for
    # Intel, the only architecture the vendor publishes, and each user installs the component.
    execute_process(COMMAND /usr/bin/lipo -archs "${FAMI_DIR}/FAMISYNTH-II.component/Contents/MacOS/SeAu" OUTPUT_VARIABLE FAMI_ARCHS OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(FAMI_ARCHS MATCHES "arm64")
        set(FAMI_HELPER_ARCH arm64)
    else()
        set(FAMI_HELPER_ARCH x86_64)
    endif()
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/FamiEngine"
        COMMAND /usr/bin/clang++ -std=c++17 -fobjc-arc -arch ${FAMI_HELPER_ARCH} -mmacosx-version-min=12.0
            "${CMAKE_CURRENT_SOURCE_DIR}/Source/FamiEngine.mm" -framework Cocoa -framework AudioToolbox
            -o "${CMAKE_CURRENT_BINARY_DIR}/FamiEngine"
        DEPENDS Source/FamiEngine.mm Source/FamiProtocol.h VERBATIM)
    add_custom_target(HwaddoruFamiEngine DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/FamiEngine")
    add_dependencies(Hwaddoru HwaddoruFamiEngine)
    add_custom_command(TARGET Hwaddoru POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/Assets/GM" "$<TARGET_BUNDLE_DIR:Hwaddoru>/Contents/Resources/GM"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_DIR:Hwaddoru>/Contents/Helpers"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Encoders/macos/lame" "$<TARGET_BUNDLE_DIR:Hwaddoru>/Contents/Helpers/lame"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_BINARY_DIR}/FamiEngine" "$<TARGET_BUNDLE_DIR:Hwaddoru>/Contents/Helpers/FamiEngine"
        VERBATIM)
    if(HWADDORU_PRIVATE_FAMI AND EXISTS "${FAMI_DIR}/FAMISYNTH-II.component/sem list.txt")
        # For this computer only. The packaging script never lets these files out.
        add_custom_command(TARGET Hwaddoru POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${FAMI_DIR}" "$<TARGET_BUNDLE_DIR:Hwaddoru>/Contents/Resources/FAMISYNTH-II"
        # Keep the vendor's module inventory beside the component so Apple's
        # strict bundle signing does not reject a file outside Contents/.
        COMMAND ${CMAKE_COMMAND} -E copy "${FAMI_DIR}/FAMISYNTH-II.component/sem list.txt" "$<TARGET_BUNDLE_DIR:Hwaddoru>/Contents/Resources/FAMISYNTH-II/sem list.txt"
        COMMAND ${CMAKE_COMMAND} -E rm -f "$<TARGET_BUNDLE_DIR:Hwaddoru>/Contents/Resources/FAMISYNTH-II/FAMISYNTH-II.component/sem list.txt"
        VERBATIM)
    endif()
endif()
