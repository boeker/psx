#include "rasterizer.h"

#include <cmath>
#include <cstring>
#include <format>
#include <iostream>

#include "util/bit.h"
#include "util/log.h"
#include "texture.h"

/*
 * Not implemented:
 * - textured_rectangle_x/y_flip
 * - drawing_to_display_area_allowed
 * - texture_disable
 *
 * TODOs:
 * - include last x for rectangles and lines
 */

using namespace util;

namespace PSX::Rendering::Renderer::Software {

Rasterizer::Rasterizer() {
    reset();
}

Rasterizer::~Rasterizer() {
}

void Rasterizer::reset() {
}

void Rasterizer::fill_rectangle(uint32_t v, uint32_t c, uint32_t width, uint32_t height) {
    uint32_t x = v & 0x0000'FFFF;
    uint32_t y = (v >> 16) & 0x0000'FFFF;
    uint16_t col = ((c >> 3) << 0) | ((c >> 11) << 5) | ((c >> 19) << 10);

    for (uint32_t i = x; i < x + width; ++i) {
        for (uint32_t j = y; j < y + height; ++j) {
            vram->write<false, false>(i, j, col); // Fill command ignores mask!
        }
    }
}

void Rasterizer::draw_triangle(uint32_t v1, uint32_t v2, uint32_t v3, uint32_t c,
                               bool semi_transparency) {
    dispatch_pixel_drawing_configuration(semi_transparency,
                                         drawing_config->semi_transparency_mode,
                                         false, // No texture, so no raw texture
                                         drawing_config->dithering,
                                         drawing_config->check_mask,
                                         drawing_config->set_mask,
                                         [&]<PixelDrawingConfiguration config>() -> void {
        MonochromeTriangle triangle {
            Vertex(v1), Vertex(v2), Vertex(v3), Color(c)
        };
        draw_triangle<config, MonochromeTriangle>(triangle);
    });
}

void Rasterizer::draw_shaded_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                                      uint32_t c1, uint32_t c2, uint32_t c3,
                                      bool semi_transparency) {
    dispatch_pixel_drawing_configuration(semi_transparency,
                                         drawing_config->semi_transparency_mode,
                                         false, // No texture, so no raw texture
                                         drawing_config->dithering,
                                         drawing_config->check_mask,
                                         drawing_config->set_mask,
                                         [&]<PixelDrawingConfiguration config>() -> void {
        ShadedTriangle triangle {
            ColoredVertex(v1, c1), ColoredVertex(v2, c2), ColoredVertex(v3, c3)
        };
        draw_triangle<config, ShadedTriangle>(triangle);
    });
}

void Rasterizer::draw_textured_triangle(uint32_t v1, uint32_t v2, uint32_t v3, uint32_t c,
                                        uint16_t tc1, uint16_t tc2, uint16_t tc3,
                                        uint16_t palette,
                                        bool raw_texture, bool semi_transparency) {
    TextureFactory::dispatch_texture(*vram, palette, *drawing_config,
                                     [&]<typename TextureType>(TextureType&& texture) -> void {
        dispatch_pixel_drawing_configuration(semi_transparency,
                                             drawing_config->semi_transparency_mode,
                                             raw_texture,
                                             drawing_config->dithering,
                                             drawing_config->check_mask,
                                             drawing_config->set_mask,
                                             [&]<PixelDrawingConfiguration config>() -> void {
            TexturedTriangle<TextureType> triangle {
                TexturedVertex(v1, tc1), TexturedVertex(v2, tc2), TexturedVertex(v3, tc3),
                Color(c),
                texture
            };
            draw_triangle<config, TexturedTriangle<TextureType>>(triangle);
        });
    });
}

