#pragma once

#include "engine/canvas.h"
#include "render/gl_shader.h"
#include "render/texture_cache.h"

#include <vector>

namespace dx {
    class GLCanvas : public Canvas2D {
    public:
        GLCanvas(UberShader& shader, TextureCache& textures);
        ~GLCanvas() override;

        void begin(int width, int height);
        void flush();
        void setMultiTextureBatches(bool enabled) override { multiTextureBatches = enabled; }
        void setFastPath(bool enabled) override { fastPath = enabled; }
        bool fastPathEnabled() const override { return fastPath; }
        void getStats(int32_t& outBatches, int32_t& outVerts, int32_t& outSampler, int32_t& outScissor, int32_t& outTex, int32_t& outState) const;

        float width() const override;
        float height() const override;
        void setClip(float x, float y, float w, float h) override;
        void clearClip() override;
        void drawTile(UTexture* texture, float x, float y, float w, float h, float u, float v, float ul, float vl, LinearColor color, BlendStyle style, bool smooth) override;
        void drawRect(float x, float y, float w, float h, LinearColor color, BlendStyle style) override;
        void drawLine(float x1, float y1, float x2, float y2, LinearColor color) override;
        void drawSolidRects(const SolidRect* rects, size_t count, BlendStyle style) override;
        void drawSolidLines(const SolidLine* lines, size_t count) override;

    private:
        struct Batch {
            uint32_t texture = 0;
            uint32_t extraTextures[3] = {};
            int extraCount = 0;
            BlendStyle style = BlendStyle::Normal;
            bool masked = false;
            bool smooth = true;
            uint32_t primitive = 0;
            bool clipping = false;
            int clipRect[4] = {};
            int32_t first = 0;
            int32_t count = 0;
            int32_t headSpan = -1;
            int32_t tailSpan = -1;
            float minX = 0;
            float minY = 0;
            float maxX = 0;
            float maxY = 0;
        };

        struct QuadSpan {
            int32_t first = 0;
            int32_t count = 0;
            int32_t next = -1;
        };

        void prepare(uint32_t texture, BlendStyle style, bool masked, bool smooth, uint32_t primitive, float minX, float minY, float maxX, float maxY);
        void groupTextures(GLVertex* ordered);

        UberShader& shader;
        TextureCache& textures;
        int viewWidth = 1;
        int viewHeight = 1;
        bool clipping = false;
        bool multiTextureBatches = false;
        bool fastPath = false;
        int clipRect[4] = {};
        std::vector<Batch> batches;
        std::vector<QuadSpan> spans;
        std::vector<GLVertex> vertices;
        std::vector<GLVertex> sortedVertices;
        size_t activeBatchIndex = 0;
        uint32_t nearestSampler = 0;
        int32_t statBatches = 0;
        int32_t statVerts = 0;
        int32_t statSamplerSwitches = 0;
        int32_t statScissorSwitches = 0;
        int32_t statTexSwitches = 0;
        int32_t statStateSwitches = 0;
    };
}
