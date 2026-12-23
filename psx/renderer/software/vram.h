#ifndef PSX_RENDERER_SOFTWARERENDERER_VRAM_H
#define PSX_RENDERER_SOFTWARERENDERER_VRAM_H

#include <cstdint>
#include <cstring>

namespace PSX {

#define VRAM_SIZE (1024 * 1024)

class VRAM {
private:
    uint8_t *vram;

public:
    VRAM() {
        vram = new uint8_t[VRAM_SIZE];
        reset();
    }

    ~VRAM() {
        delete[] vram;
    }

    void reset() {
        std::memset(vram, 0, VRAM_SIZE);
    }

    template<bool check_mask, bool set_mask>
    void write(uint32_t x, uint32_t y, uint16_t value) {
        uint16_t& pixel = ((uint16_t*)vram)[(y % 512) * 1024 + (x % 1024)];

        if constexpr (check_mask) {
            if (!(pixel & 0x8000)) {
                if constexpr (set_mask) {
                    pixel = value | 0x8000;
                } else {
                    pixel = value;
                }
            }
        } else {
            if constexpr (set_mask) {
                pixel = value | 0x8000;
            } else {
                pixel = value;
            }
        }
    }

    uint16_t read (uint32_t x, uint32_t y) const {
        return ((uint16_t*)vram)[(y % 512) * 1024 + (x % 1024)];
    }

    uint8_t* get() const {
        return vram;
    }

};

}

#endif
