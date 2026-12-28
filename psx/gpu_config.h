#pragma once

#include <cstdint>

namespace PSX {

struct GPUDisplayConfiguration {
    uint16_t display_area_top_left_x; // half-word address in VRAM
    uint16_t display_area_top_left_y; // scanline number in VRAM
    uint32_t display_area_width;
    uint32_t display_area_height;
    bool display_area_24_bit_color_depth;

    uint16_t horizontal_display_range_x1; // on screen
    uint16_t horizontal_display_range_x2; // on screen
    uint16_t vertical_display_range_y1; // on screen
    uint16_t vertical_display_range_y2; // on screen

    void reset() {
        display_area_top_left_x = 0;
        display_area_top_left_y = 0;
        display_area_width = 0;
        display_area_height = 0;
        display_area_24_bit_color_depth = false;

        horizontal_display_range_x1 = 0x200;
        horizontal_display_range_x2 = 0x200 + 256 * 10;
        vertical_display_range_y1 = 0x010;
        vertical_display_range_y2 = 0x010 + 0x010 + 240;
    }
};

struct GPUDrawingConfiguration {
    uint32_t drawing_area_top_left_x;
    uint32_t drawing_area_top_left_y;
    uint32_t drawing_area_bot_right_x;
    uint32_t drawing_area_bot_right_y;

    int32_t drawing_offset_x;
    int32_t drawing_offset_y;

    bool set_mask;
    bool check_mask;

    bool textured_rectangle_x_flip;
    bool textured_rectangle_y_flip;
    bool texture_disable;
    bool drawing_to_display_area_allowed;
    bool dithering;
    uint8_t semi_transparency_mode;
    uint8_t texpage_colors;
    uint8_t texpage_base;

    uint8_t texture_window_mask_x;
    uint8_t texture_window_mask_y;
    uint8_t texture_window_offset_x;
    uint8_t texture_window_offset_y;

    void reset() {
        drawing_area_top_left_x = 0;
        drawing_area_top_left_y = 0;
        drawing_area_bot_right_x = 639;
        drawing_area_bot_right_y = 479;

        drawing_offset_x = 0;
        drawing_offset_y = 0;

        set_mask = false;
        check_mask = false;

        textured_rectangle_x_flip = false;
        textured_rectangle_y_flip = false;
        texture_disable = false;
        drawing_to_display_area_allowed = true;
        dithering = false;
        semi_transparency_mode = 0;
        texpage_colors = 0;
        texpage_base = 0;

        texture_window_mask_x = 0;
        texture_window_mask_y = 0;
        texture_window_offset_x = 0;
        texture_window_offset_y = 0;
    }
};

}

