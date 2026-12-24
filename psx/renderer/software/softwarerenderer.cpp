#include "softwarerenderer.h"

#include <glad/glad.h>
#include <cmath>
#include <cstring>
#include <format>
#include <iostream>

#include "renderer/screen.h"
#include "util/log.h"
#include "gl.h"

using namespace util;

namespace {

int16_t vx(uint32_t v) {
    return Bit::extendSign11To16(v & 0x000007FF);
}

int16_t vy(uint32_t v) {
    return Bit::extendSign11To16((v >> 16) & 0x000007FF);
}

uint8_t tcx(uint16_t tc) {
    return tc;
}

uint8_t tcy(uint16_t tc) {
    return tc >> 8;
}

template<typename T>
T interpolate(double alpha, T a, double beta, T b, double gamma, T c) {
    return alpha * a + beta * b + gamma * c + 0.5;
}

int32_t twice_signed_triangle_area(int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t cx, int32_t cy) {
    return (by - ay) * (bx + ax) + (cy - by) * (cx + bx) + (ay - cy) * (ax + cx);
}

}

namespace PSX {

SoftwareRenderer::SoftwareRenderer(Screen *screen, Screen *vramViewer)
    : screen(screen), vramViewer(vramViewer) {
    reset();
}

SoftwareRenderer::~SoftwareRenderer() {
}

void SoftwareRenderer::installVRAMViewer(Screen *vramViewer) {
    this->vramViewer = vramViewer;
}


void SoftwareRenderer::initialize() {
    glCheckError();

    // store VRAM in a texture
    glGenFramebuffers(1, &vramFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, vramFramebuffer);

    glCheckError();

    // texture attachment
    glGenTextures(1, &vramTexture);
    glBindTexture(GL_TEXTURE_2D, vramTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1024, 512, 0, GL_RGBA,  GL_UNSIGNED_SHORT_1_5_5_5_REV, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, vramTexture, 0);

    glCheckError();

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        std::cout << "ERROR::FRAMEBUFFER:: Framebuffer is not complete!" << std::endl;

    // store screen in a separate texture
    glGenFramebuffers(1, &screenFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, screenFramebuffer);

    glCheckError();

    // texture attachment
    glGenTextures(1, &screenTexture);
    glBindTexture(GL_TEXTURE_2D, screenTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1024, 512, 0, GL_RGBA,  GL_UNSIGNED_SHORT_1_5_5_5_REV, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, screenTexture, 0);

    glCheckError();

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        std::cout << "ERROR::FRAMEBUFFER:: Framebuffer is not complete!" << std::endl;

    // bind default framebuffer
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    glCheckError();
}

void SoftwareRenderer::swapBuffers() {
    // upload vram to texture
    glBindTexture(GL_TEXTURE_2D, screenTexture);
    if (display_area_24_bit) {
    //if (true) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 682, 512, GL_RGB,  GL_UNSIGNED_BYTE, vram.get());
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1024, 512, GL_RGBA,  GL_UNSIGNED_SHORT_1_5_5_5_REV, vram.get());
    }

    // compute viewport coordinates from window size
    computeViewport();

    // screen window
    screen->makeContextCurrent();

    // set new viewport
    glViewport(viewportX, viewportY, viewportWidth, viewportHeight);

