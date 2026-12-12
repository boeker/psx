#include "gpu.h"

#include <cassert>
#include <format>
#include <sstream>

#include "bus.h"
#include "renderer/renderer.h"
#include "exceptions/exceptions.h"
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
    this->renderer = nullptr;

    reset();
}

GPU::~GPU() {
}

void GPU::reset() {
    state = State::IDLE;
    remainingGPUCycles = 0;
    currentScanline = 0;
    currentScanlineCycles = 0;
    frame_count = 0;
    verticalBlankOccurred = false;

    gp0 = 0;
    queue.clear();
    gpuReadResponse = 0;

    gp1 = 0;
    gpuStatusRegister = 0x144E200D;

    texturedRectangleXFlip = false;
    texturedRectangleYFlip = false;

    drawing_area_top_left_x = 0;
    drawing_area_top_left_y = 0;
    drawing_area_bot_right_x = 639;
    drawing_area_bot_right_y = 479;

    drawing_offset_x = 0;
    drawing_offset_y = 0;

    //if (renderer) {
    //    renderer->clear();
    //    renderer->swapBuffers();
    //}
}

void GPU::setRenderer(Renderer *renderer) {
    this->renderer = renderer;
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
                    gp0 = queue.pop();
                    gp0Command = gp0 >> 24;

                    gp0Parameters.clear();
                    neededParams = gp0ParameterNumbers[gp0Command];

                    if ((gp0Command & 0xE0) == 0x40) { // Starts with bits 010? Line command!
                        state = WAITING_FOR_DYNAMIC_GP0_PARAMS;

                    } else {
                        state = WAITING_FOR_FIXED_GP0_PARAMS;
                    }

                } else {
                    return;
                }
                break;

            case State::WAITING_FOR_FIXED_GP0_PARAMS:
                while (gp0Parameters.size() < neededParams && !queue.isEmpty()) {
                    gp0Parameters.push_back(queue.pop());
                }
                if (gp0Parameters.size() == neededParams) {
                    state = EXECUTING_CP0;

                } else {
                    return;
                }
                break;

            case State::WAITING_FOR_DYNAMIC_GP0_PARAMS:
                while (!queue.isEmpty()) {
                    gp0Parameters.push_back(queue.pop());
                    if (gp0Parameters.back() == 0x5555'5555
                        || gp0Parameters.back() == 0x5000'5000) {
                        break;
                    }
                }
                if (!gp0Parameters.empty() && (gp0Parameters.back() == 0x5555'5555
                                               || gp0Parameters.back() == 0x5000'5000)) {
                    state = EXECUTING_CP0;

                } else {
                    return;
                }
                break;

            case State::EXECUTING_CP0:
                state = State::IDLE;
                (this->*gp0Commands[gp0Command])();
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
                // they stop when receiving the termination code 0x55555555
                // (or 0x50005000 in some cases?)

                // Rectangle commands:
                // 7: 0
                // 6: 1
                // 5: 1
                // 4: \ size:
                // 3: / variable, 1x1, 8x8, 16x16
                // 2: 0 = no texture, 1 = texture
                // 1: 0 = opaque, 1 = semi-transparent
                // 0: 0 = texture-blending if present, 1 = raw texture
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
                    renderer->swapBuffers();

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


            renderer->writeToVRAM(destinationCurrentX, destinationCurrentY, (uint16_t)(word & 0x0000FFFF));
            advanceCurrentDestinationPosition();
            renderer->writeToVRAM(destinationCurrentX, destinationCurrentY, (uint16_t)(word >> 16));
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

            value2 = renderer->readFromVRAM(sourceCurrentX, sourceCurrentY);
            advanceCurrentSourcePosition();
            value1 = renderer->readFromVRAM(sourceCurrentX, sourceCurrentY);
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

void GPU::update_drawing_area() {
    LOGL_GPU(LogLevel::DEBUG, "Updating drawing area to ({:d}, {:d})-({:d}x{:d})", drawing_area_top_left_x, drawing_area_top_left_y, drawing_area_bot_right_x, drawing_area_bot_right_y);
    renderer->set_drawing_area(drawing_area_top_left_x, drawing_area_top_left_y,
                               drawing_area_bot_right_x, drawing_area_bot_right_y);
}

void GPU::update_display_area() {
    uint32_t cycles_per_pixel = get_cycles_per_pixel();
    // Horizontal resolution is rounded to multiple of four pixels
    uint32_t width = ((horizontalDisplayRangeX2 - horizontalDisplayRangeX1) / cycles_per_pixel + 2) & ~0x3;
    // Vertical resolution is not rounded
    uint32_t height = verticalDisplayRangeY2 - verticalDisplayRangeY1;
    if (get_vertical_resolution() == 480) {
        height *= 2;
    }

    LOGL_GPU(LogLevel::DEBUG, "Updating display area to ({:d}, {:d}) of size {:d}x{:d}", startOfDisplayAreaX, startOfDisplayAreaY, width, height);
    renderer->set_display_area(startOfDisplayAreaX, startOfDisplayAreaY, width, height);
}

void GPU::update_display_area_color_depth() {
    bool enable_24_bit = Bit::getBit(gpuStatusRegister, GPUSTAT_DISPLAY_AREA_COLOR_DEPTH);

    LOGL_GPU(LogLevel::DEBUG, "Updating display area color depth: 24 bit color = {:s}", enable_24_bit);
    renderer->set_display_area_color_depth(enable_24_bit);
}

const GPU::Command GPU::gp0Commands[] = {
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
    // 0x14
    &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP,
    // 0x18
    &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP,
    // 0x1C
    &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0NOP, &GPU::GP0IRQ1,
    // 0x20
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    // 0x24
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    // 0x28
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    // 0x2C
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    // 0x30
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    // 0x34
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    // 0x38
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    // 0x3C
    &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon, &GPU::GP0Polygon,
    // 0x40
    &GPU::GP0MonochromeLineOpaque,
    &GPU::GP0MonochromeLineOpaque,
    &GPU::GP0MonochromeLineSemiTransparent,
    &GPU::GP0MonochromeLineSemiTransparent,
    // 0x44
    &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown,
    // 0x48
    &GPU::GP0MonochromePolyLineOpaque,
    &GPU::GP0Unknown,
    &GPU::GP0MonochromePolyLineSemiTransparent,
    &GPU::GP0Unknown,
    // 0x4C
    &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown,
    // 0x50
    &GPU::GP0ShadedLineOpaque,
    &GPU::GP0ShadedLineOpaque,
    &GPU::GP0ShadedLineSemiTransparent,
    &GPU::GP0ShadedLineSemiTransparent,
    // 0x54
    &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown,
    // 0x58
    &GPU::GP0ShadedPolyLineOpaque,
    &GPU::GP0Unknown,
    &GPU::GP0ShadedPolyLineSemiTransparent,
    &GPU::GP0Unknown,
    // 0x5C
    &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown, &GPU::GP0Unknown,
    // 0x60
    &GPU::GP0MonochromeRectangleVariableSizeOpaque,
    &GPU::GP0MonochromeRectangleVariableSizeOpaque,
    &GPU::GP0MonochromeRectangleVariableSizeSemiTransparent,
    &GPU::GP0MonochromeRectangleVariableSizeSemiTransparent,
    // 0x64
    &GPU::GP0TexturedRectangleVariableSizeOpaqueTextureBlending,
    &GPU::GP0TexturedRectangleVariableSizeOpaqueRawTexture,
    &GPU::GP0TexturedRectangleVariableSizeSemiTransparentTextureBlending,
    &GPU::GP0TexturedRectangleVariableSizeSemiTransparentRawTexture,
    // 0x68
    &GPU::GP0MonochromeRectangleDotOpaque,
    &GPU::GP0Unknown,
    &GPU::GP0MonochromeRectangleDotSemiTransparent,
    &GPU::GP0Unknown,
    // 0x6C
    &GPU::GP0TexturedRectangle1x1OpaqueTextureBlending,
    &GPU::GP0TexturedRectangle1x1OpaqueRawTexture,
    &GPU::GP0TexturedRectangle1x1SemiTransparentTextureBlending,
    &GPU::GP0TexturedRectangle1x1SemiTransparentRawTexture,
    // 0x70
    &GPU::GP0MonochromeRectangle8x8Opaque,
    &GPU::GP0Unknown,
    &GPU::GP0MonochromeRectangle8x8SemiTransparent,
    &GPU::GP0Unknown,
    // 0x74
    &GPU::GP0TexturedRectangle8x8OpaqueTextureBlending,
    &GPU::GP0TexturedRectangle8x8OpaqueRawTexture,
    &GPU::GP0TexturedRectangle8x8SemiTransparentTextureBlending,
    &GPU::GP0TexturedRectangle8x8SemiTransparentRawTexture,
    // 0x78
    &GPU::GP0MonochromeRectangle16x16Opaque,
    &GPU::GP0Unknown,
    &GPU::GP0MonochromeRectangle16x16SemiTransparent,
    &GPU::GP0Unknown,
    // 0x7C
    &GPU::GP0TexturedRectangle16x16OpaqueTextureBlending,
    &GPU::GP0TexturedRectangle16x16OpaqueRawTexture,
    &GPU::GP0TexturedRectangle16x16SemiTransparentTextureBlending,
    &GPU::GP0TexturedRectangle16x16SemiTransparentRawTexture,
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

const uint8_t GPU::gp0ParameterNumbers[] = {
    // 0x00
    0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    // 0x10
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    // 0x20
    3, 3, 3, 3, 6, 6, 6, 6, 4, 4, 4, 4, 8, 8, 8, 8,
    // 0x30
    5, 5, 5, 5, 8, 8, 8, 8, 7, 7, 7, 7, 11, 11, 11, 11,
    // 0x40
    2, 2, 2, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    // 0x50
    3, 3, 3, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    // 0x60
    2, 2, 2, 2, 3, 3, 3, 3, 1, 0, 1, 0, 2, 2, 2, 2,
    // 0x70
    1, 0, 1, 0, 2, 2, 2, 2, 1, 0, 1, 0, 2, 2, 2, 2,
    // 0x80
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    // 0x90
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    // 0xA0
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    // 0xB0
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    // 0xC0
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    // 0xD0
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    // 0xE0
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    // 0xF0
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

void GPU::GP0Unknown() {
    uint8_t command = gp0 >> 24;
    throw exceptions::UnknownGPUCommandError(std::format("GP0: 0x{:08X}, command 0x{:02X}", gp0, command));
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
    Color c(gp0);

    uint32_t topLeft = gp0Parameters[0];
    uint32_t topLeftX = topLeft & 0xFFFF;
    uint32_t topLeftY = (topLeft >> 16) & 0xFFFF;

    uint32_t widthAndHeight = gp0Parameters[1];
    uint32_t width = widthAndHeight & 0xFFFF;
    uint32_t height = (widthAndHeight >> 16) & 0xFFFF;

    LOGL_GPU(LogLevel::TRACE, "GP0 - FillRectangleInVRAM({}, {}, {}, {}, {})", c, topLeftX, topLeftY, width, height);

    renderer->fillRectangleInVRAM(c, topLeftX, topLeftY, width, height);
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

    bool shading = gp0Command & 0x10;
    bool four_points = gp0Command & 0x08;
    bool texture = gp0Command & 0x04;
    bool semi_transparent = gp0Command & 0x02;
    bool raw_texture = gp0Command & 0x01;

    std::vector<Color> colors;
    std::vector<Vertex> vertices;
    std::vector<TextureCoordinate> texture_coordinates;
    uint16_t palette = 0;
    uint16_t texpage = 0;

    colors.emplace_back(gp0);
    for (uint32_t t = 0; t < gp0Parameters.size(); ++t) {
        vertices.emplace_back(gp0Parameters[t]);

        if (texture) {
            texture_coordinates.emplace_back(gp0Parameters[++t] & 0xFFFF);
            if (texture_coordinates.size() == 1) {
                palette = gp0Parameters[t] >> 16;
            } else if (texture_coordinates.size() == 2) {
                texpage = gp0Parameters[t] >> 16;
            }
        }

        if (shading) {
            colors.emplace_back(gp0Parameters[++t]);
        }
    }

    LOGL_GPU(LogLevel::TRACE, "GP0 - Polygon({}, {}, {}, {}, {})",
                              shading ? "shaded" : "unshaded",
                              four_points ? 4 : 3,
                              texture ? "textured" : "untextured",
                              semi_transparent ? "semi-transparent" : "opaque",
                              raw_texture ? "raw texture" : "texture blending");

    // TODO Texture-blending
    // TODO Semi-transparency
    // TODO Shading + textured

    if (texture) {
        TexturedTriangle t(colors[0], vertices[0], texture_coordinates[0],
                                      vertices[1], texture_coordinates[1],
                                      vertices[2], texture_coordinates[2],
                                      texpage, palette);
        renderer->drawTexturedTriangle(t);

        if (four_points) {
            TexturedTriangle t2(colors[0], vertices[1], texture_coordinates[1],
                                           vertices[2], texture_coordinates[2],
                                           vertices[3], texture_coordinates[3],
                                           texpage, palette);
            renderer->drawTexturedTriangle(t2);
        }

    } else if (shading) {
        Triangle t(vertices[0], colors[0],
                   vertices[1], colors[1],
                   vertices[2], colors[2]);
        renderer->drawTriangle(t);

        if (four_points) {
            Triangle t2(vertices[1], colors[1],
                        vertices[2], colors[2],
                        vertices[3], colors[3]);
            renderer->drawTriangle(t2);
        }
    } else {
        Triangle t(vertices[0], colors[0],
                   vertices[1], colors[0],
                   vertices[2], colors[0]);
        renderer->drawTriangle(t);

        if (four_points) {
            Triangle t2(vertices[1], colors[0],
                        vertices[2], colors[0],
                        vertices[3], colors[0]);
            renderer->drawTriangle(t2);
        }
    }
}

void GPU::GP0MonochromeThreePointPolygonOpaque() {
    // 0x20
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[1]);
    Vertex v3(gp0Parameters[2]);

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromeThreePointPolygonOpaque({}, {}, {}, {})", c, v1, v2, v3);

    Triangle t(v1, c, v2, c, v3, c);

    renderer->drawTriangle(t);
}

void GPU::GP0MonochromeThreePointPolygonSemiTransparent() {
    // 0x22
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[1]);
    Vertex v3(gp0Parameters[2]);

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromeThreePointPolygonSemiTransparent({}, {}, {}, {})", c, v1, v2, v3);

    Triangle t(v1, c, v2, c, v3, c);

    renderer->drawTriangle(t);
}

void GPU::GP0TexturedThreePointPolygonOpaqueTextureBlending() {
    // 0x24
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);
    Vertex v3(gp0Parameters[4]);

    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t texpage = gp0Parameters[3] >> 16;

    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    TextureCoordinate tc2(gp0Parameters[3] & 0xFFFF);
    TextureCoordinate tc3(gp0Parameters[5] & 0xFFFF);

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedThreePointPolygonOpaqueTextureBlending(0x{:04X}, 0x{:04X}, {}, {}, {}, {}, {}, {}, {})", palette, texpage, c, v1, tc1, v2, tc2, v3, tc3);

    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);

    renderer->drawTexturedTriangle(t);
}