void Rasterizer::draw_shaded_textured_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                                               uint32_t c1, uint32_t c2, uint32_t c3,
                                               uint16_t tc1, uint16_t tc2, uint16_t tc3,
                                               uint16_t palette,
                                               bool raw_texture, bool semi_transparency) {
    TextureFactory::dispatch_texture(*vram, palette, *drawing_config,
                                     [&]<typename TextureType>(TextureType&& texture) -> void {
        dispatch_pixel_drawing_configuration(semi_transparency,
                                             drawing_config->semi_transparency_mode,
                                             raw_texture,
                                             drawing_config->dithering,
                                             drawing_config->check_mask,
                                             drawing_config->set_mask,
                                             [&]<PixelDrawingConfiguration config>() -> void {
            ShadedTexturedTriangle<TextureType> triangle {
                ColoredTexturedVertex(v1, c1, tc1),
                ColoredTexturedVertex(v2, c2, tc2),
                ColoredTexturedVertex(v3, c3, tc3),
                texture
            };
            draw_triangle<config, ShadedTexturedTriangle<TextureType>>(triangle);
        });
    });
}

void Rasterizer::draw_line(uint32_t v1, uint32_t v2, uint32_t c, bool semi_transparency) {
    dispatch_pixel_drawing_configuration(semi_transparency,
                                         drawing_config->semi_transparency_mode,
                                         false, // No texture, so no raw texture
                                         drawing_config->dithering,
                                         drawing_config->check_mask,
                                         drawing_config->set_mask,
                                         [&]<PixelDrawingConfiguration config>() -> void {
        MonochromeLine line {
            Vertex(v1), Vertex(v2), Color(c)
        };
        draw_line<config, MonochromeLine>(line);
    });
}

void Rasterizer::draw_shaded_line(uint32_t v1, uint32_t v2,
                                        uint32_t c1, uint32_t c2,
                                        bool semi_transparency) {
    dispatch_pixel_drawing_configuration(semi_transparency,
                                         drawing_config->semi_transparency_mode,
                                         false, // No texture, so no raw texture
                                         drawing_config->dithering,
                                         drawing_config->check_mask,
                                         drawing_config->set_mask,
                                         [&]<PixelDrawingConfiguration config>() -> void {
        ShadedLine line {
            ColoredVertex(v1, c1), ColoredVertex(v2, c2)
        };
        draw_line<config, ShadedLine>(line);
    });
}

void Rasterizer::draw_rectangle(uint32_t v, uint16_t width, uint16_t height, uint32_t c,
                                      bool semi_transparency) {
    dispatch_pixel_drawing_configuration(semi_transparency,
                                         drawing_config->semi_transparency_mode,
                                         false, // No texture, so no raw texture
                                         false, // Rectangles are never dithered!
                                         drawing_config->check_mask,
                                         drawing_config->set_mask,
                                         [&]<PixelDrawingConfiguration config>() -> void {
        MonochromeRectangle rectangle {
            ColoredVertex(v, c), width, height
        };
        draw_rectangle<config, MonochromeRectangle>(rectangle);
    });

}

void Rasterizer::draw_textured_rectangle(uint32_t v, uint16_t width, uint16_t height,
                                               uint32_t c, uint16_t tc,
                                               uint16_t palette,
                                               bool raw_texture, bool semi_transparency) {
    TextureFactory::dispatch_texture(*vram, palette, *drawing_config,
                                     [&]<typename TextureType>(TextureType&& texture) -> void {
        dispatch_pixel_drawing_configuration(semi_transparency,
                                             drawing_config->semi_transparency_mode,
                                             raw_texture,
                                             false, // Rectangles are never dithered!
                                             drawing_config->check_mask,
                                             drawing_config->set_mask,
                                             [&]<PixelDrawingConfiguration config>() -> void {
            TexturedRectangle<TextureType> rectangle {
                ColoredTexturedVertex(v, c, tc), width, height, texture
            };
            draw_rectangle<config, TexturedRectangle<TextureType>>(rectangle);
        });
    });
}

namespace {

int32_t twice_signed_triangle_area(int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t cx, int32_t cy) {
    return (by - ay) * (bx + ax) + (cy - by) * (cx + bx) + (ay - cy) * (ax + cx);
}

}