    // blit screen framebuffer to default framebuffer
    glBindFramebuffer(GL_READ_FRAMEBUFFER, screenFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    //glBlitFramebuffer(0, 0, 1024, 512,
    glBlitFramebuffer(display_area_top_left_x, display_area_top_left_y, display_area_top_left_x + display_area_width, display_area_top_left_y + display_area_height,
                      //viewportX, viewportY, viewportX + viewportWidth, viewportY + viewportHeight,
                      viewportX, viewportY + viewportHeight, viewportX + viewportWidth, viewportY, // flip texture along y-axis
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glCheckError();

    // swap buffers
    screen->swapBuffers();

    if (vramViewer && vramViewer->isVisible()) {
        glBindTexture(GL_TEXTURE_2D, vramTexture);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1024, 512, GL_RGBA,  GL_UNSIGNED_SHORT_1_5_5_5_REV, vram.get());
        glCheckError();

        computeVRAMViewport();

        // VRAM-viewer window
        vramViewer->makeContextCurrent();

        // set new viewport
        glViewport(0, 0, 1024, 512);

        // blit vram framebuffer to default framebuffer
        glBindFramebuffer(GL_READ_FRAMEBUFFER, vramFramebuffer);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBlitFramebuffer(0, 0, 1024, 512,
                          //viewportX, viewportY, viewportX + viewportWidth, viewportY + viewportHeight,
                          //0, 512, 1024, 0, // flip texture along y-axis
                          vramViewportX, vramViewportY + vramViewportHeight, vramViewportX + vramViewportWidth, vramViewportY, // flip texture along y-axis
                          GL_COLOR_BUFFER_BIT, GL_NEAREST);

        glCheckError();

        // swap buffers
        vramViewer->swapBuffers();
    }
}

void SoftwareRenderer::computeViewport() {
    // compute where to place vram framebuffer on screen
    int windowHeight = screen->getHeight();
    int windowWidth = screen->getWidth();

    int height = windowHeight;
    int width = (windowHeight / 3) * 4;
    if (width > windowWidth) {
        height = (windowWidth / 4) * 3;
        width = windowWidth;
    }

    viewportWidth = width;
    viewportHeight = height;
    viewportX = (windowWidth - width) / 2;
    viewportY = (windowHeight - height) / 2;
}

void SoftwareRenderer::computeVRAMViewport() {
    int windowHeight = vramViewer->getHeight();
    int windowWidth = vramViewer->getWidth();

    int height = windowHeight;
    int width = windowHeight * 2;
    if (width > windowWidth) {
        height = windowWidth / 2;
        width = windowWidth;
    }

    vramViewportWidth = width;
    vramViewportHeight = height;
    vramViewportX = (windowWidth - width) / 2;
    vramViewportY = (windowHeight - height) / 2;
}


void SoftwareRenderer::reset() {
    vram.reset();

    drawing_area_top_left_x = 0;
    drawing_area_top_left_y = 0;
    drawing_area_bot_right_x = 639;
    drawing_area_bot_right_y = 479;

    drawing_offset_x = 0;
    drawing_offset_y = 0;

    display_area_top_left_x = 0;
    display_area_top_left_y = 0;
    display_area_width = 640;
    display_area_height = 480;
    display_area_24_bit = false;

    texture_window_settings = 0;
    check_mask = false;
    set_mask = false;
}

void SoftwareRenderer::set_draw_mode_settings(uint32_t draw_mode_settings) {
    // GP0(0xE1): Draw mode settings/texpage
    // 31-24 Command (0xE1)
    // 23-14 Unused, should be zero
    // 13    Textured rectangle Y-flip
    // 12    Textured rectangle X-flip
    // 11    Texture disable (0 = normal, 1 = disable if disabling enabled via GP1(0x09))
    // 10    Drawing to display area (0 = prohibited, 1 = allowed)
    //  9    Dither 24 bit to 15 bit (0 = off/strip LSBs, 1 = dithering enabled)
    //  8- 7 Texture page colors (0 = 4 bit, 1 = 8 bit, 2 = 15bit, 3 = 15bit)
    //  6- 5 Semi-transparency (0 = b/2 + f/2, 1 = b + f, 2 = b - f, 3 = b + f/4)
    //  4    Texture page Y base (in 256-line steps)
    //  3- 0 Texture page X base (in 64-halfword steps)
    textured_rectangle_y_flip = (draw_mode_settings >> 13) & 0x1; // TODO: Respect
    textured_rectangle_x_flip = (draw_mode_settings >> 12) & 0x1; // TODO: Respect
    drawing_to_display_area_allowed = (draw_mode_settings >> 10) & 0x1; // TODO: Respect
    dithering = (draw_mode_settings >> 9) & 0x1;

    // The remaining settings are shared with the texpage attribute
    set_draw_mode_texpage_settings(draw_mode_settings);
}

void SoftwareRenderer::set_draw_mode_texpage_settings(uint16_t texpage) {
    // The texpage attribute in a texture polygon is a subset of GP0(0xE1):
    // 15-12 Unused, should be zero
    // 11    Texture disable, cf. GP0(0xE1)
    // 10- 9 Unused
    //  8- 7 Texture page colors, cf. GP0(0xE1)
    //  6- 5 Semi-transparency, cf. GP0(0xE1)
    //  4    Texture page Y base, cf. GP0(0xE1)
    //  3- 0 Texture page X base, cf. GP0(0xE1)
    texture_disable = (texpage >> 11) & 0x1; // TODO: Respect
    texpage_colors = (texpage >> 7) & 0x3;
    semi_transparency_mode = (texpage >> 5) & 0x3;
    texpage_base = texpage & 0x1F;
}

void SoftwareRenderer::set_texture_window_settings(uint32_t texture_window_settings) {
    // GP0(0xE2): Texture window setting
    // 23-20 Unused, should be zero
    // 19-15 Texture window offset Y (in 8-pixel steps)
    // 14-10 Texture window offset X (in 8-pixel steps)
    //  9- 5 Texture window mask Y (in 8-pixel steps)
    //  4- 0 Texture window mask X (in 8-pixel steps)
    // Mask specifies which bits to replace, offset contains new values for these bits:
    // texture_coordinate = (texture_coordinate & ~(mask*8)) | ((offset & mask)*8)
    // This allows one to "repeat" a small part of the texture (texture window)
    // all over the texture page without it actually being there.

    this->texture_window_settings = texture_window_settings;
}

void SoftwareRenderer::set_drawing_area(uint32_t top_left_x, uint32_t top_left_y, uint32_t bot_right_x, uint32_t bot_right_y) {
    drawing_area_top_left_x = std::min(top_left_x, 1024U);
    drawing_area_top_left_y = std::min(top_left_y, 512U);
    drawing_area_bot_right_x = std::min(bot_right_x, 1024U);
    drawing_area_bot_right_y = std::min(bot_right_y, 512U);
}

void SoftwareRenderer::set_drawing_offset(int32_t x, int32_t y) {
    drawing_offset_x = x;
    drawing_offset_y = y;
}

void SoftwareRenderer::set_mask_bit_settings(uint32_t mask_bit_settings) {
    // GP0(0xE6): Mask bit setting
    // 23- 2 Unused, should be zero
    //     1 Check mask before drawing (0 = always draw, 1 = draw if bit 15 is zero)
    //     0 Set mask while drawing (0 = texture bit 15, i.e., semi-transparency bit, 1 = force bit 15 to one)
    // That is, bit 15 acts as a write protection. Works even for VRAM transfers
    // with the exception of the fill-VRAM command.

    check_mask = (mask_bit_settings >> 1) & 1;
    set_mask = (mask_bit_settings >> 0) & 1;
}

void SoftwareRenderer::set_display_area(uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    display_area_top_left_x = x;
    display_area_top_left_y = y;
    display_area_width = width;
    display_area_height = height;
}

void SoftwareRenderer::set_display_area_color_depth(bool enable_24_bit) {
    display_area_24_bit = enable_24_bit;
}

void SoftwareRenderer::fill_rectangle(uint32_t v, uint32_t c, uint32_t width, uint32_t height) {
    uint32_t x = v & 0x0000'FFFF;
    uint32_t y = (v >> 16) & 0x0000'FFFF;
    uint16_t col = ((c >> 3) << 0) | ((c >> 11) << 5) | ((c >> 19) << 10);

    for (uint32_t i = x; i < x + width; ++i) {
        for (uint32_t j = y; j < y + height; ++j) {
            vram.write<false, false>(i, j, col); // Fill command ignores mask!
        }
    }
}

void SoftwareRenderer::draw_triangle(uint32_t v1, uint32_t v2, uint32_t v3, uint32_t c,
                                     bool semi_transparency) {
    draw_shaded_triangle(v1, v2, v3, c, c, c, semi_transparency);
}

void SoftwareRenderer::draw_shaded_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                                            uint32_t c1, uint32_t c2, uint32_t c3,
                                            bool semi_transparency) {
    ColoredPoint a = {
        vx(v1) + drawing_offset_x, vy(v1) + drawing_offset_y,
        c1 & 0xFF, (c1 >> 8) & 0xFF, (c1 >> 16) & 0xFF
    };
    ColoredPoint b = {
        vx(v2) + drawing_offset_x, vy(v2) + drawing_offset_y,
        c2 & 0xFF, (c2 >> 8) & 0xFF, (c2 >> 16) & 0xFF
    };
    ColoredPoint c = {
        vx(v3) + drawing_offset_x, vy(v3) + drawing_offset_y,
        c3 & 0xFF, (c3 >> 8) & 0xFF, (c3 >> 16) & 0xFF
    };

    dispatch_pixel_drawing_configuration(semi_transparency, semi_transparency_mode, false, dithering, check_mask, set_mask, [&]<PixelDrawingConfiguration config>() -> void {
        draw_triangle<config, ShadedTriangle>(ShadedTriangle(a, b, c));
    });
}

