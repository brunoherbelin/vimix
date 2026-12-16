#####
#####  This file is part of vimix - video live mixer
#####  **Copyright** (C) 2019-2023 Bruno Herbelin <bruno.herbelin@gmail.com>
#####

cmake_minimum_required(VERSION 3.10)
include( InstallRequiredSystemLibraries )

#####
##### VIMIX TARGET BINARY
#####

set(VMIX_BINARY "vimix")
set(VMIX_SRCS
    # Main source files
    main.cpp
    Log.cpp
    ActionManager.cpp
    Audio.cpp
    Canvas.cpp
    Connection.cpp
    ControlManager.cpp
    FrameBuffer.cpp
    Exporter.cpp
    FrameGrabber.cpp
    FrameGrabbing.cpp
    Interpolator.cpp
    Draft.cpp
    Loopback.cpp
    MainWindow.cpp
    Metronome.cpp
    Mixer.cpp
    MixingGroup.cpp
    MousePointer.cpp
    MultiFileRecorder.cpp
    OutputWindow.cpp
    Overlay.cpp
    Playlist.cpp
    MediaPreviews.cpp
    MediaAnalysis.cpp
    Recorder.cpp
    RenderingManager.cpp
    Resource.cpp
    Screenshot.cpp
    Selection.cpp
    Session.cpp
    InputCallbacks.cpp
    SessionCreator.cpp
    SessionParser.cpp
    Settings.cpp
    Shader.cpp
    ImageShader.cpp
    ImageProcessingShader.cpp
    ShmdataBroadcast.cpp
    Stream.cpp
    Streamer.cpp
    TabletInput.cpp
    Timeline.cpp
    Transcoder.cpp
    Upscaler.cpp
    UserInterfaceManager.cpp
    Annotations.cpp
    VideoBroadcast.cpp
    MultiFileRifeEncoder.cpp
    
    # Automaton/ folder
    Automaton/AutomatonMath.cpp
    Automaton/Automaton.cpp
    Automaton/PathAutomaton.cpp
    Automaton/FieldAutomaton.cpp
    Automaton/AutomatonRig.cpp
    # Filter/ folder
    Filter/DelayFilter.cpp
    Filter/FrameBufferFilter.cpp
    Filter/ImageFilter.cpp
    
    # Scene/ folder
    Scene/Decorations.cpp
    Scene/Grid.cpp
    Scene/Mesh.cpp
    Scene/Primitives.cpp
    Scene/Scene.cpp
    Scene/UpdateCallback.cpp
    
    # Player/ folder
    Player/MediaPlayer.cpp
    Player/SplitMediaPlayer.cpp
    Player/MultiFilePlayer.cpp
    Player/AudioPlayer.cpp

    # Source/ folder
    Source/CloneSource.cpp
    Source/DraftSource.cpp
    Source/DeviceSource.cpp
    Source/MediaSource.cpp
    Source/SplitMediaSource.cpp
    Source/AudioSource.cpp
    Source/MultiFileSource.cpp
    Source/NetworkSource.cpp
    Source/PatternSource.cpp
    Source/RenderSource.cpp
    Source/ScreenCaptureSource.cpp
    Source/SessionSource.cpp
    Source/SessionThumbnailSource.cpp
    Source/ShaderSource.cpp
    Source/Source.cpp
    Source/SourceCallback.cpp
    Source/SourceList.cpp
    Source/SrtReceiverSource.cpp
    Source/StreamSource.cpp
    Source/TextSource.cpp
    Source/CanvasSource.cpp
    
    # Toolkit/ folder
    Toolkit/BaseToolkit.cpp
    Toolkit/DialogToolkit.cpp
    Toolkit/GlmToolkit.cpp
    Toolkit/GstToolkit.cpp
    Toolkit/ImGuiToolkit.cpp
    Toolkit/NcnnToolkit.cpp
    Toolkit/NetworkToolkit.cpp
    Toolkit/OnnxToolkit.cpp
    Toolkit/SystemToolkit.cpp
    Toolkit/tinyxml2Toolkit.cpp
    
    # View/ folder
    View/DisplaysView.cpp
    View/GeometryView.cpp
    View/GeometryHandleManipulation.cpp
    View/LayerView.cpp
    View/MixingView.cpp
    View/RenderView.cpp
    View/TextureView.cpp
    View/TransitionView.cpp
    View/StripView.cpp
    View/PresentationView.cpp
    View/SnapshotsView.cpp
    View/View.cpp
    
    # Visitor/ folder
    Visitor/BoundingBoxVisitor.cpp
    Visitor/CountVisitor.cpp
    Visitor/DrawVisitor.cpp
    Visitor/ImGuiVisitor.cpp
    Visitor/InfoVisitor.cpp
    Visitor/PickingVisitor.cpp
    Visitor/SearchVisitor.cpp
    Visitor/SessionVisitor.cpp
    
    # Navigator/ folder
    Navigator/Navigator.cpp
    Navigator/NavigatorCodec.cpp
    Navigator/NavigatorInternal.cpp
    Navigator/NavigatorPanel.cpp
    Navigator/NavigatorWidgets.cpp
    Navigator/NewSourcePanel.cpp
    Navigator/PlaylistPanel.cpp
    Navigator/SessionPanel.cpp
    Navigator/SourcePanel.cpp
    Navigator/SettingsPanel.cpp

    # Window/ folder
    Window/InputMappingWindow.cpp
    Window/OutputPreviewWindow.cpp
    Window/ShaderEditWindow.cpp
    Window/SourceControlWindow.cpp
    Window/TimerMetronomeWindow.cpp
    Window/AutomatonControlWindow.cpp
    Window/WorkspaceWindow.cpp
)