void GPU::GP0TexturedThreePointPolygonOpaqueRawTexture() {
    // 0x25
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);
    Vertex v3(gp0Parameters[4]);

    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t texpage = gp0Parameters[3] >> 16;

    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    TextureCoordinate tc2(gp0Parameters[3] & 0xFFFF);
    TextureCoordinate tc3(gp0Parameters[5] & 0xFFFF);

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedThreePointPolygonOpaqueRawTexture(0x{:04X}, 0x{:04X}, {}, {}, {}, {}, {}, {}, {})", palette, texpage, c, v1, tc1, v2, tc2, v3, tc3);

    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);

    renderer->drawTexturedTriangle(t);
}

void GPU::GP0TexturedThreePointPolygonSemiTransparentTextureBlending() {
    // 0x26
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);
    Vertex v3(gp0Parameters[4]);

    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t texpage = gp0Parameters[3] >> 16;

    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    TextureCoordinate tc2(gp0Parameters[3] & 0xFFFF);
    TextureCoordinate tc3(gp0Parameters[5] & 0xFFFF);

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedThreePointPolygonSemiTransparentTextureBlending(0x{:04X}, 0x{:04X}, {}, {}, {}, {}, {}, {}, {})", palette, texpage, c, v1, tc1, v2, tc2, v3, tc3);

    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);

    renderer->drawTexturedTriangle(t);
}

