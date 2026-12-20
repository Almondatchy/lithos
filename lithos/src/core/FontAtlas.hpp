#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace lithos {

// Embedded procedural antialiased Signed-Distance-Field (SDF) vector font atlas
// for ASCII 32..126 + a solid white 16x16 block for flat UI rectangles/lines.
// Keeps logical layout advance kGlyphW=6, kGlyphH=8 while storing 24x32 vector SDF
// glyphs inside a padded 512x256 RGBA8 atlas so text stays crisp at all UI scales.
struct FontAtlasData {
    static constexpr uint32_t kCols = 16;
    static constexpr uint32_t kRows = 6;

    // Logical text metrics preserved across Hud / BlueprintEditor layouts
    static constexpr uint32_t kGlyphW = 6;
    static constexpr uint32_t kGlyphH = 8;

    // High-resolution SDF atlas cell dimensions (power-of-two 512x256 texture)
    static constexpr uint32_t kAtlasGlyphW = 24;
    static constexpr uint32_t kAtlasGlyphH = 32;
    static constexpr uint32_t kAtlasPad = 4;
    static constexpr uint32_t kCellW = kAtlasGlyphW + 2u * kAtlasPad; // 32
    static constexpr uint32_t kCellH = kAtlasGlyphH + 2u * kAtlasPad; // 40
    static constexpr uint32_t kAtlasW = kCols * kCellW;               // 512
    static constexpr uint32_t kAtlasH = kRows * kCellH;               // 240
    static constexpr uint32_t kTexH = 256;

    std::vector<uint8_t> pixels; // RGBA8

    // Normalized UV in center of bottom-right 16x16 solid white block (d = 1.0)
    float whiteU = 504.0f / float(kAtlasW);
    float whiteV = 248.0f / float(kTexH);

    void glyphUV(char c, float& u0, float& v0, float& u1, float& v1) const {
        int code = static_cast<unsigned char>(c);
        if (code < 32 || code > 126) code = '?';
        int idx = code - 32;
        int col = idx % int(kCols);
        int row = idx / int(kCols);
        float px0 = float(col * int(kCellW) + int(kAtlasPad));
        float py0 = float(row * int(kCellH) + int(kAtlasPad));
        u0 = px0 / float(kAtlasW);
        v0 = py0 / float(kTexH);
        u1 = (px0 + float(kAtlasGlyphW)) / float(kAtlasW);
        v1 = (py0 + float(kAtlasGlyphH)) / float(kTexH);
    }

