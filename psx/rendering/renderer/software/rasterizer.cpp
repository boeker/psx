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

namespace {

template<typename T>
T interpolate(double alpha, T a, double beta, T b, double gamma, T c) {
    return alpha * a + beta * b + gamma * c + 0.5;
}

int32_t twice_signed_triangle_area(int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t cx, int32_t cy) {
    return (by - ay) * (bx + ax) + (cy - by) * (cx + bx) + (ay - cy) * (ax + cx);
}

}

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
        draw_triangle<config, MonochromeTriangle>(
            MonochromeTriangle(Vertex(v1), Vertex(v2), Vertex(v3), Color(c))
        );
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
        draw_triangle<config, ShadedTriangle>(
            ShadedTriangle(Vertex(v1), Vertex(v2), Vertex(v3),
                           Color(c1), Color(c2), Color(c3))
        );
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
            draw_triangle<config, TexturedTriangle<TextureType>>(
                TexturedTriangle<TextureType>(Vertex(v1), Vertex(v2), Vertex(v3),
                                              Color(c),
                                              TextureCoordinate(tc1), TextureCoordinate(tc2), TextureCoordinate(tc3),
                                              texture)
            );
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
            draw_triangle<config, ShadedTexturedTriangle<TextureType>>(
                ShadedTexturedTriangle<TextureType>(Vertex(v1), Vertex(v2), Vertex(v3),
                                                    Color(c1), Color(c2), Color(c3),
                                                    TextureCoordinate(tc1), TextureCoordinate(tc2), TextureCoordinate(tc3),
                                                    texture)
            );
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
        draw_line<config, MonochromeLine>(MonochromeLine(Vertex(v1), Vertex(v2), Color(c)));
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
        draw_line<config, ShadedLine>(ShadedLine(Vertex(v1), Vertex(v2), Color(c1), Color(c2)));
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
        draw_rectangle<config, MonochromeRectangle>(
            MonochromeRectangle(Vertex(v), width, height, Color(c)));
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
            draw_rectangle<config, TexturedRectangle<TextureType>>(
                TexturedRectangle<TextureType>(Vertex(v), width, height,
                                               Color(c), TextureCoordinate(tc), texture));
        });
    });
}

template<Rasterizer::PixelDrawingConfiguration config, typename TriangleType>
void Rasterizer::draw_triangle(const TriangleType& t) {
    Vertex a(t.v1.x + drawing_config->drawing_offset_x, t.v1.y + drawing_config->drawing_offset_y);
    Vertex b(t.v2.x + drawing_config->drawing_offset_x, t.v2.y + drawing_config->drawing_offset_y);
    Vertex c(t.v3.x + drawing_config->drawing_offset_x, t.v3.y + drawing_config->drawing_offset_y);
    
    int32_t total_area = twice_signed_triangle_area(a.x, a.y, b.x, b.y, c.x, c.y);
    if (std::abs(total_area) <= 0) {
        return;
    }

    // Determine a bounding box
    int32_t min_x = std::min(a.x, std::min(b.x, c.x));
    int32_t min_y = std::min(a.y, std::min(b.y, c.y));
    int32_t max_x = std::max(a.x, std::max(b.x, c.x));
    int32_t max_y = std::max(a.y, std::max(b.y, c.y));

    for (int32_t x = std::max(min_x, (int32_t)drawing_config->drawing_area_top_left_x); x < std::min(max_x, (int)drawing_config->drawing_area_bot_right_x + 1); ++x) {
        for (int32_t y = std::max(min_y, (int32_t)drawing_config->drawing_area_top_left_y); y < std::min(max_y, (int32_t)drawing_config->drawing_area_bot_right_y + 1); ++y) {
            double alpha = static_cast<double>(twice_signed_triangle_area(x, y, b.x, b.y, c.x, c.y)) / total_area;
            double beta = static_cast<double>(twice_signed_triangle_area(x, y, c.x, c.y, a.x, a.y)) / total_area;
            double gamma = static_cast<double>(twice_signed_triangle_area(x, y, a.x, a.y, b.x, b.y)) / total_area;

            if (alpha < 0 || beta < 0 || gamma < 0) {
                continue;
            }

            draw_triangle_pixel<config>(t, x, y, alpha, beta, gamma);
        }
    }
}