#####
##### DEFINE THE TARGET (OS specific)
#####

if (USE_GST_OPENGL_SYNC_HANDLER)
    # Add GPU video recorder implementation
    list(APPEND VMIX_SRCS GPUVideoRecorder.cpp)
endif()

IF(APPLE)

    # Add macOS implementation of SystemToolkit (executable directory)
    list(APPEND VMIX_SRCS ${CMAKE_SOURCE_DIR}/osx/SystemToolkit_macos.cpp)
    # Add macOS tablet input implementation
    list(APPEND VMIX_SRCS ${CMAKE_SOURCE_DIR}/osx/TabletInput_macos.mm)
    # Enable Objective-C++
    set_source_files_properties(${CMAKE_SOURCE_DIR}/osx/TabletInput_macos.mm PROPERTIES COMPILE_FLAGS "-x objective-c++")
    # Add macOS list of screens for screen capture
    list(APPEND VMIX_SRCS ${CMAKE_SOURCE_DIR}/osx/ScreenCapture_macos.mm)
    set_source_files_properties(${CMAKE_SOURCE_DIR}/osx/ScreenCapture_macos.mm PROPERTIES COMPILE_FLAGS "-x objective-c++")

ELSEIF(WIN32)

    # Windows implementation of SystemToolkit (executable directory)
    list(APPEND VMIX_SRCS ${CMAKE_SOURCE_DIR}/windows/SystemToolkit_win32.cpp)
    # Windows tablet input (no pressure support yet), and no freedesktop services
    list(APPEND VMIX_SRCS ${CMAKE_SOURCE_DIR}/windows/TabletInput_win32.cpp)
    # resources: manifest with the UTF-8 code page
    list(APPEND VMIX_SRCS ${CMAKE_SOURCE_DIR}/windows/vimix.rc)