template<Rasterizer::PixelDrawingConfiguration config, typename TriangleType>
void Rasterizer::draw_triangle(TriangleType& triangle) {
    auto& v1 = triangle.v1;
    auto& v2 = triangle.v2;
    auto& v3 = triangle.v3;
    
    v1.x += drawing_config->drawing_offset_x;
    v2.x += drawing_config->drawing_offset_x;
    v3.x += drawing_config->drawing_offset_x;
    v1.y += drawing_config->drawing_offset_y;
    v2.y += drawing_config->drawing_offset_y;
    v3.y += drawing_config->drawing_offset_y;

    int32_t total_area = twice_signed_triangle_area(v1.x, v1.y, v2.x, v2.y, v3.x, v3.y);
    if (std::abs(total_area) <= 0) {
        return;
    }

    // Determine a bounding box
    int16_t min_x = std::min(v1.x, std::min(v2.x, v3.x));
    int16_t min_y = std::min(v1.y, std::min(v2.y, v3.y));
    int16_t max_x = std::max(v1.x, std::max(v2.x, v3.x));
    int16_t max_y = std::max(v1.y, std::max(v2.y, v3.y));

    int16_t from_y = std::max(min_y, (int16_t)drawing_config->drawing_area_top_left_y);
    int16_t to_y = std::min(max_y, (int16_t)(drawing_config->drawing_area_bot_right_y + 1));
    int16_t from_x = std::max(min_x, (int16_t)drawing_config->drawing_area_top_left_x);
    int16_t to_x = std::min(max_x, (int16_t)(drawing_config->drawing_area_bot_right_x + 1));

    for (int16_t y = from_y; y < to_y; ++y) {
        for (int16_t x = from_x; x < to_x; ++x) {
            double alpha = static_cast<double>(twice_signed_triangle_area(x, y, v2.x, v2.y, v3.x, v3.y)) / total_area;
            double beta = static_cast<double>(twice_signed_triangle_area(x, y, v3.x, v3.y, v1.x, v1.y)) / total_area;
            double gamma = static_cast<double>(twice_signed_triangle_area(x, y, v1.x, v1.y, v2.x, v2.y)) / total_area;

            if (alpha < 0 || beta < 0 || gamma < 0) {
                continue;
            }

            draw_triangle_pixel<config>(triangle, x, y, alpha, beta, gamma);
        }
    }
}

namespace {

template<typename T>
T interpolate(double alpha, T a, double beta, T b, double gamma, T c) {
    return alpha * a + beta * b + gamma * c + 0.5;
}

}

template<Rasterizer::PixelDrawingConfiguration config>
void Rasterizer::draw_triangle_pixel(const MonochromeTriangle& triangle, int32_t x, int32_t y, double alpha, double beta, double gamma) {
    draw_colored_pixel<config>(x, y, triangle.c.r, triangle.c.g, triangle.c.b);
}

template<Rasterizer::PixelDrawingConfiguration config>
void Rasterizer::draw_triangle_pixel(const ShadedTriangle& triangle, int32_t x, int32_t y, double alpha, double beta, double gamma) {
    uint32_t r = interpolate(alpha, triangle.v1.c.r, beta, triangle.v2.c.r, gamma, triangle.v3.c.r);
    uint32_t g = interpolate(alpha, triangle.v1.c.g, beta, triangle.v2.c.g, gamma, triangle.v3.c.g);
    uint32_t b = interpolate(alpha, triangle.v1.c.b, beta, triangle.v2.c.b, gamma, triangle.v3.c.b);

    draw_colored_pixel<config>(x, y, r, g, b);
}

template<Rasterizer::PixelDrawingConfiguration config, typename TextureType>
void Rasterizer::draw_triangle_pixel(const ShadedTexturedTriangle<TextureType>& triangle, int32_t x, int32_t y, double alpha, double beta, double gamma) {
    uint32_t r = interpolate(alpha, triangle.v1.c.r, beta, triangle.v2.c.r, gamma, triangle.v3.c.r);
    uint32_t g = interpolate(alpha, triangle.v1.c.g, beta, triangle.v2.c.g, gamma, triangle.v3.c.g);
    uint32_t b = interpolate(alpha, triangle.v1.c.b, beta, triangle.v2.c.b, gamma, triangle.v3.c.b);

    int32_t tx = interpolate(alpha, triangle.v1.tc.x, beta, triangle.v2.tc.x, gamma, triangle.v3.tc.x);
    int32_t ty = interpolate(alpha, triangle.v1.tc.y, beta, triangle.v2.tc.y, gamma, triangle.v3.tc.y);

    draw_textured_pixel<config, TextureType>(x, y, triangle.texture, tx, ty, r, g, b);
}