template<Rasterizer::PixelDrawingConfiguration config>
void Rasterizer::draw_triangle_pixel(const MonochromeTriangle& t, int32_t x, int32_t y, double alpha, double beta, double gamma) {
    draw_colored_pixel<config>(x, y, t.c.r, t.c.g, t.c.b);
}

template<Rasterizer::PixelDrawingConfiguration config>
void Rasterizer::draw_triangle_pixel(const ShadedTriangle& t, int32_t x, int32_t y, double alpha, double beta, double gamma) {
    uint32_t r = interpolate(alpha, t.c1.r, beta, t.c2.r, gamma, t.c3.r);
    uint32_t g = interpolate(alpha, t.c1.g, beta, t.c2.g, gamma, t.c3.g);
    uint32_t b = interpolate(alpha, t.c1.b, beta, t.c2.b, gamma, t.c3.b);

    draw_colored_pixel<config>(x, y, r, g, b);
}

template<Rasterizer::PixelDrawingConfiguration config, typename TextureType>
void Rasterizer::draw_triangle_pixel(const ShadedTexturedTriangle<TextureType>& t, int32_t x, int32_t y, double alpha, double beta, double gamma) {
    uint32_t r = interpolate(alpha, t.c1.r, beta, t.c2.r, gamma, t.c3.r);
    uint32_t g = interpolate(alpha, t.c1.g, beta, t.c2.g, gamma, t.c3.g);
    uint32_t b = interpolate(alpha, t.c1.b, beta, t.c2.b, gamma, t.c3.b);

    int32_t tx = interpolate(alpha, t.tc1.x, beta, t.tc2.x, gamma, t.tc3.x);
    int32_t ty = interpolate(alpha, t.tc1.y, beta, t.tc2.y, gamma, t.tc3.y);

    draw_textured_pixel<config, TextureType>(x, y, t.texture, tx, ty, r, g, b);
}

template<Rasterizer::PixelDrawingConfiguration config, typename TextureType>
void Rasterizer::draw_triangle_pixel(const TexturedTriangle<TextureType>& t, int32_t x, int32_t y, double alpha, double beta, double gamma) {
    int32_t tx = interpolate(alpha, t.tc1.x, beta, t.tc2.x, gamma, t.tc3.x);
    int32_t ty = interpolate(alpha, t.tc1.y, beta, t.tc2.y, gamma, t.tc3.y);

    draw_textured_pixel<config, TextureType>(x, y, t.texture, tx, ty, t.c.r, t.c.g, t.c.b);
}

