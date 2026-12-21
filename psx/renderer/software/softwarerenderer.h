#ifndef PSX_RENDERER_SOFTWARERENDERER_H
#define PSX_RENDERER_SOFTWARERENDERER_H

#include <cassert>
#include <cstdint>
#include <vector>

#include "renderer/renderer.h"
#include "vram.h"

namespace PSX {

class Screen;

class SoftwareRenderer {
private:
    /*
     * OS <-> Renderer
     * (Uploading PSX display area/VRAM to OpenGL frambuffer etc.)
     */

    Screen *screen;
    Screen *vramViewer;

    unsigned int vramFramebuffer;
    unsigned int vramTexture;

    unsigned int screenFramebuffer;
    unsigned int screenTexture;

    int viewportX, viewportY;
    int viewportWidth, viewportHeight;
    int vramViewportX, vramViewportY;
    int vramViewportWidth, vramViewportHeight;

public:
    SoftwareRenderer(Screen *screen, Screen *vramViewer);
    virtual ~SoftwareRenderer();

    // Set the Screen object for rendering the whole VRAM to
    void installVRAMViewer(Screen *vramViewer);
    // Initialize OpenGL textures etc. used
    void initialize();
    // Upload PSX display area/VRAM and swap buffers
    void swapBuffers();

private:
    // Internal helper functions used in swapBuffers
    void computeViewport();
    void computeVRAMViewport();

private:
    /*
     * GPU <-> Renderer (Emulation)
     */
    VRAM vram;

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

public:
    // Resets internal emulation state (and nothing else)
    void reset();

    // GPU settings that affect rendering
    void set_drawing_area(uint32_t top_left_x, uint32_t top_left_y, uint32_t bot_right_x, uint32_t bot_right_y);
    void set_drawing_offset(int32_t x, int32_t y);
    void set_display_area(uint32_t x, uint32_t y, uint32_t width, uint32_t height);
    void set_display_area_color_depth(bool enable_24_bit);

    // VRAM manipulation
    void vram_write(uint32_t x, uint32_t y, uint16_t value) {
        vram.write(x, y, value);
    }

    uint16_t vram_read (uint32_t x, uint32_t y) {
        return vram.read(x, y);
    }
    void fill_rectangle(uint32_t v, uint32_t c, uint32_t width, uint32_t height);

    // Drawing
    void draw_triangle(uint32_t v1, uint32_t v2, uint32_t v3, uint32_t c,
                       bool semi_transparency);
    void draw_shaded_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                              uint32_t c1, uint32_t c2, uint32_t c3,
                              bool semi_transparency);
    void draw_textured_triangle(uint32_t v1, uint32_t v2, uint32_t v3, uint32_t c,
                                uint16_t tc1, uint16_t tc2, uint16_t tc3,
                                uint16_t palette, uint16_t texpage,
                                bool raw_texture, bool semi_transparency);
    void draw_shaded_textured_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                                       uint32_t c1, uint32_t c2, uint32_t c3,
                                       uint16_t tc1, uint16_t tc2, uint16_t tc3,
                                       uint16_t palette, uint16_t texpage,
                                       bool raw_texture, bool semi_transparency);

    void draw_line(uint32_t v1, uint32_t v2, uint32_t c,
                   bool semi_transparency);
    void draw_shaded_line(uint32_t v1, uint32_t v2,
                          uint32_t c1, uint32_t c2,
                          bool semi_transparency);

    void draw_rectangle(uint32_t v, uint16_t width, uint16_t height,
                        uint32_t c, bool semi_transparency);
    void draw_textured_rectangle(uint32_t v, uint16_t width, uint16_t height,
                                 uint32_t c, uint16_t tc,
                                 uint16_t palette, uint16_t texpage,
                                 bool raw_texture, bool semi_transparency);

private:
    template<typename Function>
    static void create_and_apply_texture(const VRAM &vram, uint16_t palette, uint16_t texpage, Function&& f) {
        uint8_t texpage_colors = (texpage >> 7) & 0x3;
        if (texpage_colors == 0) {
            f(Texture<0>(vram, palette, texpage));
        } else if (texpage_colors == 1) {
            f(Texture<1>(vram, palette, texpage));
        } else if (texpage_colors == 2) {
            f(Texture<2>(vram, palette, texpage));
        } else {
            f(Texture<3>(vram, palette, texpage));
        }
    }

    template<uint8_t texpage_colors>
    struct Texture {
        const VRAM& vram;

        uint16_t palette_x; // halfwords
        uint16_t palette_y; // lines
        uint16_t base_x; // halfwords
        uint16_t base_y; // lines
        uint8_t semi_transparency;
        uint8_t texture_disable;

        Texture(const VRAM &vram, uint16_t palette, uint16_t texpage)
                : vram(vram) {
            assert(texpage_colors == (texpage >> 7) & 0x3);

            palette_x = (palette & 0x3F) * 16;
            palette_y = (palette >> 6) & 0x1FF;
            base_x = (texpage & 0xF) * 64;
            base_y = ((texpage >> 4) & 1) * 256;

            semi_transparency = (texpage >> 5) & 3;
            texture_disable = (texpage >> 11) & 1;
        }

        uint16_t get_texel(int32_t tx, int32_t ty) const {
            if constexpr (texpage_colors == 0) {
                // 4-bit texture
                uint16_t texture_data = vram.read(base_x + (tx / 4), base_y + ty);
                uint8_t palette_index = (texture_data >> (4 * (tx % 4))) & 0xF;
                return vram.read(palette_x + palette_index, palette_y);

            } else if constexpr (texpage_colors == 1) {
                // 8-bit texture
                uint16_t texture_data = vram.read(base_x + (tx / 2), base_y + ty);
                uint8_t palette_index = (texture_data >> (8 * (tx % 2)));
                return vram.read(palette_x + palette_index, palette_y);

            } else {
                // 15-bit texture
                return vram.read(base_x + tx, base_y + ty);
            }
        }
    };

    struct ColoredPoint {
        int32_t x;
        int32_t y;
        uint32_t r;
        uint32_t g;
        uint32_t b;
    };

    struct TexturedPoint {
        int32_t x;
        int32_t y;
        int32_t tx;
        int32_t ty;
    };

    struct ShadedTriangle {
        ColoredPoint a;
        ColoredPoint b;
        ColoredPoint c;
    };

    template<typename TextureType>
    struct TexturedTriangle {
        const TextureType& texture;

        TexturedPoint a;
        TexturedPoint b;
        TexturedPoint c;
    };

    template<typename TriangleType>
    void draw_triangle(const TriangleType& t);
    void draw_triangle_pixel(const ShadedTriangle& t, int32_t x, int32_t y, double alpha, double beta, double gamma);
    template<typename TextureType>
    void draw_triangle_pixel(const TexturedTriangle<TextureType>& t, int32_t x, int32_t y, double alpha, double beta, double gamma);
};

}

#endif