void GPU::GP0TexturedThreePointPolygonSemiTransparentRawTexture() {
    // 0x27
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);
    Vertex v3(gp0Parameters[4]);

    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t texpage = gp0Parameters[3] >> 16;

    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    TextureCoordinate tc2(gp0Parameters[3] & 0xFFFF);
    TextureCoordinate tc3(gp0Parameters[5] & 0xFFFF);

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedThreePointPolygonSemiTransparentRawTexture(0x{:04X}, 0x{:04X}, {}, {}, {}, {}, {}, {}, {})", palette, texpage, c, v1, tc1, v2, tc2, v3, tc3);

    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);

    renderer->drawTexturedTriangle(t);
}

void GPU::GP0MonochromeFourPointPolygonOpaque() {
    // 0x28
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[1]);
    Vertex v3(gp0Parameters[2]);
    Vertex v4(gp0Parameters[3]);

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromeFourPointPolygonOpaque({}, {}, {}, {}, {})", c, v1, v2, v3, v4);

    Triangle t(v1, c, v2, c, v3, c);
    Triangle t2(v2, c, v3, c, v4, c);

    renderer->drawTriangle(t);
    renderer->drawTriangle(t2);
}

void GPU::GP0MonochromeFourPointPolygonSemiTransparent() {
    // 0x2A
    // TODO: semi transparent
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[1]);
    Vertex v3(gp0Parameters[2]);
    Vertex v4(gp0Parameters[3]);

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromeFourPointPolygonSemiTransparent({}, {}, {}, {}, {})", c, v1, v2, v3, v4);

    Triangle t(v1, c, v2, c, v3, c);
    Triangle t2(v2, c, v3, c, v4, c);

    renderer->drawTriangle(t);
    renderer->drawTriangle(t2);
}

