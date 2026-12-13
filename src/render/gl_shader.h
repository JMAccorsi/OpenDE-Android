#pragma once

#include "render/gl_math.h"
#include "render/render_device.h"

#include <cstdint>
#include <vector>

namespace dx {
    class UberShader {
    public:
        static constexpr size_t StreamRingCount = 3;

        UberShader();
        ~UberShader();
        UberShader(const UberShader&) = delete;
        UberShader& operator=(const UberShader&) = delete;

        void nextFrame();
        int32_t drawCalls() const { return frameDrawCalls; }
        int32_t triangles() const { return frameTriangles; }
        bool supportsCanvasMulti() const;
        void setStaticLightShader(bool enabled);
        void setLitLightmapShader(bool enabled);
        void setBakedLightmapShader(bool enabled);
        void setMirrorFastShader(bool enabled);
        void setStreamRangeHint(bool enabled) { streamRangeHint = enabled; }
#ifdef __ANDROID__
        void setSequentialRangeIndices(bool enabled);
#endif
        void setGroupedLightUpload(bool enabled);
        bool prepareActorTextures(bool clipped = false);
        void setClippedActorTextures(bool enabled);
        bool drawActorTextures(const int32_t* firsts, const uint32_t* textures, int32_t ranges, int32_t vertices);

        void use();
        void setViewProj(const Mat4& matrix);
        void setFlags(int32_t flags);
        void setQuality(bool smoothLightmap, float detailDistance);
        void setPan(float u, float v);
        void setScale(float u, float v);
        void setTint(float r, float g, float b, float a);
        void setEye(const Vector& eye, const Vector& forward);
        void setClipPlanes(const float* planes, int32_t count);
        void setOcclusion(float weight);
        void setMrtOcclusion(bool enabled);
        void setGamma(float exponent);
        void setBlend(BlendMode mode);
        void setCulling(bool enabled);
        void setDynamicLights(const std::vector<DynamicLight>& lights);
        void bindTexture(uint32_t texture);
        void bindLightmap(uint32_t texture);
        void draw(const std::vector<GLVertex>& vertices, uint32_t primitive);
        void upload(const std::vector<GLVertex>& vertices);
        GLVertex* beginUpload(size_t vertexCount);
        void endUpload();
        void drawRange(int32_t first, int32_t count, uint32_t primitive = 0x0004 /* GL_TRIANGLES */);
        void bindStatic(uint32_t vao);
        void drawStatic(uint32_t vao, int32_t first, int32_t count);
        void drawStaticRanges(uint32_t vao, const int32_t* firsts, const int32_t* counts, int32_t ranges);
        uint32_t* beginStaticIndexUpload(uint32_t vao, size_t indexCount, size_t& outByteOffset);
        void endStaticIndexUpload();
        void drawStaticIndexed(uint32_t vao, size_t byteOffset, int32_t count, int32_t firstVertex, int32_t lastVertex);
        uint32_t createStatic(const std::vector<GLVertex>& vertices, uint32_t& buffer);
        void invalidateTexture();
        void invalidateLightmap();
        void invalidateBlend();
        void invalidateVao(uint32_t vao = ~0u);
        bool hasHardwareClip() const { return hardwareClip; }

    private:
        struct Locations {
            int32_t viewProj = -1;
            int32_t flags = -1;
            int32_t pan = -1;
            int32_t scale = -1;
            int32_t tint = -1;
            int32_t lightCount = -1;
            int32_t lightPosition = -1;
            int32_t lightColor = -1;
            int32_t lightDirection = -1;
            int32_t lightData = -1;
            int32_t eye = -1;
            int32_t forward = -1;
            int32_t clipPlanes = -1;
            int32_t clipCount = -1;
            int32_t occlusion = -1;
            int32_t gamma = -1;
            int32_t textureStarts = -1;
        };

