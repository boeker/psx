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

    // Draw mode settings
    bool textured_rectangle_y_flip;
    bool textured_rectangle_x_flip;
    bool texture_disable;
    bool drawing_to_display_area_allowed;
    bool dithering;
    uint8_t semi_transparency_mode;
    uint8_t texpage_colors;
    uint8_t texpage_base;

    uint32_t texture_window_settings;

    bool check_mask;
    bool set_mask;

public:
    // Resets internal emulation state (and nothing else)
    void reset();

    /*
     * GPU settings that affect rendering
     */
    // GP0(0xE1)
    void set_draw_mode_settings(uint32_t draw_mode_settings);
    // Sets subset of draw mode settings from texpage attribute in textured polygon
    void set_draw_mode_texpage_settings(uint16_t texpage);
    // GP0(0xE2)
    void set_texture_window_settings(uint32_t texture_window_settings);
    // GP0(0xE3) and GP0(0xE4)
    void set_drawing_area(uint32_t top_left_x, uint32_t top_left_y, uint32_t bot_right_x, uint32_t bot_right_y);
    // GP0(0xE5)
    void set_drawing_offset(int32_t x, int32_t y);
    // GP0(0xE6)
    void set_mask_bit_settings(uint32_t mask_bit_settings);

    // GP1(0x05), GP1(0x06), and GP1(0x07)
    void set_display_area(uint32_t x, uint32_t y, uint32_t width, uint32_t height);
    // GP1(0x08) (one bit of it)
    void set_display_area_color_depth(bool enable_24_bit);

    /*
     * VRAM manipulation
     */
    void vram_write(uint32_t x, uint32_t y, uint16_t value) {
        if (check_mask) {
            if (set_mask) {
                vram.write<true, true>(x, y, value);
            } else {
                vram.write<true, false>(x, y, value);
            }
        } else {
            if (set_mask) {
                vram.write<false, true>(x, y, value);
            } else {
                vram.write<false, false>(x, y, value);
            }
        }
    }

    uint16_t vram_read (uint32_t x, uint32_t y) {
        return vram.read(x, y);
    }
    void fill_rectangle(uint32_t v, uint32_t c, uint32_t width, uint32_t height);

    /*
     * Drawing
     */
    void draw_triangle(uint32_t v1, uint32_t v2, uint32_t v3, uint32_t c,
                       bool semi_transparency);
    void draw_shaded_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                              uint32_t c1, uint32_t c2, uint32_t c3,
                              bool semi_transparency);
    void draw_textured_triangle(uint32_t v1, uint32_t v2, uint32_t v3, uint32_t c,
                                uint16_t tc1, uint16_t tc2, uint16_t tc3,
                                uint16_t palette,
                                bool raw_texture, bool semi_transparency);
    void draw_shaded_textured_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                                       uint32_t c1, uint32_t c2, uint32_t c3,
                                       uint16_t tc1, uint16_t tc2, uint16_t tc3,
                                       uint16_t palette,
                                       bool raw_texture, bool semi_transparency);

    void draw_line(uint32_t v1, uint32_t v2, uint32_t c,
                   bool semi_transparency);
    void draw_shaded_line(uint32_t v1, uint32_t v2,
                          uint32_t c1, uint32_t c2,
                          bool semi_transparency);

    void draw_rectangle(uint32_t v, uint16_t width, uint16_t height, uint32_t c,
                        bool semi_transparency);
    void draw_textured_rectangle(uint32_t v, uint16_t width, uint16_t height,
                                 uint32_t c, uint16_t tc,
                                 uint16_t palette,
                                 bool raw_texture, bool semi_transparency);

