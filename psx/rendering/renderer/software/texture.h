#pragma once

#include <cstdint>

#include "gpu_config.h"
#include "vram.h"

namespace PSX::Rendering::Renderer::Software {

template<uint8_t texpage_colors>
struct Texture {
    const VRAM& vram;

    uint16_t palette_x; // halfwords
    uint16_t palette_y; // lines
    uint16_t base_x; // halfwords
    uint16_t base_y; // lines

    uint8_t texture_window_mask_x;
    uint8_t texture_window_mask_y;
    uint8_t texture_window_offset_x;
    uint8_t texture_window_offset_y;

    Texture(const VRAM &vram, uint16_t palette, const GPUDrawingConfiguration& drawing_config)
            : vram(vram) {
        // Palette specifies position of texture color palette/color lookup table in VRAM
        // 15    Unused, should be zero
        // 14- 6 Y coordinate (in lines)
        // 5 - 0 X coordinate (in 16-halfword steps)
        palette_x = (palette & 0x3F) * 16; // at most 1008
        palette_y = (palette >> 6) & 0x1FF; // at most 511


        // The texpage base specified the position of the actual texture in VRAM
        //  4    Texture page Y base (in 256-line steps)
        //  3- 0 Texture page X base (in 64-halfword steps)
        base_x = (drawing_config.texpage_base & 0xF) * 64;
        base_y = ((drawing_config.texpage_base >> 4) & 1) * 256;

        texture_window_mask_x = drawing_config.texture_window_mask_x;
        texture_window_mask_y = drawing_config.texture_window_mask_y;
        texture_window_offset_x = drawing_config.texture_window_offset_x;
        texture_window_offset_y = drawing_config.texture_window_offset_y;
    }

    uint16_t get_texel(int32_t tx, int32_t ty) const {
        tx = (tx & ~texture_window_mask_x) | (texture_window_offset_x & texture_window_mask_x);
        ty = (ty & ~texture_window_mask_y) | (texture_window_offset_y & texture_window_mask_y);

        if constexpr (texpage_colors == 0) {
            // 4-bit texture
            uint16_t texture_data = vram.read(base_x + (tx / 4), base_y + ty);
            uint8_t palette_index = (texture_data >> (4 * (tx % 4))) & 0xF;
            return vram.read(palette_x + palette_index, palette_y);

        } else if constexpr (texpage_colors == 1) {
            // 8-bit texture
            uint16_t texture_data = vram.read(base_x + (tx / 2), base_y + ty);
            uint8_t palette_index = (texture_data >> (8 * (tx % 2)));
            return vram.read(palette_x + palette_index, palette_y);

        } else {
            // 15-bit texture
            return vram.read(base_x + tx, base_y + ty);
        }
    }
};

class TextureFactory {
public:
template<typename Function>
static void dispatch_texture(const VRAM &vram, uint16_t palette, const GPUDrawingConfiguration& drawing_config, Function&& f) {
    if (drawing_config.texpage_colors == 0) {
        f(Texture<0>(vram, palette, drawing_config));
    } else if (drawing_config.texpage_colors == 1) {
        f(Texture<1>(vram, palette, drawing_config));
    } else if (drawing_config.texpage_colors == 2) {
        f(Texture<2>(vram, palette, drawing_config));
    } else {
        f(Texture<3>(vram, palette, drawing_config));
    }
}
};

}

