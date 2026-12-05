// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <string_view>

namespace fs::presentation {
struct HullLineColor {
    const char* key;
    const char* label;
    int rgb;
};

inline constexpr int hullSectionRgb=0x75879A;
inline constexpr HullLineColor hullControlCurve{"controlcurvecolor", "控制曲线", 0x7446A0};
inline constexpr HullLineColor hullFlowline{"flowlinecolor", "流线", 0x007E72};

enum class HullPalettePreview { Current, Copper, Cobalt, Pine };

struct HullReviewPalette {
    HullPalettePreview id;
    const char* key;
    const char* label;
    const char* preferenceId;
    int canvas, legendBackground, legendText;
    struct Points { int regular, crease, dart, corner, leak, selected; } points;
    struct Lines { int outline, edge, crease, mirror, section, controlCurve, flowline, reference; } lines;
    struct Guides { int grid, label, datum, hydro; } guides;
};

inline constexpr std::array hullReviewPalettes{
    HullReviewPalette{
        HullPalettePreview::Copper, "copper", "暖色", "builtin/copper",
        0xF5ECE2, 0xFFFAF4, 0x323032,
        {0xB93622, 0x66320A, 0x007683, 0x512C73, 0xAD206D, 0x1551BC},
        {0x492F2A, 0x906015, 0x833655, 0xAD8A68, 0x1E6599, 0x276A55, 0x69429A, 0x78550A},
        {0xC8C0B8, 0x5F504B, 0x516383, 0x7F392D}},
    HullReviewPalette{
        HullPalettePreview::Cobalt, "cobalt", "蓝色", "builtin/cobalt",
        0xE7F0F5, 0xF8FCFF, 0x27373D,
        {0x214CC6, 0x773100, 0x05755D, 0x233452, 0xA41C45, 0xB34900},
        {0x193C52, 0x276A7A, 0xAD560B, 0x77A4AE, 0x41722F, 0xA02960, 0x424FBA, 0x8C5322},
        {0xB9C8C9, 0x415D66, 0x4B6184, 0x8C4230}},
    HullReviewPalette{
        HullPalettePreview::Pine, "pine", "绿色", "builtin/pine",
        0xE6EEE0, 0xF9FCF5, 0x30343A,
        {0x006E48, 0x694A12, 0x2166A1, 0x542577, 0xB82A19, 0xAF5300},
        {0x3C274D, 0x79459A, 0x2659A4, 0x9F88AB, 0xA13759, 0x925D15, 0x167857, 0x326477},
        {0xC5BEC9, 0x575066, 0x5D6081, 0x83482D}}
};

constexpr const HullReviewPalette* hullDrawingPreset(std::string_view id) {
    for(const auto& palette:hullReviewPalettes)
        if(id==palette.preferenceId)return &palette;
    return nullptr;
}

constexpr const HullReviewPalette* hullReviewPalette(HullPalettePreview id) {
    for (const auto& palette : hullReviewPalettes)
        if (palette.id == id) return &palette;
    return nullptr;
}

constexpr int hullLineBgr(int rgb) {
    return ((rgb & 255) << 16) | (rgb & 0xff00) | ((rgb >> 16) & 255);
}
}
