add_library(psx)

# 1. Look for a SDL3 package,
# 2. look for the SDL3-shared component, and
# 3. fail if the shared component cannot be found.
find_package(SDL3 REQUIRED CONFIG REQUIRED COMPONENTS SDL3-shared)

target_compile_features(psx PUBLIC cxx_std_20)

target_sources(psx PRIVATE
    bios.cpp
    bus.cpp
    cd.cpp
    cdrom.cpp
    core.cpp
    cp0.cpp
    cpu.cpp
    dma.cpp
    executable.cpp
    gio.cpp
    gamepad.cpp
    gpu.cpp
    gte.cpp
    interrupts.cpp
    mdec.cpp
    memory.cpp
    registers.cpp
    rendering/opengl_common/check_error.cpp
    rendering/opengl_common/glad.cpp
    rendering/software_renderer/opengl_presenter.cpp
    rendering/software_renderer/rasterizer.cpp
    spu.cpp
    timers.cpp
    util/disassembler.cpp
    util/cue.cpp
    util/log.cpp
)

target_include_directories(psx PRIVATE
    "${CMAKE_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_SOURCE_DIR}/psx"
)

target_link_libraries(psx PRIVATE
    SDL3::SDL3
)