template<Rasterizer::PixelDrawingConfiguration config, typename TextureType>
void Rasterizer::draw_triangle_pixel(const TexturedTriangle<TextureType>& triangle, int32_t x, int32_t y, double alpha, double beta, double gamma) {
    int32_t tx = interpolate(alpha, triangle.v1.tc.x, beta, triangle.v2.tc.x, gamma, triangle.v3.tc.x);
    int32_t ty = interpolate(alpha, triangle.v1.tc.y, beta, triangle.v2.tc.y, gamma, triangle.v3.tc.y);

    draw_textured_pixel<config, TextureType>(x, y, triangle.texture, tx, ty, triangle.c.r, triangle.c.g, triangle.c.b);
}

template<Rasterizer::PixelDrawingConfiguration config, typename LineType>
void Rasterizer::draw_line(LineType& line) {
    auto& v1 = line.v1;
    auto& v2 = line.v2;

    v1.x += drawing_config->drawing_offset_x;
    v2.x += drawing_config->drawing_offset_x;
    v1.y += drawing_config->drawing_offset_y;
    v2.y += drawing_config->drawing_offset_y;

    if (v1.x == v2.x && v1.y == v2.y) { // Single pixel
        draw_line_pixel<config>(line, v1.x, v2.x, 0, 1);

    } else if (std::abs(v1.x - v2.x) > std::abs(v1.y - v2.y)) {
        // Draw in x-direction to have slope <= 1
        if (v1.x > v2.x) {
            std::swap(v1, v2);
        }
        // Now, v1 is left and v2 is right
        int16_t length = v2.x - v1.x; // >= 1 since abs(x diff.) > abs(y diff.) >= 0

        int16_t from_x = std::max(v1.x, (int16_t)drawing_config->drawing_area_top_left_x);
        int16_t to_x = std::min(v2.x, (int16_t)drawing_config->drawing_area_bot_right_x);

        double m = static_cast<double>(v2.y - v1.y) / static_cast<double>(v2.x - v1.x);
        double y = v1.y + m * (from_x - v1.x);
        for (int16_t x = from_x; x <= to_x; ++x) {
            int16_t rounded_y = y + 0.5;

            if (rounded_y >= drawing_config->drawing_area_top_left_y
                && rounded_y <= drawing_config->drawing_area_bot_right_y) {
                draw_line_pixel<config>(line, x, rounded_y, x - v1.x, length);
            }

            y += m;
        }

    } else {
        // Draw in y-direction to have slope <= 1
        if (line.v1.y > line.v2.y) {
            std::swap(line.v1, line.v2);
        }
        // Now, v1 is at the top (lower value) and v2 is at the bottom (higher value)
        int16_t length = v2.y - v1.y; // >= 1 since abs(y diff.) >= abs(x diff.) and not both 0

        int16_t from_y = std::max(v1.y, (int16_t)drawing_config->drawing_area_top_left_y);
        int16_t to_y = std::min(v2.y, (int16_t)drawing_config->drawing_area_bot_right_y);

        double m = static_cast<double>(v2.x - v1.x) / static_cast<double>(v2.y - v1.y);
        double x = v1.x + m * (from_y - v1.y);
        for (int16_t y = from_y; y <= to_y; ++y) {
            int16_t rounded_x = x + 0.5;

            if (rounded_x >= drawing_config->drawing_area_top_left_x
                && rounded_x <= drawing_config->drawing_area_bot_right_x) {
                draw_line_pixel<config>(line, rounded_x, y, y - v1.y, length);
            }

            x += m;
        }
    }

}

