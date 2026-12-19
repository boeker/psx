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
    void draw_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                       uint32_t c,
                       bool semi_transparency);
    void draw_shaded_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                              uint32_t c1, uint32_t c2, uint32_t c3,
                              bool semi_transparency);
    void draw_textured_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                                uint32_t c,
                                uint16_t tc1, uint16_t tc2, uint16_t tc3,
                                uint16_t palette, uint16_t texpage,
                                bool raw_texture,
                                bool semi_transparency);
    void draw_shaded_textured_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                                       uint32_t c1, uint32_t c2, uint32_t c3,
                                       uint16_t tc1, uint16_t tc2, uint16_t tc3,
                                       uint16_t palette, uint16_t texpage,
                                       bool raw_texture,
                                       bool semi_transparency);

    void draw_line(uint32_t v1, uint32_t v2,
                   uint32_t c,
                   bool semi_transparency);
    void draw_shaded_line(uint32_t v1, uint32_t v2,
                          uint32_t c1, uint32_t c2,
                          bool semi_transparency);

    void draw_rectangle(uint32_t v, uint16_t width, uint16_t height,
                        uint32_t c,
                        bool semi_transparency);
    void draw_textured_rectangle(uint32_t v, uint16_t width, uint16_t height,
                                 uint32_t c,
                                 uint16_t tc,
                                 uint16_t palette, uint16_t texpage,
                                 bool raw_texture,
                                 bool semi_transparency);

    inline void vram_write(uint32_t x, uint32_t y, uint16_t value) {
        ((uint16_t*)vram)[(y % 512) * 1024 + (x % 1024)] = value;
    }

    inline uint16_t vram_read (uint32_t x, uint32_t y) {
        return ((uint16_t*)vram)[(y % 512) * 1024 + (x % 1024)];
    }
    
    // Rewrite above

private:
    template<typename TriangleType>
    void draw_triangle(const TriangleType& t);

    inline static int32_t twice_signed_triangle_area(int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t cx, int32_t cy) {
        return (by - ay) * (bx + ax) + (cy - by) * (cx + bx) + (ay - cy) * (ax + cx);
    }

    template <typename T>
    static inline T interpolate(double alpha, T a, double beta, T b, double gamma, T c) {
        return alpha * a + beta * b + gamma * c + 0.5;
    }

    struct ShadedPoint {
        int32_t x;
        int32_t y;
        uint32_t r;
        uint32_t g;
        uint32_t b;
    };

    struct InternalShadedTriangle {
        ShadedPoint a;
        ShadedPoint b;
        ShadedPoint c;

        bool valid() const {
            return true;
        }
    };

    inline void draw_pixel(int32_t x, int32_t y, double alpha, double beta, double gamma, const InternalShadedTriangle& t) {
        uint32_t r = interpolate(alpha, t.a.r, beta, t.b.r, gamma, t.c.r);
        uint32_t g = interpolate(alpha, t.a.g, beta, t.b.g, gamma, t.c.g);
        uint32_t b = interpolate(alpha, t.a.b, beta, t.b.b, gamma, t.c.b);
        vram_write(x, y, ((r >> 3) << 0) | ((g >> 3) << 5) | ((b >> 3) << 10));
    }

    struct TexturedPoint {
        int32_t x;
        int32_t y;
        int32_t tx;
        int32_t ty;
    };

    struct InternalTexturedTriangle {
        TexturedPoint a;
        TexturedPoint b;
        TexturedPoint c;

        uint32_t xBase;
        uint32_t yBase;
        uint8_t semiTransparency;
        uint8_t texturePageColors;
        uint8_t textureDisable;

        uint32_t xPalette;
        uint32_t yPalette;

        InternalTexturedTriangle(const TexturedPoint& a, const TexturedPoint& b, const TexturedPoint& c,
                                 uint16_t texpage, uint16_t palette)
                : a(a), b(b), c(c) {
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

    inline void draw_pixel(int32_t x, int32_t y, double alpha, double beta, double gamma, const InternalTexturedTriangle& t) {
        int32_t tx = interpolate(alpha, t.a.tx, beta, t.b.tx, gamma, t.c.tx);
        int32_t ty = interpolate(alpha, t.a.ty, beta, t.b.ty, gamma, t.c.ty);

        uint16_t halfword = vram_read(t.xBase + (tx / 4), t.yBase + ty);
        uint8_t textureIndex = (halfword >> (4 * (tx % 4))) & 0xF;
        uint16_t color = vram_read(t.xPalette + textureIndex, t.yPalette);

        if (color) { // nothing, not even semiTransparency set -> transparent
            vram_write(x, y, color & 0x7FFF); // set mask bit to 0 for now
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

