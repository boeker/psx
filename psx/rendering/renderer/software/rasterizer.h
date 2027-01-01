#pragma once

#include <cassert>
#include <cstdint>
#include <vector>

#include "gpu_config.h"
#include "vram.h"
#include "primitive.h"

namespace PSX::Rendering::Renderer::Software {

/*
 * GPU <-> Renderer (Emulation)
 */
class Rasterizer {
private:
    VRAM* vram;
    const GPUDrawingConfiguration* drawing_config;

public:
    Rasterizer();
    virtual ~Rasterizer();

    // Resets internal emulation state (and nothing else)
    void reset();

    void install_drawing_config(const GPUDrawingConfiguration* config) {
        drawing_config = config;
    }

    void install_vram(VRAM* vram) {
        this->vram = vram;
    }

    /*
     * Drawing
     */
    void fill_rectangle(uint32_t v, uint32_t c, uint32_t width, uint32_t height);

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
    // Literal class used to configure rendering at compile time
    struct PixelDrawingConfiguration {
        bool semi_transparency;
        uint8_t semi_transparency_mode;
        bool raw_texture;
        bool dithering;
        bool check_mask;
        bool set_mask;
    };

    // Rectangle drawing

    // Triangle drawing
    template<PixelDrawingConfiguration config, typename TriangleType>
    void draw_triangle(TriangleType& triangle);
    template<PixelDrawingConfiguration config>
    void draw_triangle_pixel(const MonochromeTriangle& triangle, int32_t x, int32_t y, double alpha, double beta, double gamma);
    template<PixelDrawingConfiguration config>
    void draw_triangle_pixel(const ShadedTriangle& triangle, int32_t x, int32_t y, double alpha, double beta, double gamma);
    template<PixelDrawingConfiguration config, typename TextureType>
    void draw_triangle_pixel(const ShadedTexturedTriangle<TextureType>& triangle, int32_t x, int32_t y, double alpha, double beta, double gamma);
    template<PixelDrawingConfiguration config, typename TextureType>
    void draw_triangle_pixel(const TexturedTriangle<TextureType>& triangle, int32_t x, int32_t y, double alpha, double beta, double gamma);

    // Line drawing
    template<PixelDrawingConfiguration config, typename LineType>
    void draw_line(LineType& l);
    template<PixelDrawingConfiguration config>
    void draw_line_pixel(const MonochromeLine& line, int32_t x, int32_t y, int32_t drawn, int32_t total);
    template<PixelDrawingConfiguration config>
    void draw_line_pixel(const ShadedLine& line, int32_t x, int32_t y, int32_t drawn, int32_t total);

    // Rectangle drawing
    template<PixelDrawingConfiguration config, typename RectangleType>
    void draw_rectangle(const RectangleType& rectangle);
    template<PixelDrawingConfiguration config>
    void draw_rectangle_pixel(const MonochromeRectangle& rectangle, int32_t x, int32_t y, int32_t top_left_x, int32_t top_left_y);
    template<PixelDrawingConfiguration config, typename TextureType>
    void draw_rectangle_pixel(const TexturedRectangle<TextureType>& rectangle, int32_t x, int32_t y, int32_t top_left_x, int32_t top_left_y);

    // Pixel drawing (used for triangles, lines, and rectangles)
    template<PixelDrawingConfiguration config>
    void draw_colored_pixel(int32_t x, int32_t y, uint8_t r, uint8_t g, uint8_t b);
    template<PixelDrawingConfiguration config, typename TextureType>
    void draw_textured_pixel(int32_t x, int32_t y, const TextureType& texture, int32_t tx, int32_t ty, uint8_t r, uint8_t g, uint8_t b);

    // Helpers for semi-transparency and texture blending
    template<uint8_t semi_transparency_mode>
    uint16_t apply_semi_transparency(uint16_t front, uint16_t back);
    Color blend_texture(uint16_t texel, uint8_t r, uint8_t g, uint8_t b);
    template<bool dithering>
    uint16_t convert_24bit_to_15bit(uint32_t x, uint32_t y, Color color);

    // Helpers to resolve function parameters to template parameters
    template<typename Function>
    static void dispatch_pixel_drawing_configuration(bool semi_transparency, uint8_t semi_transparency_mode, bool raw_texture, bool dithering, bool check_mask, bool set_mask, Function&& function);

};

}

