#ifndef PSX_GPU_H
#define PSX_GPU_H

#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include "vram.h"

namespace PSX {

// Even/odd lines in interlace mode (0 = even or vblank, 1 = odd)
#define GPUSTAT_INTERLACE_EVEN_ODD 31
// DMA Direction (0 = off, 1 = FIFO, 2 = CPU to GP0, 3 = GPUREAD to CPU)
#define GPUSTAT_DMA_DIRECTION1 30
#define GPUSTAT_DMA_DIRECTION0 29
// Ready to receive DMA block?
#define GPUSTAT_DMA_RECEIVE_READY 28
// Ready to send VRAM TO CPU?
#define GPUSTAT_VRAM_SEND_READY 27
// Ready to receive command word?
#define GPUSTAT_CMDWORD_RECEIVE_READY 26
// DMA / Data Request, meaning depends on DMA Direction
// direction 0 -> always zero
// direction 1 -> FIFO State (0 = Full, 1 = Not Full)
// direction 2 -> same as bit 28
// direction 3 -> same as bit 27
#define GPUSTAT_DATAREQUEST 25
// Interrupt request (IRQ1)
#define GPUSTAT_IRQ 24
// 0 = display enabled, 1 = display disabled
#define GPUSTAT_DISPLAY_ENABLE 23
// Vertical interlace (0 = off, 1 = on)
#define GPUSTAT_VERTICAL_INTERLACE 22
// Display area color depth (0 = 15 bit, 1 = 24 bit)
#define GPUSTAT_DISPLAY_AREA_COLOR_DEPTH 21
// Video mode (0 = NTSC/60Hz, 1 = PAL/50Hz)
#define GPUSTAT_VIDEO_MODE 20
// Vertical Resolution (0 = 240, 1 = 480 if vertical interlace enabled)
#define GPUSTAT_VERTICAL_RESOLUTION 19
// (0 = 256, 1 = 320, 2 = 512, 3 = 640)
#define GPUSTAT_HORIZONTAL_RESOLUTION11 18
#define GPUSTAT_HORIZONTAL_RESOLUTION10 17
// Horizontal resolution (0 = 256/320/512/640, 1 = 368)
#define GPUSTAT_HORIZONTAL_RESOLUTION2 16
// Texture disable (0 = normal, 1 = disable textures)
#define GPUSTAT_TEXTURE_DISABLE 15
// Reverse flag (0 = normal, 1 = distorted)
#define GPUSTAT_REVERSEFLAG 14
// Interlace field (always 1 when interlacing disabled)
#define GPUSTAT_INTERLACE_FIELD 13
// Draw pixels (0 = always, 1 = not to masked areas)
#define GPUSTAT_DRAW_PIXELS 12
// Set mask bit when drawing pixels (0 = no, 1 = yes/mask)
#define GPUSTAT_SET_MASK 11
// Drawing to display area allowed (0 = prohibited, 1 = allowed)
#define GPUSTAT_DRAWING_TO_DISPLAY_AREA_ALLOWED 10
// Dither 24bit to 15bit (0 = off/strip LSBs, 1 = dithering enabled)
#define GPUSTAT_DITHER 9
// Texture page colors (0 = 4bit, 1 = 8bit, 2 = 15bit, 3 = reserved)
#define GPUSTAT_TEXTURE_PAGE_COLORS1 8
#define GPUSTAT_TEXTURE_PAGE_COLORS0 7
// Semi transparency (0 = B/2 + F/2, 1 = B + F, 2 = B - F, 3 = B + F/4)
#define GPUSTAT_SEMI_TRANSPARENCY1 6
#define GPUSTAT_SEMI_TRANSPARENCY0 5
// Texture page Y base (0 = 0, 1 = 256)
#define GPUSTAT_TEXTURE_PAGE_Y_BASE 4
// Texture page X base (N * 64)
#define GPUSTAT_TEXTURE_PAGE_X_BASE3 3
#define GPUSTAT_TEXTURE_PAGE_X_BASE2 2
#define GPUSTAT_TEXTURE_PAGE_X_BASE1 1
#define GPUSTAT_TEXTURE_PAGE_X_BASE0 0

class CommandQueue {
private:
    uint32_t queue[16];
    uint8_t in;
    uint8_t out;
    uint8_t elements;