ELSE(APPLE)

    # Add Linux implementation of SystemToolkit (executable directory)
    list(APPEND VMIX_SRCS ${CMAKE_SOURCE_DIR}/linux/SystemToolkit_linux.cpp)

    # Add Linux tablet input: selects at runtime XInput2 under X11 or the tablet
    # protocol under Wayland (each optional, see below)
    list(APPEND VMIX_SRCS ${CMAKE_SOURCE_DIR}/linux/TabletInput_linux.cpp)
    if(X11_Xi_FOUND)
        list(APPEND VMIX_SRCS ${CMAKE_SOURCE_DIR}/linux/TabletInput_x11.cpp)
    endif()

    # Add Linux freedesktop services (portals for screen capture and settings, media keys)
    list(APPEND VMIX_SRCS ${CMAKE_SOURCE_DIR}/linux/FreedesktopToolkit.cpp)

    # Add Wayland tablet input, with client code generated from the protocols
    if(WAYLAND_TABLET_FOUND)
        set(WAYLAND_GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/wayland)
        file(MAKE_DIRECTORY ${WAYLAND_GENERATED_DIR})
        include_directories(${WAYLAND_GENERATED_DIR})
        set(WAYLAND_PROTOCOLS_XML ${WAYLAND_TABLET_XML})
        set(WAYLAND_PROTOCOLS_NAME tablet-v2)
        if(EXISTS ${WAYLAND_CURSOR_SHAPE_XML})
            list(APPEND WAYLAND_PROTOCOLS_XML ${WAYLAND_CURSOR_SHAPE_XML})
            list(APPEND WAYLAND_PROTOCOLS_NAME cursor-shape-v1)
        endif()
        list(LENGTH WAYLAND_PROTOCOLS_XML num_protocols)
        math(EXPR last_protocol "${num_protocols} - 1")
        foreach(i RANGE ${last_protocol})
            list(GET WAYLAND_PROTOCOLS_XML ${i} xml)
            list(GET WAYLAND_PROTOCOLS_NAME ${i} name)
            add_custom_command(
                OUTPUT ${WAYLAND_GENERATED_DIR}/${name}-client-protocol.h ${WAYLAND_GENERATED_DIR}/${name}-protocol.c
                COMMAND ${WAYLAND_SCANNER_BIN} client-header ${xml} ${WAYLAND_GENERATED_DIR}/${name}-client-protocol.h
                COMMAND ${WAYLAND_SCANNER_BIN} private-code ${xml} ${WAYLAND_GENERATED_DIR}/${name}-protocol.c
                DEPENDS ${xml}
                VERBATIM)
            list(APPEND VMIX_SRCS ${WAYLAND_GENERATED_DIR}/${name}-client-protocol.h ${WAYLAND_GENERATED_DIR}/${name}-protocol.c)
        endforeach()
        list(APPEND VMIX_SRCS ${CMAKE_SOURCE_DIR}/linux/TabletInput_wayland.cpp)
    endif()

ENDIF(APPLE)