        struct State {
            Mat4 viewProj {};
            int32_t flags = 0;
            float pan[2] = {};
            float scale[2] = { 1, 1 };
            float tint[4] = { 1, 1, 1, 1 };
            int32_t lightCount = 0;
            // Three adjacent blocks of lightCount vec4s: position, color, direction.
            float lightData[MaxDynamicLights * 12] = {};
            float eye[3] = {};
            float forward[3] = {};
            float clipPlanes[32] = {};
            int32_t clipCount = 0;
            float occlusion = 0;
            float gamma = 1.0f;
        };

        void setupAttributes();
        int32_t stream(const std::vector<GLVertex>& vertices);
        bool select(int32_t index);
        int32_t targetIndex() const;
        void markOthersDirty(uint32_t mask);
        void sendState();
        void uploadLightUniforms() const;
        void initializeProgram(int32_t index);
        void syncDirtyState();
        float activeGamma() const;
        void bindVao(uint32_t vao);

        static constexpr int32_t CanvasProgram = 12;
#ifdef __ANDROID__
        static constexpr int32_t StaticLightProgram = CanvasProgram + 1;
        static constexpr int32_t LitLightmapProgram = StaticLightProgram + 2;
        static constexpr int32_t BakedLightmapProgram = LitLightmapProgram + 1;
        static constexpr int32_t ClipStaticLightProgram = BakedLightmapProgram + 1;
        static constexpr int32_t ClipLitLightmapProgram = ClipStaticLightProgram + 1;
        static constexpr int32_t ClipBakedLightmapProgram = ClipLitLightmapProgram + 1;
        static constexpr int32_t ActorTextureProgram = ClipBakedLightmapProgram + 1;
        static constexpr int32_t ClippedActorTextureProgram = ActorTextureProgram + 1;
        static constexpr int32_t GroupedProgram = ClippedActorTextureProgram + 1;
        // Counterparts of the 12 general programs and the lit lightmap specialization.
        static constexpr int32_t GroupedLitProgram = GroupedProgram + 12;
        static constexpr int32_t ProgramCount = GroupedLitProgram + 1;
        int32_t initializedPrograms = GroupedProgram;
        bool groupedLightUpload = false;
        bool staticLightShader = false;
        bool litLightmapShader = false;
        bool bakedLightmapShader = false;
        bool mirrorFastShader = false;
        bool clippedActorTextures = false;
        uint32_t sequentialRangeEbo = 0;
#else
        static constexpr int32_t ProgramCount = 12;
        static constexpr int32_t initializedPrograms = ProgramCount;
#endif

        uint32_t programs[ProgramCount] = {};
        Locations locations[ProgramCount];
        uint32_t dirtyMask[ProgramCount] = {};
        float programGamma[ProgramCount] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
        int32_t current = 0;
        State state;
        bool smoothLightmapActive = false;
        float currentDetailDistance = 380.0f;
        bool streamRangeHint = false;
        bool mrtOcclusionActive = false;
        uint32_t boundTexture = ~0u;
        uint32_t boundLightmap = ~0u;
        uint32_t boundVao = ~0u;
        BlendMode currentBlend = BlendMode::Opaque;
        bool blendInitialized = false;
        bool cullInitialized = false;
        bool cullEnabled = false;
        bool hasViewProj = false;
        bool hasEye = false;
        uint32_t streamVaos[StreamRingCount] = {};
        uint32_t streamVbos[StreamRingCount] = {};
        size_t streamCapacities[StreamRingCount] = {};
        uint32_t streamEbos[StreamRingCount] = {};
        size_t streamEboCapacities[StreamRingCount] = {};
        size_t streamRingIndex = 0;
        size_t streamOffset = 0;
        size_t streamEboOffset = 0;
        int32_t uploadBase = 0;
        int32_t frameDrawCalls = 0;
        int32_t frameTriangles = 0;
        bool hardwareClip = false;
    };

    class GammaPass {
    public:
        GammaPass();
        ~GammaPass();
        GammaPass(const GammaPass&) = delete;
        GammaPass& operator=(const GammaPass&) = delete;

        void apply(int width, int height, float exponent);
        void bindTarget(int width, int height);
        void resolve(int width, int height, float exponent);
        uint32_t targetFramebuffer() const;