    friend std::ostream& operator<<(std::ostream &os, const CommandQueue &queue);

public:
    CommandQueue();
    void clear();
    void push(uint32_t command);
    uint32_t pop();
    uint32_t front();
    bool isEmpty();
    bool isFull();
};

class Bus;
class SoftwareRenderer;

class GPU {
public:
    struct DisplayConfiguration {
        uint16_t display_area_top_left_x; // half-word address in VRAM
        uint16_t display_area_top_left_y; // scanline number in VRAM
        uint32_t display_area_width;
        uint32_t display_area_height;
        bool display_area_24_bit_color_depth;

        uint16_t horizontal_display_range_x1; // on screen
        uint16_t horizontal_display_range_x2; // on screen
        uint16_t vertical_display_range_y1; // on screen
        uint16_t vertical_display_range_y2; // on screen

        void reset() {
            display_area_top_left_x = 0;
            display_area_top_left_y = 0;
            display_area_width = 0;
            display_area_height = 0;
            display_area_24_bit_color_depth = false;

            horizontal_display_range_x1 = 0x200;
            horizontal_display_range_x2 = 0x200 + 256 * 10;
            vertical_display_range_y1 = 0x010;
            vertical_display_range_y2 = 0x010 + 0x010 + 240;
        }
    };

    struct DrawingConfiguration {
        uint32_t drawing_area_top_left_x;
        uint32_t drawing_area_top_left_y;
        uint32_t drawing_area_bot_right_x;
        uint32_t drawing_area_bot_right_y;

        int32_t drawing_offset_x;
        int32_t drawing_offset_y;

        bool set_mask;
        bool check_mask;

        bool textured_rectangle_x_flip;
        bool textured_rectangle_y_flip;
        bool texture_disable;
        bool drawing_to_display_area_allowed;
        bool dithering;
        uint8_t semi_transparency_mode;
        uint8_t texpage_colors;
        uint8_t texpage_base;

        uint8_t texture_window_mask_x;
        uint8_t texture_window_mask_y;
        uint8_t texture_window_offset_x;
        uint8_t texture_window_offset_y;

        void reset() {
            drawing_area_top_left_x = 0;
            drawing_area_top_left_y = 0;
            drawing_area_bot_right_x = 639;
            drawing_area_bot_right_y = 479;

            drawing_offset_x = 0;
            drawing_offset_y = 0;

            set_mask = false;
            check_mask = false;

            textured_rectangle_x_flip = false;
            textured_rectangle_y_flip = false;
            texture_disable = false;
            drawing_to_display_area_allowed = true;
            dithering = false;
            semi_transparency_mode = 0;
            texpage_colors = 0;
            texpage_base = 0;

            texture_window_mask_x = 0;
            texture_window_mask_y = 0;
            texture_window_offset_x = 0;
            texture_window_offset_y = 0;
        }
    };

private:
    Bus *bus;
    SoftwareRenderer *renderer;

    VRAM vram;
    DisplayConfiguration display_config;
    DrawingConfiguration drawing_config;

    enum State {
        IDLE,
        EXECUTING_CP0,
        WAITING_FOR_FIXED_GP0_PARAMS,
        WAITING_FOR_DYNAMIC_GP0_PARAMS,
        TRANSFER_TO_VRAM,
        TRANSFER_TO_CPU
    };
    State state;
    uint32_t remainingGPUCycles;
    uint32_t currentScanline;
    uint32_t currentScanlineCycles;
    uint32_t frame_count;
    bool verticalBlankOccurred;

    // 1F801810
    // Write GP0     Send GP0 Commands/Packets (Rendering and VRAM Access)
    // Read  GPUREAD Receive responses to GP0(C0h) and GP1(10h) commands
    CommandQueue queue;
    std::vector<uint32_t> gp0; // GP0 command word and parameters taken from queue
    uint8_t gp0_command; // Current GP0 command, extracted from gp0[0]
    uint8_t gp0_needed_params; // Number of required parameters for current command (incl. command)

    // transfer to VRAM
    uint32_t transferToVRAMRemainingWords;
    uint32_t destinationX;
    uint32_t destinationY;
    uint32_t destinationSizeX;
    uint32_t destinationSizeY;
    uint32_t destinationCurrentX;
    uint32_t destinationCurrentY;

