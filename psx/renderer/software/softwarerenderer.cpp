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

namespace PSX {

SoftwareRenderer::SoftwareRenderer(Screen *screen, Screen *vramViewer)
    : screen(screen), vramViewer(vramViewer) {

    vram = new uint8_t[VRAM_SIZE];
    reset();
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

SoftwareRenderer::~SoftwareRenderer() {
    delete[] vram;
}

void SoftwareRenderer::installVRAMViewer(Screen *vramViewer) {
    this->vramViewer = vramViewer;
}

void SoftwareRenderer::reset() {
    std::memset(vram, 0, VRAM_SIZE);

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
}

void SoftwareRenderer::clear() {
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

void SoftwareRenderer::swapBuffers() {
    // upload vram to texture
    glBindTexture(GL_TEXTURE_2D, screenTexture);
    if (display_area_24_bit) {
    //if (true) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 682, 512, GL_RGB,  GL_UNSIGNED_BYTE, vram);
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1024, 512, GL_RGBA,  GL_UNSIGNED_SHORT_1_5_5_5_REV, vram);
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
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1024, 512, GL_RGBA,  GL_UNSIGNED_SHORT_1_5_5_5_REV, vram);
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

void SoftwareRenderer::writeToVRAM(uint32_t x, uint32_t y, uint16_t value) {
    ((uint16_t*)vram)[(y % 512) * 1024 + (x % 1024)] = value;
}

uint16_t SoftwareRenderer::readFromVRAM(uint32_t x, uint32_t y) {
    return ((uint16_t*)vram)[(y % 512) * 1024 + (x % 1024)];
}

void SoftwareRenderer::fillRectangleInVRAM(const PSX::Color &c, uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    for (uint32_t i = x; i < x + width; ++i) {
        for (uint32_t j = y; j < y + height; ++j) {
            writeToVRAM(i, j, c.to16Bit());
        }
    }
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


void SoftwareRenderer::set_display_area(uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    display_area_top_left_x = x;
    display_area_top_left_y = y;
    display_area_width = width;
    display_area_height = height;

}

void SoftwareRenderer::set_display_area_color_depth(bool enable_24_bit) {
    display_area_24_bit = enable_24_bit;
}

void SoftwareRenderer::drawTriangle(const Triangle &triangle) {
    LOGL_RND(LogLevel::TRACE, "drawTriangle({},{},{})", triangle.v1, triangle.v2, triangle.v3);
    ShadedPoint a = {
        triangle.v1.x + drawing_offset_x, triangle.v1.y + drawing_offset_y,
        triangle.c1.r, triangle.c1.g, triangle.c1.b
    };
    ShadedPoint b = {
        triangle.v2.x + drawing_offset_x, triangle.v2.y + drawing_offset_y,
        triangle.c2.r, triangle.c2.g, triangle.c2.b
    };
    ShadedPoint c = {
        triangle.v3.x + drawing_offset_x, triangle.v3.y + drawing_offset_y,
        triangle.c3.r, triangle.c3.g, triangle.c3.b
    };
    InternalShadedTriangle shaded_triangle(a, b, c);

    draw_triangle<InternalShadedTriangle>(shaded_triangle);
}

void SoftwareRenderer::drawTexturedTriangle(const TexturedTriangle &triangle) {
    LOGL_RND(LogLevel::TRACE, "drawTexturedTriangle({},{},{})", triangle.v1, triangle.v2, triangle.v3);
    TexturedPoint a = {
        triangle.v1.x + drawing_offset_x, triangle.v1.y + drawing_offset_y,
        triangle.tc1.x, triangle.tc1.y
    };
    TexturedPoint b = {
        triangle.v2.x + drawing_offset_x, triangle.v2.y + drawing_offset_y,
        triangle.tc2.x, triangle.tc2.y
    };
    TexturedPoint c = {
        triangle.v3.x + drawing_offset_x, triangle.v3.y + drawing_offset_y,
        triangle.tc3.x, triangle.tc3.y
    };

    InternalTexturedTriangle internal_triangle(a, b, c, triangle.texpage, triangle.palette);
    draw_triangle<InternalTexturedTriangle>(internal_triangle);
}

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
}

void SoftwareRenderer::draw_triangle(uint32_t v1, uint32_t v2, uint32_t v3, uint32_t c,
                                     bool semi_transparency) {
    draw_shaded_triangle(v1, v2, v3, c, c, c, semi_transparency);
}

void SoftwareRenderer::draw_shaded_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                                            uint32_t c1, uint32_t c2, uint32_t c3,
                                            bool semi_transparency) {
    ShadedPoint a = {
        vx(v1) + drawing_offset_x, vy(v1) + drawing_offset_y,
        c1 & 0xFF, (c1 >> 8) & 0xFF, (c1 >> 16) & 0xFF
    };
    ShadedPoint b = {
        vx(v2) + drawing_offset_x, vy(v2) + drawing_offset_y,
        c2 & 0xFF, (c2 >> 8) & 0xFF, (c2 >> 16) & 0xFF
    };
    ShadedPoint c = {
        vx(v3) + drawing_offset_x, vy(v3) + drawing_offset_y,
        c3 & 0xFF, (c3 >> 8) & 0xFF, (c3 >> 16) & 0xFF
    };
    InternalShadedTriangle shaded_triangle(a, b, c);

    draw_triangle<InternalShadedTriangle>(shaded_triangle);
}

void SoftwareRenderer::draw_textured_triangle(uint32_t v1, uint32_t v2, uint32_t v3, uint32_t c,
                                              uint16_t tc1, uint16_t tc2, uint16_t tc3,
                                              uint16_t palette, uint16_t texpage,
                                              bool raw_texture, bool semi_transparency) {
    draw_shaded_textured_triangle(v1, v2, v3, c, c, c, tc1, tc2, tc3,
                                  palette, texpage, raw_texture, semi_transparency);
}

void SoftwareRenderer::draw_shaded_textured_triangle(uint32_t v1, uint32_t v2, uint32_t v3,
                                                     uint32_t c1, uint32_t c2, uint32_t c3,
                                                     uint16_t tc1, uint16_t tc2, uint16_t tc3,
                                                     uint16_t palette, uint16_t texpage,
                                                     bool raw_texture, bool semi_transparency) {
    // Palette specifies position of texture color palette/color lookup table in VRAM
    // 15    Unused, should be zero
    // 14- 6 Y coordinate (in lines)
    // 5 - 0 X coordinate (in 16-halfword steps)
    //uint16_t palette_y = (palette >> 6) & 0x1FF; // at most 511
    //uint16_t palette_x = (palette & 0x3F) * 16; // at most 1008

    // Texpage specifies draw mode settings
    // 15-14 Unused, should be zero
    // 13    Textured rectangle Y-flip
    // 12    Textured rectangle X-flip
    // 11    Texture disable (0 = normal, 1 = disable if disabling enabled via GP1(0x09))
    // 10    Drawing to display area (0 = prohibited, 1 = allowed)
    //  9    Dither 24 bit to 15 bit (0 = off/strip LSBs, 1 = dithering enabled)
    //  8- 7 Texture page colors (0 = 4 bit, 1 = 8 bit, 2 = 15bit, 3 = 15bit)
    //  6- 5 Semi-transparency (0 = b/2 + f/2, 1 = b + f, 2 = b - f, 3 = b + f/4)
    //  4    Texture page Y base (in 256-line steps)
    //  3- 0 Texture page X base (in 64-halfword steps)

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

    // GP0(0xE6): Mask bit setting
    // 23- 2 Unused, should be zero
    //     1 Check mask before drawing (0 = always draw, 1 = draw if bit 15 is zero)
    //     0 Set mask while drawing (0 = texture bit 15, i.e., semi-transparency bit, 1 = force bit 15 to one)
    // That is, bit 15 acts as a write protection. Works even for VRAM transfers
    // with the exception of the fill-VRAM command.

    TexturedPoint p1 = {
        vx(v1) + drawing_offset_x, vy(v1) + drawing_offset_y,
        tcx(tc1), tcy(tc1)
    };
    TexturedPoint p2 = {
        vx(v2) + drawing_offset_x, vy(v2) + drawing_offset_y,
        tcx(tc2), tcy(tc2)
    };
    TexturedPoint p3 = {
        vx(v3) + drawing_offset_x, vy(v3) + drawing_offset_y,
        tcx(tc3), tcy(tc3)
    };

    InternalTexturedTriangle internal_triangle(p1, p2, p3, texpage, palette);
    draw_triangle<InternalTexturedTriangle>(internal_triangle);
}

void SoftwareRenderer::draw_line(uint32_t v1, uint32_t v2, uint32_t c,
                                 bool semi_transparency) {
    draw_shaded_line(v1, v2, c, c, semi_transparency);
}

void SoftwareRenderer::draw_shaded_line(uint32_t v1, uint32_t v2,
                                        uint32_t c1, uint32_t c2,
                                        bool semi_transparency) {
    draw_shaded_triangle(v1, v2, v2, c1, c2, c2, semi_transparency);
}

void SoftwareRenderer::draw_rectangle(uint32_t v, uint16_t width, uint16_t height,
                                      uint32_t c, bool semi_transparency) {
    int32_t x = vx(v);
    int32_t y = vy(v);
    uint8_t r = c & 0xFF;
    uint8_t g = (c >> 8) & 0xFF;
    uint8_t b = (c >> 16) & 0xFF;
    ShadedPoint p1 = {
        x + drawing_offset_x, y + drawing_offset_y,
        r, g, b
    };
    ShadedPoint p2 = {
        x + drawing_offset_x + width + 1, y + drawing_offset_y,
        r, g, b
    };
    ShadedPoint p3 = {
        x + drawing_offset_x, y + drawing_offset_y + height + 1,
        r, g, b
    };
    ShadedPoint p4 = {
        x + drawing_offset_x + width + 1, y + drawing_offset_y + height + 1,
        r, g, b
    };
    InternalShadedTriangle shaded_triangle(p1, p2, p3);
    InternalShadedTriangle shaded_triangle2(p2, p3, p4);
    draw_triangle<InternalShadedTriangle>(shaded_triangle);
    draw_triangle<InternalShadedTriangle>(shaded_triangle2);
}

void SoftwareRenderer::draw_textured_rectangle(uint32_t v, uint16_t width, uint16_t height,
                                               uint32_t c, uint16_t tc,
                                               uint16_t palette, uint16_t texpage,
                                               bool raw_texture, bool semi_transparency) {
    int32_t x = vx(v);
    int32_t y = vy(v);
    uint8_t tx = tcx(tc);
    uint8_t ty = tcy(tc);

    TexturedPoint p1 = {
        x + drawing_offset_x, y + drawing_offset_y,
        tx, ty
    };
    TexturedPoint p2 = {
        x + drawing_offset_x + width + 1, y + drawing_offset_y,
        tx + width, ty
    };
    TexturedPoint p3 = {
        x + drawing_offset_x, y + drawing_offset_y + height + 1,
        tx, ty + height
    };
    TexturedPoint p4 = {
        x + drawing_offset_x + width + 1, y + drawing_offset_y + height + 1,
        tx + width, ty + height
    };

    InternalTexturedTriangle internal_triangle(p1, p2, p3, texpage, palette);
    InternalTexturedTriangle internal_triangle2(p2, p3, p4, texpage, palette);
    draw_triangle<InternalTexturedTriangle>(internal_triangle);
    draw_triangle<InternalTexturedTriangle>(internal_triangle2);
}

template<typename TriangleType>
void SoftwareRenderer::draw_triangle(const TriangleType& t) {
    if (!t.valid()) {
        LOGL_RND(LogLevel::INFO, "TriangleType not valid: format not implemented?");
        return;
    }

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

            draw_pixel(x, y, alpha, beta, gamma, t);
        }
    }

}

}

