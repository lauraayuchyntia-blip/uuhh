#pragma once
#include "gles3_renderer.h"
#include <cctype>
#include <cstdint>
#include <string>

namespace varmintz {

// Minimal 5x7 glyph rows solely for the 5 dynamic AOT Flash HUD fields (InGame_scorestuff2F).
inline const std::uint8_t* hudGlyph5x7(char c) {
    static constexpr std::uint8_t k0[7] = {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E};
    static constexpr std::uint8_t k1[7] = {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E};
    static constexpr std::uint8_t k2[7] = {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F};
    static constexpr std::uint8_t k3[7] = {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E};
    static constexpr std::uint8_t k4[7] = {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02};
    static constexpr std::uint8_t k5[7] = {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E};
    static constexpr std::uint8_t k6[7] = {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E};
    static constexpr std::uint8_t k7[7] = {0x1F,0x01,0x02,0x04,0x08,0x08,0x08};
    static constexpr std::uint8_t k8[7] = {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E};
    static constexpr std::uint8_t k9[7] = {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C};
    static constexpr std::uint8_t kA[7] = {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11};
    static constexpr std::uint8_t kC[7] = {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E};
    static constexpr std::uint8_t kE[7] = {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F};
    static constexpr std::uint8_t kG[7] = {0x0E,0x11,0x10,0x17,0x11,0x11,0x0E};
    static constexpr std::uint8_t kH[7] = {0x11,0x11,0x11,0x1F,0x11,0x11,0x11};
    static constexpr std::uint8_t kI[7] = {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E};
    static constexpr std::uint8_t kL[7] = {0x10,0x10,0x10,0x10,0x10,0x10,0x1F};
    static constexpr std::uint8_t kN[7] = {0x11,0x19,0x15,0x13,0x11,0x11,0x11};
    static constexpr std::uint8_t kO[7] = {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E};
    static constexpr std::uint8_t kR[7] = {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11};
    static constexpr std::uint8_t kS[7] = {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E};
    static constexpr std::uint8_t kV[7] = {0x11,0x11,0x11,0x11,0x11,0x0A,0x04};
    static constexpr std::uint8_t kCol[7] = {0x00,0x04,0x04,0x00,0x04,0x04,0x00};
    static constexpr std::uint8_t kCom[7] = {0x00,0x00,0x00,0x00,0x04,0x04,0x08};
    static constexpr std::uint8_t kSp[7] = {0,0,0,0,0,0,0};
    switch (std::toupper(static_cast<unsigned char>(c))) {
        case '0': return k0; case '1': return k1; case '2': return k2; case '3': return k3; case '4': return k4;
        case '5': return k5; case '6': return k6; case '7': return k7; case '8': return k8; case '9': return k9;
        case 'A': return kA; case 'C': return kC; case 'E': return kE; case 'G': return kG; case 'H': return kH;
        case 'I': return kI; case 'L': return kL; case 'N': return kN; case 'O': return kO; case 'R': return kR;
        case 'S': return kS; case 'V': return kV; case ':': return kCol; case ',': return kCom;
        default: return kSp;
    }
}

inline void drawHudText(Gles3Renderer& r, const std::string& text,
                        float x, float y, float scale,
                        float cr, float cg, float cb, float ca = 1.0f) {
    float cx = x;
    for (char ch : text) {
        const std::uint8_t* g = hudGlyph5x7(ch);
        for (int row = 0; row < 7; ++row) {
            std::uint8_t bits = g[row];
            for (int col = 0; col < 5; ++col) {
                if (bits & (1u << (4 - col))) {
                    r.drawSolidRect(cx + col * scale, y + row * scale, scale, scale, cr, cg, cb, ca);
                }
            }
        }
        cx += 6.0f * scale;
    }
}

} // namespace varmintz