void GPU::GP0TexturedFourPointPolygonOpaqueTextureBlending() {
    // 0x2C
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);
    Vertex v3(gp0Parameters[4]);
    Vertex v4(gp0Parameters[6]);

    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t texpage = gp0Parameters[3] >> 16;

    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    TextureCoordinate tc2(gp0Parameters[3] & 0xFFFF);
    TextureCoordinate tc3(gp0Parameters[5] & 0xFFFF);
    TextureCoordinate tc4(gp0Parameters[7] & 0xFFFF);

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedFourPointPolygonOpaqueTextureBlending(0x{:04X}, 0x{:04X}, {}, {}, {}, {}, {}, {}, {}, {}, {})", palette, texpage, c, v1, tc1, v2, tc2, v3, tc3, v4, tc4);

    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedFourPointPolygonOpaqueRawTexture() {
    // 0x2D
    // TODO: What is the difference to TextureBlending? You ignore the color
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);
    Vertex v3(gp0Parameters[4]);
    Vertex v4(gp0Parameters[6]);

    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t texpage = gp0Parameters[3] >> 16;

    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    TextureCoordinate tc2(gp0Parameters[3] & 0xFFFF);
    TextureCoordinate tc3(gp0Parameters[5] & 0xFFFF);
    TextureCoordinate tc4(gp0Parameters[7] & 0xFFFF);

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedFourPointPolygonOpaqueRawTexture(0x{:04X}, 0x{:04X}, {}, {}, {}, {}, {}, {}, {}, {}, {})", palette, texpage, c, v1, tc1, v2, tc2, v3, tc3, v4, tc4);

    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedFourPointPolygonSemiTransparentTextureBlending() {
    // 0x2E
    // TODO: TextureBlending
    // TODO: SemiTransparent
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);
    Vertex v3(gp0Parameters[4]);
    Vertex v4(gp0Parameters[6]);

    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t texpage = gp0Parameters[3] >> 16;

    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    TextureCoordinate tc2(gp0Parameters[3] & 0xFFFF);
    TextureCoordinate tc3(gp0Parameters[5] & 0xFFFF);
    TextureCoordinate tc4(gp0Parameters[7] & 0xFFFF);

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedFourPointPolygonSemiTransparentTextureBlending(0x{:04X}, 0x{:04X}, {}, {}, {}, {}, {}, {}, {}, {}, {})", palette, texpage, c, v1, tc1, v2, tc2, v3, tc3, v4, tc4);

    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedFourPointPolygonSemiTransparentRawTexture() {
    // 0x2F
    // TODO: What is the difference to TextureBlending? You ignore the color
    // TODO: SemiTransparent
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);
    Vertex v3(gp0Parameters[4]);
    Vertex v4(gp0Parameters[6]);

    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t texpage = gp0Parameters[3] >> 16;

    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    TextureCoordinate tc2(gp0Parameters[3] & 0xFFFF);
    TextureCoordinate tc3(gp0Parameters[5] & 0xFFFF);
    TextureCoordinate tc4(gp0Parameters[7] & 0xFFFF);

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedFourPointPolygonSemiTransparentRawTexture(0x{:04X}, 0x{:04X}, {}, {}, {}, {}, {}, {}, {}, {}, {})", palette, texpage, c, v1, tc1, v2, tc2, v3, tc3, v4, tc4);

    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0ShadedThreePointPolygonOpaque() {
    // 0x30
    Color c1(gp0);
    Color c2(gp0Parameters[1]);
    Color c3(gp0Parameters[3]);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);
    Vertex v3(gp0Parameters[4]);

    LOGL_GPU(LogLevel::TRACE, "GP0 - ShadedThreePointPolygonOpaque({}, {}, {}, {}, {}, {})", c1, v1, c2, v2, c3, v3);

    Triangle t(v1, c1, v2, c2, v3, c3);
    renderer->drawTriangle(t);
}

void GPU::GP0ShadedThreePointPolygonSemiTransparent() {
    // 0x32
    Color c1(gp0);
    Color c2(gp0Parameters[1]);
    Color c3(gp0Parameters[3]);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);
    Vertex v3(gp0Parameters[4]);

    LOGL_GPU(LogLevel::TRACE, "GP0 - ShadedThreePointPolygonSemiTransparent({}, {}, {}, {}, {}, {})", c1, v1, c2, v2, c3, v3);

    Triangle t(v1, c1, v2, c2, v3, c3);
    renderer->drawTriangle(t);
}

void GPU::GP0ShadedTexturedThreePointPolygonOpaqueTextureBlending() {
    // 0x34
    Color c1(gp0);
    Color c2(gp0Parameters[2]);
    Color c3(gp0Parameters[5]);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[3]);
    Vertex v3(gp0Parameters[6]);

    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t texpage = gp0Parameters[4] >> 16;

    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    TextureCoordinate tc2(gp0Parameters[4] & 0xFFFF);
    TextureCoordinate tc3(gp0Parameters[7] & 0xFFFF);

    LOGL_GPU(LogLevel::TRACE, "GP0 - ShadedTexturedThreePointPolygonOpaqueTextureBlending(0x{:04X}, 0x{:04X}, {}, {}, {}, {}, {}, {}, {}, {}, {})", palette, texpage, c1, v1, tc1, c2, v2, tc2, c3, v3, tc3);

    // TODO Use colors

    TexturedTriangle t(c1, v1, tc1, v2, tc2, v3, tc3, texpage, palette);

    renderer->drawTexturedTriangle(t);
}

void GPU::GP0ShadedTexturedThreePointPolygonSemiTransparentTextureBlending() {
    // 0x36
    Color c1(gp0);
    Color c2(gp0Parameters[2]);
    Color c3(gp0Parameters[5]);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[3]);
    Vertex v3(gp0Parameters[6]);

    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t texpage = gp0Parameters[4] >> 16;

    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    TextureCoordinate tc2(gp0Parameters[4] & 0xFFFF);
    TextureCoordinate tc3(gp0Parameters[7] & 0xFFFF);

    LOGL_GPU(LogLevel::TRACE, "GP0 - ShadedTexturedThreePointPolygonSemiTransparentTextureBlending(0x{:04X}, 0x{:04X}, {}, {}, {}, {}, {}, {}, {}, {}, {})", palette, texpage, c1, v1, tc1, c2, v2, tc2, c3, v3, tc3);

    // TODO Use colors

    TexturedTriangle t(c1, v1, tc1, v2, tc2, v3, tc3, texpage, palette);

    renderer->drawTexturedTriangle(t);
}

