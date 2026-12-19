#ifndef PSX_RENDERER_RENDERER_H
#define PSX_RENDERER_RENDERER_H

#include <format>

#include <util/bit.h>

using namespace util;

namespace PSX {

struct Color {
    uint8_t r;
    uint8_t g;
    uint8_t b;

    Color(uint32_t color) {
        r = color & 0x000000FF;
        g = (color >> 8) & 0x000000FF;
        b = (color >> 16) & 0x000000FF;
    }

    Color(uint8_t r, uint8_t g, uint8_t b)
        : r(r), g(g), b(b) {
    }

    uint16_t to16Bit() const {
        return ((r >> 3) << 0)
               | ((g >> 3) << 5)
               | ((b >> 3) << 10);
    }
};

}


template <>
struct std::formatter<PSX::Color> : std::formatter<string_view> {
    auto format(const PSX::Color& c, std::format_context& ctx) const {
        std::string temp;
        std::format_to(std::back_inserter(temp), "({}, {}, {})", c.r, c.g, c.b);
        return std::formatter<string_view>::format(temp, ctx);
    }
};

#endif