    static FontAtlasData build() {
        struct Seg {
            float x0, y0, x1, y1;
        };
        struct GlyphBuilder {
            std::vector<Seg> segs;
            std::vector<std::array<float, 3>> dots; // x, y, radiusMul

            void line(float x0, float y0, float x1, float y1) {
                segs.push_back({ x0, y0, x1, y1 });
            }
            void dot(float x, float y, float rMul = 1.35f) {
                dots.push_back({ x, y, rMul });
            }
            void poly(std::initializer_list<std::pair<float, float>> pts) {
                auto it = pts.begin();
                if (it == pts.end()) return;
                auto prev = *it++;
                for (; it != pts.end(); ++it) {
                    line(prev.first, prev.second, it->first, it->second);
                    prev = *it;
                }
            }
            void arc(float cx, float cy, float rx, float ry, float a0Deg, float a1Deg, int steps = 10) {
                constexpr float kDeg2Rad = 3.14159265f / 180.0f;
                for (int i = 0; i < steps; ++i) {
                    float t0 = (a0Deg + (a1Deg - a0Deg) * (float(i) / float(steps))) * kDeg2Rad;
                    float t1 = (a0Deg + (a1Deg - a0Deg) * (float(i + 1) / float(steps))) * kDeg2Rad;
                    line(cx + rx * std::cos(t0), cy + ry * std::sin(t0),
                         cx + rx * std::cos(t1), cy + ry * std::sin(t1));
                }
            }
        };

        auto buildGlyph = [](int ch, GlyphBuilder& g) {
            // Coordinates normalized to [0..1] across kAtlasGlyphW x kAtlasGlyphH
            // Cap top = 0.14, x-height = 0.36, baseline = 0.78, descender = 0.93
            // Left = 0.16, Center = 0.50, Right = 0.84
            constexpr float L = 0.16f, C = 0.50f, R = 0.84f;
            constexpr float T = 0.14f, XH = 0.36f, M = 0.46f, B = 0.78f, D = 0.93f;
            switch (ch) {
                case ' ': break;
                case '!': g.line(C, T, C, 0.58f); g.dot(C, B - 0.02f); break;
                case '"': g.line(0.36f, T, 0.36f, 0.32f); g.line(0.64f, T, 0.64f, 0.32f); break;
                case '#':
                    g.line(0.36f, T + 0.02f, 0.30f, B - 0.02f);
                    g.line(0.70f, T + 0.02f, 0.64f, B - 0.02f);
                    g.line(L, 0.36f, R, 0.36f);
                    g.line(L, 0.58f, R, 0.58f);
                    break;
                case '$':
                    g.line(C, T - 0.04f, C, B + 0.05f);
                    g.arc(C, 0.31f, 0.26f, 0.12f, -35.0f, -255.0f, 10);
                    g.line(0.24f, 0.33f, 0.76f, 0.56f);
                    g.arc(C, 0.62f, 0.27f, 0.13f, -20.0f, 155.0f, 10);
                    break;
                case '%':
                    g.line(R, T + 0.02f, L, B - 0.02f);
                    g.arc(0.30f, 0.27f, 0.12f, 0.10f, 0.0f, 360.0f, 12);
                    g.arc(0.70f, 0.66f, 0.12f, 0.10f, 0.0f, 360.0f, 12);
                    break;
                case '&':
                    g.arc(0.46f, 0.27f, 0.16f, 0.12f, -30.0f, 240.0f, 10);
                    g.line(0.35f, 0.36f, 0.78f, B);
                    g.arc(0.44f, 0.61f, 0.24f, 0.17f, 115.0f, 245.0f, 8);
                    g.arc(0.46f, 0.63f, 0.26f, 0.15f, 20.0f, 130.0f, 6);
                    g.line(0.72f, 0.64f, R, 0.52f);
                    break;
                case '\'': g.line(C, T, C - 0.04f, 0.33f); break;
                case '(': g.arc(0.72f, M, 0.34f, 0.36f, 118.0f, 242.0f, 12); break;
                case ')': g.arc(0.28f, M, 0.34f, 0.36f, -62.0f, 62.0f, 12); break;
                case '*':
                    g.line(C, 0.22f, C, 0.54f);
                    g.line(0.28f, 0.30f, 0.72f, 0.46f);
                    g.line(0.72f, 0.30f, 0.28f, 0.46f);
                    break;
                case '+': g.line(L, M, R, M); g.line(C, 0.26f, C, 0.66f); break;
                case ',': g.dot(C, B - 0.02f, 1.2f); g.line(C + 0.02f, B - 0.01f, 0.38f, 0.90f); break;
                case '-': g.line(L + 0.04f, M, R - 0.04f, M); break;
                case '.': g.dot(C, B - 0.02f); break;
                case '/': g.line(R, T, L, B); break;
                case '0':
                    g.arc(C, M, 0.31f, 0.32f, 0.0f, 360.0f, 18);
                    g.line(0.32f, 0.63f, 0.68f, 0.29f);
                    break;
                case '1':
                    g.poly({ {0.30f, 0.26f}, {0.52f, T}, {0.52f, B} });
                    g.line(0.28f, B, 0.76f, B);
                    break;
                case '2':
                    g.arc(C, 0.31f, 0.30f, 0.17f, 195.0f, 375.0f, 10);
                    g.poly({ {0.79f, 0.35f}, {0.20f, B}, {R, B} });
                    break;
                case '3':
                    g.arc(0.48f, 0.29f, 0.30f, 0.15f, 205.0f, 445.0f, 10);
                    g.arc(0.48f, 0.61f, 0.31f, 0.17f, -85.0f, 155.0f, 10);
                    break;
                case '4':
                    g.poly({ {0.66f, B}, {0.66f, T}, {0.18f, 0.57f}, {R + 0.02f, 0.57f} });
                    break;
                case '5':
                    g.poly({ {R - 0.02f, T}, {0.24f, T}, {0.22f, 0.43f} });
                    g.arc(0.49f, 0.59f, 0.31f, 0.19f, -130.0f, 150.0f, 12);
                    break;
                case '6':
                    g.arc(C, 0.44f, 0.30f, 0.30f, 130.0f, 315.0f, 10);
                    g.arc(C, 0.59f, 0.31f, 0.19f, 0.0f, 360.0f, 14);
                    break;
                case '7':
                    g.poly({ {L, T}, {R, T}, {0.38f, B} });
                    break;
                case '8':
                    g.arc(C, 0.29f, 0.26f, 0.15f, 0.0f, 360.0f, 14);
                    g.arc(C, 0.61f, 0.30f, 0.17f, 0.0f, 360.0f, 14);
                    break;
                case '9':
                    g.arc(C, 0.33f, 0.30f, 0.19f, 0.0f, 360.0f, 14);
                    g.arc(C, 0.48f, 0.30f, 0.30f, -10.0f, 130.0f, 10);
                    break;
                case ':': g.dot(C, 0.36f); g.dot(C, 0.68f); break;
                case ';': g.dot(C, 0.36f); g.dot(C, 0.68f, 1.2f); g.line(C + 0.02f, 0.69f, 0.38f, 0.84f); break;
                case '<': g.poly({ {R - 0.04f, 0.24f}, {L + 0.02f, M}, {R - 0.04f, 0.68f} }); break;
                case '=': g.line(L, 0.38f, R, 0.38f); g.line(L, 0.55f, R, 0.55f); break;
                case '>': g.poly({ {L + 0.04f, 0.24f}, {R - 0.02f, M}, {L + 0.04f, 0.68f} }); break;
                case '?':
                    g.arc(C, 0.28f, 0.27f, 0.14f, 190.0f, 395.0f, 10);
                    g.poly({ {0.73f, 0.34f}, {C, 0.48f}, {C, 0.59f} });
                    g.dot(C, B - 0.02f);
                    break;
                case '@':
                    g.arc(C, M, 0.34f, 0.32f, 20.0f, 325.0f, 16);
                    g.arc(C, M + 0.02f, 0.16f, 0.14f, 0.0f, 360.0f, 12);
                    g.line(0.66f, 0.38f, 0.66f, 0.58f);
                    g.arc(0.75f, 0.58f, 0.09f, 0.08f, 0.0f, 180.0f, 6);
                    break;
                case 'A':
                    g.poly({ {L, B}, {C, T}, {R, B} });
                    g.line(0.28f, 0.55f, 0.72f, 0.55f);
                    break;
                case 'B':
                    g.poly({ {0.20f, B}, {0.20f, T}, {0.56f, T} });
                    g.line(0.20f, 0.45f, 0.58f, 0.45f);
                    g.line(0.20f, B, 0.58f, B);
                    g.arc(0.56f, 0.295f, 0.23f, 0.155f, -90.0f, 90.0f, 8);
                    g.arc(0.58f, 0.615f, 0.25f, 0.165f, -90.0f, 90.0f, 8);
                    break;
                case 'C': g.arc(0.54f, M, 0.34f, 0.32f, 45.0f, 315.0f, 14); break;
                case 'D':
                    g.poly({ {0.20f, T}, {0.20f, B}, {0.50f, B} });
                    g.line(0.20f, T, 0.50f, T);
                    g.arc(0.50f, M, 0.34f, 0.32f, -90.0f, 90.0f, 12);
                    break;
                case 'E':
                    g.poly({ {R - 0.02f, T}, {0.20f, T}, {0.20f, B}, {R, B} });
                    g.line(0.20f, M, 0.72f, M);
                    break;
                case 'F':
                    g.poly({ {R, T}, {0.20f, T}, {0.20f, B} });
                    g.line(0.20f, 0.47f, 0.74f, 0.47f);
                    break;
                case 'G':
                    g.arc(0.52f, M, 0.33f, 0.32f, 20.0f, 318.0f, 14);
                    g.poly({ {0.54f, 0.50f}, {0.84f, 0.50f}, {0.84f, B} });
                    break;
                case 'H':
                    g.line(0.20f, T, 0.20f, B);
                    g.line(0.80f, T, 0.80f, B);
                    g.line(0.20f, M, 0.80f, M);
                    break;
                case 'I':
                    g.line(0.30f, T, 0.70f, T);
                    g.line(C, T, C, B);
                    g.line(0.30f, B, 0.70f, B);
                    break;
                case 'J':
                    g.line(0.74f, T, 0.74f, 0.60f);
                    g.arc(0.47f, 0.60f, 0.27f, 0.18f, 0.0f, 170.0f, 10);
                    break;
                case 'K':
                    g.line(0.20f, T, 0.20f, B);
                    g.line(0.80f, T, 0.20f, 0.52f);
                    g.line(0.40f, 0.42f, 0.82f, B);
                    break;
                case 'L': g.poly({ {0.22f, T}, {0.22f, B}, {0.82f, B} }); break;
                case 'M': g.poly({ {0.16f, B}, {0.16f, T}, {C, 0.55f}, {R, T}, {R, B} }); break;
                case 'N': g.poly({ {0.20f, B}, {0.20f, T}, {0.80f, B}, {0.80f, T} }); break;
                case 'O': g.arc(C, M, 0.34f, 0.32f, 0.0f, 360.0f, 18); break;
                case 'P':
                    g.poly({ {0.20f, B}, {0.20f, T}, {0.56f, T} });
                    g.line(0.20f, 0.48f, 0.56f, 0.48f);
                    g.arc(0.56f, 0.31f, 0.26f, 0.17f, -90.0f, 90.0f, 10);
                    break;
                case 'Q':
                    g.arc(C, M, 0.33f, 0.31f, 0.0f, 360.0f, 18);
                    g.line(0.56f, 0.60f, 0.86f, 0.85f);
                    break;
                case 'R':
                    g.poly({ {0.20f, B}, {0.20f, T}, {0.56f, T} });
                    g.line(0.20f, 0.47f, 0.56f, 0.47f);
                    g.arc(0.56f, 0.305f, 0.25f, 0.165f, -90.0f, 90.0f, 10);
                    g.line(0.52f, 0.47f, 0.82f, B);
                    break;
                case 'S':
                    g.arc(C, 0.30f, 0.28f, 0.16f, -20.0f, -245.0f, 10);
                    g.line(0.24f, 0.35f, 0.76f, 0.55f);
                    g.arc(C, 0.62f, 0.29f, 0.16f, -20.0f, 155.0f, 10);
                    break;
                case 'T': g.line(L, T, R, T); g.line(C, T, C, B); break;
                case 'U':
                    g.line(0.20f, T, 0.20f, 0.58f);
                    g.arc(C, 0.58f, 0.30f, 0.20f, 0.0f, 180.0f, 10);
                    g.line(0.80f, T, 0.80f, 0.58f);
                    break;
                case 'V': g.poly({ {L, T}, {C, B}, {R, T} }); break;
                case 'W': g.poly({ {0.12f, T}, {0.32f, B}, {C, 0.40f}, {0.68f, B}, {0.88f, T} }); break;
                case 'X': g.line(L, T, R, B); g.line(R, T, L, B); break;
                case 'Y': g.poly({ {L, T}, {C, 0.48f}, {R, T} }); g.line(C, 0.48f, C, B); break;
                case 'Z': g.poly({ {L, T}, {R, T}, {L, B}, {R, B} }); break;
                case '[': g.poly({ {0.68f, T}, {0.36f, T}, {0.36f, B + 0.04f}, {0.68f, B + 0.04f} }); break;
                case '\\': g.line(L, T, R, B); break;
                case ']': g.poly({ {0.32f, T}, {0.64f, T}, {0.64f, B + 0.04f}, {0.32f, B + 0.04f} }); break;
                case '^': g.poly({ {0.22f, 0.36f}, {C, T}, {0.78f, 0.36f} }); break;
                case '_': g.line(L - 0.04f, B + 0.08f, R + 0.04f, B + 0.08f); break;
                case '`': g.line(0.38f, T, 0.58f, 0.30f); break;
                case 'a':
                    g.arc(0.49f, 0.42f, 0.25f, 0.09f, 200.0f, 360.0f, 6);
                    g.line(0.74f, 0.42f, 0.74f, B);
                    g.arc(0.48f, 0.65f, 0.26f, 0.13f, 0.0f, 360.0f, 12);
                    break;
                case 'b':
                    g.line(0.22f, T, 0.22f, B);
                    g.arc(0.50f, 0.57f, 0.28f, 0.21f, 0.0f, 360.0f, 14);
                    break;
                case 'c': g.arc(0.54f, 0.57f, 0.30f, 0.21f, 45.0f, 315.0f, 12); break;
                case 'd':
                    g.line(0.78f, T, 0.78f, B);
                    g.arc(0.50f, 0.57f, 0.28f, 0.21f, 0.0f, 360.0f, 14);
                    break;
                case 'e':
                    g.line(0.22f, 0.56f, 0.78f, 0.56f);
                    g.arc(0.50f, 0.57f, 0.29f, 0.21f, 40.0f, 360.0f, 14);
                    break;
                case 'f':
                    g.arc(0.64f, 0.24f, 0.18f, 0.12f, 180.0f, 340.0f, 8);
                    g.line(0.46f, 0.24f, 0.46f, B);
                    g.line(0.26f, XH + 0.04f, 0.72f, XH + 0.04f);
                    break;
                case 'g':
                    g.arc(0.49f, 0.55f, 0.27f, 0.19f, 0.0f, 360.0f, 14);
                    g.line(0.76f, XH, 0.76f, 0.80f);
                    g.arc(0.49f, 0.80f, 0.27f, 0.13f, 0.0f, 155.0f, 8);
                    break;
                case 'h':
                    g.line(0.22f, T, 0.22f, B);
                    g.arc(0.50f, 0.50f, 0.28f, 0.15f, 180.0f, 360.0f, 8);
                    g.line(0.78f, 0.50f, 0.78f, B);
                    break;
                case 'i': g.dot(C, 0.20f); g.line(C, XH + 0.02f, C, B); break;
                case 'j':
                    g.dot(0.60f, 0.20f);
                    g.line(0.60f, XH + 0.02f, 0.60f, 0.80f);
                    g.arc(0.42f, 0.80f, 0.18f, 0.13f, 0.0f, 155.0f, 8);
                    break;
                case 'k':
                    g.line(0.24f, T, 0.24f, B);
                    g.line(0.78f, XH, 0.24f, 0.60f);
                    g.line(0.44f, 0.52f, 0.80f, B);
                    break;
                case 'l': g.poly({ {0.42f, T}, {0.42f, 0.72f} }); g.arc(0.56f, 0.72f, 0.14f, 0.06f, 90.0f, 180.0f, 4); break;
                case 'm':
                    g.line(0.16f, XH, 0.16f, B);
                    g.arc(0.33f, 0.48f, 0.17f, 0.13f, 180.0f, 360.0f, 6);
                    g.line(0.50f, 0.48f, 0.50f, B);
                    g.arc(0.67f, 0.48f, 0.17f, 0.13f, 180.0f, 360.0f, 6);
                    g.line(0.84f, 0.48f, 0.84f, B);
                    break;
                case 'n':
                    g.line(0.22f, XH, 0.22f, B);
                    g.arc(0.50f, 0.50f, 0.28f, 0.15f, 180.0f, 360.0f, 8);
                    g.line(0.78f, 0.50f, 0.78f, B);
                    break;
                case 'o': g.arc(C, 0.57f, 0.29f, 0.21f, 0.0f, 360.0f, 16); break;
                case 'p':
                    g.line(0.22f, XH, 0.22f, D);
                    g.arc(0.50f, 0.56f, 0.28f, 0.20f, 0.0f, 360.0f, 14);
                    break;
                case 'q':
                    g.line(0.78f, XH, 0.78f, D);
                    g.arc(0.50f, 0.56f, 0.28f, 0.20f, 0.0f, 360.0f, 14);
                    break;
                case 'r':
                    g.line(0.26f, XH, 0.26f, B);
                    g.arc(0.54f, 0.50f, 0.28f, 0.15f, 180.0f, 330.0f, 8);
                    break;
                case 's':
                    g.arc(C, 0.46f, 0.24f, 0.10f, -20.0f, -245.0f, 8);
                    g.line(0.27f, 0.50f, 0.73f, 0.62f);
                    g.arc(C, 0.67f, 0.25f, 0.11f, -20.0f, 155.0f, 8);
                    break;
                case 't':
                    g.line(0.46f, 0.20f, 0.46f, 0.69f);
                    g.arc(0.60f, 0.69f, 0.14f, 0.09f, 75.0f, 180.0f, 5);
                    g.line(0.26f, XH + 0.02f, 0.72f, XH + 0.02f);
                    break;
                case 'u':
                    g.line(0.22f, XH, 0.22f, 0.64f);
                    g.arc(C, 0.64f, 0.28f, 0.14f, 0.0f, 180.0f, 8);
                    g.line(0.78f, XH, 0.78f, B);
                    break;
                case 'v': g.poly({ {0.18f, XH}, {C, B}, {0.82f, XH} }); break;
                case 'w': g.poly({ {0.12f, XH}, {0.32f, B}, {C, 0.48f}, {0.68f, B}, {0.88f, XH} }); break;
                case 'x': g.line(0.20f, XH, 0.80f, B); g.line(0.80f, XH, 0.20f, B); break;
                case 'y':
                    g.line(0.20f, XH, C, B - 0.02f);
                    g.line(0.80f, XH, 0.36f, D);
                    break;
                case 'z': g.poly({ {0.20f, XH}, {0.80f, XH}, {0.20f, B}, {0.80f, B} }); break;
                case '{':
                    g.poly({ {0.68f, T}, {0.50f, T}, {0.50f, 0.40f}, {0.30f, M}, {0.50f, 0.52f}, {0.50f, B + 0.04f}, {0.68f, B + 0.04f} });
                    break;
                case '|': g.line(C, 0.10f, C, 0.88f); break;
                case '}':
                    g.poly({ {0.32f, T}, {0.50f, T}, {0.50f, 0.40f}, {0.70f, M}, {0.50f, 0.52f}, {0.50f, B + 0.04f}, {0.32f, B + 0.04f} });
                    break;
                case '~':
                    g.arc(0.34f, 0.46f, 0.17f, 0.08f, 180.0f, 360.0f, 6);
                    g.arc(0.66f, 0.46f, 0.17f, 0.08f, 0.0f, 180.0f, 6);
                    break;
                default: break;
            }
        };

        auto distPointToSeg = [](float px, float py, float x0, float y0, float x1, float y1) -> float {
            float vx = x1 - x0;
            float vy = y1 - y0;
            float wx = px - x0;
            float wy = py - y0;
            float lenSq = vx * vx + vy * vy;
            float t = (lenSq > 1e-8f) ? std::clamp((wx * vx + wy * vy) / lenSq, 0.0f, 1.0f) : 0.0f;
            float dx = px - (x0 + t * vx);
            float dy = py - (y0 + t * vy);
            return std::sqrt(dx * dx + dy * dy);
        };

        FontAtlasData data;
        data.pixels.assign(kAtlasW * kTexH * 4u, 0);

        const float strokeHalfW = 1.65f; // stroke radius in atlas px (stroke width ~3.3px inside 24x32)
        const float sdfSpread = 3.5f;    // +/-3.5px SDF range mapped across [0..1] alpha

        for (int idx = 0; idx < 95; ++idx) {
            int ch = 32 + idx;
            GlyphBuilder g;
            buildGlyph(ch, g);
            if (g.segs.empty() && g.dots.empty()) continue;

            int col = idx % int(kCols);
            int row = idx / int(kCols);
            int cellX = col * int(kCellW);
            int cellY = row * int(kCellH);

            for (int py = 0; py < int(kCellH); ++py) {
                float localY = float(py) + 0.5f - float(kAtlasPad);
                for (int px = 0; px < int(kCellW); ++px) {
                    float localX = float(px) + 0.5f - float(kAtlasPad);

                    float minDist = 1e6f;
                    for (const auto& s : g.segs) {
                        float d = distPointToSeg(localX, localY,
                                                 s.x0 * float(kAtlasGlyphW), s.y0 * float(kAtlasGlyphH),
                                                 s.x1 * float(kAtlasGlyphW), s.y1 * float(kAtlasGlyphH)) - strokeHalfW;
                        minDist = std::min(minDist, d);
                    }
                    for (const auto& dpt : g.dots) {
                        float dx = localX - dpt[0] * float(kAtlasGlyphW);
                        float dy = localY - dpt[1] * float(kAtlasGlyphH);
                        float d = std::sqrt(dx * dx + dy * dy) - strokeHalfW * dpt[2];
                        minDist = std::min(minDist, d);
                    }

                    // Positive inside (0.5..1.0), negative outside (0.0..0.5)
                    float norm = std::clamp(0.5f - minDist / sdfSpread, 0.0f, 1.0f);
                    uint8_t a = static_cast<uint8_t>(std::lround(norm * 255.0f));
                    size_t p = (size_t(cellY + py) * kAtlasW + size_t(cellX + px)) * 4u;
                    data.pixels[p + 0] = 255;
                    data.pixels[p + 1] = 255;
                    data.pixels[p + 2] = 255;
                    data.pixels[p + 3] = a;
                }
            }
        }

        // Solid 16x16 white block in bottom-right corner for flat UI quads (d = 1.0 everywhere)
        for (uint32_t y = kTexH - 16u; y < kTexH; ++y) {
            for (uint32_t x = kAtlasW - 16u; x < kAtlasW; ++x) {
                size_t p = (size_t(y) * kAtlasW + size_t(x)) * 4u;
                data.pixels[p + 0] = 255;
                data.pixels[p + 1] = 255;
                data.pixels[p + 2] = 255;
                data.pixels[p + 3] = 255;
            }
        }

        return data;
    }
};

} // namespace lithos
