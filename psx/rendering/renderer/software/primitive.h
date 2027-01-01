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
    
    // TODO: Remove this constructor?
    Vertex(int32_t x, int32_t y)
        : x(x),
          y(y) {
    }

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
    Vertex v1, v2, v3;
    Color c1, c2, c3;
};

template<typename TextureType>
struct TexturedTriangle {
    Vertex v1, v2, v3;
    Color c;
    TextureCoordinate tc1, tc2, tc3;
    const TextureType& texture;
};

template<typename TextureType>
struct ShadedTexturedTriangle {
    Vertex v1, v2, v3;
    Color c1, c2, c3;
    TextureCoordinate tc1, tc2, tc3;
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
    Vertex v; // upper-left coordinate
    uint16_t w, h;
    Color c;
};

template<typename TextureType>
struct TexturedRectangle {
    Vertex v;
    uint16_t w, h;
    Color c;
    TextureCoordinate tc;
    const TextureType& texture;
};

}

