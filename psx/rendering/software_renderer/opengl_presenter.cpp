#include "opengl_presenter.h"

#include <glad/glad.h>
#include <cmath>
#include <cstring>
#include <format>
#include <iostream>

#include "util/log.h"
#include "rendering/opengl_common/check_error.h"
#include "rendering/opengl_common/render_target.h"

using namespace util;

namespace PSX::Rendering::SoftwareRenderer {

OpenGLPresenter::OpenGLPresenter(OpenGLCommon::RenderTarget *screen, OpenGLCommon::RenderTarget *vramViewer)
    : screen(screen), vramViewer(vramViewer) {
    reset();
}

OpenGLPresenter::~OpenGLPresenter() {
}

void OpenGLPresenter::installVRAMViewer(OpenGLCommon::RenderTarget *vramViewer) {
    this->vramViewer = vramViewer;
}


void OpenGLPresenter::initialize() {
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

void OpenGLPresenter::vblank() {
    // upload vram to texture
    glBindTexture(GL_TEXTURE_2D, screenTexture);
    if (display_config->display_area_24_bit_color_depth) {
    //if (true) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 682, 512, GL_RGB,  GL_UNSIGNED_BYTE, vram->get());
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1024, 512, GL_RGBA,  GL_UNSIGNED_SHORT_1_5_5_5_REV, vram->get());
    }

    // compute viewport coordinates from window size
    computeViewport();

    // screen window
    screen->make_current();

    // set new viewport
    glViewport(viewportX, viewportY, viewportWidth, viewportHeight);

    // blit screen framebuffer to default framebuffer
    glBindFramebuffer(GL_READ_FRAMEBUFFER, screenFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    //glBlitFramebuffer(0, 0, 1024, 512,
    glBlitFramebuffer(display_config->display_area_top_left_x, display_config->display_area_top_left_y, display_config->display_area_top_left_x + display_config->display_area_width, display_config->display_area_top_left_y + display_config->display_area_height,
                      //viewportX, viewportY, viewportX + viewportWidth, viewportY + viewportHeight,
                      viewportX, viewportY + viewportHeight, viewportX + viewportWidth, viewportY, // flip texture along y-axis
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glCheckError();

    // swap buffers
    screen->swap_buffers();

    if (vramViewer && vramViewer->is_visible()) {
        glBindTexture(GL_TEXTURE_2D, vramTexture);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1024, 512, GL_RGBA,  GL_UNSIGNED_SHORT_1_5_5_5_REV, vram->get());
        glCheckError();

        computeVRAMViewport();

        // VRAM-viewer window
        vramViewer->make_current();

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
        vramViewer->swap_buffers();
    }
}

void OpenGLPresenter::computeViewport() {
    // compute where to place vram framebuffer on screen
    int windowHeight = screen->get_height();
    int windowWidth = screen->get_width();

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

void OpenGLPresenter::computeVRAMViewport() {
    int windowHeight = vramViewer->get_height();
    int windowWidth = vramViewer->get_width();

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


void OpenGLPresenter::reset() {
}

}

