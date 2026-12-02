#include "render/gl_canvas.h"

#include <glad/gl.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace dx {
    GLCanvas::GLCanvas(UberShader& shaderRef, TextureCache& textureRef)
        : shader(shaderRef)
        , textures(textureRef)
    {
        glGenSamplers(1, &nearestSampler);
        glSamplerParameteri(nearestSampler, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glSamplerParameteri(nearestSampler, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glSamplerParameteri(nearestSampler, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glSamplerParameteri(nearestSampler, GL_TEXTURE_WRAP_T, GL_REPEAT);
        batches.reserve(256);
        spans.reserve(512);
        vertices.reserve(4096);
        sortedVertices.reserve(4096);
    }

    GLCanvas::~GLCanvas()
    {
        glDeleteSamplers(1, &nearestSampler);
    }

    void GLCanvas::begin(int w, int h)
    {
        viewWidth = std::max(w, 1);
        viewHeight = std::max(h, 1);
        vertices.clear();
        batches.clear();
        spans.clear();
        activeBatchIndex = 0;
        clipping = false;
        statBatches = 0;
        statVerts = 0;
        statSamplerSwitches = 0;
        statScissorSwitches = 0;
        statTexSwitches = 0;
        statStateSwitches = 0;
    }

    void GLCanvas::getStats(int32_t& outBatches, int32_t& outVerts, int32_t& outSampler, int32_t& outScissor, int32_t& outTex, int32_t& outState) const
    {
        outBatches = statBatches;
        outVerts = statVerts;
        outSampler = statSamplerSwitches;
        outScissor = statScissorSwitches;
        outTex = statTexSwitches;
        outState = statStateSwitches;
    }

    float GLCanvas::width() const
    {
        return static_cast<float>(viewWidth);
    }

    float GLCanvas::height() const
    {
        return static_cast<float>(viewHeight);
    }

    void GLCanvas::flush()
    {
        if (vertices.empty() || batches.empty()) {
            vertices.clear();
            batches.clear();
            spans.clear();
            activeBatchIndex = 0;
            return;
        }
        shader.use();
        const bool needReorder = spans.size() > batches.size();
        if (needReorder) {
            sortedVertices.resize(vertices.size());
            GLVertex* dst = sortedVertices.data();
            int32_t cursor = 0;
            for (Batch& batch : batches) {
                batch.first = cursor;
                int32_t spanIdx = batch.headSpan;
                while (spanIdx >= 0) {
                    const QuadSpan& sp = spans[static_cast<size_t>(spanIdx)];
                    if (sp.count > 0) {
                        std::memcpy(dst + cursor, vertices.data() + sp.first, static_cast<size_t>(sp.count) * sizeof(GLVertex));
                        cursor += sp.count;
                    }
                    spanIdx = sp.next;
                }
            }
            shader.upload(sortedVertices);
        } else {
            shader.upload(vertices);
        }
        shader.setViewProj(orthoMatrix(static_cast<float>(viewWidth), static_cast<float>(viewHeight)));
        shader.setPan(0, 0);
        shader.setScale(1, 1);
        shader.setTint(1, 1, 1, 1);
        shader.setClipPlanes(nullptr, 0);
        glDisable(GL_DEPTH_TEST);
        shader.setCulling(false);

        const uint32_t whiteTex = textures.white();
        bool scissorKnown = false;
        bool scissorActive = false;
        bool hasScissorRect = false;
        int lastClipRect[4] = {};
        uint32_t activeSampler = 0;
        bool hasBatchState = false;
        int32_t lastFlags = 0;
        BlendMode lastMode = BlendMode::Opaque;
        uint32_t lastTexture = 0;

        for (const Batch& batch : batches) {
            if (batch.count <= 0) {
                continue;
            }
            statBatches++;
            statVerts += batch.count;
            if (batch.clipping) {
                if (!scissorKnown || !scissorActive) {
                    glEnable(GL_SCISSOR_TEST);
                    scissorActive = true;
                    scissorKnown = true;
                    statScissorSwitches++;
                }
                if (!hasScissorRect || !std::equal(batch.clipRect, batch.clipRect + 4, lastClipRect)) {
                    glScissor(batch.clipRect[0], viewHeight - batch.clipRect[1] - batch.clipRect[3], batch.clipRect[2], batch.clipRect[3]);
                    std::copy(batch.clipRect, batch.clipRect + 4, lastClipRect);
                    hasScissorRect = true;
                    statScissorSwitches++;
                }
            } else if (!scissorKnown || scissorActive) {
                glDisable(GL_SCISSOR_TEST);
                scissorActive = false;
                scissorKnown = true;
                statScissorSwitches++;
            }

            int32_t flags = SHADER_Textured;
            BlendMode mode = BlendMode::Alpha;
            switch (batch.style) {
            case BlendStyle::Masked:
                if (batch.smooth) {
                    flags |= SHADER_AlphaTest;
                    mode = BlendMode::Masked;
                } else {
                    mode = BlendMode::Alpha;
                }
                break;
            case BlendStyle::Translucent:
                mode = BlendMode::Translucent;
                break;
            case BlendStyle::Modulated:
                mode = BlendMode::Modulated;
                if (batch.masked) {
                    flags |= SHADER_AlphaTest;
                }
                break;
            case BlendStyle::None:
            case BlendStyle::Normal:
                if (batch.masked) {
                    if (batch.smooth) {
                        flags |= SHADER_AlphaTest;
                        mode = BlendMode::Masked;
                    } else {
                        mode = BlendMode::Alpha;
                    }
                } else {
                    mode = (batch.texture == whiteTex ? BlendMode::Alpha : BlendMode::Opaque);
                }
                break;
            }

            uint32_t wantedSampler = batch.smooth ? 0 : nearestSampler;
            if (wantedSampler != activeSampler) {
                glBindSampler(0, wantedSampler);
                activeSampler = wantedSampler;
                statSamplerSwitches++;
            }

            if (!hasBatchState || flags != lastFlags) {
                shader.setFlags(flags);
                lastFlags = flags;
                statStateSwitches++;
            }
            if (!hasBatchState || mode != lastMode) {
                shader.setBlend(mode);
                lastMode = mode;
                statStateSwitches++;
            }
            if (!hasBatchState || batch.texture != lastTexture) {
                shader.bindTexture(batch.texture);
                lastTexture = batch.texture;
                statTexSwitches++;
            }
            hasBatchState = true;
            shader.drawRange(batch.first, batch.count, batch.primitive);
        }

        if (activeSampler != 0) {
            glBindSampler(0, 0);
        }
        if (scissorActive) {
            glDisable(GL_SCISSOR_TEST);
        }
        shader.setBlend(BlendMode::Opaque);
        vertices.clear();
        batches.clear();
        spans.clear();
        activeBatchIndex = 0;
    }

    void GLCanvas::setClip(float x, float y, float w, float h)
    {
        int rect[4] = { static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)), static_cast<int>(std::ceil(w)), static_cast<int>(std::ceil(h)) };
        rect[2] = std::max(rect[2], 0);
        rect[3] = std::max(rect[3], 0);
        if (rect[0] <= 0 && rect[1] <= 0 && rect[0] + rect[2] >= viewWidth && rect[1] + rect[3] >= viewHeight) {
            clipping = false;
            return;
        }
        clipping = true;
        std::copy(rect, rect + 4, clipRect);
    }

    void GLCanvas::clearClip()
    {
        clipping = false;
    }

    void GLCanvas::prepare(uint32_t texture, BlendStyle style, bool masked, bool smooth, uint32_t primitive, float minX, float minY, float maxX, float maxY)
    {
        if (texture == textures.white()) {
            smooth = false;
            masked = false;
        } else if (!smooth && masked && (style == BlendStyle::None || style == BlendStyle::Normal)) {
            style = BlendStyle::Masked;
        }
        bool effectiveClip = clipping;
        if (clipping) {
            const float cx0 = static_cast<float>(clipRect[0]);
            const float cy0 = static_cast<float>(clipRect[1]);
            const float cx1 = cx0 + static_cast<float>(clipRect[2]);
            const float cy1 = cy0 + static_cast<float>(clipRect[3]);
            if (minX >= cx0 && minY >= cy0 && maxX <= cx1 && maxY <= cy1) {
                effectiveClip = false;
            } else {
                minX = std::max(minX, cx0);
                minY = std::max(minY, cy0);
                maxX = std::min(maxX, cx1);
                maxY = std::min(maxY, cy1);
            }
        }
        const int32_t curVert = static_cast<int32_t>(vertices.size());
        for (int32_t k = static_cast<int32_t>(batches.size()) - 1; k >= 0; --k) {
            Batch& cand = batches[static_cast<size_t>(k)];
            const bool sameClip = cand.clipping == effectiveClip && (!effectiveClip || std::equal(cand.clipRect, cand.clipRect + 4, clipRect));
            if (sameClip && cand.texture == texture && cand.style == style && cand.masked == masked && cand.smooth == smooth && cand.primitive == primitive) {
                cand.minX = std::min(cand.minX, minX);
                cand.minY = std::min(cand.minY, minY);
                cand.maxX = std::max(cand.maxX, maxX);
                cand.maxY = std::max(cand.maxY, maxY);
                QuadSpan& tail = spans[static_cast<size_t>(cand.tailSpan)];
                if (tail.first + tail.count != curVert) {
                    const int32_t newSpan = static_cast<int32_t>(spans.size());
                    spans.push_back({ curVert, 0, -1 });
                    spans[static_cast<size_t>(cand.tailSpan)].next = newSpan;
                    cand.tailSpan = newSpan;
                }
                activeBatchIndex = static_cast<size_t>(k);
                return;
            }
            if (minX < cand.maxX && maxX > cand.minX && minY < cand.maxY && maxY > cand.minY) {
                break;
            }
        }
        const int32_t newSpan = static_cast<int32_t>(spans.size());
        spans.push_back({ curVert, 0, -1 });
        Batch batch;
        batch.texture = texture;
        batch.style = style;
        batch.masked = masked;
        batch.smooth = smooth;
        batch.primitive = primitive;
        batch.clipping = effectiveClip;
        if (effectiveClip) {
            std::copy(clipRect, clipRect + 4, batch.clipRect);
        }
        batch.first = curVert;
        batch.count = 0;
        batch.headSpan = newSpan;
        batch.tailSpan = newSpan;
        batch.minX = minX;
        batch.minY = minY;
        batch.maxX = maxX;
        batch.maxY = maxY;
        activeBatchIndex = batches.size();
        batches.push_back(batch);
    }

    void GLCanvas::drawTile(UTexture* texture, float x, float y, float w, float h, float u, float v, float ul, float vl, LinearColor color, BlendStyle style, bool smooth)
    {
        if (style == BlendStyle::None) {
            return;
        }
        uint32_t id = textures.white();
        float texWidth = 1;
        float texHeight = 1;
        bool masked = false;
        if (texture) {
            UTexture* frame = textures.animated(texture);
            const GLTextureInfo* info = style == BlendStyle::Masked ? textures.getMasked(frame) : textures.get(frame);
            if (!info) {
                return;
            }
            id = info->id;
            texWidth = static_cast<float>(info->width);
            texHeight = static_cast<float>(info->height);
            masked = info->masked;
        }
        const float minX = std::min(x, x + w) - 0.5f;
        const float minY = std::min(y, y + h) - 0.5f;
        const float maxX = std::max(x, x + w) + 0.5f;
        const float maxY = std::max(y, y + h) + 0.5f;
        prepare(id, style, masked, smooth, GL_TRIANGLES, minX, minY, maxX, maxY);
        if (style == BlendStyle::Modulated) {
            color = { 1, 1, 1, 1 };
        }
        float u0 = u / texWidth;
        float v0 = v / texHeight;
        float u1 = (u + ul) / texWidth;
        float v1 = (v + vl) / texHeight;
        GLVertex v00;
        v00.x = x;
        v00.y = y;
        v00.u = u0;
        v00.v = v0;
        v00.setColor(color.r, color.g, color.b, color.a);
        GLVertex v10 = v00;
        v10.x = x + w;
        v10.u = u1;
        GLVertex v11 = v10;
        v11.y = y + h;
        v11.v = v1;
        GLVertex v01 = v00;
        v01.y = y + h;
        v01.v = v1;
        const size_t base = vertices.size();
        vertices.resize(base + 6);
        vertices[base + 0] = v00;
        vertices[base + 1] = v10;
        vertices[base + 2] = v11;
        vertices[base + 3] = v00;
        vertices[base + 4] = v11;
        vertices[base + 5] = v01;
        Batch& b = batches[activeBatchIndex];
        b.count += 6;
        spans[static_cast<size_t>(b.tailSpan)].count += 6;
    }

    void GLCanvas::drawRect(float x, float y, float w, float h, LinearColor color, BlendStyle style)
    {
        if (style == BlendStyle::None) {
            return;
        }
        BlendStyle resolved = style == BlendStyle::Masked ? BlendStyle::Normal : style;
        const float minX = std::min(x, x + w) - 0.5f;
        const float minY = std::min(y, y + h) - 0.5f;
        const float maxX = std::max(x, x + w) + 0.5f;
        const float maxY = std::max(y, y + h) + 0.5f;
        prepare(textures.white(), resolved, false, false, GL_TRIANGLES, minX, minY, maxX, maxY);
        if (resolved == BlendStyle::Modulated) {
            color = { 1, 1, 1, 1 };
        }
        GLVertex v00;
        v00.x = x;
        v00.y = y;
        v00.u = 0.0f;
        v00.v = 0.0f;
        v00.setColor(color.r, color.g, color.b, color.a);
        GLVertex v10 = v00;
        v10.x = x + w;
        v10.u = 1.0f;
        GLVertex v11 = v10;
        v11.y = y + h;
        v11.v = 1.0f;
        GLVertex v01 = v00;
        v01.y = y + h;
        v01.v = 1.0f;
        const size_t base = vertices.size();
        vertices.resize(base + 6);
        vertices[base + 0] = v00;
        vertices[base + 1] = v10;
        vertices[base + 2] = v11;
        vertices[base + 3] = v00;
        vertices[base + 4] = v11;
        vertices[base + 5] = v01;
        Batch& b = batches[activeBatchIndex];
        b.count += 6;
        spans[static_cast<size_t>(b.tailSpan)].count += 6;
    }

    void GLCanvas::drawLine(float x1, float y1, float x2, float y2, LinearColor color)
    {
        const float minX = std::min(x1, x2) - 1.0f;
        const float minY = std::min(y1, y2) - 1.0f;
        const float maxX = std::max(x1, x2) + 1.0f;
        const float maxY = std::max(y1, y2) + 1.0f;
        prepare(textures.white(), BlendStyle::Normal, false, true, GL_LINES, minX, minY, maxX, maxY);
        GLVertex a;
        a.x = x1 + 0.5f;
        a.y = y1 + 0.5f;
        a.setColor(color.r, color.g, color.b, color.a);
        GLVertex b = a;
        b.x = x2 + 0.5f;
        b.y = y2 + 0.5f;
        vertices.push_back(a);
        vertices.push_back(b);
        Batch& batch = batches[activeBatchIndex];
        batch.count += 2;
        spans[static_cast<size_t>(batch.tailSpan)].count += 2;
    }
}