template<Rasterizer::PixelDrawingConfiguration config>
void Rasterizer::draw_line_pixel(const MonochromeLine& line, int32_t x, int32_t y, int32_t cur_pixel, int32_t max_pixel) {
    draw_colored_pixel<config>(x, y, line.c.r, line.c.g, line.c.b);
}

template<Rasterizer::PixelDrawingConfiguration config>
void Rasterizer::draw_line_pixel(const ShadedLine& line, int32_t x, int32_t y, int32_t cur_pixel, int32_t max_pixel) {
    uint32_t r = ((max_pixel - cur_pixel) * line.v1.c.r + cur_pixel * line.v2.c.r) / max_pixel;
    uint32_t g = ((max_pixel - cur_pixel) * line.v1.c.g + cur_pixel * line.v2.c.g) / max_pixel;
    uint32_t b = ((max_pixel - cur_pixel) * line.v1.c.b + cur_pixel * line.v2.c.b) / max_pixel;

    draw_colored_pixel<config>(x, y, r, g, b);
}

template<Rasterizer::PixelDrawingConfiguration config, typename RectangleType>
void Rasterizer::draw_rectangle(RectangleType& rectangle) {
    auto& v = rectangle.v;
    auto width = rectangle.w;
    auto height = rectangle.h;

    v.x += drawing_config->drawing_offset_x;
    v.y += drawing_config->drawing_offset_y;

    int16_t from_y = std::max(v.y, (int16_t)drawing_config->drawing_area_top_left_y);
    int16_t to_y = std::min(v.y + height, (int16_t)drawing_config->drawing_area_bot_right_y + 1);
    int16_t from_x = std::max(v.x, (int16_t)drawing_config->drawing_area_top_left_x);
    int16_t to_x = std::min(v.x + width, (int16_t)drawing_config->drawing_area_bot_right_x + 1);
    
    for (int16_t y = from_y; y < to_y; ++y) {
        for (int16_t x = from_x; x < to_x; ++x) {
            draw_rectangle_pixel<config>(rectangle, x, y, v.x, v.y);
        }
    }
}

template<Rasterizer::PixelDrawingConfiguration config>
void Rasterizer::draw_rectangle_pixel(const MonochromeRectangle& rectangle, int32_t x, int32_t y, int32_t top_left_x, int32_t top_left_y) {
    draw_colored_pixel<config>(x, y, rectangle.v.c.r, rectangle.v.c.g, rectangle.v.c.b);
}

template<Rasterizer::PixelDrawingConfiguration config, typename TextureType>
void Rasterizer::draw_rectangle_pixel(const TexturedRectangle<TextureType>& rectangle, int32_t x, int32_t y, int32_t top_left_x, int32_t top_left_y) {
    int32_t tx = rectangle.v.tc.x + (x - top_left_x);
    int32_t ty = rectangle.v.tc.y + (y - top_left_y);

    draw_textured_pixel<config, TextureType>(x, y, rectangle.texture, tx, ty,
                                             rectangle.v.c.r, rectangle.v.c.g, rectangle.v.c.b);
}

template<Rasterizer::PixelDrawingConfiguration config>
void Rasterizer::draw_colored_pixel(int32_t x, int32_t y, uint8_t r, uint8_t g, uint8_t b) {
    uint16_t color = convert_24bit_to_15bit<config.dithering>(x, y, Color {r, g, b});

    // Always perform semi-transparency (if enabled)
    if constexpr (config.semi_transparency) {
        color = apply_semi_transparency<config.semi_transparency_mode>(color, vram->read(x, y));
    }

    vram->write<config.check_mask, config.set_mask>(x, y, color);
}

template<Rasterizer::PixelDrawingConfiguration config, typename TextureType>
void Rasterizer::draw_textured_pixel(int32_t x, int32_t y, const TextureType& texture, int32_t tx, int32_t ty, uint8_t r, uint8_t g, uint8_t b) {
    uint16_t texel = texture.get_texel(tx, ty);
    bool semi_transparent = texel & 0x8000;

    if (texel) { // Texture color 0x0000 is always completely transparent
        if constexpr (!config.raw_texture) {
            texel = convert_24bit_to_15bit<config.dithering>(x, y, blend_texture(texel, r, g, b));
        }

        if constexpr (config.semi_transparency) {
            // Apply semi-transparency only if texel is semi-transparent
            if (semi_transparent) {
                texel = apply_semi_transparency<config.semi_transparency_mode>(texel, vram->read(x, y));
            }
        }

        vram->write<config.check_mask, config.set_mask>(x, y, texel | (semi_transparent ? 0x8000 : 0x0000));
    }
}