private:
    template<typename Function>
    static void create_and_apply_texture(const VRAM &vram, uint16_t palette, uint8_t texpage_base, uint8_t texpage_colors, uint32_t texture_window_settings, Function&& f) {
        if (texpage_colors == 0) {
            f(Texture<0>(vram, palette, texpage_base, texture_window_settings));
        } else if (texpage_colors == 1) {
            f(Texture<1>(vram, palette, texpage_base, texture_window_settings));
        } else if (texpage_colors == 2) {
            f(Texture<2>(vram, palette, texpage_base, texture_window_settings));
        } else {
            f(Texture<3>(vram, palette, texpage_base, texture_window_settings));
        }
    }

    template<uint8_t texpage_colors>
    struct Texture {
        const VRAM& vram;

        uint16_t palette_x; // halfwords
        uint16_t palette_y; // lines
        uint16_t base_x; // halfwords
        uint16_t base_y; // lines

        uint8_t texture_window_mask_x;
        uint8_t texture_window_mask_y;
        uint8_t texture_window_offset_x;
        uint8_t texture_window_offset_y;

        Texture(const VRAM &vram, uint16_t palette, uint16_t texpage_base, uint32_t texture_window_settings)
                : vram(vram) {
            // Palette specifies position of texture color palette/color lookup table in VRAM
            // 15    Unused, should be zero
            // 14- 6 Y coordinate (in lines)
            // 5 - 0 X coordinate (in 16-halfword steps)
            palette_x = (palette & 0x3F) * 16; // at most 1008
            palette_y = (palette >> 6) & 0x1FF; // at most 511


            // The texpage base specified the position of the actual texture in VRAM
            //  4    Texture page Y base (in 256-line steps)
            //  3- 0 Texture page X base (in 64-halfword steps)
            base_x = (texpage_base & 0xF) * 64;
            base_y = ((texpage_base >> 4) & 1) * 256;

            texture_window_mask_x = (texture_window_settings & 0x1F) << 3;
            texture_window_mask_y = ((texture_window_settings >> 5) & 0x1F) << 3;
            texture_window_offset_x = ((texture_window_settings >> 10) & 0x1F) << 3;
            texture_window_offset_y = ((texture_window_settings >> 15) & 0x1F) << 3;
        }

        uint16_t get_texel(int32_t tx, int32_t ty) const {
            tx = (tx & ~texture_window_mask_x) | (texture_window_offset_x & texture_window_mask_x);
            ty = (ty & ~texture_window_mask_y) | (texture_window_offset_y & texture_window_mask_y);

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
        // 8-bit colors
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

    struct ColoredTexturedPoint {
        int32_t x;
        int32_t y;
        int32_t tx;
        int32_t ty;
        // 8-bit colors
        uint32_t r;
        uint32_t g;
        uint32_t b;
    };

    struct ShadedTriangle {
        ColoredPoint a;
        ColoredPoint b;
        ColoredPoint c;
    };

    template<typename TextureType>
    struct ShadedTexturedTriangle {
        const TextureType& texture;

        ColoredTexturedPoint a;
        ColoredTexturedPoint b;
        ColoredTexturedPoint c;
    };

    // Helpers to resolve function parameters to template parameters
    struct PixelDrawingConfiguration {
        bool semi_transparency;
        uint8_t semi_transparency_mode;
        bool raw_texture;
        bool dithering;
        bool check_mask;
        bool set_mask;
    };

    template<typename Function>
    static void dispatch_pixel_drawing_configuration(bool semi_transparency, uint8_t semi_transparency_mode, bool raw_texture, bool dithering, bool check_mask, bool set_mask, Function&& function) {

        auto dispatch_set_mask = [&]<bool t_semi_transparency, uint8_t t_semi_transparency_mode, bool t_raw_texture, bool t_dithering, bool t_check_mask>() {
            if (set_mask) {
                std::forward<Function>(function).template operator()<PixelDrawingConfiguration {t_semi_transparency, t_semi_transparency_mode, t_raw_texture, t_dithering, t_check_mask, true}>();
            } else {
                std::forward<Function>(function).template operator()<PixelDrawingConfiguration {t_semi_transparency, t_semi_transparency_mode, t_raw_texture, t_dithering, t_check_mask, false}>();
            }
        };

        auto dispatch_check_mask = [&]<bool t_semi_transparency, uint8_t t_semi_transparency_mode, bool t_raw_texture, bool t_dithering>() {
            if (check_mask) {
                dispatch_set_mask.template operator()<t_semi_transparency, t_semi_transparency_mode, t_raw_texture, t_dithering, true>();
            } else {
                dispatch_set_mask.template operator()<t_semi_transparency, t_semi_transparency_mode, t_raw_texture, t_dithering, false>();
            }
        };

        auto dispatch_dithering = [&]<bool t_semi_transparency, uint8_t t_semi_transparency_mode, bool t_raw_texture>() {
            if (dithering) {
                dispatch_check_mask.template operator()<t_semi_transparency, t_semi_transparency_mode, t_raw_texture, true>();
            } else {
                dispatch_check_mask.template operator()<t_semi_transparency, t_semi_transparency_mode, t_raw_texture, false>();
            }
        };

        auto dispatch_raw_texture = [&]<bool t_semi_transparency, uint8_t t_semi_transparency_mode>() {
            if (raw_texture) {
                dispatch_dithering.template operator()<t_semi_transparency, t_semi_transparency_mode, true>();
            } else {
                dispatch_dithering.template operator()<t_semi_transparency, t_semi_transparency_mode, false>();
            }
        };

        auto dispatch_semi_transparency_mode = [&]<bool t_semi_transparency>() {
            if (semi_transparency_mode == 0) {
                dispatch_raw_texture.template operator()<t_semi_transparency, 0>();
            } else if (semi_transparency_mode == 1) {
                dispatch_raw_texture.template operator()<t_semi_transparency, 1>();
            } else if (semi_transparency_mode == 2) {
                dispatch_raw_texture.template operator()<t_semi_transparency, 2>();
            } else if (semi_transparency_mode == 3) {
                dispatch_raw_texture.template operator()<t_semi_transparency, 3>();
            }
        };

        if (semi_transparency) {
            dispatch_semi_transparency_mode.template operator()<true>();
        } else {
            dispatch_semi_transparency_mode.template operator()<false>();
        }
    }


    // Triangle drawing
    template<PixelDrawingConfiguration config, typename TriangleType>
    void draw_triangle(const TriangleType& t);
    template<PixelDrawingConfiguration config>
    void draw_triangle_pixel(const ShadedTriangle& t, int32_t x, int32_t y, double alpha, double beta, double gamma);
    template<PixelDrawingConfiguration config, typename TextureType>
    void draw_triangle_pixel(const ShadedTexturedTriangle<TextureType>& t, int32_t x, int32_t y, double alpha, double beta, double gamma);

    // Pixel drawing
    template<PixelDrawingConfiguration config>
    void draw_shaded_pixel(int32_t x, int32_t y, uint8_t r, uint8_t g, uint8_t b);
    template<PixelDrawingConfiguration config, typename TextureType>
    void draw_textured_pixel(int32_t x, int32_t y, const TextureType& texture, int32_t tx, int32_t ty, uint8_t r, uint8_t g, uint8_t b);

    // Helpers for semi-transparency and texture blending
    template<bool semi_transparency, uint8_t semi_transparency_mode>
    uint16_t handle_semi_transparency(int32_t x, int32_t y, uint16_t front);
    template<bool raw_texture, bool dithering>
    uint16_t handle_texture_blending(uint32_t x, uint32_t y, uint16_t texture, uint8_t r, uint8_t g, uint8_t b);
    template<bool dithering>
    uint16_t convert_24bit_to_15bit(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b);
};

}

#endif

