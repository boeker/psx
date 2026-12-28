#pragma once

namespace PSX::Rendering::OpenGLCommon {

class RenderTarget {
public:
    RenderTarget() = default;
    RenderTarget(const RenderTarget&) = delete;
    virtual ~RenderTarget() = default;

    virtual int get_height() = 0;
    virtual int get_width() = 0;
    virtual bool is_visible() = 0;

    virtual void make_current() = 0;
    virtual void swap_buffers() = 0;
};

}