template<Rasterizer::PixelDrawingConfiguration config, typename LineType>
void Rasterizer::draw_line(const LineType& line) {
    int32_t v1_x = line.v1.x + drawing_config->drawing_offset_x;
    int32_t v1_y = line.v1.y + drawing_config->drawing_offset_y;
    int32_t v2_x = line.v2.x + drawing_config->drawing_offset_x;
    int32_t v2_y = line.v2.y + drawing_config->drawing_offset_y;

    // TODO: Also swap color
    // TODO: Respect drawing area

    if (v1_x == v2_x && v1_y == v2_y) { // Single pixel
        draw_line_pixel<config>(line, v1_x, v2_x, 0, 1);

    } else if (std::abs(v1_x - v2_x) > std::abs(v1_y - v2_y)) {
        // Draw in x-direction to have slope <= 1
        int32_t left_x, left_y, right_x, right_y;
        if (v1_x < v2_x) {
            left_x = v1_x;
            left_y = v1_y;
            right_x = v2_x;
            right_y = v2_y;
        } else {
            left_x = v2_x;
            left_y = v2_y;
            right_x = v1_x;
            right_y = v1_y;
        }
        double m = static_cast<double>(right_y - left_y)/static_cast<double>(right_x - left_x);
        int32_t length = right_x - left_x; // >= 1 since abs(x diff.) > abs(y diff.) >= 0

        int32_t from_x = std::max(left_x, (int32_t)drawing_config->drawing_area_top_left_x);
        int32_t to_x = std::min(right_x, (int32_t)drawing_config->drawing_area_bot_right_x);

        double y = left_y + m * (from_x - left_x);
        for (int32_t x = from_x; x <= to_x; ++x) {
            int32_t rounded_y = y + 0.5;

            if (rounded_y >= drawing_config->drawing_area_top_left_y
                && rounded_y <= drawing_config->drawing_area_bot_right_y) {
                draw_line_pixel<config>(line, x, rounded_y, x - left_x, length);
            }

            y += m;
        }

    } else {
        // Draw in y-direction to have slope <= 1
        int32_t top_x, top_y, bot_x, bot_y;
        if (v1_y < v2_y) {
            bot_x = v2_x;
            bot_y = v2_y;
            top_x = v1_x;
            top_y = v1_y;
        } else {
            bot_x = v1_x;
            bot_y = v1_y;
            top_x = v2_x;
            top_y = v2_y;
        }
        double m = static_cast<double>(bot_x - top_x)/static_cast<double>(bot_y - top_y);
        int32_t length = bot_y - top_y; // >= 1 since abs(y diff.) >= abs(x diff.) and not both 0

        int32_t from_y = std::max(top_y, (int32_t)drawing_config->drawing_area_top_left_y);
        int32_t to_y = std::min(bot_y, (int32_t)drawing_config->drawing_area_bot_right_y);

        double x = top_x + m * (from_y - top_y);
        for (int32_t y = from_y; y <= to_y; ++y) {
            int32_t rounded_x = x + 0.5;

            if (rounded_x >= drawing_config->drawing_area_top_left_x
                && rounded_x <= drawing_config->drawing_area_bot_right_x) {
                draw_line_pixel<config>(line, rounded_x, y, y - top_y, length);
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
    uint32_t r = ((max_pixel - cur_pixel) * line.c1.r + cur_pixel * line.c2.r) / max_pixel;
    uint32_t g = ((max_pixel - cur_pixel) * line.c1.g + cur_pixel * line.c2.g) / max_pixel;
    uint32_t b = ((max_pixel - cur_pixel) * line.c1.b + cur_pixel * line.c2.b) / max_pixel;

    draw_colored_pixel<config>(x, y, r, g, b);
}

template<Rasterizer::PixelDrawingConfiguration config, typename RectangleType>
void Rasterizer::draw_rectangle(const RectangleType& rectangle) {
    int32_t top_left_x = rectangle.v.x + drawing_config->drawing_offset_x;
    int32_t top_left_y = rectangle.v.y + drawing_config->drawing_offset_y;

    int32_t from_y = std::max(top_left_y, (int32_t)drawing_config->drawing_area_top_left_y);
    int32_t to_y = std::min(top_left_y + rectangle.h, (int32_t)drawing_config->drawing_area_bot_right_y + 1);

    int32_t from_x = std::max(top_left_x, (int32_t)drawing_config->drawing_area_top_left_x);
    int32_t to_x = std::min(top_left_x + rectangle.w, (int32_t)drawing_config->drawing_area_bot_right_x + 1);
    
    for (int32_t y = from_y; y < to_y; ++y) {
        for (int32_t x = from_x; x < to_x; ++x) {
            draw_rectangle_pixel<config>(rectangle, x, y, top_left_x, top_left_y);
        }
    }
}

template<Rasterizer::PixelDrawingConfiguration config>
void Rasterizer::draw_rectangle_pixel(const MonochromeRectangle& rectangle, int32_t x, int32_t y, int32_t top_left_x, int32_t top_left_y) {
    draw_colored_pixel<config>(x, y, rectangle.c.r, rectangle.c.g, rectangle.c.b);
}

template<Rasterizer::PixelDrawingConfiguration config, typename TextureType>
void Rasterizer::draw_rectangle_pixel(const TexturedRectangle<TextureType>& rectangle, int32_t x, int32_t y, int32_t top_left_x, int32_t top_left_y) {
    int32_t tx = rectangle.tc.x + (x - top_left_x);
    int32_t ty = rectangle.tc.y + (y - top_left_y);

    draw_textured_pixel<config, TextureType>(x, y, rectangle.texture, tx, ty,
                                             rectangle.c.r, rectangle.c.g, rectangle.c.b);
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

