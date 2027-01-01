#pragma once

#include <cstdint>

#include "util/bit.h"

namespace PSX::Rendering::Renderer::Software {

// 24-bit color
struct Color {
    uint8_t r;
    uint8_t g;
    uint8_t b;

    Color(uint8_t r, uint8_t g, uint8_t b)
        : r(r),
          g(g),
          b(b) {
    }

    Color(uint32_t c)
        : r(c),
          g(c >> 8),
          b(c >> 16) {
    }
};

struct TextureCoordinate {
    uint8_t x;
    uint8_t y;

    TextureCoordinate(uint16_t tc)
        : x(tc),
          y(tc >> 8) {
    }
};

struct Vertex {
    int16_t x;
    int16_t y;
    
    Vertex(uint32_t v)
        : x(util::Bit::extendSign11To16(v & 0x000007FF)),
          y(util::Bit::extendSign11To16((v >> 16) & 0x000007FF)) {
    }
};

struct ColoredVertex : public Vertex {
    Color c;
    ColoredVertex(uint32_t vertex, uint32_t color)
        : Vertex(vertex),
          c(color) {
    }
};

struct TexturedVertex : public Vertex {
    TextureCoordinate tc;
    TexturedVertex(uint32_t vertex, uint32_t texture_coordinate)
        : Vertex(vertex),
          tc(texture_coordinate) {
    }
};

struct ColoredTexturedVertex : public Vertex {
    Color c;
    TextureCoordinate tc;
    ColoredTexturedVertex(uint32_t vertex, uint32_t color, uint32_t texture_coordinate)
        : Vertex(vertex),
          c(color),
          tc(texture_coordinate) {
    }
};

/*
 * Triangles
 */

struct MonochromeTriangle {
    Vertex v1, v2, v3;
    Color c;
};

struct ShadedTriangle {
    ColoredVertex v1, v2, v3;
};

template<typename TextureType>
struct TexturedTriangle {
    TexturedVertex v1, v2, v3;
    Color c;
    const TextureType& texture;
};

template<typename TextureType>
struct ShadedTexturedTriangle {
    ColoredTexturedVertex v1, v2, v3;
    const TextureType& texture;
};

/*
 * Lines
 */

struct MonochromeLine {
    Vertex v1, v2;
    Color c;
};

struct ShadedLine {
    ColoredVertex v1, v2;
};

/*
 * Rectangles
 */
struct MonochromeRectangle {
    ColoredVertex v; // upper-left coordinate
    uint16_t w, h;
};

template<typename TextureType>
struct TexturedRectangle {
    ColoredTexturedVertex v;
    uint16_t w, h;
    const TextureType& texture;
};

}

