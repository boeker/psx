#pragma once

#include <cassert>
#include <cstdint>
#include <vector>

#include "gpu_config.h"
#include "vram.h"

namespace PSX::Rendering::OpenGL {
class RenderTarget;
}

namespace PSX::Rendering::Renderer::Software {

/*
 * OS <-> Renderer
 * (Uploading PSX display area/VRAM to OpenGL frambuffer etc.)
 */
class OpenGLPresenter {
private:
    VRAM* vram;
    const GPUDisplayConfiguration* display_config;

    OpenGL::RenderTarget *screen;
    OpenGL::RenderTarget *vramViewer;

    unsigned int vramFramebuffer;
    unsigned int vramTexture;

    unsigned int screenFramebuffer;
    unsigned int screenTexture;

    int viewportX, viewportY;
    int viewportWidth, viewportHeight;
    int vramViewportX, vramViewportY;
    int vramViewportWidth, vramViewportHeight;

public:
    OpenGLPresenter(OpenGL::RenderTarget *screen, OpenGL::RenderTarget *vramViewer);
    virtual ~OpenGLPresenter();

    void reset();

    void install_display_config(const GPUDisplayConfiguration* config) {
        display_config = config;
    }

    void install_vram(VRAM* vram) {
        this->vram = vram;
    }

    // Set the OpenGL::RenderTarget object for rendering the whole VRAM to
    void installVRAMViewer(OpenGL::RenderTarget *vramViewer);
    // Initialize OpenGL textures etc. used
    void initialize();
    // Upload PSX display area/VRAM and swap buffers
    void vblank();

private:
    // Internal helper functions used in swapBuffers
    void computeViewport();
    void computeVRAMViewport();

};

}

