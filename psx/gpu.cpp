#include "gpu.h"

#include <cassert>
#include <format>
#include <sstream>

#include "bus.h"
#include "exceptions/exceptions.h"
#include "rendering/presenter.h"
#include "rendering/rasterizer.h"
#include "util/bit.h"
#include "util/log.h"

using namespace util;

namespace PSX {

std::ostream& operator<<(std::ostream &os, const CommandQueue &queue) {
    CommandQueue copy = queue;

    if (!copy.isEmpty()) {
        os << std::format("0x{:08X}", copy.pop());
    }

    while (!copy.isEmpty()) {
        os << std::format(", 0x{:08X}", copy.pop());
    }

    return os;
}

CommandQueue::CommandQueue() {
    clear();
}

void CommandQueue::clear() {
    for (int i = 0; i < 16; ++i) {
        queue[i] = 0;
    }

    in = 0;
    out = 0;
    elements = 0;
}

void CommandQueue::push(uint32_t command) {
    if (elements < 16) {
        queue[in] = command;

        in = (in + 1) % 16;
        ++elements;
    }
}

uint32_t CommandQueue::pop() {
    if (elements > 0) {
        uint32_t value = queue[out];

        out = (out + 1) % 16;
        --elements;
        return value;
    }

    throw std::runtime_error("Queue is empty");

    return 0;
}

uint32_t CommandQueue::front() {
    if (elements > 0) {
        uint32_t value = queue[out];
        return value;
    }

    throw std::runtime_error("Queue is empty");

    return 0;
}

bool CommandQueue::isEmpty() {
    return elements == 0;
}

bool CommandQueue::isFull() {
    return elements == 16;
}

std::ostream& operator<<(std::ostream &os, const GPU &gpu) {
    os << "GPUSTAT: " << gpu.getGPUStatusRegisterExplanation() << std::endl;
    os << "GPUSTAT (cont.): " << gpu.getGPUStatusRegisterExplanation2() << std::endl;
    os << "Command queue: " << gpu.queue;
    return os;
}

GPU::GPU(Bus *bus) {
    this->bus = bus;
    this->presenter = nullptr;
    this->rasterizer = nullptr;

    reset();
}

GPU::~GPU() {
}

void GPU::reset() {
    vram.reset();

    state = State::IDLE;
    remainingGPUCycles = 0;
    currentScanline = 0;
    currentScanlineCycles = 0;
    frame_count = 0;
    verticalBlankOccurred = false;

    queue.clear();
    gp0.clear();
    gp0_command = 0;
    gp0_needed_params = 0;

    gpuReadResponse = 0;

    gp1 = 0;
    gpuStatusRegister = 0x144E200D;

    display_config.reset();
    drawing_config.reset();
}

void GPU::install_presenter(Rendering::Presenter* presenter) {
    assert(presenter);

    this->presenter = presenter;
    this->presenter->install_vram(&vram);
    this->presenter->install_display_config(&display_config);
}

void GPU::install_rasterizer(Rendering::Rasterizer* rasterizer) {
    assert(rasterizer);

    this->rasterizer = rasterizer;
    this->rasterizer->install_vram(&vram);
    this->rasterizer->install_drawing_config(&drawing_config);
}

bool GPU::vBlankOccurred() {
    bool occurred = verticalBlankOccurred;
    verticalBlankOccurred = false;
    return occurred;
}

void GPU::catchUpToCPU(uint32_t cpuCycles) {
    updateTimers(cpuCycles);

    while (true) {
        switch (state) {
            case State::IDLE:
                if (!queue.isEmpty()) {
                    gp0.clear();
                    gp0.push_back(queue.pop());
                    gp0_command = gp0[0] >> 24;
                    gp0_needed_params = gp0_param_table[gp0_command];

                    state = WAITING_FOR_FIXED_GP0_PARAMS;

                } else {
                    return;
                }
                break;

            case State::WAITING_FOR_FIXED_GP0_PARAMS:
                while (gp0.size() < gp0_needed_params && !queue.isEmpty()) {
                    gp0.push_back(queue.pop());
                }
                if (gp0.size() == gp0_needed_params) {
                    if ((gp0_command & 0xE8) == 0x48) { // Poly-line command
                        state = WAITING_FOR_DYNAMIC_GP0_PARAMS;

                    } else {
                        state = EXECUTING_CP0;
                    }

                } else {
                    return;
                }
                break;

            case State::WAITING_FOR_DYNAMIC_GP0_PARAMS:
                while (!queue.isEmpty()) {
                    gp0.push_back(queue.pop());
                    if (gp0.back() == 0x5555'5555 || gp0.back() == 0x5000'5000) {
                        break;
                    }
                }
                if (gp0.back() == 0x5555'5555 || gp0.back() == 0x5000'5000) {
                    gp0.pop_back();
                    state = EXECUTING_CP0;

                } else {
                    return;
                }
                break;

            case State::EXECUTING_CP0:
                state = State::IDLE;
                (this->*gp0_command_table[gp0_command])();
                break;

            case State::TRANSFER_TO_CPU:
            case State::TRANSFER_TO_VRAM:
                return;
                break;
        }
    }
}

void GPU::updateTimers(uint32_t cpuCycles) {
    // The GPU clock can be obtained (approximately) from the CPU clock by
    // multiplication with 103896 / 65536
    // remainingGPUCycles stores the remaining GPU cycles multiplied by 65536
    remainingGPUCycles += cpuCycles * 103896;

    // We work with 263 scanlines, 3413 GPU cycles per scanline
    uint32_t todoGPUCycles = remainingGPUCycles >> 16; // Division by 65536
    remainingGPUCycles = remainingGPUCycles & 0xFFFF;

    uint32_t cycles_per_pixel = get_cycles_per_pixel();
    bool interlaced = get_vertical_resolution() == 480;

    while (todoGPUCycles > 0) {
        if (currentScanlineCycles < 2560) { // In screen part of scanline
            uint32_t todoUntilHBlank = 2560 - currentScanlineCycles;
            uint32_t cycles = std::min(todoUntilHBlank, todoGPUCycles);
            currentScanlineCycles += cycles;
            todoGPUCycles -= cycles;

            // TODO: Make sure that cycles is a multiple of cycles_per_pixel
            bus->timers.notifyAboutDots(cycles / cycles_per_pixel);
            if (currentScanlineCycles == 2560) {
                bus->timers.notifyAboutHBlankStart();
            }

        } else { // In horizontal retrace
            assert(currentScanlineCycles < 3412); // Round down (4 * 853 = 3412)
            uint32_t todoUntilHBlankEnd = 3412 - currentScanlineCycles;
            uint32_t cycles = std::min(todoUntilHBlankEnd, todoGPUCycles);

            currentScanlineCycles += cycles;
            todoGPUCycles -= cycles;

            // TODO: Make sure that cycles is a multiple of cycles_per_pixel
            bus->timers.notifyAboutDots(cycles / cycles_per_pixel);
            if (currentScanlineCycles == 3412) {
                // Next scanline
                currentScanlineCycles = 0;
                ++currentScanline;

                if (!interlaced) {
                    if (currentScanline < 240) {
                        Bit::setBit(gpuStatusRegister, GPUSTAT_INTERLACE_EVEN_ODD, currentScanline % 2);
                    } else {
                        Bit::clearBit(gpuStatusRegister, GPUSTAT_INTERLACE_EVEN_ODD);
                    }
                }

                bus->timers.notifyAboutHBlankEnd();

                // Check for VBlank start/end
                assert(currentScanline <= 263);
                if (currentScanline == 240) {
                    bus->timers.notifyAboutVBlankStart();
                    // Just continue with scanline handling during vertical retrace

                    // Swap buffers
                    LOGL_GPU(LogLevel::TRACE, "VBlank");
                    presenter->vblank();

                    // Issue VBlank interrupt
                    bus->interrupts.notifyAboutVBLANK();

                    verticalBlankOccurred = true;

                } else if (currentScanline == 263) {
                    currentScanline = 0;
                    ++frame_count;

                    if (interlaced) {
                        Bit::setBit(gpuStatusRegister, GPUSTAT_INTERLACE_EVEN_ODD, frame_count % 2);
                    }

                    bus->timers.notifyAboutVBlankEnd();
                }
            }
        }
    }
}

void GPU::receiveGP0Data(uint32_t word) {
    LOGL_GPU(LogLevel::TRACE, "Received word 0x{:08X}", word);

    switch (state) {
        case State::TRANSFER_TO_VRAM:
            LOGL_GPU(LogLevel::DEBUG, "To VRAM: Remaining words: {:d}", transferToVRAMRemainingWords);
            LOGL_GPU(LogLevel::DEBUG, "Transfering word: 0x{:08X}", word);


            vram_write(destinationCurrentX, destinationCurrentY, (uint16_t)(word & 0x0000FFFF));
            advanceCurrentDestinationPosition();
            vram_write(destinationCurrentX, destinationCurrentY, (uint16_t)(word >> 16));
            advanceCurrentDestinationPosition();

            transferToVRAMRemainingWords--;

            if (transferToVRAMRemainingWords == 0) {
                state = State::IDLE;
                LOGL_GPU(LogLevel::TRACE, "State::IDLE");
            }
            break;

        default:
            if (!queue.isFull()) {
                queue.push(word);

                if (queue.isFull()) {
                    if ((gpuStatusRegister >> GPUSTAT_DMA_DIRECTION0 & 3) == 1) {
                        setGPUStatusRegisterBit(GPUSTAT_CMDWORD_RECEIVE_READY, 0);
                    }
                }

            } else {
                LOGL_GPU(LogLevel::INFO, "Queue is full");
            }
            break;
    }

}

uint32_t GPU::sendGP0Data() {
    LOGL_GPU(LogLevel::TRACE, "Sending word");

    uint32_t value1, value2;

    switch (state) {
        case State::TRANSFER_TO_CPU:
            LOGL_GPU(LogLevel::TRACE, "To CPU: Remaining words: {:d}", transferToCPURemainingWords);
            transferToCPURemainingWords--;

            if (transferToCPURemainingWords == 0) {
                state = State::IDLE;
                setGPUStatusRegisterBit(GPUSTAT_VRAM_SEND_READY, 0);
                LOGL_GPU(LogLevel::TRACE, "State::IDLE");
            }

            value2 = vram_read(sourceCurrentX, sourceCurrentY);
            advanceCurrentSourcePosition();
            value1 = vram_read(sourceCurrentX, sourceCurrentY);
            advanceCurrentSourcePosition();

            return (value1 << 16) | value2;

        default:
            return gpuReadResponse;
    }
}

void GPU::decodeAndExecuteGP1() {
    uint8_t command = gp1 >> 24;

    if (command == 0x00) {
        GP1ResetGPU();

    } else if (command == 0x01) {
        GP1ResetCommandBuffer();

    } else if (command == 0x02) {
        GP1AcknowledgeGPUInterrupt();

    } else if (command == 0x03) {
        GP1DisplayEnable();

    } else if (command == 0x04) {
        GP1DMADirection();

    } else if (command == 0x05) {
        GP1StartOfDisplayArea();

    } else if (command == 0x06) {
        GP1HorizontalDisplayRange();

    } else if (command == 0x07) {
        GP1VerticalDisplayRange();

    } else if (command == 0x08) {
        GP1DisplayMode();

    } else if (command == 0x09) {
        GP1NewTextureDisable();

    } else if (command == 0x10) {
        GP1GetGPUInfo();

    } else {
        throw exceptions::UnknownGPUCommandError(std::format("GP1: 0x{:08X}, command 0x{:02X}", gp1, command));
    }

    LOGL_GPU(LogLevel::TRACE, "GPUSTAT: {:s}", getGPUStatusRegisterExplanation());
    LOGL_GPU(LogLevel::TRACE, "GPUSTAT: {:s}", getGPUStatusRegisterExplanation2());
}

void GPU::advanceCurrentDestinationPosition() {
    ++destinationCurrentX;
    if (destinationCurrentX >= destinationX + destinationSizeX) {
        ++destinationCurrentY;
        destinationCurrentX = destinationX;
    }
}

void GPU::advanceCurrentSourcePosition() {
    ++sourceCurrentX;
    if (sourceCurrentX >= sourceX + sourceSizeX) {
        ++sourceCurrentY;
        sourceCurrentX = sourceX;
    }
}

template <> void GPU::write(uint32_t address, uint32_t value) {
    assert ((address == 0x1F801810) || (address == 0x1F801814));

    LOGL_GPU(LogLevel::TRACE, "GPU write 0x{:08X} -> @0x{:08X}", value, address);

    if (address == 0x1F801810) { // GP0
        receiveGP0Data(value);

    } else { // GP1
        gp1 = value;

        decodeAndExecuteGP1();
    }
}

template <> void GPU::write(uint32_t address, uint16_t value) {
    throw exceptions::UnimplementedAddressingError(std::format("half-word write @0x{:08X}", address));
}

template <> void GPU::write(uint32_t address, uint8_t value) {
    throw exceptions::UnimplementedAddressingError(std::format("byte write @0x{:08X}", address));
}

template <>
uint32_t GPU::read(uint32_t address) {
    assert ((address == 0x1F801810) || (address == 0x1F801814));

    if (address == 0x1F801810) { // GPUREAD
        uint32_t word = sendGP0Data();

        LOGL_GPU(LogLevel::TRACE, "GPUREAD -> 0x{:08X}", word);

        return word;

    } else { // GPUSTAT
        assert (address == 0x1F801814);

        LOGL_GPU(LogLevel::TRACE, "GPUSTAT -> 0x{:08X}", gpuStatusRegister);

        return gpuStatusRegister;

    }

}

template <> uint16_t GPU::read(uint32_t address) {
    throw exceptions::UnimplementedAddressingError(std::format("half-word read @0x{:08X}", address));
}

template <> uint8_t GPU::read(uint32_t address) {
    throw exceptions::UnimplementedAddressingError(std::format("byte read @0x{:08X}", address));
}

bool GPU::transferFromGPURequested() {
    return (gpuStatusRegister & (1 << GPUSTAT_VRAM_SEND_READY))
           && (gpuStatusRegister & (1 << GPUSTAT_DMA_DIRECTION1))
           && (gpuStatusRegister & (1 << GPUSTAT_DMA_DIRECTION0))
           && (gpuStatusRegister & (1 << GPUSTAT_DATAREQUEST));
}

bool GPU::transferToGPURequested() {
    return (gpuStatusRegister & (1 << GPUSTAT_DMA_RECEIVE_READY))
           && (gpuStatusRegister & (1 << GPUSTAT_DMA_DIRECTION1))
           && !(gpuStatusRegister & (1 << GPUSTAT_DMA_DIRECTION0))
           && (gpuStatusRegister & (1 << GPUSTAT_DATAREQUEST));
}

std::string GPU::getGPUStatusRegisterExplanation() const {
    std::stringstream ss;
    uint32_t gpustat = gpuStatusRegister;

    ss << std::format("INT_EVEN_ODD[{:01b}], ",
                      (gpustat >> GPUSTAT_INTERLACE_EVEN_ODD) & 1);
    ss << std::format("DMA_DIR[{:d}], ",
                      (gpustat >> GPUSTAT_DMA_DIRECTION0) & 3);
    ss << std::format("DMA_REC_RDY[{:01b}], ",
                      (gpustat >> GPUSTAT_DMA_RECEIVE_READY) & 1);
    ss << std::format("VRAM_SEND_RDY[{:01b}], ",
                      (gpustat >> GPUSTAT_VRAM_SEND_READY) & 1);
    ss << std::format("CMDWORD_REC_RDY[{:01b}], ",
                      (gpustat >> GPUSTAT_CMDWORD_RECEIVE_READY) & 1);
    ss << std::format("DATAREQ[{:01b}], ",
                      (gpustat >> GPUSTAT_DATAREQUEST) & 1);
    ss << std::format("IRQ[{:01b}], ",
                      (gpustat >> GPUSTAT_IRQ) & 1);
    ss << std::format("DISP_ENABLE[{:01b}], ",
                      (gpustat >> GPUSTAT_DISPLAY_ENABLE) & 1);
    ss << std::format("V_INT[{:01b}], ",
                      (gpustat >> GPUSTAT_VERTICAL_INTERLACE) & 1);
    ss << std::format("DA_COLOR_DEPTH[{:01b}], ",
                      (gpustat >> GPUSTAT_DISPLAY_AREA_COLOR_DEPTH) & 1);
    ss << std::format("VIDEO_MODE[{:01b}], ",
                      (gpustat >> GPUSTAT_VIDEO_MODE) & 1);
    ss << std::format("V_RES[{:01b}], ",
                      (gpustat >> GPUSTAT_VERTICAL_RESOLUTION) & 1);
    ss << std::format("H_RES2[{:01b}], ",
                      (gpustat >> GPUSTAT_HORIZONTAL_RESOLUTION2) & 1);
    ss << std::format("H_RES1[{:d}]",
                      (gpustat >> GPUSTAT_HORIZONTAL_RESOLUTION10) & 3);

    return ss.str();
}

std::string GPU::getGPUStatusRegisterExplanation2() const {
    std::stringstream ss;
    uint32_t gpustat = gpuStatusRegister;

    ss << std::format("TEX_DISABLE[{:01b}], ",
                      (gpustat >> GPUSTAT_TEXTURE_DISABLE) & 1);
    ss << std::format("REVERSEFLAG[{:01b}], ",
                      (gpustat >> GPUSTAT_REVERSEFLAG) & 1);
    ss << std::format("INT_FIELD[{:01b}], ",
                      (gpustat >> GPUSTAT_INTERLACE_FIELD) & 1);
    ss << std::format("DRAW_PIXELS[{:01b}], ",
                      (gpustat >> GPUSTAT_DRAW_PIXELS) & 1);
    ss << std::format("SET_MASK[{:01b}], ",
                      (gpustat >> GPUSTAT_SET_MASK) & 1);
    ss << std::format("DR_TO_DA_ALLOWED[{:01b}], ",
                      (gpustat >> GPUSTAT_DRAWING_TO_DISPLAY_AREA_ALLOWED) & 1);
    ss << std::format("DITHER[{:01b}], ",
                      (gpustat >> GPUSTAT_DITHER) & 1);
    ss << std::format("TEX_PAGE_COLORS[{:d}], ",
                      (gpustat >> GPUSTAT_TEXTURE_PAGE_COLORS0) & 3);
    ss << std::format("SEMI_TRANS[{:d}], ",
                      (gpustat >> GPUSTAT_SEMI_TRANSPARENCY0) & 3);
    ss << std::format("TEX_PAGE_Y_BASE[{:01b}], ",
                      (gpustat >> GPUSTAT_TEXTURE_PAGE_Y_BASE) & 1);
    ss << std::format("TEX_PAGE_X_BASE[{:d}]",
                      (gpustat >> GPUSTAT_TEXTURE_PAGE_X_BASE0) & 0xF);

    return ss.str();
}

void GPU::setGPUStatusRegisterBit(uint32_t bit, uint32_t value) {
    gpuStatusRegister = (gpuStatusRegister & ~(1 << bit)) | ((value & 1) << bit);
}

uint32_t GPU::get_horizontal_resolution() {
    if (!Bit::getBit(gpuStatusRegister, GPUSTAT_HORIZONTAL_RESOLUTION2)) {
        switch (Bit::getBits<2>(gpuStatusRegister, GPUSTAT_HORIZONTAL_RESOLUTION10)) {
            case 0:
                return 256;
            case 1:
                return 320;
            case 2:
                return 512;
            case 3:
                return 640;
            default:
                assert(false);
        }
    }

    return 368;
}

bool GPU::interlacing_enabled() {
    return Bit::getBit(gpuStatusRegister, GPUSTAT_VERTICAL_INTERLACE);
}

uint32_t GPU::get_vertical_resolution() {
    if (interlacing_enabled() && Bit::getBit(gpuStatusRegister, GPUSTAT_VERTICAL_RESOLUTION)) {
        return 480;
    } else {
        return 240;
    }
}

uint32_t GPU::get_cycles_per_pixel() {
    uint32_t horizontal_resolution = get_horizontal_resolution();
    if (horizontal_resolution == 368) {
        return 7;
    }

    return 2560 / horizontal_resolution;
}

void GPU::update_display_area() {
    uint32_t cycles_per_pixel = get_cycles_per_pixel();
    // Horizontal resolution is rounded to multiple of four pixels
    display_config.display_area_width = ((display_config.horizontal_display_range_x2 - display_config.horizontal_display_range_x1) / cycles_per_pixel + 2) & ~0x3;
    // Vertical resolution is not rounded
    display_config.display_area_height = display_config.vertical_display_range_y2 - display_config.vertical_display_range_y1;
    if (get_vertical_resolution() == 480) {
        display_config.display_area_height *= 2;
    }

    LOGL_GPU(LogLevel::DEBUG, "Updating display area to ({:d}, {:d}) of size {:d}x{:d}", display_config.display_area_top_left_x, display_config.display_area_top_left_y, display_config.display_area_width, display_config.display_area_height);
}

void GPU::update_display_area_color_depth() {
    display_config.display_area_24_bit_color_depth = Bit::getBit(gpuStatusRegister, GPUSTAT_DISPLAY_AREA_COLOR_DEPTH);
    LOGL_GPU(LogLevel::DEBUG, "Updating display area color depth: 24 bit color = {:s}", display_config.display_area_24_bit_color_depth);
}

const GPU::Command GPU::gp0_command_table[] = {
    // 0x00
    &GPU::GP0NOP,
    &GPU::GP0ClearCache,
    &GPU::GP0FillRectangleInVRAM,
    &GPU::GP0Mystery,
    // 0x04
    &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP,
    &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP,
    &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP,
    // 0x10
    &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP,
    &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP,
    &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP,
    &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0IRQ1,
    // 0x20
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    // 0x30
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    // 0x40
    &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line,
    &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line,
    &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line,
    &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line,
    // 0x50
    &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line,
    &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line,
    &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line,
    &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line, &GPU::GP0Line,
    // 0x60
    &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle,
    &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle,
    &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle,
    &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle,
    // 0x70
    &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle,
    &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle,
    &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle,
    &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle, &GPU::GP0Rectangle,
    // 0x80
    &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle,
    &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle,
    &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle,
    &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle,
    // 0x90
    &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle,
    &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle,
    &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle,
    &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle, &GPU::GP0CopyRectangle,
    // 0xA0
    &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM,
    &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM,
    &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM,
    &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM,
    // 0xB0
    &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM,
    &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM,
    &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM,
    &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM, &GPU::GP0CopyRectangleToVRAM,
    // 0xC0
    &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU,
    &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU,
    &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU,
    &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU,
    // 0xD0
    &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU,
    &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU,
    &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU,
    &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU, &GPU::GP0CopyRectangleVRAMToCPU,
    // 0xE0
    &GPU::GP0NOP,
    // 0xE1
    &GPU::GP0DrawModeSetting,
    // 0xE2
    &GPU::GP0TextureWindowSetting,
    // 0xE3
    &GPU::GP0SetDrawingAreaTopLeft,
    // 0xE4
    &GPU::GP0SetDrawingAreaBottomRight,
    // 0xE5
    &GPU::GP0SetDrawingOffset,
    // 0xE6
    &GPU::GP0MaskBitSetting,
    &GPU::GP0NOP,
    &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP,
    &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP,
    // 0xF0
    &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown,
    &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown,
    &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown,
    &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown,
};

const uint8_t GPU::gp0_param_table[] = {
    // 0x00
    1, 1, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    // 0x10
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    // 0x20 - 0x3F: Polygon
    4, 4, 4, 4, 7, 7, 7, 7, 5, 5, 5, 5, 9, 9, 9, 9,
    6, 6, 6, 6, 9, 9, 9, 9, 8, 8, 8, 8, 12, 12, 12, 12,
    // 0x40 - 0x5F: Line
    3, 3, 3, 3, 3, 3, 3, 3, 2, 2, 2, 2, 2, 2, 2, 2,
    4, 4, 4, 4, 4, 4, 4, 4, 3, 3, 3, 3, 3, 3, 3, 3,
    // 0x60 - 0x7F: Rectangle
    3, 3, 3, 3, 4, 4, 4, 4, 2, 2, 2, 2, 3, 3, 3, 3,
    2, 2, 2, 2, 3, 3, 3, 3, 2, 2, 2, 2, 3, 3, 3, 3,
    // 0x80 - 0x9F: Copy rectangle
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    // 0xA0 - 0xBF: Copy rectangle to VRAM
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    // 0xC0 - 0xDF: Copy rectangle from VRAM
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    // 0xE0
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    // 0xF0
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1
};

void GPU::GP0Unknown() {
    throw exceptions::UnknownGPUCommandError(std::format("GP0: 0x{:08X}, command 0x{:02X}", gp0[0], gp0_command));
}

void GPU::GP0NOP() {
    LOGL_GPU(LogLevel::INFO, "GP0 - NOP");
}

void GPU::GP0ClearCache() {
    // 0x01
    LOGL_GPU(LogLevel::INFO, "GP0 - ClearCache");
    // TODO Implement?
}

void GPU::GP0FillRectangleInVRAM() {
    // 0x02
    uint32_t c = gp0[0];
    uint32_t v = gp0[1];

    uint32_t size = gp0[2];
    uint32_t width = size & 0xFFFF;
    uint32_t height = (size >> 16) & 0xFFFF;

    LOGL_GPU(LogLevel::TRACE, "GP0 - FillRectangleInVRAM({}, {}, {}, {})", c, width, height);

    rasterizer->fill_rectangle(v, c, width, height);
}

void GPU::GP0Mystery() {
    LOGL_GPU(LogLevel::INFO, "GP0 - Mystery");
}

void GPU::GP0IRQ1() {
    LOGL_GPU(LogLevel::INFO, "GP0 - IRQ1");
    gpuStatusRegister |= (1 << GPUSTAT_IRQ);
    bus->interrupts.notifyAboutInterrupt(INTERRUPT_BIT_GPU);
}

void GPU::GP0Polygon() {
    // Polygon commands:
    // 7: 0
    // 6: 0
    // 5: 1
    // 4: 0 = no shading, 1 = shading
    // 3: 0 = three points, 1 = four points
    // 2: 0 = no texture, 1 = texture
    // 1: 0 = opaque, 1 = semi-transparent
    // 0: 0 = texture-blending if present, 1 = raw texture
    // Unexpected combinations:
    // - no texture + raw texture: raw texture makes no sense, should be texture-blending if present
    // - texture + raw texture + shading: shading makes no sense, command has useless color parameters for shading that are not used

    bool shading = gp0_command & 0x10;
    bool four_points = gp0_command & 0x08;
    bool texture = gp0_command & 0x04;
    bool semi_transparent = gp0_command & 0x02;
    bool raw_texture = gp0_command & 0x01;

    std::vector<uint32_t> c;
    std::vector<uint32_t> v;
    std::vector<uint32_t> tc; // Use uint32_t to also store palette and texpage
    for (uint32_t t = 0; t < gp0.size();) {
        if (shading || t == 0) {
            c.push_back(gp0[t++]);
        }
        v.push_back(gp0[t++]);
        if (texture) {
            tc.push_back(gp0[t++]);
        }

    }

    LOGL_GPU(LogLevel::TRACE, "GP0 - Polygon({}, {}, {}, {}, {})",
                              shading ? "shaded" : "unshaded",
                              four_points ? 4 : 3,
                              texture ? "textured" : "untextured",
                              semi_transparent ? "semi-transparent" : "opaque",
                              raw_texture ? "raw texture" : "texture blending");

    if (texture) {
        uint16_t palette = tc[0] >> 16;
        uint16_t texpage = tc[1] >> 16;
        set_draw_mode_texpage_settings(texpage);

        if (shading) {
            rasterizer->draw_shaded_textured_triangle(v[0], v[1], v[2], c[0], c[1], c[2],
                                                    tc[0], tc[1], tc[2], palette,
                                                    raw_texture, semi_transparent);
            if (four_points) {
                rasterizer->draw_shaded_textured_triangle(v[1], v[2], v[3], c[1], c[2], c[3],
                                                        tc[1], tc[2], tc[3], palette,
                                                        raw_texture, semi_transparent);
            }
        } else {
            rasterizer->draw_textured_triangle(v[0], v[1], v[2], c[0],
                                             tc[0], tc[1], tc[2], palette,
                                             raw_texture, semi_transparent);
            if (four_points) {
                rasterizer->draw_textured_triangle(v[1], v[2], v[3], c[0],
                                                 tc[1], tc[2], tc[3], palette,
                                                 raw_texture, semi_transparent);
            }
        }
    } else if (shading) {
        rasterizer->draw_shaded_triangle(v[0], v[1], v[2], c[0], c[1], c[2],
                                       semi_transparent);
        if (four_points) {
            rasterizer->draw_shaded_triangle(v[1], v[2], v[3], c[1], c[2], c[3],
                                           semi_transparent);
        }
    } else {
        rasterizer->draw_triangle(v[0], v[1], v[2], c[0],
                                semi_transparent);
        if (four_points) {
            rasterizer->draw_triangle(v[1], v[2], v[3], c[0],
                                    semi_transparent);
        }
    }
}

void GPU::GP0Line() {
    // Line commands:
    // 7: 0
    // 6: 1
    // 5: 0
    // 4: 0 = no shading, 1 = shading
    // 3: 0 = line, 1 = poly-line
    // 2: ignored
    // 1: 0 = opaque, 1 = semi-transparent
    // 0: ignored
    // Note: Poly-lines do not have a fixed number of arguments,
    // they stop when receiving the termination code 0x5555'5555
    // (or 0x5000'5000 in some cases?)
    // This termination code is already removed from gp0Parameters when
    // this method is called

    drawing_config.dithering = true; // Lines are always dithered, TODO: Let renderer handle this

    bool shading = gp0_command & 0x10;
    bool poly_line = gp0_command & 0x08;
    bool semi_transparent = gp0_command & 0x02;

    LOGL_GPU(LogLevel::TRACE, "GP0 - Line({}, {}, {})",
                              shading ? "shaded" : "unshaded",
                              poly_line ? "poly-line" : "line",
                              semi_transparent ? "semi-transparent" : "opaque");

    std::vector<uint32_t> c;
    std::vector<uint32_t> v;
    for (uint32_t t = 0; t < gp0.size();) {
        if (shading || t == 0) {
            c.push_back(gp0[t++]);
        }

        v.push_back(gp0[t++]);
    }

    if (shading) {
        for (uint32_t i = 0; i + 1 < c.size(); ++i) {
            rasterizer->draw_shaded_line(v[i], v[i+1], c[i], c[i+1], semi_transparent);
        }
    } else {
        for (uint32_t i = 0; i + 1 < c.size(); ++i) {
            rasterizer->draw_line(v[i], v[i+1], c[0], semi_transparent);
        }
    }
}

void GPU::GP0Rectangle() {
    // Rectangle commands:
    // 7: 0
    // 6: 1
    // 5: 1
    // 4: \ size:
    // 3: / variable, 1x1, 8x8, 16x16
    // 2: 0 = no texture, 1 = texture
    // 1: 0 = opaque, 1 = semi-transparent
    // 0: 0 = texture-blending if present, 1 = raw texture

    uint8_t size = (gp0_command & 0x18) >> 3;
    bool texture = gp0_command & 0x04;
    bool semi_transparent = gp0_command & 0x02;
    bool raw_texture = gp0_command & 0x01;

    LOGL_GPU(LogLevel::INFO, "GP0 - Rectangle({}, {}, {}, {})",
                              size,
                              texture ? "textured" : "untextured",
                              semi_transparent ? "semi-transparent" : "opaque",
                              raw_texture ? "raw texture" : "texture blending");

    uint16_t width = (size == 0) ? (gp0[texture ? 3 : 2] & 0xFFFF)
                                 : ((size == 1) ? 1 : ((size == 2) ? 8 : 16));
    uint16_t height = (size == 0) ? (gp0[texture ? 3 : 2] >> 16)
                                  : ((size == 1) ? 1 : ((size == 2) ? 8 : 16));

    uint32_t c = gp0[0] & 0x00FF'FFFF;
    uint32_t v = gp0[1];

    if (texture) {
        uint32_t tc = gp0[2];
        uint16_t palette = tc >> 16;
        rasterizer->draw_textured_rectangle(v, width, height, c, tc, palette,
                                          raw_texture, semi_transparent);
    } else {
        rasterizer->draw_rectangle(v, width, height, c, semi_transparent);
    }
}

void GPU::GP0CopyRectangle() {
    // 0x80
    uint32_t sourceCoord = gp0[1];
    uint32_t destinationCoord = gp0[2];
    uint32_t widthAndHeight = gp0[3];

    uint32_t sourceX = sourceCoord & 0x0000FFFF;
    uint32_t sourceY = sourceCoord >> 16;

    uint32_t destinationX = destinationCoord & 0x0000FFFF;
    uint32_t destinationY = destinationCoord >> 16;

    // counted in half words
    uint32_t sizeX = widthAndHeight & 0x0000FFFF;
    uint32_t sizeY = widthAndHeight >> 16;

    LOGL_GPU(LogLevel::TRACE, "GP0 - CopyRectangle({:d}, {:d}, {:d}, {:d}, {:d}x{:d})", sourceX, sourceY, destinationX, destinationY, destinationSizeX, destinationSizeY);

    // TODO respect mask
    for (uint32_t x = 0; x < sizeX; ++x) {
        for (uint32_t y = 0; y < sizeY; ++y) {
            vram_write(destinationX + x, destinationY + y, vram_read(sourceX + x, sourceY + y));
        }
    }
}


void GPU::GP0CopyRectangleToVRAM() {
    // 0xA0
    uint32_t destinationCoord = gp0[1];
    uint32_t widthAndHeight = gp0[2];

    destinationX = destinationCoord & 0x0000FFFF;
    destinationY = destinationCoord >> 16;

    // counted in half words
    destinationSizeX = widthAndHeight & 0x0000FFFF;
    destinationSizeY  = widthAndHeight >> 16;

    LOGL_GPU(LogLevel::TRACE, "GP0 - CopyRectangleToVRAM({:d}, {:d}, {:d}x{:d})", destinationX, destinationY, destinationSizeX, destinationSizeY);

    // read data from GPUREAD
    transferToVRAMRemainingWords = (destinationSizeX * destinationSizeY) / 2;
    if (transferToVRAMRemainingWords > 0) {
        state = State::TRANSFER_TO_VRAM;
        LOGL_GPU(LogLevel::TRACE, "State::TRANSFER_TO_VRAM");
        destinationCurrentX = destinationX;
        destinationCurrentY = destinationY;
    }
}

void GPU::GP0CopyRectangleVRAMToCPU() {
    // 0xC0
    uint32_t sourceCoord = gp0[1];
    uint32_t widthAndHeight = gp0[2];

    sourceX = sourceCoord & 0x0000FFFF;
    sourceY = sourceCoord >> 16;

    // counted in half words
    sourceSizeX = widthAndHeight & 0x0000FFFF;
    sourceSizeY = widthAndHeight >> 16;

    LOGL_GPU(LogLevel::TRACE, "GP0 - CopyRectangleVRAMToCPU({:d}, {:d}, {:d}x{:d})", sourceX, sourceY, sourceSizeX, sourceSizeY);

    // write data to GPUREAD
    transferToCPURemainingWords = (sourceSizeX * sourceSizeY) / 2;
    if (transferToCPURemainingWords > 0) {
        state = State::TRANSFER_TO_CPU;
        setGPUStatusRegisterBit(GPUSTAT_VRAM_SEND_READY, 1);
        LOGL_GPU(LogLevel::TRACE, "State::TRANSFER_TO_CPU");
        sourceCurrentX = sourceX;
        sourceCurrentY = sourceY;
    }
}

void GPU::GP0DrawModeSetting() {
    // GP0(0xE1): Draw mode settings/texpage
    // 31-24 Command (0xE1)
    // 23-14 Unused, should be zero
    // 13    Textured rectangle Y-flip
    // 12    Textured rectangle X-flip
    // 11    Texture disable (0 = normal, 1 = disable if disabling enabled via GP1(0x09))
    // 10    Drawing to display area (0 = prohibited, 1 = allowed)
    //  9    Dither 24 bit to 15 bit (0 = off/strip LSBs, 1 = dithering enabled)
    //  8- 7 Texture page colors (0 = 4 bit, 1 = 8 bit, 2 = 15bit, 3 = 15bit)
    //  6- 5 Semi-transparency (0 = b/2 + f/2, 1 = b + f, 2 = b - f, 3 = b + f/4)
    //  4    Texture page Y base (in 256-line steps)
    //  3- 0 Texture page X base (in 64-halfword steps)

    LOGL_GPU(LogLevel::INFO, "GP0 - DrawModeSetting");

    gpuStatusRegister = (gpuStatusRegister & 0xFFFFFC00) | (gp0[0] & 0x000003FF);
    gpuStatusRegister = (gpuStatusRegister & ~(1 << 15)) | ((gp0[0] & (1 << 11)) << 4);

    drawing_config.textured_rectangle_y_flip = (gp0[0] >> 13) & 0x1;
    drawing_config.textured_rectangle_x_flip = (gp0[0] >> 12) & 0x1;
    drawing_config.drawing_to_display_area_allowed = (gp0[0] >> 10) & 0x1;
    drawing_config.dithering = (gp0[0] >> 9) & 0x1;

    // The remaining settings are shared with the texpage attribute
    set_draw_mode_texpage_settings(gp0[0] & 0xFFFF);
}

void GPU::set_draw_mode_texpage_settings(uint16_t texpage) {
    // The texpage attribute in a texture polygon is a subset of GP0(0xE1):
    // 15-12 Unused, should be zero
    // 11    Texture disable, cf. GP0(0xE1)
    // 10- 9 Unused
    //  8- 7 Texture page colors, cf. GP0(0xE1)
    //  6- 5 Semi-transparency, cf. GP0(0xE1)
    //  4    Texture page Y base, cf. GP0(0xE1)
    //  3- 0 Texture page X base, cf. GP0(0xE1)
    drawing_config.texture_disable = (texpage >> 11) & 0x1;
    drawing_config.texpage_colors = (texpage >> 7) & 0x3;
    drawing_config.semi_transparency_mode = (texpage >> 5) & 0x3;
    drawing_config.texpage_base = texpage & 0x1F;
}

void GPU::GP0TextureWindowSetting() {
    // 0xE2
    // 23-20 Unused, should be zero
    // 19-15 Texture window offset Y (in 8-pixel steps)
    // 14-10 Texture window offset X (in 8-pixel steps)
    //  9- 5 Texture window mask Y (in 8-pixel steps)
    //  4- 0 Texture window mask X (in 8-pixel steps)
    // Mask specifies which bits to replace, offset contains new values for these bits:
    // texture_coordinate = (texture_coordinate & ~(mask*8)) | ((offset & mask)*8)
    // This allows one to "repeat" a small part of the texture (texture window)
    // all over the texture page without it actually being there.

    drawing_config.texture_window_mask_x = (gp0[0] & 0x1F) << 3;
    drawing_config.texture_window_mask_y = ((gp0[0] >> 5) & 0x1F) << 3;
    drawing_config.texture_window_offset_x = ((gp0[0] >> 10) & 0x1F) << 3;
    drawing_config.texture_window_offset_y = ((gp0[0] >> 15) & 0x1F) << 3;

    LOGL_GPU(LogLevel::INFO, "GP0 - TextureWindowSetting({:d}, {:d}, {:d}, {:d})", drawing_config.texture_window_mask_x, drawing_config.texture_window_mask_y, drawing_config.texture_window_offset_x, drawing_config.texture_window_offset_y);
}

void GPU::GP0SetDrawingAreaTopLeft() {
    // 0xE3
    uint32_t xCoord = gp0[0] & 0x3FF;
    uint32_t yCoord = (gp0[0] >> 10) & 0x1FF;

    LOGL_GPU(LogLevel::INFO, "GP0 - SetDrawingAreaTopLeft({:d}, {:d})", xCoord, yCoord);

    drawing_config.drawing_area_top_left_x = xCoord;
    drawing_config.drawing_area_top_left_y = yCoord;
}

void GPU::GP0SetDrawingAreaBottomRight() {
    // 0xE4
    uint32_t xCoord = gp0[0] & 0x3FF;
    uint32_t yCoord = (gp0[0] >> 10) & 0x1FF;

    LOGL_GPU(LogLevel::INFO, "GP0 - SetDrawingAreaBottomRight({:d}, {:d})", xCoord, yCoord);

    drawing_config.drawing_area_bot_right_x = xCoord;
    drawing_config.drawing_area_bot_right_y = yCoord;
}

void GPU::GP0SetDrawingOffset() {
    // 0xE5
    uint32_t xOffset = gp0[0] & 0x7FF;
    uint32_t yOffset = (gp0[0] >> 11) & 0x7FF;

    int32_t signedXOffset = ((xOffset >> 10) ? 0xFFFFF800 : 0x00000000) | xOffset;
    int32_t signedYOffset = ((yOffset >> 10) ? 0xFFFFF800 : 0x00000000) | yOffset;

    LOGL_GPU(LogLevel::INFO, "GP0 - SetDrawingOffset({:d}, {:d})", signedXOffset, signedYOffset);
    drawing_config.drawing_offset_x = signedXOffset;
    drawing_config.drawing_offset_y = signedYOffset;
}

void GPU::GP0MaskBitSetting() {
    // 0xE6
    // 23- 2 Unused, should be zero
    //     1 Check mask before drawing (0 = always draw, 1 = draw if bit 15 is zero)
    //     0 Set mask while drawing (0 = texture bit 15, i.e., semi-transparency bit, 1 = force bit 15 to one)
    // That is, bit 15 acts as a write protection. Works even for VRAM transfers
    // with the exception of the fill-VRAM command.

    drawing_config.set_mask = gp0[0] & 1;
    drawing_config.check_mask = (gp0[0] >> 1) & 1;

    LOGL_GPU(LogLevel::INFO, "GP0 - MaskBitSetting({:01b}, {:01b})", drawing_config.set_mask, drawing_config.check_mask);

    setGPUStatusRegisterBit(GPUSTAT_SET_MASK, drawing_config.set_mask);
    setGPUStatusRegisterBit(GPUSTAT_DRAW_PIXELS, drawing_config.check_mask);
}

void GPU::GP1ResetGPU() {
    // 0x00
    LOGL_GPU(LogLevel::INFO, "GP1 - ResetGPU");

    queue.clear();
    gpuStatusRegister = gpuStatusRegister & ~(1 << GPUSTAT_IRQ);
    setGPUStatusRegisterBit(GPUSTAT_DISPLAY_ENABLE, 1);
    gpuStatusRegister = gpuStatusRegister & ~(3 << GPUSTAT_DMA_DIRECTION0);
    display_config.reset();
    setGPUStatusRegisterBit(17, 0);
    setGPUStatusRegisterBit(18, 0);
    setGPUStatusRegisterBit(19, 0);
    setGPUStatusRegisterBit(20, 0);
    setGPUStatusRegisterBit(21, 0);
    setGPUStatusRegisterBit(22, 0);
    setGPUStatusRegisterBit(16, 0);
    setGPUStatusRegisterBit(14, 0);

    // TODO GP0(E1...E6)
    drawing_config.reset(); // TODO Is this correct?

    LOGL_GPU(LogLevel::INFO, "GPUSTAT: 0x{:08X}", gpuStatusRegister);
}

void GPU::GP1ResetCommandBuffer() {
    // 0x01
    LOGL_GPU(LogLevel::DEBUG, "GP1 - ResetCommandBuffer");
    // First clear command queue
    queue.clear();
    // And then abort current command
    state = State::IDLE;
}

void GPU::GP1AcknowledgeGPUInterrupt() {
    // 0x02
    LOGL_GPU(LogLevel::DEBUG, "GP1 - AcknowledgeGPUInterrupt");

    gpuStatusRegister = gpuStatusRegister & ~(1 << GPUSTAT_IRQ);
}

void GPU::GP1DisplayEnable() {
    // 0x03
    uint32_t parameter = gp1 & 0x00FFFFFF;

    LOGL_GPU(LogLevel::DEBUG, "GP1 - DisplayEnable (0x{:06X})", parameter);

    setGPUStatusRegisterBit(GPUSTAT_DISPLAY_ENABLE, parameter & 1);
}

void GPU::GP1DMADirection() {
    // 0x04
    uint32_t parameter = gp1 & 0x00FFFFFF;

    LOGL_GPU(LogLevel::DEBUG, "GP1 - DMADirection(0x{:06X})", parameter);

    uint32_t direction = parameter & 3;
    gpuStatusRegister = (gpuStatusRegister & ~(3 << GPUSTAT_DMA_DIRECTION0))
                        | ((direction) << GPUSTAT_DMA_DIRECTION0);

    uint32_t dataRequestBit = 0;
    switch (direction) {
        case 0:
            dataRequestBit = 0;
            break;
        case 1:
            setGPUStatusRegisterBit(GPUSTAT_DATAREQUEST, (queue.isFull() ? 0 : 1));
            dataRequestBit = queue.isFull() ? 0 : 1;
            break;
        case 2:
            dataRequestBit = (gpuStatusRegister >> GPUSTAT_DMA_RECEIVE_READY) & 1;
            break;
        case 3:
            dataRequestBit = (gpuStatusRegister >> GPUSTAT_VRAM_SEND_READY) & 1;
            break;
        default:
            break;
    }

    setGPUStatusRegisterBit(GPUSTAT_DATAREQUEST, dataRequestBit);
}

void GPU::GP1StartOfDisplayArea() {
    // 0x05
    uint32_t parameter = gp1 & 0x00FFFFFF;

    display_config.display_area_top_left_x = parameter & 0x000003FF;
    display_config.display_area_top_left_y = (parameter >> 10) & 0x000001FF;

    LOGL_GPU(LogLevel::DEBUG, "GP1 - StartOfDisplayArena({:d}, {:d})", display_config.display_area_top_left_x, display_config.display_area_top_left_y);

    update_display_area();
}

void GPU::GP1HorizontalDisplayRange() {
    // 0x06
    uint32_t parameter = gp1 & 0x00FFFFFF;

    display_config.horizontal_display_range_x1 = parameter & 0x00000FFF;
    display_config.horizontal_display_range_x2 = (parameter >> 12) & 0x00000FFF;

    LOGL_GPU(LogLevel::DEBUG, "GP1 - HorizontalDisplayRange(0x{:03X}, 0x{:03X})", display_config.horizontal_display_range_x1, display_config.horizontal_display_range_x2);

    update_display_area();
}

void GPU::GP1VerticalDisplayRange() {
    // 0x07
    uint32_t parameter = gp1 & 0x00FFFFFF;

    display_config.vertical_display_range_y1 = parameter & 0x000003FF;
    display_config.vertical_display_range_y2 = (parameter >> 10) & 0x000003FF;

    LOGL_GPU(LogLevel::DEBUG, "GP1 - VerticalDisplayRange(0x{:03X}, 0x{:03X})", display_config.vertical_display_range_y1, display_config.vertical_display_range_y2);

    update_display_area();
}

void GPU::GP1DisplayMode() {
    // 0x08
    // parameter bits 0...5 are GPUSTAT bits 17...22
    // parameter bit 6 is GPUSTAT bit 16
    // parameter bit 7 is GPUSTAT bit 14
    uint32_t parameter = gp1 & 0x00FFFFFF;

    LOGL_GPU(LogLevel::DEBUG, "GP1 - DisplayMode(0x{:06X})", parameter);

    bool interlacing_enabled_before = interlacing_enabled();

    gpuStatusRegister = (gpuStatusRegister & 0xFF81FFFF) | ((parameter & 0x0000003F) << 17);
    setGPUStatusRegisterBit(16, (parameter >> 6) & 1);
    setGPUStatusRegisterBit(14, (parameter >> 7) & 1);

    bool interlacing_enabled_after = interlacing_enabled();

    // Update interlacing field if interlacing is switched on
    if (interlacing_enabled_after && !interlacing_enabled_before) {
        setGPUStatusRegisterBit(GPUSTAT_INTERLACE_FIELD,
                                Bit::getBit(gpuStatusRegister, GPUSTAT_INTERLACE_EVEN_ODD));
    }

    if (!interlacing_enabled_after) {
        // Always 1 on new GPU (0 on old GPU) if interlacing disabled
        setGPUStatusRegisterBit(GPUSTAT_INTERLACE_FIELD, 1);
    }

    // TODO: Handle updated video mode, reverseflag
    update_display_area_color_depth();

    // Resolution might have changed, which affects the display area through the number of cycles per pixel
    update_display_area();
}

void GPU::GP1NewTextureDisable() {
    // 0x09
    uint32_t parameter = gp1 & 0x00FFFFFF;

    LOGL_GPU(LogLevel::DEBUG, "GP1 - NewTextureDisable(0x{:06X})", parameter);

    setGPUStatusRegisterBit(GPUSTAT_TEXTURE_DISABLE, parameter & 1);
}

void GPU::GP1GetGPUInfo() {
    // 0x10...0x1F
    uint32_t parameter = gp1 & 0x00000007;
    switch (parameter) {
        case 0x00: // Return nothing (old value remains unchanged)
        case 0x01: // Return nothing (old value remains unchanged)
        case 0x02: // Texture window setting
            // TODO
            break;
        case 0x03: // Draw area top left
            // TODO
            break;
        case 0x04: // Draw area bottom right
            // TODO
            break;
        case 0x05: // Draw offset
            // TODO
            break;
        case 0x06: // Return nothing (old value remains unchanged)
        case 0x07: // Return nothing (old value remains unchanged)
        default:
            break;
    }
}

}

