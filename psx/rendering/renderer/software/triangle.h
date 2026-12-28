#pragma once

#include <cstdint>

namespace PSX::Rendering::Renderer::Software {

struct Color24 {
    uint8_t r;
    uint8_t g;
    uint8_t b;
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

}

