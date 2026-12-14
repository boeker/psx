#ifndef PSX_RENDERER_SOFTWARERENDERER_H
#define PSX_RENDERER_SOFTWARERENDERER_H

#include <cstdint>
#include <vector>

#include "renderer/renderer.h"

namespace PSX {

#define VRAM_SIZE (1024 * 1024)

class Screen;

class SoftwareRenderer {
public:
    SoftwareRenderer(Screen *screen, Screen *vramViewer);
    virtual ~SoftwareRenderer();

    void initialize();

    void installVRAMViewer(Screen *vramViewer);

    void reset();
    void clear();
    void computeViewport();
    void computeVRAMViewport();
    void swapBuffers();

    void writeToVRAM(uint32_t line, uint32_t pos, uint16_t value);
    uint16_t readFromVRAM(uint32_t line, uint32_t pos);
    void fillRectangleInVRAM(const PSX::Color &c, uint32_t x, uint32_t y, uint32_t width, uint32_t height);

    void set_drawing_area(uint32_t top_left_x, uint32_t top_left_y, uint32_t bot_right_x, uint32_t bot_right_y);
    void set_drawing_offset(int32_t x, int32_t y);
    void set_display_area(uint32_t x, uint32_t y, uint32_t width, uint32_t height);
    void set_display_area_color_depth(bool enable_24_bit);

    void drawTriangle(const Triangle &triangle);
    void drawTexturedTriangle(const TexturedTriangle &triangle);

    // Rewrite below
    void draw_shaded_textured_triangle(uint16_t palette, uint16_t texpage,
                                       uint8_t v1, uint8_t v2, uint8_t v3,
                                       uint8_t c1, uint8_t c2, uint8_t c3,
                                       uint8_t tc1, uint8_t tc2, uint8_t tc3);
    
    // Rewrite above

private:
    template<typename Point, typename Context>
    void draw_triangle(Point a, Point b, Point c, Context context);

    static int32_t twice_signed_triangle_area(int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t cx, int32_t cy) {
        return (by - ay) * (bx + ax) + (cy - by) * (cx + bx) + (ay - cy) * (ax + cx);
    }


    struct Color {
        uint32_t r;
        uint32_t g;
        uint32_t b;
    };

    struct ColoredPoint {
        int32_t x;
        int32_t y;
        Color c;
    };

    struct ColorContext {
        using ColorType = Color;
        static Color interpolate(double alpha, const Color &a, double beta, const Color &b, double gamma, const Color &c) {
            return {
                static_cast<uint32_t>(alpha * a.r + beta * b.r + gamma * c.r),
                static_cast<uint32_t>(alpha * a.g + beta * b.g + gamma * c.g),
                static_cast<uint32_t>(alpha * a.b + beta * b.b + gamma * c.b),
            };
        }
        bool valid() {
            return true;
        }
    };

    void draw_pixel(int32_t x, int32_t y, const ColorContext &context, const Color &c) {
        PSX::Color col(c.r, c.g, c.b);
        writeToVRAM(x, y, col.to16Bit());
    }

    struct TextureCoordinate {
        int32_t x;
        int32_t y;
    };

    struct TexturedPoint {
        int32_t x;
        int32_t y;
        TextureCoordinate c;
    };

    struct TextureContext {
        using ColorType = TextureCoordinate;
        static TextureCoordinate interpolate(double alpha, const TextureCoordinate &a, double beta, const TextureCoordinate &b, double gamma, const TextureCoordinate &c) {
            return {
                static_cast<int32_t>(alpha * a.x + beta * b.x + gamma * c.x + 0.5),
                static_cast<int32_t>(alpha * a.y + beta * b.y + gamma * c.y + 0.5)
            };
        }

        uint32_t xBase;
        uint32_t yBase;
        uint8_t semiTransparency;
        uint8_t texturePageColors;
        uint8_t textureDisable;

        uint32_t xPalette;
        uint32_t yPalette;

        TextureContext(uint16_t texpage, uint16_t palette) {
            xBase = (texpage & 0xF) * 64; // in halfwords
            yBase = ((texpage >> 4) & 1) * 256; // in lines
            semiTransparency = (texpage >> 5) & 3;
            texturePageColors = (texpage >> 7) & 3;
            textureDisable = (texpage >> 11) & 1;

            xPalette = (palette & 0x3F) * 16; // in halfwords
            yPalette = (palette >> 6) & 0x1FF; // in lines
        }

        bool valid() const {
            return texturePageColors == 0; // 4-bit colors, everything else not implemented yet
        }
    };

    void draw_pixel(int32_t x, int32_t y, const TextureContext &context, const TextureCoordinate &c) {
        uint16_t halfword = readFromVRAM(context.xBase + (c.x / 4), context.yBase + c.y);
        uint8_t textureIndex = (halfword >> (4 * (c.x % 4))) & 0xF;
        uint16_t color = readFromVRAM(context.xPalette + textureIndex, context.yPalette);

        if (color) { // nothing, not even semiTransparency set -> transparent
            writeToVRAM(x, y, color & 0x7FFF); // set mask bit to 0 for now
        }
    }

private:
    Screen *screen;
    Screen *vramViewer;
    uint8_t *vram;

    unsigned int vramFramebuffer;
    unsigned int vramTexture;

    unsigned int screenFramebuffer;
    unsigned int screenTexture;

    int viewportX, viewportY;
    int viewportWidth, viewportHeight;
    int vramViewportX, vramViewportY;
    int vramViewportWidth, vramViewportHeight;

    uint32_t drawing_area_top_left_x;
    uint32_t drawing_area_top_left_y;
    uint32_t drawing_area_bot_right_x;
    uint32_t drawing_area_bot_right_y;

    int32_t drawing_offset_x;
    int32_t drawing_offset_y;

    uint32_t display_area_top_left_x;
    uint32_t display_area_top_left_y;
    uint32_t display_area_width;
    uint32_t display_area_height;
    bool display_area_24_bit;
};

}

#endif

