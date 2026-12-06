#pragma once

/// @file font.hpp
/// @brief G41 2D UI layer: Font metrics + word wrap for the embedded 8x8 bitmap font
/// (fuhgl::render::font8x8Glyph — the atlas texture itself is built by Batch2D).
/// Pure CPU — unit-testable. One monospace cell per character, cell = 8 px * scale.
///
/// The font covers printable ASCII plus the German letters (a/o/u umlauts in both cases and sharp s,
/// glyph slots 1..7). Every string is passed through toGlyphs() first: those seven code points
/// become their glyph byte, every other non-ASCII UTF-8 code point becomes one '?' glyph (instead of
/// one garbage glyph per byte), tabs become a space, other control characters except '\n' are
/// dropped. toGlyphs() is idempotent. Metrics, wrap and Batch2D::text() all agree on that mapping.

#include <fuhgl/math.hpp>
#include <fuhgl/render/text.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace fuhglgraphics::ui {

class Font {
public:
    float scale = 1.f; ///< glyph scale (1 = 8 px cell height)

    /// Glyph bytes of the German letters (atlas slots of otherwise unused control codes).
    static constexpr char kGlyphA = 1, kGlyphO = 2, kGlyphU = 3, kGlyphCapA = 4, kGlyphCapO = 5, kGlyphCapU = 6,
                          kGlyphSharpS = 7;

    /// @brief Maps UTF-8 text onto the glyphs the 8x8 font can draw (see file comment).
    static std::string toGlyphs(const std::string& text) {
        std::string out;
        out.reserve(text.size());
        for (std::size_t i = 0; i < text.size(); ++i) {
            const unsigned char c = static_cast<unsigned char>(text[i]);
            if (c < 0x80) {
                if (c == '\n' || (c >= 32 && c < 127) || (c >= kGlyphA && c <= kGlyphSharpS)) out += static_cast<char>(c);
                else if (c == '\t') out += ' ';
            } else if (c == 0xC3 && i + 1 < text.size()) {
                const unsigned char d = static_cast<unsigned char>(text[i + 1]);
                const char g = d == 0xA4 ? kGlyphA : d == 0xB6 ? kGlyphO : d == 0xBC ? kGlyphU : d == 0x84 ? kGlyphCapA
                             : d == 0x96 ? kGlyphCapO : d == 0x9C ? kGlyphCapU : d == 0x9F ? kGlyphSharpS : '?';
                out += g;
                ++i; // the continuation byte belongs to this code point
            } else if ((c & 0xC0) != 0x80) {
                out += '?'; // lead byte of a multi-byte code point -> one replacement glyph
            }               // continuation bytes are swallowed
        }
        return out;
    }

    /// @brief Edge length of one glyph cell in pixels at the current scale.
    float cell() const { return static_cast<float>(fuhgl::render::kFontGlyphSize) * scale; }
    /// @brief Line height in pixels (one cell per line).
    float lineHeight() const { return cell(); }
    /// @brief Size of `text` in pixels: widest line x number of lines ('\n' separated).
    fuhgl::math::Vec2 measure(const std::string& text) const {
        const std::string g = toGlyphs(text);
        std::size_t widest = 0, cur = 0, lines = 1;
        for (const char c : g) {
            if (c == '\n') {
                widest = std::max(widest, cur);
                cur = 0;
                ++lines;
            } else {
                ++cur;
            }
        }
        widest = std::max(widest, cur);
        return {static_cast<float>(widest) * cell(), static_cast<float>(lines) * lineHeight()};
    }
    /// @brief Glyph index (caret position) closest to the pixel offset `px` from the text start.
    std::size_t indexAt(const std::string& glyphs, float px) const {
        if (px <= 0.f) return 0;
        const std::size_t i = static_cast<std::size_t>(px / cell() + 0.5f);
        return std::min(i, glyphs.size());
    }
    /// @brief Word-wraps `text` to `maxWidth` pixels (breaks at spaces and '\n'; words
    /// longer than a line are hard-split; always at least one glyph per line).
    std::vector<std::string> wrap(const std::string& text, float maxWidth) const {
        const std::string g = toGlyphs(text);
        std::vector<std::string> lines;
        std::string line;
        const float cw = cell();
        const std::size_t maxGlyphs = std::max<std::size_t>(1, static_cast<std::size_t>(maxWidth / cw));
        auto flush = [&] {
            lines.push_back(line);
            line.clear();
        };
        std::string word;
        auto pushWord = [&] {
            if (word.empty()) return;
            if (!line.empty() && line.size() + 1 + word.size() > maxGlyphs) flush();
            // hard-split overlong words
            while (word.size() > maxGlyphs) {
                if (!line.empty()) flush();
                line = word.substr(0, maxGlyphs);
                word.erase(0, maxGlyphs);
                flush();
            }
            if (word.empty()) return;
            if (!line.empty()) line += ' ';
            line += word;
            word.clear();
        };
        for (const char c : g) {
            if (c == ' ' || c == '\n') {
                pushWord();
                if (c == '\n') flush();
            } else {
                word += c;
            }
        }
        pushWord();
        if (!line.empty() || lines.empty()) flush();
        return lines;
    }
};

} // namespace fuhglgraphics::ui
