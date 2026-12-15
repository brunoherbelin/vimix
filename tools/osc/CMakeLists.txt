# vimix-osc : tester of the OSC Triggers of the Input Mapping of vimix
#
# Small Dear ImGui program with a 4 x 4 grid of buttons, each sending the OSC
# message /vimix/!{i}/value to vimix. Self-contained: it compiles the sources of
# Dear ImGui, GLAD and OSCPack bundled in vimix/ext (only GLFW is needed).
#
# Standalone build (from vimix top level directory):
#    cmake -S tools/osc -B build/osc && cmake --build build/osc
# Standalone run:
#    ./build/osc/vimix-osc

cmake_minimum_required(VERSION 3.10)

if(NOT CMAKE_PROJECT_NAME)
    project(vimix-osc CXX C)
endif()

set(OSC_EXT_DIR ${CMAKE_CURRENT_LIST_DIR}/../../ext)

# GLFW
find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
    pkg_check_modules(OSC_GLFW3 REQUIRED glfw3>=3.2)
    set(OSC_GLFW3_INCLUDE ${OSC_GLFW3_INCLUDE_DIRS})
    set(OSC_GLFW3_LIBS    ${OSC_GLFW3_LIBRARIES})
    link_directories(${OSC_GLFW3_LIBRARY_DIRS})
else()
    find_package(glfw3 3.2 REQUIRED)
    set(OSC_GLFW3_LIBS glfw)
endif()

find_package(Threads REQUIRED)

# GLAD (OpenGL loader)
add_library(vimix-osc-glad STATIC ${OSC_EXT_DIR}/glad/src/glad.c)
target_include_directories(vimix-osc-glad PUBLIC ${OSC_EXT_DIR}/glad/include)
set_property(TARGET vimix-osc-glad PROPERTY C_STANDARD 11)
target_link_libraries(vimix-osc-glad PUBLIC ${CMAKE_DL_LIBS})

# Dear ImGui with GLFW and OpenGL3 backends
add_library(vimix-osc-imgui STATIC
    ${OSC_EXT_DIR}/imgui/imgui.cpp
    ${OSC_EXT_DIR}/imgui/imgui_draw.cpp
    ${OSC_EXT_DIR}/imgui/imgui_widgets.cpp
    ${OSC_EXT_DIR}/imgui/examples/imgui_impl_glfw.cpp
    ${OSC_EXT_DIR}/imgui/examples/imgui_impl_opengl3.cpp
)
target_include_directories(vimix-osc-imgui PUBLIC
    ${OSC_EXT_DIR}/imgui
    ${OSC_EXT_DIR}/imgui/examples
    ${OSC_GLFW3_INCLUDE}
)
target_compile_definitions(vimix-osc-imgui PUBLIC IMGUI_IMPL_OPENGL_LOADER_GLAD)
target_compile_options(vimix-osc-imgui PRIVATE -Wno-nontrivial-memcall)
target_link_libraries(vimix-osc-imgui PUBLIC vimix-osc-glad)

# OSCPack (OSC messages and UDP socket)
if(WIN32)
    set(OSC_OSCPACK_PLATFORM_DIR ${OSC_EXT_DIR}/OSCPack/ip/win32)
else()
    set(OSC_OSCPACK_PLATFORM_DIR ${OSC_EXT_DIR}/OSCPack/ip/posix)
endif()
add_library(vimix-osc-oscpack STATIC
    ${OSC_EXT_DIR}/OSCPack/osc/OscTypes.cpp
    ${OSC_EXT_DIR}/OSCPack/osc/OscOutboundPacketStream.cpp
    ${OSC_EXT_DIR}/OSCPack/ip/IpEndpointName.cpp
    ${OSC_OSCPACK_PLATFORM_DIR}/NetworkingUtils.cpp
    ${OSC_OSCPACK_PLATFORM_DIR}/UdpSocket.cpp
)
target_include_directories(vimix-osc-oscpack PUBLIC ${OSC_EXT_DIR}/OSCPack)
target_compile_definitions(vimix-osc-oscpack PRIVATE _M_X64)
if(WIN32)
    target_link_libraries(vimix-osc-oscpack PUBLIC ws2_32 winmm)
endif()

# Program
add_executable(vimix-osc main.cpp)
set_property(TARGET vimix-osc PROPERTY CXX_STANDARD 17)
target_link_libraries(vimix-osc PRIVATE
    vimix-osc-imgui
    vimix-osc-oscpack
    ${OSC_GLFW3_LIBS}
    Threads::Threads
)
if(APPLE)
    target_link_libraries(vimix-osc PRIVATE
        "-framework Cocoa" "-framework IOKit" "-framework CoreVideo" "-framework OpenGL")
    # keep the OpenGL deprecation warnings quiet on macOS
    target_compile_definitions(vimix-osc PRIVATE GL_SILENCE_DEPRECATION)
endif()

# Not on macOS when built as part of vimix (an unsigned binary would end up in the DMG)
if(NOT APPLE OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    install(TARGETS vimix-osc
            CONFIGURATIONS Release RelWithDebInfo
            RUNTIME DESTINATION bin COMPONENT Runtime)
endif()