void SoftwareRenderer::draw_textured_triangle(uint32_t v1, uint32_t v2, uint32_t v3, uint32_t c,
                                              uint16_t tc1, uint16_t tc2, uint16_t tc3,
                                              uint16_t palette,
                                              bool raw_texture, bool semi_transparency) {
    draw_shaded_textured_triangle(v1, v2, v3, c, c, c, tc1, tc2, tc3,
                                  palette, raw_texture, semi_transparency);
}

void SoftwareRenderer::draw_shaded_textured_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                                                     uint32_t c1, uint32_t c2, uint32_t c3,
                                                     uint16_t tc1, uint16_t tc2, uint16_t tc3,
                                                     uint16_t palette,
                                                     bool raw_texture, bool semi_transparency) {
    ColoredTexturedPoint p1 = {
        vx(v1) + drawing_offset_x, vy(v1) + drawing_offset_y,
        tcx(tc1), tcy(tc1),
        c1 & 0xFF, (c1 >> 8) & 0xFF, (c1 >> 16) & 0xFF
    };
    ColoredTexturedPoint p2 = {
        vx(v2) + drawing_offset_x, vy(v2) + drawing_offset_y,
        tcx(tc2), tcy(tc2),
        c2 & 0xFF, (c2 >> 8) & 0xFF, (c2 >> 16) & 0xFF
    };
    ColoredTexturedPoint p3 = {
        vx(v3) + drawing_offset_x, vy(v3) + drawing_offset_y,
        tcx(tc3), tcy(tc3),
        c3 & 0xFF, (c3 >> 8) & 0xFF, (c3 >> 16) & 0xFF
    };

    create_and_apply_texture(vram, palette, texpage_base, texpage_colors, texture_window_settings,
                             [&]<typename TextureType>(TextureType&& texture) -> void {
        dispatch_pixel_drawing_configuration(semi_transparency, semi_transparency_mode, raw_texture, dithering, check_mask, set_mask, [&]<PixelDrawingConfiguration config>() -> void {
            draw_triangle<config, ShadedTexturedTriangle<TextureType>>(ShadedTexturedTriangle<TextureType>(texture, p1, p2, p3));
        });
    });
}