IF(APPLE)

    # set icon
    set(MACOSX_BUNDLE_ICON vimix.icns)
    set(MACOSX_BUNDLE_ICON_FILE ${CMAKE_SOURCE_DIR}/osx/${MACOSX_BUNDLE_ICON})
    # set where in the bundle to put the icns file
    set_source_files_properties(${MACOSX_BUNDLE_ICON_FILE} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)

    # create the application
    add_executable(${VMIX_BINARY} MACOSX_BUNDLE
        ${VMIX_SRCS}
        ${MACOSX_BUNDLE_ICON_FILE}
    )

    # set the Info.plist file
    set(MACOSX_BUNDLE_PLIST_FILE ${CMAKE_SOURCE_DIR}/osx/Info.plist.in)
    set_target_properties(${VMIX_BINARY} PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST ${MACOSX_BUNDLE_PLIST_FILE}
    )

    # Sign the bundle after each build, for development. macOS grants its
    # permissions (Screen Recording, Camera...) to an application by its
    # signature: an ad-hoc signed build is a new application after every
    # rebuild, and loses them, while one signed with APPLE_CODESIGN_IDENTITY
    # is the same application as the installed vimix, and shares its permissions.
    # No hardened runtime here, so that libraries of the system (e.g. Homebrew) still load.
    option(APPLE_CODESIGN_BUILD "Sign the bundle with APPLE_CODESIGN_IDENTITY after each build" OFF)
    if(APPLE_CODESIGN_BUILD)
        add_custom_command(TARGET ${VMIX_BINARY} POST_BUILD
            # codesign refuses files with extended attributes (Finder information...)
            COMMAND xattr -cr "$<TARGET_BUNDLE_DIR:${VMIX_BINARY}>"
            # Signing with a Developer ID identity requests a secure timestamp
            # from Apple's server, which fails without internet access. The
            # script detects that and falls back to signing without timestamp,
            # so that offline builds still produce a signed bundle.
            COMMAND ${CMAKE_COMMAND}
                    "-DBUNDLE=$<TARGET_BUNDLE_DIR:${VMIX_BINARY}>"
                    "-DIDENTITY=${APPLE_CODESIGN_IDENTITY}"
                    -P "${CMAKE_SOURCE_DIR}/cmake/modules/CodeSignBundle.cmake"
            COMMENT "Signing ${VMIX_BINARY}.app with ${APPLE_CODESIGN_IDENTITY}"
            VERBATIM
        )
    endif()

    # link with base frameworks
    set(PLATFORM_LIBS
        "-framework CoreFoundation"
        "-framework CoreGraphics"
        "-framework OpenGL"
        "-framework Appkit"
    )

ELSEIF(WIN32)

    # a GUI application, without console window, unless the console is
    # wanted to read the messages of vimix and GStreamer
    option(WIN32_CONSOLE "Build vimix as a console application, to see its messages" OFF)
    if(WIN32_CONSOLE)
        add_executable(${VMIX_BINARY} ${VMIX_SRCS})
    else()
        add_executable(${VMIX_BINARY} WIN32 ${VMIX_SRCS})
    endif()

    set(PLATFORM_LIBS
        opengl32
        ws2_32
        iphlpapi
        winmm
        psapi
        shlwapi
    )

ELSE(APPLE)

    link_directories (${GTK3_LIBRARY_DIRS})

    add_executable(${VMIX_BINARY}
        ${VMIX_SRCS}
    )

    set(PLATFORM_LIBS
        GTK::GTK
        X11::X11
        X11::xcb
    )

    # Add XInput2 library for tablet support on Linux (if available)
    if(X11_Xi_FOUND)
        list(APPEND PLATFORM_LIBS ${X11_Xi_LIB})
    endif()

    # Add wayland client for tablet support on Wayland (if available)
    if(WAYLAND_TABLET_FOUND)
        list(APPEND PLATFORM_LIBS ${WAYLAND_CLIENT_LIBRARIES})
    endif()


ENDIF(APPLE)

#####
##### COMPILE THE TARGET (all OS)
#####

set_property(TARGET ${VMIX_BINARY} PROPERTY CXX_STANDARD 17)
set_property(TARGET ${VMIX_BINARY} PROPERTY C_STANDARD 11)

