#pragma once

#include "core/math.h"

#include <cstdint>
#include <string_view>

namespace dx {
    class UTexture;
    class UFont;

    enum class BlendStyle : uint8_t {
        None = 0,
        Normal = 1,
        Masked = 2,
        Translucent = 3,
        Modulated = 4,
    };

    struct LinearColor {
        float r = 1;
        float g = 1;
        float b = 1;
        float a = 1;
    };

    class Canvas2D {
    public:
        struct SolidRect {
            float x = 0;
            float y = 0;
            float w = 0;
            float h = 0;
            LinearColor color {};
        };

        struct SolidLine {
            float x1 = 0;
            float y1 = 0;
            float x2 = 0;
            float y2 = 0;
            LinearColor color {};
        };

        virtual ~Canvas2D() = default;
        virtual float width() const = 0;
        virtual float height() const = 0;
        virtual void setMultiTextureBatches(bool) {}
        virtual void setFastPath(bool) {}
        virtual bool fastPathEnabled() const { return false; }
        virtual void setClip(float x, float y, float w, float h) = 0;
        virtual void clearClip() = 0;
        virtual void drawTile(UTexture* texture, float x, float y, float w, float h, float u, float v, float ul, float vl, LinearColor color, BlendStyle style, bool smooth) = 0;
        virtual void drawRect(float x, float y, float w, float h, LinearColor color, BlendStyle style) = 0;
        virtual void drawLine(float x1, float y1, float x2, float y2, LinearColor color) = 0;
        virtual void drawSolidRects(const SolidRect* rects, size_t count, BlendStyle style)
        {
            for (size_t i = 0; i < count; ++i) {
                drawRect(rects[i].x, rects[i].y, rects[i].w, rects[i].h, rects[i].color, style);
            }
        }
        virtual void drawSolidLines(const SolidLine* lines, size_t count)
        {
            for (size_t i = 0; i < count; ++i) {
                drawLine(lines[i].x1, lines[i].y1, lines[i].x2, lines[i].y2, lines[i].color);
            }
        }
    };

    float textWidth(UFont* font, std::string_view text, float spacing);
    float textHeight(UFont* font);
    void drawText(Canvas2D& canvas, UFont* font, std::string_view text, float x, float y, LinearColor color, BlendStyle style, float spacing);
}