void GPU::GP0ShadedFourPointPolygonOpaque() {
    // 0x38
    Color c1(gp0);
    Color c2(gp0Parameters[1]);
    Color c3(gp0Parameters[3]);
    Color c4(gp0Parameters[5]);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);
    Vertex v3(gp0Parameters[4]);
    Vertex v4(gp0Parameters[6]);

    LOGL_GPU(LogLevel::TRACE, "GP0 - ShadedFourPointPolygonOpaque({}, {}, {}, {}, {}, {}, {}, {})", c1, v1, c2, v2, c3, v3, c4, v4);

    Triangle t(v1, c1, v2, c2, v3, c3);
    Triangle t2(v2, c2, v3, c3, v4, c4);

    renderer->drawTriangle(t);
    renderer->drawTriangle(t2);
}

void GPU::GP0ShadedFourPointPolygonSemiTransparent() {
    // 0x3A
    Color c1(gp0);
    Color c2(gp0Parameters[1]);
    Color c3(gp0Parameters[3]);
    Color c4(gp0Parameters[5]);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);
    Vertex v3(gp0Parameters[4]);
    Vertex v4(gp0Parameters[6]);

    LOGL_GPU(LogLevel::TRACE, "GP0 - ShadedFourPointPolygonSemiTransparent({}, {}, {}, {}, {}, {}, {}, {})", c1, v1, c2, v2, c3, v3, c4, v4);

    Triangle t(v1, c1, v2, c2, v3, c3);
    Triangle t2(v2, c2, v3, c3, v4, c4);

    renderer->drawTriangle(t);
    renderer->drawTriangle(t2);
}

void GPU::GP0ShadedTexturedFourPointPolygonOpaqueTextureBlending() {
    // 0x3C
    Color c1(gp0);
    Color c2(gp0Parameters[2]);
    Color c3(gp0Parameters[5]);
    Color c4(gp0Parameters[8]);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[3]);
    Vertex v3(gp0Parameters[6]);
    Vertex v4(gp0Parameters[9]);

    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t texpage = gp0Parameters[4] >> 16;

    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    TextureCoordinate tc2(gp0Parameters[4] & 0xFFFF);
    TextureCoordinate tc3(gp0Parameters[7] & 0xFFFF);
    TextureCoordinate tc4(gp0Parameters[10] & 0xFFFF);

    LOGL_GPU(LogLevel::TRACE, "GP0 - ShadedTexturedFourPointPolygonOpaqueTextureBlending(0x{:04X}, 0x{:04X}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {})", palette, texpage, c1, v1, tc1, c2, v2, tc2, c3, v3, tc3, c4, v4, tc4);

    // TODO Use colors

    TexturedTriangle t(c1, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c1, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0ShadedTexturedFourPointPolygonSemiTransparentTextureBlending() {
    // 0x3E
    Color c1(gp0);
    Color c2(gp0Parameters[2]);
    Color c3(gp0Parameters[5]);
    Color c4(gp0Parameters[8]);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[3]);
    Vertex v3(gp0Parameters[6]);
    Vertex v4(gp0Parameters[9]);

    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t texpage = gp0Parameters[4] >> 16;

    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    TextureCoordinate tc2(gp0Parameters[4] & 0xFFFF);
    TextureCoordinate tc3(gp0Parameters[7] & 0xFFFF);
    TextureCoordinate tc4(gp0Parameters[10] & 0xFFFF);

    LOGL_GPU(LogLevel::TRACE, "GP0 - ShadedTexturedFourPointPolygonSemiTransparentTextureBlending(0x{:04X}, 0x{:04X}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {})", palette, texpage, c1, v1, tc1, c2, v2, tc2, c3, v3, tc3, c4, v4, tc4);

    // TODO Use colors

    TexturedTriangle t(c1, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c1, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0MonochromeLineOpaque() {
    // 0x40
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[1]);

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromeLineOpaque({}, {}, {})", c, v1, v2);

    Triangle t(v1, c, v2, c, v2, c);

    renderer->drawTriangle(t);
}

void GPU::GP0MonochromeLineSemiTransparent() {
    // 0x41
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[1]);

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromeLineSemiTransparent({}, {}, {})", c, v1, v2);

    Triangle t(v1, c, v2, c, v2, c);

    renderer->drawTriangle(t);
}

void GPU::GP0MonochromePolyLineOpaque() {
    // 0x48
    Color c(gp0);

    std::vector<Vertex> vs;
    for (uint32_t param : gp0Parameters) {
        if (param == 0x5555'5555) {
            break;
        }
        vs.emplace_back(param);
    }

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromePolyLineOpaque({}, {:d} vertices)", c, vs.size());

    for (uint32_t i = 0; i + 1 < vs.size(); ++i) {
        Triangle t(vs[i], c, vs[i+1], c, vs[i+1], c);
        renderer->drawTriangle(t);
    }
}

void GPU::GP0MonochromePolyLineSemiTransparent() {
    // 0x4A
    Color c(gp0);

    std::vector<Vertex> vs;
    for (uint32_t param : gp0Parameters) {
        if (param == 0x5555'5555) {
            break;
        }
        vs.emplace_back(param);
    }

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromePolyLineSemiTransparent({}, {:d} vertices)", c, vs.size());

    for (uint32_t i = 0; i + 1 < vs.size(); ++i) {
        Triangle t(vs[i], c, vs[i+1], c, vs[i+1], c);
        renderer->drawTriangle(t);
    }
}

void GPU::GP0ShadedLineOpaque() {
    // 0x50
    Color c1(gp0);
    Color c2(gp0Parameters[1]);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);

    LOGL_GPU(LogLevel::TRACE, "GP0 - ShadedLineOpaque({}, {}, {}, {})", c1, v1, c2, v2);

    Triangle t(v1, c1, v2, c2, v2, c2);

    renderer->drawTriangle(t);
}

void GPU::GP0ShadedLineSemiTransparent() {
    // 0x51
    Color c1(gp0);
    Color c2(gp0Parameters[1]);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(gp0Parameters[2]);

    LOGL_GPU(LogLevel::TRACE, "GP0 - ShadedLineSemiTransparent({}, {}, {}, {})", c1, v1, c2, v2);

    Triangle t(v1, c1, v2, c2, v2, c2);

    renderer->drawTriangle(t);
}