void SoftwareRenderer::draw_line(uint32_t v1, uint32_t v2, uint32_t c,
                                 bool semi_transparency) {
    draw_shaded_line(v1, v2, c, c, semi_transparency);
}

void SoftwareRenderer::draw_shaded_line(uint32_t v1, uint32_t v2,
                                        uint32_t c1, uint32_t c2,
                                        bool semi_transparency) {
    dithering = true; // Lines are always dithered
    draw_shaded_triangle(v1, v2, v2, c1, c2, c2, semi_transparency);
}

void SoftwareRenderer::draw_rectangle(uint32_t v, uint16_t width, uint16_t height, uint32_t c,
                                      bool semi_transparency) {
    int32_t x = vx(v);
    int32_t y = vy(v);
    uint8_t r = c & 0xFF;
    uint8_t g = (c >> 8) & 0xFF;
    uint8_t b = (c >> 16) & 0xFF;
    ColoredPoint p1 = {
        x + drawing_offset_x, y + drawing_offset_y,
        r, g, b
    };
    ColoredPoint p2 = {
        x + drawing_offset_x + width + 1, y + drawing_offset_y,
        r, g, b
    };
    ColoredPoint p3 = {
        x + drawing_offset_x, y + drawing_offset_y + height + 1,
        r, g, b
    };
    ColoredPoint p4 = {
        x + drawing_offset_x + width + 1, y + drawing_offset_y + height + 1,
        r, g, b
    };

    // Rectangles are never dithered!
    dispatch_pixel_drawing_configuration(semi_transparency, semi_transparency_mode, false, false, check_mask, set_mask, [&]<PixelDrawingConfiguration config>() -> void {
        draw_triangle<config, ShadedTriangle>(ShadedTriangle(p1, p2, p3));
        draw_triangle<config, ShadedTriangle>(ShadedTriangle(p2, p3, p4));
    });

}