    private:
        void resize(int width, int height);
        void draw(int width, int height, float exponent);

        uint32_t program = 0;
        uint32_t vao = 0;
        uint32_t texture = 0;
        uint32_t framebuffer = 0;
        uint32_t depthBuffer = 0;
        int textureWidth = 0;
        int textureHeight = 0;
        int32_t exponentLocation = -1;
    };

    class ScenePass {
    public:
        ScenePass();
        ~ScenePass();
        ScenePass(const ScenePass&) = delete;
        ScenePass& operator=(const ScenePass&) = delete;

        void begin(int width, int height, int samples, bool occlusion, int32_t targetFbo = -1);
        void end(int width, int height, bool fxaa);
        bool occluding() const;
        bool supportsColorMaski() const;
        uint32_t sceneFramebuffer() const;
        uint32_t sceneDepth() const;
        uint32_t sceneMask() const;
        uint32_t resolveColorForOcclusion(int width, int height);
        void beginOcclusion();
        void endOcclusion();
        void setBlendWritesMask(bool enabled);
        void setMaskWrites(bool enabled);
        void applyMaskWriteMask();
        void clearMask();

    private:
        void prepareColorResolve(int width, int height);
        void releaseTextures();
        void releaseMask();

        uint32_t program = 0;
        uint32_t vao = 0;
        uint32_t texture = 0;
        uint32_t framebuffer = 0;
        uint32_t fxaaFramebuffer = 0;
        uint32_t colorBuffer = 0;
        uint32_t depthBuffer = 0;
        uint32_t maskBuffer = 0;
        uint32_t depthTexture = 0;
        uint32_t maskTexture = 0;
        int32_t target = 0;
        int32_t maxSamples = 0;
        int32_t inverseSizeLocation = -1;
        int bufferWidth = 0;
        int bufferHeight = 0;
        int bufferSamples = 0;
        bool bufferOcclusion = false;
        int textureWidth = 0;
        int textureHeight = 0;
        bool offscreen = false;
        bool occlusionActive = false;
        bool colorMaskiSupported = false;
        bool occlusionCapture = false;
        bool blendWritesMask = false;
        bool maskClean = false;
        bool maskWrites = false;
        bool colorResolved = false;
        bool fxaaTextureAttached = false;
    };

    class OcclusionPass {
    public:
        OcclusionPass();
        ~OcclusionPass();
        OcclusionPass(const OcclusionPass&) = delete;
        OcclusionPass& operator=(const OcclusionPass&) = delete;

        void apply(uint32_t sceneFramebuffer, uint32_t sceneDepth, uint32_t sceneMask, uint32_t resolveColorFbo, int width, int height, OcclusionQuality quality, float nearPlane, float farPlane, float tanHalfWidth, float tanHalfHeight, bool colorMaskiSupported);
        void release();

    private:
        struct Program {
            uint32_t id = 0;
            int32_t linearize = -1;
            int32_t divisor = -1;
            int32_t unproject = -1;
            int32_t direction = -1;
            int32_t mapping = -1;
        };

        void resize(int width, int height, int divisor);
        void resolve(uint32_t sceneFramebuffer, int width, int height);
        void releaseResolve();
        void run(const Program& program, uint32_t target, int width, int height, uint32_t texture, bool invalidate = false);

        Program prepare;
        Program occlusion[3];
        Program blur;
        Program blurResolve;
        Program composite;
        uint32_t vao = 0;
        uint32_t resolveFramebuffer = 0;
        uint32_t depthTexture = 0;
        uint32_t maskTexture = 0;
        uint32_t packedFramebuffers[3] = {};
        uint32_t packedTextures[3] = {};
        uint32_t resultFramebuffer = 0;
        uint32_t resultTexture = 0;
        int textureWidth = 0;
        int textureHeight = 0;
        int textureDivisor = 0;
        int packedWidth = 0;
        int packedHeight = 0;
        int resolveWidth = 0;
        int resolveHeight = 0;
    };
}
