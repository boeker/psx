#ifndef PSX_GPU_H
#define PSX_GPU_H

#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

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
class Renderer;

class GPU {
private:
    Bus *bus;
    Renderer *renderer;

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
    uint32_t gp0;
    uint8_t gp0Command;
    uint8_t neededParams;
    std::vector<uint32_t> gp0Parameters;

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

    bool texturedRectangleXFlip;
    bool texturedRectangleYFlip;

    uint32_t drawing_area_top_left_x;
    uint32_t drawing_area_top_left_y;
    uint32_t drawing_area_bot_right_x;
    uint32_t drawing_area_bot_right_y;

    uint16_t startOfDisplayAreaX; // half-word address in VRAM
    uint16_t startOfDisplayAreaY; // scanline number in VRAM

    uint16_t horizontalDisplayRangeX1; // on screen
    uint16_t horizontalDisplayRangeX2; // on screen

    uint16_t verticalDisplayRangeY1; // on screen
    uint16_t verticalDisplayRangeY2; // on screen

    int32_t drawing_offset_x;
    int32_t drawing_offset_y;

    uint8_t textureWindowMaskX;
    uint8_t textureWindowMaskY;
    uint8_t textureWindowOffsetX;
    uint8_t textureWindowOffsetY;

    friend std::ostream& operator<<(std::ostream &os, const GPU &gpu);

public:
    GPU(Bus *bus);
    virtual ~GPU();
    void reset();
    void setRenderer(Renderer *renderer);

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
    std::string getGPUStatusRegisterExplanation() const;
    std::string getGPUStatusRegisterExplanation2() const;
    void setGPUStatusRegisterBit(uint32_t bit, uint32_t value);

    uint32_t get_horizontal_resolution();
    bool interlacing_enabled();
    uint32_t get_vertical_resolution();
    uint32_t get_cycles_per_pixel();
    void update_drawing_area();
    void update_display_area();
    void update_display_area_color_depth();

    // GPU commands
    typedef void (GPU::*Command) ();
    static const Command gp0Commands[];
    static const uint8_t gp0ParameterNumbers[];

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

    void GP0Polygon();

    // 0x20
    void GP0MonochromeThreePointPolygonOpaque();
    // 0x21 Same as 0x20?
    // 0x22
    void GP0MonochromeThreePointPolygonSemiTransparent();
    // 0x23 Same as 0x22?
    // 0x24
    void GP0TexturedThreePointPolygonOpaqueTextureBlending();
    // 0x25
    void GP0TexturedThreePointPolygonOpaqueRawTexture();
    // 0x26
    void GP0TexturedThreePointPolygonSemiTransparentTextureBlending();
    // 0x27
    void GP0TexturedThreePointPolygonSemiTransparentRawTexture();
    // 0x28
    void GP0MonochromeFourPointPolygonOpaque();
    // 0x29 Same as 0x28?
    // 0x2A
    void GP0MonochromeFourPointPolygonSemiTransparent();
    // 0x2B Same as 0x2A?
    // 0x2C
    void GP0TexturedFourPointPolygonOpaqueTextureBlending();
    // 0x2D
    void GP0TexturedFourPointPolygonOpaqueRawTexture();
    // 0x2E
    void GP0TexturedFourPointPolygonSemiTransparentTextureBlending();
    // 0x2F
    void GP0TexturedFourPointPolygonSemiTransparentRawTexture();
    // 0x30
    void GP0ShadedThreePointPolygonOpaque();
    // 0x31 Same as 0x30?
    // 0x32
    void GP0ShadedThreePointPolygonSemiTransparent();
    // 0x33 Same as 0x32?
    // 0x34
    void GP0ShadedTexturedThreePointPolygonOpaqueTextureBlending();
    // 0x35 Same as 0x34?
    // 0x36
    void GP0ShadedTexturedThreePointPolygonSemiTransparentTextureBlending();
    // 0x37 Same as 0x36?
    // 0x38
    void GP0ShadedFourPointPolygonOpaque();
    // 0x39 Same as 0x38?
    // 0x3A
    void GP0ShadedFourPointPolygonSemiTransparent();
    // 0x3B Same as 0x3A?
    // 0x3C
    void GP0ShadedTexturedFourPointPolygonOpaqueTextureBlending();
    // 0x3D Same as 0x3C?
    // 0x3E
    void GP0ShadedTexturedFourPointPolygonSemiTransparentTextureBlending();
    // 0x3F Same as 0x3E?
    // 0x40
    void GP0MonochromeLineOpaque();
    // 0x41 Same as 0x40?
    // 0x42
    void GP0MonochromeLineSemiTransparent();
    // 0x43 Same as 0x42?
    // 0x48
    void GP0MonochromePolyLineOpaque();
    // 0x4A
    void GP0MonochromePolyLineSemiTransparent();
    // 0x50
    void GP0ShadedLineOpaque();
    // 0x51 Same as 0x50?
    // 0x52
    void GP0ShadedLineSemiTransparent();
    // 0x53 Same as 0x52?
    // 0x58
    void GP0ShadedPolyLineOpaque();
    // 0x5A
    void GP0ShadedPolyLineSemiTransparent();
    // 0x60
    void GP0MonochromeRectangleVariableSizeOpaque();
    // 0x61 Same as 0x60?
    // 0x62
    void GP0MonochromeRectangleVariableSizeSemiTransparent();
    // 0x63 Same as 0x62?
    // 0x64
    void GP0TexturedRectangleVariableSizeOpaqueTextureBlending();
    // 0x65
    void GP0TexturedRectangleVariableSizeOpaqueRawTexture();
    // 0x66
    void GP0TexturedRectangleVariableSizeSemiTransparentTextureBlending();
    // 0x67
    void GP0TexturedRectangleVariableSizeSemiTransparentRawTexture();
    // 0x68
    void GP0MonochromeRectangleDotOpaque();
    // 0x6A
    void GP0MonochromeRectangleDotSemiTransparent();
    // 0x6C
    void GP0TexturedRectangle1x1OpaqueTextureBlending();
    // 0x6D
    void GP0TexturedRectangle1x1OpaqueRawTexture();
    // 0x6E
    void GP0TexturedRectangle1x1SemiTransparentTextureBlending();
    // 0x6F
    void GP0TexturedRectangle1x1SemiTransparentRawTexture();
    // 0x70
    void GP0MonochromeRectangle8x8Opaque();
    // 0x72
    void GP0MonochromeRectangle8x8SemiTransparent();
    // 0x74
    void GP0TexturedRectangle8x8OpaqueTextureBlending();
    // 0x75
    void GP0TexturedRectangle8x8OpaqueRawTexture();
    // 0x76
    void GP0TexturedRectangle8x8SemiTransparentTextureBlending();
    // 0x77
    void GP0TexturedRectangle8x8SemiTransparentRawTexture();
    // 0x78
    void GP0MonochromeRectangle16x16Opaque();
    // 0x7A
    void GP0MonochromeRectangle16x16SemiTransparent();
    // 0x7C
    void GP0TexturedRectangle16x16OpaqueTextureBlending();
    // 0x7D
    void GP0TexturedRectangle16x16OpaqueRawTexture();
    // 0x7E
    void GP0TexturedRectangle16x16SemiTransparentTextureBlending();
    // 0x7F
    void GP0TexturedRectangle16x16SemiTransparentRawTexture();
    // 0x80
    void GP0CopyRectangle();
    // 0xA0
    void GP0CopyRectangleToVRAM();
    // 0xC0
    void GP0CopyRectangleVRAMToCPU();
    // 0xE1
    void GP0DrawModeSetting();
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