void SoftwareRenderer::draw_textured_rectangle(uint32_t v, uint16_t width, uint16_t height,
                                               uint32_t c, uint16_t tc,
                                               uint16_t palette,
                                               bool raw_texture, bool semi_transparency) {
    int32_t x = vx(v);
    int32_t y = vy(v);
    uint8_t tx = tcx(tc);
    uint8_t ty = tcy(tc);

    ColoredTexturedPoint p1 = {
        x + drawing_offset_x, y + drawing_offset_y,
        tx, ty,
        c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF
    };
    ColoredTexturedPoint p2 = {
        x + drawing_offset_x + width + 1, y + drawing_offset_y,
        tx + width, ty,
        c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF
    };
    ColoredTexturedPoint p3 = {
        x + drawing_offset_x, y + drawing_offset_y + height + 1,
        tx, ty + height,
        c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF
    };
    ColoredTexturedPoint p4 = {
        x + drawing_offset_x + width + 1, y + drawing_offset_y + height + 1,
        tx + width, ty + height,
        c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF
    };

    create_and_apply_texture(vram, palette, texpage_base, texpage_colors, texture_window_settings,
                             [&]<typename TextureType>(TextureType&& texture) -> void {
        dispatch_pixel_drawing_configuration(semi_transparency, semi_transparency_mode, raw_texture, false, check_mask, set_mask, [&]<PixelDrawingConfiguration config>() -> void {
            draw_triangle<config, ShadedTexturedTriangle<TextureType>>(ShadedTexturedTriangle<TextureType>(texture, p1, p2, p3));
            draw_triangle<config, ShadedTexturedTriangle<TextureType>>(ShadedTexturedTriangle<TextureType>(texture, p2, p3, p4));
        });
    });
}