void GPU::GP0ShadedPolyLineOpaque() {
    // 0x58
    std::vector<Color> cs;
    cs.emplace_back(gp0);
    for (uint32_t i = 1; i < gp0Parameters.size(); i += 2) {
        if (gp0Parameters[i] == 0x5555'5555) {
            break;
        }
        cs.emplace_back(gp0Parameters[i]);
    }

    std::vector<Vertex> vs;
    for (uint32_t i = 0; i < gp0Parameters.size(); i += 2) {
        if (gp0Parameters[i] == 0x5555'5555) {
            break;
        }
        vs.emplace_back(gp0Parameters[i]);
    }

    LOGL_GPU(LogLevel::TRACE, "GP0 - ShadedPolyLineOpaque({:d} colors, {:d} vertices)", cs.size(), vs.size());

    assert(cs.size() == vs.size());

    for (uint32_t i = 0; i + 1 < cs.size(); ++i) {
        Triangle t(vs[i], cs[i], vs[i+1], cs[i+1], vs[i+1], cs[i+1]);
        renderer->drawTriangle(t);
    }
}

void GPU::GP0ShadedPolyLineSemiTransparent() {
    // 0x58
    std::vector<Color> cs;
    cs.emplace_back(gp0);
    for (uint32_t i = 1; i < gp0Parameters.size(); i += 2) {
        if (gp0Parameters[i] == 0x5555'5555) {
            break;
        }
        cs.emplace_back(gp0Parameters[i]);
    }

    std::vector<Vertex> vs;
    for (uint32_t i = 0; i < gp0Parameters.size(); i += 2) {
        if (gp0Parameters[i] == 0x5555'5555) {
            break;
        }
        vs.emplace_back(gp0Parameters[i]);
    }

    LOGL_GPU(LogLevel::TRACE, "GP0 - ShadedPolySemiTransparent({:d} colors, {:d} vertices)", cs.size(), vs.size());

    assert(cs.size() == vs.size());

    for (uint32_t i = 0; i + 1 < cs.size(); ++i) {
        Triangle t(vs[i], cs[i], vs[i+1], cs[i+1], vs[i+1], cs[i+1]);
        renderer->drawTriangle(t);
    }
}