template<uint8_t semi_transparency_mode>
uint16_t Rasterizer::apply_semi_transparency(uint16_t front, uint16_t back) {
    uint8_t front_r = (front >> 0) & 0x1F;
    uint8_t front_g = (front >> 5) & 0x1F;
    uint8_t front_b = (front >> 10) & 0x1F;

    uint8_t back_r = (back >> 0) & 0x1F;
    uint8_t back_g = (back >> 5) & 0x1F;
    uint8_t back_b = (back >> 10) & 0x1F;

    int16_t r;
    int16_t g;
    int16_t b;
    if constexpr (semi_transparency_mode == 0) {
        r = std::min(back_r / 2 + front_r / 2, 0x1F);
        g = std::min(back_g / 2 + front_g / 2, 0x1F);
        b = std::min(back_b / 2 + front_b / 2, 0x1F);
    } else if constexpr (semi_transparency_mode == 1) {
        r = std::min(back_r + front_r, 0x1F);
        g = std::min(back_g + front_g, 0x1F);
        b = std::min(back_b + front_b, 0x1F);
    } else if constexpr (semi_transparency_mode == 2) {
        r = std::max(static_cast<int16_t>(back_r) - front_r, 0);
        g = std::max(static_cast<int16_t>(back_g) - front_g, 0);
        b = std::max(static_cast<int16_t>(back_b) - front_b, 0);
    } else {
        r = std::min(back_r + front_r / 4, 0x1F);
        g = std::min(back_g + front_g / 4, 0x1F);
        b = std::min(back_b + front_b / 4, 0x1F);
    }

    return (r << 0) | (g << 5) | (b << 10);
}

Color Rasterizer::blend_texture(uint16_t texel, uint8_t r, uint8_t g, uint8_t b) {
    uint8_t texel_r = (texel >> 0) & 0x1F;
    uint8_t texel_g = (texel >> 5) & 0x1F;
    uint8_t texel_b = (texel >> 10) & 0x1F;

    // 8-bit color channels are blended as follows: (texel * color) / 128
    return Color {
        static_cast<uint8_t>(std::min(((texel_r << 3) * static_cast<uint32_t>(r)) / 0x80, 0xFFU)),
        static_cast<uint8_t>(std::min(((texel_g << 3) * static_cast<uint32_t>(g)) / 0x80, 0xFFU)),
        static_cast<uint8_t>(std::min(((texel_b << 3) * static_cast<uint32_t>(b)) / 0x80, 0xFFU))
    };
}

template<bool dithering>
uint16_t Rasterizer::convert_24bit_to_15bit(uint32_t x, uint32_t y, Color color) {
    if constexpr (dithering) {
        constexpr int32_t dithering_table[4][4] = {
            { -4, +0, -3, +1 },
            { +2, -2, +3, -1 },
            { -3, +1, -4, +0 },
            { +3, -1, +2, -2 }
        };

        color.r = std::max(std::min(color.r + dithering_table[x % 4][y % 4], 0xFF), 0x00);
        color.g = std::max(std::min(color.g + dithering_table[x % 4][y % 4], 0xFF), 0x00);
        color.b = std::max(std::min(color.b + dithering_table[x % 4][y % 4], 0xFF), 0x00);
    }

    return ((color.r >> 3) << 0) | ((color.g >> 3) << 5) | ((color.b >> 3) << 10);
}

template<typename Function>
void Rasterizer::dispatch_pixel_drawing_configuration(bool semi_transparency, uint8_t semi_transparency_mode, bool raw_texture, bool dithering, bool check_mask, bool set_mask, Function&& function) {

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

}