# Add src directory to include path so Visitor subfolder files can include without ../
target_include_directories(${VMIX_BINARY} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_compile_definitions(${VMIX_BINARY} PUBLIC "IMGUI_IMPL_OPENGL_LOADER_GLAD")

target_link_libraries(${VMIX_BINARY} LINK_PRIVATE
    ${PLATFORM_LIBS}
    ${GLM_LIBRARIES}
    ${GLAD_LIBRARIES}
    ${OSCPACK_LIBRARIES}
    ${IMGUI_LIBRARIES}
    ${TINYFD_LIBRARIES}
    ${GLFW3_LIBRARIES}
    ${TINYXML2_LIBRARIES}
    ${ICU_LIBRARIES}
    ${CMAKE_DL_LIBS}
    ${GSTREAMER_LIBRARIES}
    Threads::Threads
    ZLIB::ZLIB
    Ableton::Link
    vmix::rc
)

# Avahi for Linux mDNS peer discovery (macOS uses built-in Bonjour, no extra link needed)
if(AVAHI_FOUND)
    target_include_directories(${VMIX_BINARY} PRIVATE ${AVAHI_INCLUDE_DIRS})
    target_link_libraries(${VMIX_BINARY} LINK_PRIVATE ${AVAHI_LIBRARIES})
endif()

# Linux specific code (linux/ folder: tablet input, freedesktop services)
if(UNIX AND NOT APPLE)
    target_include_directories(${VMIX_BINARY} PRIVATE ${CMAKE_SOURCE_DIR}/linux)
endif()

# GIO (D-Bus and unix fd passing) for the Linux screen cast portal
if(GIO_UNIX_FOUND)
    target_include_directories(${VMIX_BINARY} PRIVATE ${GIO_UNIX_INCLUDE_DIRS})
    target_link_libraries(${VMIX_BINARY} LINK_PRIVATE ${GIO_UNIX_LIBRARIES})
endif()

# miniz for ZIP compression (optional, present when submodule is initialised)
if(MINIZ_LIBRARIES)
    target_compile_definitions(${VMIX_BINARY} PUBLIC VIMIX_USE_MINIZ)
    target_link_libraries(${VMIX_BINARY} LINK_PRIVATE ${MINIZ_LIBRARIES})
endif()

# ncnn for RIFE frame interpolation and Real-ESRGAN upscaling
# (optional, present when the ext/ sources were fetched)
if(USE_NCNN)
    target_link_libraries(${VMIX_BINARY} PRIVATE NCNNRIFE NCNNUPSCALE)
endif()

# ONNX for RIFE frame interpolation (optional, present when submodule is initialised)
if(USE_ONNX)
    target_compile_definitions(${VMIX_BINARY} PRIVATE HAVE_ONNX)
    target_link_libraries(${VMIX_BINARY} PRIVATE onnxruntime::onnxruntime)
endif()

#####
##### DEFINE THE APPLICATION PACKAGING (OS specific)
#####

IF(APPLE)

    set(CPACK_GENERATOR "DragNDrop")
    set(CPACK_BINARY_DRAGNDROP ON)

    set(CPACK_BUNDLE_NAME "vimix.app")
    set(CPACK_BUNDLE_PLIST ${CMAKE_SOURCE_DIR}/osx/Info.plist.in)
    set(CPACK_BUNDLE_ICON  ${CMAKE_SOURCE_DIR}/osx/vimix.icns)
    set(CPACK_BUNDLE_APPLE_CERT_APP ${APPLE_CODESIGN_IDENTITY})
    set(CPACK_BUNDLE_APPLE_ENTITLEMENTS ${APPLE_CODESIGN_ENTITLEMENTS})

    install(TARGETS ${VMIX_BINARY}
            CONFIGURATIONS Release RelWithDebInfo
            BUNDLE  DESTINATION . COMPONENT Runtime
            RUNTIME DESTINATION bin COMPONENT Runtime
    )

    # create GST plugins directory in Bundle Resources subfolder
    set(plugin_dest_dir ${CPACK_BUNDLE_NAME}/Contents/Resources/)

    ### install gst plugins
    message(STATUS "Install with gst-plugins ${PKG_GSTREAMER_PLUGIN_DIR}")
    install(DIRECTORY "${PKG_GSTREAMER_PLUGIN_DIR}" DESTINATION "${plugin_dest_dir}" COMPONENT Runtime)
    list(APPEND GSTPLUGINS_EXCLUDE "libgstgtk4.dylib" "libgstgtk.dylib" "libgstpython.dylib" "libgstnice.dylib")

    # install the gst-plugin-scanner program (used by plugins at load time)
    set(PKG_GSTREAMER_SCANNER "${PKG_GSTREAMER_PREFIX}/libexec/gstreamer-1.0/gst-plugin-scanner")
    message(STATUS "Install with gst-plugin-scanner ${PKG_GSTREAMER_SCANNER}")
    install(FILES "${PKG_GSTREAMER_SCANNER}"
        DESTINATION "${plugin_dest_dir}"
        PERMISSIONS OWNER_READ OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
        COMPONENT Runtime
    )

    # install frei0r plugins (dependencies of gstreamer-1.0/libgstfrei0r.dylib plugin)
    pkg_check_modules(FREI0R QUIET frei0r)
    set(PKG_FREI0R_PLUGIN_DIR ${FREI0R_LIBDIR}/frei0r-1)
    message(STATUS "Install with frei0r plugins ${PKG_FREI0R_PLUGIN_DIR}")
    install(DIRECTORY "${PKG_FREI0R_PLUGIN_DIR}" DESTINATION "${plugin_dest_dir}" COMPONENT Runtime)

    # install the vimix-beat plugin next to the vimix executable, if it was built
    # (see USE_BEAT_DETECTOR in the top-level CMakeLists; its target is defined after
    # this directory, so the binary is looked for in the build tree at install time)
    set(VIMIX_BEAT_BINARY "${CMAKE_BINARY_DIR}/tools/vimix-beat/vimix-beat")
    install(CODE "
        if(EXISTS \"${VIMIX_BEAT_BINARY}\")
            message(\"       - Adding vimix-beat to bundle...\")
            file(INSTALL \"${VIMIX_BEAT_BINARY}\"
                 DESTINATION \"\${CMAKE_INSTALL_PREFIX}/${CPACK_BUNDLE_NAME}/Contents/MacOS\"
                 FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
        else()
            message(\"       - vimix-beat not found (${VIMIX_BEAT_BINARY}), not added to bundle.\")
        endif()
        "
        COMPONENT Runtime
    )

    # package runtime fixup bundle
    set(APPS "\${CMAKE_INSTALL_PREFIX}/${CPACK_BUNDLE_NAME}")

    ##
    ## APPLE BUNDLE FIX
    ## with install_name_tool using cmake 'fixup_bundle'
    ##
    install(CODE "
        file(GLOB_RECURSE GSTPLUGINS \"\${CMAKE_INSTALL_PREFIX}/${plugin_dest_dir}/gstreamer-1.0/*.dylib\")
        foreach(PLUGIN \${GSTPLUGINS})
            set(ADD_PLUGIN true)
            foreach(EXCLUDED ${GSTPLUGINS_EXCLUDE})
                string(FIND \${PLUGIN} \${EXCLUDED} _found)
                if(NOT \${_found} EQUAL -1)
                    file(REMOVE \${PLUGIN})
                    set(ADD_PLUGIN false)
                endif()
            endforeach()
            if(ADD_PLUGIN)
                list(APPEND ALLPLUGINS \${PLUGIN})
            endif()
        endforeach()
        file(GLOB FREI0RPLUGINS \"\${CMAKE_INSTALL_PREFIX}/${plugin_dest_dir}/frei0r-1/*.so\")
        list(APPEND ALLPLUGINS \${FREI0RPLUGINS} )
        if(EXISTS \"${APPS}/Contents/MacOS/vimix-beat\")
            list(APPEND ALLPLUGINS \"${APPS}/Contents/MacOS/vimix-beat\")
        endif()
        list(LENGTH ALLPLUGINS SIZE)
        message(\"       - Adding \${SIZE} plugins to bundle...\")
        include(BundleUtilities)
        set(BU_CHMOD_BUNDLE_ITEMS TRUE)
        fixup_bundle(\"${APPS}\" \"\${ALLPLUGINS}\" \"/opt/homebrew/lib;/usr/local/lib;${ICU_LIBRARY_DIRS}\" IGNORE_ITEM \"Python\")
        file(REMOVE_RECURSE \"${APPS}/Contents/Frameworks/Python.framework\")
        "
        COMPONENT Runtime
    )

    ##
    ## APPLE CODE SIGNING
    ## Sign the bundle and ALL binary (executables and dynamic library)
    ##
    string(LENGTH "${APPLE_CODESIGN_IDENTITY}" APPLE_CODESIGN_IDENTITY_LENGHT)
    if( ${APPLE_CODESIGN_IDENTITY_LENGHT} LESS 40 )
        message(STATUS "Not signing bundle. Specify APPLE_CODESIGN_IDENTITY to cmake before running cpack if you want to sign the bundle")
    else()
        message(STATUS "Signing bundle with identity " ${APPLE_CODESIGN_IDENTITY})
        install(CODE "
                cmake_policy(VERSION 3.8)
                file(GLOB_RECURSE DEPENDENCIES ${APPS}/Contents/*.dylib)
                file(GLOB_RECURSE SO_DEPENDENCIES ${APPS}/Contents/*.so)
                list(APPEND DEPENDENCIES \${SO_DEPENDENCIES})
                foreach(DEP \${DEPENDENCIES})
                    execute_process(COMMAND
                        codesign --verify --verbose=0 --force
                        --sign \"${APPLE_CODESIGN_IDENTITY}\"
                        \"\${DEP}\"
                    )
                endforeach()
                list(LENGTH DEPENDENCIES SIZE)
                message(\" - \${SIZE} dependency libraries signed.\")
                message(\" - Signing executables in ${APPS}\")
                set(EXECUTABLES \"${APPS}/Contents/MacOS/vimix\" \"${APPS}/Contents/Resources/gst-plugin-scanner\")
                if(EXISTS \"${APPS}/Contents/MacOS/vimix-beat\")
                    list(APPEND EXECUTABLES \"${APPS}/Contents/MacOS/vimix-beat\")
                endif()
                execute_process(COMMAND
                    codesign -vvv --force
                    --options runtime --timestamp
                    --entitlements \"${APPLE_CODESIGN_ENTITLEMENTS}\"
                    --sign \"${APPLE_CODESIGN_IDENTITY}\"
                    \${EXECUTABLES}
                )
                message(\" - Signing bundle ${APPS}\")
                execute_process(COMMAND
                    codesign -vvv --force --strict
                    --options runtime --timestamp
                    --entitlements \"${APPLE_CODESIGN_ENTITLEMENTS}\"
                    --sign \"${APPLE_CODESIGN_IDENTITY}\"
                    \"${APPS}\"
                )
                "
                COMPONENT Runtime
        )
    endif()

    ##
    ## APPLE NOTARIZATION
    ## Custom target to sign, notarize, and staple the DMG after cpack
    ## Usage: cmake --build . --target notarize
    ##
    set(DMG_NAME "${CPACK_PACKAGE_FILE_NAME}.dmg")
    add_custom_target(notarize
        COMMAND ${CMAKE_COMMAND}
            -DDMG_PATH=${CMAKE_BINARY_DIR}/${DMG_NAME}
            -DCODESIGN_IDENTITY=${APPLE_CODESIGN_IDENTITY}
            -DKEYCHAIN_PROFILE=vimix
            -P ${CMAKE_SOURCE_DIR}/osx/notarize.cmake
        COMMENT "Signing and notarizing DMG..."
        USES_TERMINAL
        VERBATIM
    )

ELSE(APPLE)

    install(DIRECTORY ${CMAKE_SOURCE_DIR}/share DESTINATION ${CMAKE_INSTALL_PREFIX})
    install(FILES "${CMAKE_SOURCE_DIR}/rsc/launch_vimix.sh"
        DESTINATION bin
        PERMISSIONS OWNER_READ OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
        COMPONENT Runtime
    )

    install(TARGETS ${VMIX_BINARY}
            CONFIGURATIONS Release RelWithDebInfo
            RUNTIME DESTINATION bin COMPONENT Runtime
    )

ENDIF(APPLE)