void GPU::GP0MonochromeRectangleVariableSizeOpaque() {
    // 0x60
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    uint16_t width = gp0Parameters[1] >> 16;
    uint16_t height = gp0Parameters[1] & 0xFFFF;

    LOGL_GPU(LogLevel::TRACE, "GP0 - GP0MonochromeRectangleVariableSizeOpaque({}, {}, 0x{:04X}, 0x{:04X})", c, v1, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    Triangle t(v1, c, v2, c, v3, c);
    Triangle t2(v2, c, v3, c, v4, c);

    renderer->drawTriangle(t);
    renderer->drawTriangle(t2);
}

void GPU::GP0MonochromeRectangleVariableSizeSemiTransparent() {
    // 0x62
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    uint16_t width = gp0Parameters[1] >> 16;
    uint16_t height = gp0Parameters[1] & 0xFFFF;

    LOGL_GPU(LogLevel::TRACE, "GP0 - GP0MonochromeRectangleVariableSizeSemiTransparent({}, {}, 0x{:04X}, 0x{:04X})", c, v1, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    Triangle t(v1, c, v2, c, v3, c);
    Triangle t2(v2, c, v3, c, v4, c);

    renderer->drawTriangle(t);
    renderer->drawTriangle(t2);
}

void GPU::GP0TexturedRectangleVariableSizeOpaqueTextureBlending() {
    // 0x64
    // TODO texture blending
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = gp0Parameters[2] & 0xFFFF;
    uint16_t height = gp0Parameters[2] >> 16;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangleVariableSizeOpaqueTextureBlending({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedRectangleVariableSizeOpaqueRawTexture() {
    // 0x65
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = gp0Parameters[2] & 0xFFFF;
    uint16_t height = gp0Parameters[2] >> 16;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangleVariableSizeOpaqueRawTexture({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedRectangleVariableSizeSemiTransparentTextureBlending() {
    // 0x66
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = gp0Parameters[2] & 0xFFFF;
    uint16_t height = gp0Parameters[2] >> 16;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangleVariableSizeSemiTransparentTextureBlending({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO SemiTransparentTextureBlending
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedRectangleVariableSizeSemiTransparentRawTexture() {
    // 0x67
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = gp0Parameters[2] & 0xFFFF;
    uint16_t height = gp0Parameters[2] >> 16;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangleVariableSizeSemiTransparentRawTexture({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO SemiTransparent
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0MonochromeRectangleDotOpaque() {
    // 0x68
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(v1.x + 1, v1.y);
    Vertex v3(v1.x, v1.y + 1);
    Vertex v4(v1.x + 1, v1.y + 1);

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromeRectangleDotOpaque({}, {})", c, v1);

    Triangle t(v1, c, v2, c, v3, c);
    Triangle t2(v2, c, v3, c, v4, c);

    renderer->drawTriangle(t);
    renderer->drawTriangle(t2);
}

void GPU::GP0MonochromeRectangleDotSemiTransparent() {
    // 0x6A
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(v1.x + 1, v1.y);
    Vertex v3(v1.x, v1.y + 1);
    Vertex v4(v1.x + 1, v1.y + 1);

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromeRectangleDotSemiTransparent({}, {})", c, v1);

    Triangle t(v1, c, v2, c, v3, c);
    Triangle t2(v2, c, v3, c, v4, c);

    renderer->drawTriangle(t);
    renderer->drawTriangle(t2);
}

void GPU::GP0TexturedRectangle1x1OpaqueTextureBlending() {
    // 0x6C
    // TODO texture blending
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = 1;
    uint16_t height = 1;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangle1x1OpaqueTextureBlending({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedRectangle1x1OpaqueRawTexture() {
    // 0x6D
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = 1;
    uint16_t height = 1;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangle1x1OpaqueRawTexture({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedRectangle1x1SemiTransparentTextureBlending() {
    // 0x6E
    // TODO texture blending
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = 1;
    uint16_t height = 1;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangle1x1SemiTransparentTextureBlending({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedRectangle1x1SemiTransparentRawTexture() {
    // 0x6F
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = 1;
    uint16_t height = 1;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangle1x1SemiTransparentRawTexture({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}
void GPU::GP0MonochromeRectangle8x8Opaque() {
    // 0x70
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(v1.x + 8, v1.y);
    Vertex v3(v1.x, v1.y + 8);
    Vertex v4(v1.x + 8, v1.y + 8);

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromeRectangle8x8Opaque({}, {})", c, v1);

    Triangle t(v1, c, v2, c, v3, c);
    Triangle t2(v2, c, v3, c, v4, c);

    renderer->drawTriangle(t);
    renderer->drawTriangle(t2);
}

void GPU::GP0MonochromeRectangle8x8SemiTransparent() {
    // 0x72
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(v1.x + 8, v1.y);
    Vertex v3(v1.x, v1.y + 8);
    Vertex v4(v1.x + 8, v1.y + 8);

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromeRectangle8x8SemiTransparent({}, {})", c, v1);

    Triangle t(v1, c, v2, c, v3, c);
    Triangle t2(v2, c, v3, c, v4, c);

    renderer->drawTriangle(t);
    renderer->drawTriangle(t2);
}

void GPU::GP0TexturedRectangle8x8OpaqueTextureBlending() {
    // 0x74
    // TODO texture blending
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = 8;
    uint16_t height = 8;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangle8x8OpaqueTextureBlending({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedRectangle8x8OpaqueRawTexture() {
    // 0x75
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = 8;
    uint16_t height = 8;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangle8x8OpaqueRawTexture({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedRectangle8x8SemiTransparentTextureBlending() {
    // 0x76
    // TODO texture blending
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = 8;
    uint16_t height = 8;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangle8x8SemiTransparentTextureBlending({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedRectangle8x8SemiTransparentRawTexture() {
    // 0x77
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = 8;
    uint16_t height = 8;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangle8x8SemiTransparentRawTexture({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0MonochromeRectangle16x16Opaque() {
    // 0x78
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(v1.x + 16, v1.y);
    Vertex v3(v1.x, v1.y + 16);
    Vertex v4(v1.x + 16, v1.y + 16);

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromeRectangle16x16Opaque({}, {})", c, v1);

    Triangle t(v1, c, v2, c, v3, c);
    Triangle t2(v2, c, v3, c, v4, c);

    renderer->drawTriangle(t);
    renderer->drawTriangle(t2);
}

void GPU::GP0MonochromeRectangle16x16SemiTransparent() {
    // 0x7A
    Color c(gp0);

    Vertex v1(gp0Parameters[0]);
    Vertex v2(v1.x + 16, v1.y);
    Vertex v3(v1.x, v1.y + 16);
    Vertex v4(v1.x + 16, v1.y + 16);

    LOGL_GPU(LogLevel::TRACE, "GP0 - MonochromeRectangle16x16SemiTransparent({}, {})", c, v1);

    Triangle t(v1, c, v2, c, v3, c);
    Triangle t2(v2, c, v3, c, v4, c);

    renderer->drawTriangle(t);
    renderer->drawTriangle(t2);
}

void GPU::GP0TexturedRectangle16x16OpaqueTextureBlending() {
    // 0x7C
    // TODO texture blending
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = 16;
    uint16_t height = 16;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangle16x16OpaqueTextureBlending({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedRectangle16x16OpaqueRawTexture() {
    // 0x7D
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = 16;
    uint16_t height = 16;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangle16x16OpaqueRawTexture({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedRectangle16x16SemiTransparentTextureBlending() {
    // 0x7E
    // TODO texture blending
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = 16;
    uint16_t height = 16;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangle16x16SemiTransparentTextureBlending({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0TexturedRectangle16x16SemiTransparentRawTexture() {
    // 0x7F
    Color c(gp0);

    Vertex v1(gp0Parameters[0]); // upper left edge
    TextureCoordinate tc1(gp0Parameters[1] & 0xFFFF);
    uint16_t palette = gp0Parameters[1] >> 16;
    uint16_t width = 16;
    uint16_t height = 16;

    LOGL_GPU(LogLevel::TRACE, "GP0 - TexturedRectangle16x16SemiTransparentRawTexture({}, {}, {}, 0x{:04X}, 0x{:04X}, 0x{:04X})", c, v1, tc1, palette, width, height);

    Vertex v2(v1.x + width, v1.y);
    Vertex v3(v1.x, v1.y + height);
    Vertex v4(v1.x + width, v1.y + height);

    // TODO Handle texture coordinates larger than 255 (repeat instead of stretch)
    TextureCoordinate tc2(tc1.x + width, tc1.y);
    TextureCoordinate tc3(tc1.x, tc1.y + height);
    TextureCoordinate tc4(tc1.x + width, tc1.y + height);

    uint16_t texpage = gpuStatusRegister & 0x09FF; // Bits 0 to 8 and 11
    TexturedTriangle t(c, v1, tc1, v2, tc2, v3, tc3, texpage, palette);
    TexturedTriangle t2(c, v2, tc2, v3, tc3, v4, tc4, texpage, palette);

    renderer->drawTexturedTriangle(t);
    renderer->drawTexturedTriangle(t2);
}

void GPU::GP0CopyRectangle() {
    // 0x80
    uint32_t sourceCoord = gp0Parameters[0];
    uint32_t destinationCoord = gp0Parameters[1];
    uint32_t widthAndHeight = gp0Parameters[2];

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
            renderer->writeToVRAM(destinationX + x, destinationY + y, renderer->readFromVRAM(sourceX + x, sourceY + y));
        }
    }
}


void GPU::GP0CopyRectangleToVRAM() {
    // 0xA0
    uint32_t destinationCoord = gp0Parameters[0];
    uint32_t widthAndHeight = gp0Parameters[1];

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
    uint32_t sourceCoord = gp0Parameters[0];
    uint32_t widthAndHeight = gp0Parameters[1];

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
    // 0xE1h - Draw Mode setting (aka "Texpage")
    // 0-3   Texture page X Base   (N*64) (ie. in 64-halfword steps)    ;GPUSTAT.0-3
    // 4     Texture page Y Base   (N*256) (ie. 0 or 256)               ;GPUSTAT.4
    // 5-6   Semi Transparency     (0=B/2+F/2, 1=B+F, 2=B-F, 3=B+F/4)   ;GPUSTAT.5-6
    // 7-8   Texture page colors   (0=4bit, 1=8bit, 2=15bit, 3=Reserved);GPUSTAT.7-8
    // 9     Dither 24bit to 15bit (0=Off/strip LSBs, 1=Dither Enabled) ;GPUSTAT.9
    // 10    Drawing to display area (0=Prohibited, 1=Allowed)          ;GPUSTAT.10
    // 11    Texture Disable (0=Normal, 1=Disable if GP1(09h).Bit0=1)   ;GPUSTAT.15
    //         (Above might be chipselect for (absent) second VRAM chip?)
    // 12    Textured Rectangle X-Flip   (BIOS does set this bit on power-up...?)
    // 13    Textured Rectangle Y-Flip   (BIOS does set it equal to GPUSTAT.13...?)
    // 14-23 Not used (should be 0)

    LOGL_GPU(LogLevel::INFO, "GP0 - DrawModeSetting");


    gpuStatusRegister = (gpuStatusRegister & 0xFFFFFC00) | (gp0 & 0x000003FF);
    gpuStatusRegister = (gpuStatusRegister & ~(1 << 15)) | ((gp0 & (1 << 11)) << 4);
    texturedRectangleXFlip = (gp0 & (1 << 12));
    texturedRectangleYFlip = (gp0 & (1 << 13));
}

void GPU::GP0TextureWindowSetting() {
    // 0xE2
    this->textureWindowMaskX = gp0 & 0x1F;
    this->textureWindowMaskY = (gp0 >> 5) & 0x1F;
    this->textureWindowOffsetX = (gp0 >> 10) & 0x1F;
    this->textureWindowOffsetY = (gp0 >> 15) & 0x1F;

    LOGL_GPU(LogLevel::INFO, "GP0 - TextureWindowSetting({:d}, {:d}, {:d}, {:d})", this->textureWindowMaskX, this->textureWindowMaskY, this->textureWindowOffsetX, this->textureWindowOffsetY);
}

void GPU::GP0SetDrawingAreaTopLeft() {
    // 0xE3
    uint32_t xCoord = gp0 & 0x3FF;
    uint32_t yCoord = (gp0 >> 10) & 0x1FF;

    LOGL_GPU(LogLevel::INFO, "GP0 - SetDrawingAreaTopLeft({:d}, {:d})", xCoord, yCoord);

    drawing_area_top_left_x = xCoord;
    drawing_area_top_left_y = yCoord;

    update_drawing_area();
}

void GPU::GP0SetDrawingAreaBottomRight() {
    // 0xE4
    uint32_t xCoord = gp0 & 0x3FF;
    uint32_t yCoord = (gp0 >> 10) & 0x1FF;

    LOGL_GPU(LogLevel::INFO, "GP0 - SetDrawingAreaBottomRight({:d}, {:d})", xCoord, yCoord);

    drawing_area_bot_right_x = xCoord;
    drawing_area_bot_right_y = yCoord;

    update_drawing_area();
}

void GPU::GP0SetDrawingOffset() {
    // 0xE5
    uint32_t xOffset = gp0 & 0x7FF;
    uint32_t yOffset = (gp0 >> 11) & 0x7FF;

    int32_t signedXOffset = ((xOffset >> 10) ? 0xFFFFF800 : 0x00000000) | xOffset;
    int32_t signedYOffset = ((yOffset >> 10) ? 0xFFFFF800 : 0x00000000) | yOffset;

    LOGL_GPU(LogLevel::INFO, "GP0 - SetDrawingOffset({:d}, {:d})", signedXOffset, signedYOffset);
    drawing_offset_x = signedXOffset;
    drawing_offset_y = signedYOffset;
    renderer->set_drawing_offset(drawing_offset_x, drawing_offset_y);
}

void GPU::GP0MaskBitSetting() {
    // 0xE6
    uint8_t setMaskWhileDrawing = gp0 & 1;
    uint8_t checkMaskBeforeDraw = (gp0 >> 1) & 1;

    LOGL_GPU(LogLevel::INFO, "GP0 - MaskBitSetting({:01b}, {:01b})", setMaskWhileDrawing, checkMaskBeforeDraw);

    setGPUStatusRegisterBit(GPUSTAT_SET_MASK, setMaskWhileDrawing);
    setGPUStatusRegisterBit(GPUSTAT_DRAW_PIXELS, checkMaskBeforeDraw);
}

void GPU::GP1ResetGPU() {
    // 0x00
    LOGL_GPU(LogLevel::INFO, "GP1 - ResetGPU");

    queue.clear();
    gpuStatusRegister = gpuStatusRegister & ~(1 << GPUSTAT_IRQ);
    setGPUStatusRegisterBit(GPUSTAT_DISPLAY_ENABLE, 1);
    gpuStatusRegister = gpuStatusRegister & ~(3 << GPUSTAT_DMA_DIRECTION0);
    startOfDisplayAreaX = 0;
    startOfDisplayAreaY = 0;
    horizontalDisplayRangeX1 = 0x200;
    horizontalDisplayRangeX2 = 0x200 + 256 * 10;
    verticalDisplayRangeY1 = 0x010;
    verticalDisplayRangeY2 = 0x010 + 0x010 + 240;
    setGPUStatusRegisterBit(17, 0);
    setGPUStatusRegisterBit(18, 0);
    setGPUStatusRegisterBit(19, 0);
    setGPUStatusRegisterBit(20, 0);
    setGPUStatusRegisterBit(21, 0);
    setGPUStatusRegisterBit(22, 0);
    setGPUStatusRegisterBit(16, 0);
    setGPUStatusRegisterBit(14, 0);

    // TODO GP0(E1...E6)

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

    startOfDisplayAreaX = parameter & 0x000003FF;
    startOfDisplayAreaY = (parameter >> 10) & 0x000001FF;

    LOGL_GPU(LogLevel::DEBUG, "GP1 - StartOfDisplayArena({:d}, {:d})", startOfDisplayAreaX, startOfDisplayAreaY);

    update_display_area();
}

void GPU::GP1HorizontalDisplayRange() {
    // 0x06
    uint32_t parameter = gp1 & 0x00FFFFFF;

    horizontalDisplayRangeX1 = parameter & 0x00000FFF;
    horizontalDisplayRangeX2 = (parameter >> 12) & 0x00000FFF;

    LOGL_GPU(LogLevel::DEBUG, "GP1 - HorizontalDisplayRange(0x{:03X}, 0x{:03X})", horizontalDisplayRangeX1, horizontalDisplayRangeX2);

    update_display_area();
}

void GPU::GP1VerticalDisplayRange() {
    // 0x07
    uint32_t parameter = gp1 & 0x00FFFFFF;

    verticalDisplayRangeY1 = parameter & 0x000003FF;
    verticalDisplayRangeY2 = (parameter >> 10) & 0x000003FF;

    LOGL_GPU(LogLevel::DEBUG, "GP1 - VerticalDisplayRange(0x{:03X}, 0x{:03X})", verticalDisplayRangeY1, verticalDisplayRangeY2);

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