    // transfer from VRAM
    uint32_t transferToCPURemainingWords;
    uint32_t sourceX;
    uint32_t sourceY;
    uint32_t sourceSizeX;
    uint32_t sourceSizeY;
    uint32_t sourceCurrentX;
    uint32_t sourceCurrentY;

    uint32_t gpuReadResponse;

    // 1F801814
    // Write GP1     Send GP1 Commands (Display Control) (and DMA Control)
    // Read  GPUSTAT Receive GPU Status Register
    uint32_t gp1;
    uint32_t gpuStatusRegister;

    friend std::ostream& operator<<(std::ostream &os, const GPU &gpu);

public:
    GPU(Bus *bus);
    virtual ~GPU();
    void reset();
    void setRenderer(SoftwareRenderer *renderer);

    bool vBlankOccurred();

    void catchUpToCPU(uint32_t cpuCycles);
    void updateTimers(uint32_t cpuCycles);
    void decodeAndExecuteGP1();

    void advanceCurrentDestinationPosition();
    void advanceCurrentSourcePosition();

    template <typename T>
    void write(uint32_t address, T value);

    template <typename T>
    T read(uint32_t address);

    bool transferFromGPURequested();
    bool transferToGPURequested();
    void receiveGP0Data(uint32_t word);
    uint32_t sendGP0Data();

private:
    /*
     * VRAM manipulation
     */
    void vram_write(uint32_t x, uint32_t y, uint16_t value) {
        if (drawing_config.check_mask) {
            if (drawing_config.set_mask) {
                vram.write<true, true>(x, y, value);
            } else {
                vram.write<true, false>(x, y, value);
            }
        } else {
            if (drawing_config.set_mask) {
                vram.write<false, true>(x, y, value);
            } else {
                vram.write<false, false>(x, y, value);
            }
        }
    }

    uint16_t vram_read (uint32_t x, uint32_t y) {
        return vram.read(x, y);
    }

    std::string getGPUStatusRegisterExplanation() const;
    std::string getGPUStatusRegisterExplanation2() const;
    void setGPUStatusRegisterBit(uint32_t bit, uint32_t value);

    uint32_t get_horizontal_resolution();
    bool interlacing_enabled();
    uint32_t get_vertical_resolution();
    uint32_t get_cycles_per_pixel();
    void update_display_area();
    void update_display_area_color_depth();

    // GPU commands
    typedef void (GPU::*Command) ();
    static const Command gp0_command_table[];
    static const uint8_t gp0_param_table[];

    void GP0Unknown();

    // 0x00
    void GP0NOP();
    // 0x01
    void GP0ClearCache();
    // 0x02
    void GP0FillRectangleInVRAM();
    // 0x03
    void GP0Mystery();
    // 0x1F
    void GP0IRQ1();
    // 0x20 - 0x3F
    void GP0Polygon();
    // 0x40 - 0x5F
    void GP0Line();
    // 0x60 - 0x7F
    void GP0Rectangle();
    // 0x80
    void GP0CopyRectangle();
    // 0xA0
    void GP0CopyRectangleToVRAM();
    // 0xC0
    void GP0CopyRectangleVRAMToCPU();
    // 0xE1
    void GP0DrawModeSetting();
    // Sets subset of draw mode settings from texpage attribute in textured polygon
    void set_draw_mode_texpage_settings(uint16_t texpage);
    // 0xE2
    void GP0TextureWindowSetting();
    // 0xE3
    void GP0SetDrawingAreaTopLeft();
    // 0xE4
    void GP0SetDrawingAreaBottomRight();
    // 0xE5
    void GP0SetDrawingOffset();
    // 0xE6
    void GP0MaskBitSetting();

    // 0x00
    void GP1ResetGPU();
    // 0x01
    void GP1ResetCommandBuffer();
    // 0x02
    void GP1AcknowledgeGPUInterrupt();
    // 0x03
    void GP1DisplayEnable();
    // 0x04
    void GP1DMADirection();
    // 0x05
    void GP1StartOfDisplayArea();
    // 0x06
    void GP1HorizontalDisplayRange();
    // 0x07
    void GP1VerticalDisplayRange();
    // 0x08
    void GP1DisplayMode();
    // 0x09
    void GP1NewTextureDisable();
    // 0x10...0x1F
    void GP1GetGPUInfo();
};

}

#endif