template<SoftwareRenderer::PixelDrawingConfiguration config, typename TriangleType>
void SoftwareRenderer::draw_triangle(const TriangleType& t) {
    auto a = t.a;
    auto b = t.b;
    auto c = t.c;
    int32_t total_area = twice_signed_triangle_area(a.x, a.y, b.x, b.y, c.x, c.y);
    if (std::abs(total_area) <= 1) {
        return;
    }

    // Determine a bounding box
    int32_t min_x = std::min(a.x, std::min(b.x, c.x));
    int32_t min_y = std::min(a.y, std::min(b.y, c.y));
    int32_t max_x = std::max(a.x, std::max(b.x, c.x));
    int32_t max_y = std::max(a.y, std::max(b.y, c.y));

    for (int32_t x = std::max(min_x, (int32_t)drawing_area_top_left_x); x < std::min(max_x, (int)drawing_area_bot_right_x); ++x) {
        for (int32_t y = std::max(min_y, (int32_t)drawing_area_top_left_y); y < std::min(max_y, (int32_t)drawing_area_bot_right_y); ++y) {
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

template<SoftwareRenderer::PixelDrawingConfiguration config>
void SoftwareRenderer::draw_triangle_pixel(const ShadedTriangle& t, int32_t x, int32_t y, double alpha, double beta, double gamma) {
    uint32_t r = interpolate(alpha, t.a.r, beta, t.b.r, gamma, t.c.r);
    uint32_t g = interpolate(alpha, t.a.g, beta, t.b.g, gamma, t.c.g);
    uint32_t b = interpolate(alpha, t.a.b, beta, t.b.b, gamma, t.c.b);

    draw_shaded_pixel<config>(x, y, r, g, b);
}

template<SoftwareRenderer::PixelDrawingConfiguration config, typename TextureType>
void SoftwareRenderer::draw_triangle_pixel(const ShadedTexturedTriangle<TextureType>& t, int32_t x, int32_t y, double alpha, double beta, double gamma) {
    uint32_t r = interpolate(alpha, t.a.r, beta, t.b.r, gamma, t.c.r);
    uint32_t g = interpolate(alpha, t.a.g, beta, t.b.g, gamma, t.c.g);
    uint32_t b = interpolate(alpha, t.a.b, beta, t.b.b, gamma, t.c.b);

    int32_t tx = interpolate(alpha, t.a.tx, beta, t.b.tx, gamma, t.c.tx);
    int32_t ty = interpolate(alpha, t.a.ty, beta, t.b.ty, gamma, t.c.ty);

    draw_textured_pixel<config, TextureType>(x, y, t.texture, tx, ty, r, g, b);
}


template<SoftwareRenderer::PixelDrawingConfiguration config>
void SoftwareRenderer::draw_shaded_pixel(int32_t x, int32_t y, uint8_t r, uint8_t g, uint8_t b) {
    uint16_t color = convert_24bit_to_15bit<config.dithering>(x, y, r, g, b);

    // Always perform semi-transparency (if enabled)
    color = handle_semi_transparency<config.semi_transparency, config.semi_transparency_mode>(x, y, color);

    vram.write<config.check_mask, config.set_mask>(x, y, color);
}

template<SoftwareRenderer::PixelDrawingConfiguration config, typename TextureType>
void SoftwareRenderer::draw_textured_pixel(int32_t x, int32_t y, const TextureType& texture, int32_t tx, int32_t ty, uint8_t r, uint8_t g, uint8_t b) {
    uint16_t color = texture.get_texel(tx, ty);
    bool semi_transparent = color & 0x8000;

    if (color) { // Texture color 0x0000 is always completely transparent
        color = handle_texture_blending<config.raw_texture, config.dithering>(x, y, color, r, g, b);

        // Apply semi-transparency only if texel is semi-transparent
        if (semi_transparent) {
            color = handle_semi_transparency<config.semi_transparency, config.semi_transparency_mode>(x, y, color);
        }

        vram.write<config.check_mask, config.set_mask>(x, y, color | (semi_transparent ? 0x8000 : 0x0000));
    }
}

template<bool semi_transparency, uint8_t semi_transparency_mode>
uint16_t SoftwareRenderer::handle_semi_transparency(int32_t x, int32_t y, uint16_t front) {
    if constexpr (semi_transparency) {
        uint8_t front_r = (front >> 0) & 0x1F;
        uint8_t front_g = (front >> 5) & 0x1F;
        uint8_t front_b = (front >> 10) & 0x1F;

        uint16_t back = vram_read(x, y);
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

    return front;
}

template<bool raw_texture, bool dithering>
uint16_t SoftwareRenderer::handle_texture_blending(uint32_t x, uint32_t y, uint16_t texture, uint8_t r, uint8_t g, uint8_t b) {
    if constexpr (!raw_texture) {
        uint8_t texture_r = (texture >> 0) & 0x1F;
        uint8_t texture_g = (texture >> 5) & 0x1F;
        uint8_t texture_b = (texture >> 10) & 0x1F;

        // 8-bit color channels are blended as follows: (texture * color) / 128
        uint16_t blend_r = std::min(((texture_r << 3) * static_cast<uint32_t>(r)) / 0x80, 0xFFU);
        uint16_t blend_g = std::min(((texture_g << 3) * static_cast<uint32_t>(g)) / 0x80, 0xFFU);
        uint16_t blend_b = std::min(((texture_b << 3) * static_cast<uint32_t>(b)) / 0x80, 0xFFU);
        return convert_24bit_to_15bit<dithering>(x, y, blend_r, blend_g, blend_b);
    }

    return texture;
}

template<bool dithering>
uint16_t SoftwareRenderer::convert_24bit_to_15bit(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b) {
    if constexpr (dithering) {
        constexpr int32_t dithering_table[4][4] = {
            { -4, +0, -3, +1 },
            { +2, -2, +3, -1 },
            { -3, +1, -4, +0 },
            { +3, -1, +2, -2 }
        };

        r = std::max(std::min(r + dithering_table[x % 4][y % 4], 0xFF), 0x00);
        g = std::max(std::min(g + dithering_table[x % 4][y % 4], 0xFF), 0x00);
        b = std::max(std::min(b + dithering_table[x % 4][y % 4], 0xFF), 0x00);
    }

    return ((r >> 3) << 0) | ((g >> 3) << 5) | ((b >> 3) << 10);
}

template<typename Function>
void SoftwareRenderer::create_and_apply_texture(const VRAM &vram, uint16_t palette, uint8_t texpage_base, uint8_t texpage_colors, uint32_t texture_window_settings, Function&& f) {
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

template<typename Function>
void SoftwareRenderer::dispatch_pixel_drawing_configuration(bool semi_transparency, uint8_t semi_transparency_mode, bool raw_texture, bool dithering, bool check_mask, bool set_mask, Function&& function) {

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

