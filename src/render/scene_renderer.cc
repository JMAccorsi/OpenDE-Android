#include "core/prof_clock.h"
#include "render/scene_renderer.h"

#include "core/objects.h"
#include "engine/mesh.h"
#include "engine/props_engine.h"
#include "engine/world.h"
#include "render/gl_device.h"
#include "render/lighting.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#ifdef __ANDROID__
#include <SDL3/SDL_log.h>
#include <cstdio>
#include <sched.h>
#endif

namespace dx {
    namespace {
        constexpr float sceneNearPlane = 4.0f;
        constexpr float sceneFarPlane = 65536.0f;
        constexpr float overlayNearPlane = 1.0f;

        constexpr uint32_t PF_Invisible = 0x00000001;
        constexpr uint32_t PF_Masked = 0x00000002;
        constexpr uint32_t PF_Translucent = 0x00000004;
        constexpr uint32_t PF_Environment = 0x00000010;
        constexpr uint32_t PF_Modulated = 0x00000040;
        constexpr uint32_t PF_FakeBackdrop = 0x00000080;
        constexpr uint32_t PF_TwoSided = 0x00000100;
        constexpr uint32_t PF_AutoUPan = 0x00000200;
        constexpr uint32_t PF_AutoVPan = 0x00000400;
        constexpr uint32_t PF_SmallWavy = 0x00002000;
        constexpr uint32_t PF_SpecialLit = 0x00100000;
        constexpr uint32_t PF_Unlit = 0x00400000;
        constexpr uint32_t PF_Portal = 0x04000000;
        constexpr uint32_t PF_Mirrored = 0x08000000;
#ifdef __ANDROID__
        constexpr int32_t MaxFrameRecursion = 2;
#else
        constexpr int32_t MaxFrameRecursion = 4;
#endif

        constexpr uint8_t DT_Sprite = 1;
        constexpr uint8_t DT_Mesh = 2;
        constexpr uint8_t DT_Brush = 3;
        constexpr uint8_t DT_SpriteAnimOnce = 7;

        constexpr uint8_t STY_None = 0;
        constexpr uint8_t STY_Masked = 2;
        constexpr uint8_t STY_Translucent = 3;
        constexpr uint8_t STY_Modulated = 4;

        bool isTranslucentFlags(uint32_t flags)
        {
            return (flags & (PF_Translucent | PF_Modulated)) != 0;
        }

        uint32_t styleFlags(UObject* actor)
        {
            switch (actor::Style(actor)) {
            case STY_Masked:
                return PF_Masked;
            case STY_Translucent:
                return PF_Translucent;
            case STY_Modulated:
                return PF_Modulated;
            default:
                return 0;
            }
        }

        uint32_t textureFlags(UTexture* texture)
        {
            if (!texture || !texture->data) {
                return 0;
            }
            uint32_t flags = 0;
            if (texture::bMasked(texture)) {
                flags |= PF_Masked;
            }
            if (texture::bTransparent(texture)) {
                flags |= PF_Translucent;
            }
            if (texture::bModulate(texture)) {
                flags |= PF_Modulated;
            }
            if (texture::bUnlit(texture)) {
                flags |= PF_Unlit;
            }
            if (texture::bTwoSided(texture)) {
                flags |= PF_TwoSided;
            }
            return flags;
        }

        UTexture* asTexture(UObject* object)
        {
            if (!object) {
                return nullptr;
            }
            objects::ensureLoaded(object);
            return cast<UTexture>(object);
        }

        void boundingSphere(const std::vector<Vector>& points, Vector& center, float& radius)
        {
            if (points.empty()) {
                center = {};
                radius = 0;
                return;
            }
            Vector low = points[0];
            Vector high = points[0];
            for (const Vector& point : points) {
                low = { std::min(low.x, point.x), std::min(low.y, point.y), std::min(low.z, point.z) };
                high = { std::max(high.x, point.x), std::max(high.y, point.y), std::max(high.z, point.z) };
            }
            center = (low + high) * 0.5f;
            float radiusSquared = 0;
            for (const Vector& point : points) {
                radiusSquared = std::max(radiusSquared, (point - center).sizeSquared());
            }
            radius = std::sqrt(radiusSquared) + 1.0f;
        }

        bool sameVector(const Vector& a, const Vector& b)
        {
            return a.x == b.x && a.y == b.y && a.z == b.z;
        }

        bool samePrepared(const PreparedLight& a, const PreparedLight& b)
        {
            return sameVector(a.location, b.location) && a.radius == b.radius && a.effect == b.effect && sameVector(a.spotDirection, b.spotDirection) && a.outer == b.outer;
        }

        bool timeDependentEffect(uint8_t effect)
        {
            return effect == 5 || effect == 6;
        }

        Vector scaleOf(uint8_t* scaleStruct)
        {
            Vector value = *reinterpret_cast<Vector*>(scaleStruct);
            if (value.x == 0 && value.y == 0 && value.z == 0) {
                return { 1, 1, 1 };
            }
            return value;
        }
    }

    UTexture* meshSkin(UObject* actor, UMesh* mesh, size_t index)
    {
        UTexture* skin = index < 8 ? asTexture(actor::MultiSkins(actor, static_cast<int>(index))) : nullptr;
        if (skin) {
            return skin;
        }
        UTexture* meshTexture = index < mesh->textures.size() ? asTexture(mesh->textures[index]) : nullptr;
        if (index != 0 && meshTexture) {
            return meshTexture;
        }
        UTexture* actorSkin = asTexture(actor::Skin(actor));
        if (actorSkin) {
            return actorSkin;
        }
        return meshTexture;
    }

    UTexture* meshEnvironmentMap(UObject* actor, UMesh* mesh, UObject* zone, UObject* levelInfo, UTexture* skinOverride)
    {
        if (UTexture* texture = asTexture(actor::Texture(actor))) {
            return texture;
        }
        if (zone && zone->data && zone->hasClassBit(CLS_ZoneInfo)) {
            if (UTexture* texture = asTexture(zoneinfo::EnvironmentMap(zone))) {
                return texture;
            }
        }
        if (levelInfo && levelInfo->data) {
            if (UTexture* texture = asTexture(zoneinfo::EnvironmentMap(levelInfo))) {
                return texture;
            }
        }
        UTexture* last = nullptr;
        for (size_t i = 0; i < mesh->textures.size(); i++) {
            if (UTexture* texture = skinOverride ? skinOverride : meshSkin(actor, mesh, i)) {
                last = texture;
            }
        }
        return last;
    }

    void environmentCoords(const Vector& eyeToPoint, const Vector& normal, float& u, float& v)
    {
        Vector direction = eyeToPoint.normal();
        Vector reflected = direction - normal * (2.0f * direction.dot(normal));
        u = (reflected.x + 1.0f) * 0.5f;
        v = (reflected.y + 1.0f) * 0.5f;
    }

    UObject* frameSkyZone(UObject* zone)
    {
        if (!zone || !zone->data || !zone->hasClassBit(CLS_ZoneInfo)) {
            return nullptr;
        }
        UObject* sky = zoneinfo::SkyZone(zone);
        if (!sky || !sky->data || sky->destroyed || !sky->hasClassBit(CLS_SkyZoneInfo)) {
            return nullptr;
        }
        return sky;
    }

    UTexture* matrixTexture(UObject* viewport)
    {
        if (!viewport || !viewport->data || viewport->destroyed || !viewport->hasClassBit(CLS_PlayerPawn)) {
            return nullptr;
        }
        return asTexture(actor::Sprite(viewport));
    }

    UTexture* spriteAnimOnceFrame(UObject* actor, UTexture* texture)
    {
        int32_t count = 1;
        for (UTexture* test = asTexture(texture::AnimNext(texture)); test && test != texture; test = asTexture(texture::AnimNext(test))) {
            count++;
        }
        double ratio = 1.0 - static_cast<double>(actor::LifeSpan(actor)) / static_cast<double>(actor::LifeSpan(actor->cls->defaultObject));
        double fraction = ratio < 0.0 ? 0.0 : (ratio < 1.0 ? ratio : 1.0);
        float scaled = static_cast<float>(fraction * static_cast<double>(count));
        int32_t frame = static_cast<int32_t>(std::nearbyint(scaled - 0.5f));
        frame = frame < 0 ? 0 : std::min(frame, count - 1);
        while (frame-- > 0) {
            texture = asTexture(texture::AnimNext(texture));
        }
        return texture;
    }

    bool drawnAsSprite(uint8_t drawType)
    {
        return drawType == DT_Sprite || drawType == DT_SpriteAnimOnce;
    }

#ifdef __ANDROID__
        void pinThreadToBigCores(const char* label)
        {
            static std::once_flag initOnce;
            static cpu_set_t bigMask;
            static uint32_t maskBits = 0;
            static int bigCount = 0;
            std::call_once(initOnce, []() {
                CPU_ZERO(&bigMask);
                long freqs[32] = {};
                int cpuCount = 0;
                long maxFreq = 0;
                for (int cpu = 0; cpu < 32; cpu++) {
                    char path[96];
                    std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpu);
                    std::FILE* f = std::fopen(path, "rb");
                    if (!f) {
                        continue;
                    }
                    long freq = 0;
                    if (std::fscanf(f, "%ld", &freq) == 1 && freq > 0) {
                        freqs[cpu] = freq;
                        cpuCount++;
                        if (freq > maxFreq) {
                            maxFreq = freq;
                        }
                    }
                    std::fclose(f);
                }
                if (maxFreq > 0 && cpuCount > 2) {
                    long threshold = maxFreq * 95 / 100;
                    for (int cpu = 0; cpu < 32; cpu++) {
                        if (freqs[cpu] >= threshold) {
                            CPU_SET(cpu, &bigMask);
                            maskBits |= (1u << static_cast<unsigned>(cpu));
                            bigCount++;
                        }
                    }
                    if (bigCount < 2) {
                        long secondFreq = 0;
                        for (int cpu = 0; cpu < 32; cpu++) {
                            if (freqs[cpu] > secondFreq && freqs[cpu] < threshold) {
                                secondFreq = freqs[cpu];
                            }
                        }
                        if (secondFreq > 0) {
                            long threshold2 = secondFreq * 95 / 100;
                            for (int cpu = 0; cpu < 32; cpu++) {
                                if (freqs[cpu] >= threshold2 && !CPU_ISSET(cpu, &bigMask)) {
                                    CPU_SET(cpu, &bigMask);
                                    maskBits |= (1u << static_cast<unsigned>(cpu));
                                    bigCount++;
                                }
                            }
                        }
                    }
                    if (bigCount >= cpuCount) {
                        bigCount = 0;
                        maskBits = 0;
                    }
                }
                SDL_Log("OpenDE_Affinity: detected cpuCount=%d maxFreq=%ld bigCount=%d mask=0x%x", cpuCount, maxFreq, bigCount, maskBits);
            });
            if (bigCount >= 2) {
                int rc = sched_setaffinity(0, sizeof(bigMask), &bigMask);
                SDL_Log("OpenDE_Affinity: pin %s mask=0x%x rc=%d", label, maskBits, rc);
            }
        }
#endif

    SceneRenderer::Worker::Worker()
    {
        thread = std::thread([this]() {
#ifdef __ANDROID__
            pinThreadToBigCores("worker");
#endif
            std::unique_lock<std::mutex> lock(mutex);
            while (true) {
                cv.wait(lock, [this]() { return stop || busy; });
                if (stop) {
                    return;
                }
                auto fn = std::move(task);
                lock.unlock();
                if (fn) {
                    fn();
                }
                lock.lock();
                busy = false;
                cv.notify_all();
            }
        });
    }

    SceneRenderer::Worker::~Worker()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stop = true;
            cv.notify_all();
        }
        if (thread.joinable()) {
            thread.join();
        }
    }

    void SceneRenderer::Worker::run(std::function<void()> fn)
    {
        std::lock_guard<std::mutex> lock(mutex);
        task = std::move(fn);
        busy = true;
        cv.notify_one();
    }

    void SceneRenderer::Worker::wait()
    {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait(lock, [this]() { return !busy; });
    }

    SceneRenderer::SceneRenderer()
        : device(std::make_unique<GLRenderDevice>())
        , lightmaps(*device)
    {
#ifdef __ANDROID__
        pinThreadToBigCores("main");
#endif
        startTime = static_cast<double>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()) / 1e6;
    }

    SceneRenderer::~SceneRenderer()
    {
        waitAsyncProcedural();
        flushLevel();
    }

    void SceneRenderer::setTime(double seconds)
    {
        time = seconds;
        timeSet = true;
    }

    void SceneRenderer::setViewportTime(double seconds)
    {
        viewportTime = seconds;
    }

    void SceneRenderer::setRenderMode(RenderMode mode)
    {
        renderMode = mode;
    }

    void SceneRenderer::flushLevel()
    {
        waitAsyncProcedural();
        if (levelData.vao) {
            device->deleteStatic(levelData.vao);
        }
        if (levelData.detailVao) {
            device->deleteStatic(levelData.detailVao);
        }
        if (levelData.mirrorVao) {
            device->deleteStatic(levelData.mirrorVao);
        }
        for (UObject* light : lights) {
            if (light) {
                light->renderLightSlot = -1;
            }
        }
        lights.clear();
        nonStaticLights.clear();
        dynamicLightCandidates.clear();
        coronaLightCandidates.clear();
        volumetricLightCandidates.clear();
        staticLightActors.clear();
        staticDynamicLightCandidates.clear();
        staticCoronaLightCandidates.clear();
        staticVolumetricLightCandidates.clear();
        placedDynamicActors.clear();
        staticGatherActors.clear();
        placedDynamicGatherActors.clear();
        staticGatherLevel = nullptr;
        staticGatherFirstDyn = 0;
        staticLightPrepared.clear();
        staticLightColors.clear();
        staticAnimatedLightIndices.clear();
        staticSkyActors.clear();
        staticLightLevel = nullptr;
        staticLightFirstDyn = 0;
        staticSkyZoneIndex = 0;
        staticLightLevelBrightness = -1.0f;
        lightPrepared.clear();
        lightColors.clear();
        for (size_t i = 0; i < 2; i++) {
            if (levelData.flatVaos[i]) {
                device->deleteStatic(levelData.flatVaos[i]);
            }
        }
        levelData = LevelData {};
        moverMirrorActorSource = nullptr;
        moverMirrorCandidates.clear();
        for (auto& entry : visibilityCache) {
            entry.visibility.reset();
        }
        touchedBatches.clear();
        device->flushCanvas();
        device->clearTextures();
        lightmaps.clear();
        triangleCache.clear();
        poseCaches.clear();
        meshDrawCaches.clear();
        brushDrawCaches.clear();
        meshBatches.clear();
        brushBatches.clear();
        decalBatches.clear();
        orderActor = nullptr;
        orderView = nullptr;
        orderLeaf = -1;
        orderReady = false;
        actorLightCache.clear();
        for (auto& [actor, state] : occlusion) {
            if (state.query) {
                device->deleteQuery(state.query);
            }
        }
        occlusion.clear();
    }

    Canvas2D& SceneRenderer::canvas()
    {
        return device->canvas();
    }

    void SceneRenderer::beginAsyncProcedural(double nextTime)
    {
        if (proceduralAsyncActive) {
            worker.wait();
            proceduralAsyncActive = false;
        }
        proceduralAsyncActive = true;
        worker.run([this, nextTime]() {
            device->prepareProceduralTextures(nextTime);
        });
    }

    void SceneRenderer::waitAsyncProcedural()
    {
        if (proceduralAsyncActive) {
            worker.wait();
            proceduralAsyncActive = false;
        }
    }

    void SceneRenderer::beginFrame(int width, int height)
    {
        waitAsyncProcedural();
        frameStats = {};
        if (!timeSet) {
            double now = static_cast<double>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()) / 1e6;
            time = now - startTime;
        }
        currentTime = viewportTime >= 0 ? viewportTime : time;
        lightDelta = lastFrameTime < 0 ? 0 : std::clamp(static_cast<int32_t>((currentTime - lastFrameTime) * 768.0), 0, 255);
        lastFrameTime = currentTime;
        lightFrameCount++;
        tickLightRandoms(static_cast<float>(time));
        frameWidth = std::max(width, 1);
        frameHeight = std::max(height, 1);
        viewAspect = static_cast<float>(frameWidth) / static_cast<float>(frameHeight);
        device->beginTextureFrame(currentTime);
        offscreen = false;
        device->setGamma(gammaExponent);
        device->setViewport(0, 0, frameWidth, frameHeight);
        device->setDepthWrite(true);
        device->clear(true, true, 1.0f);
        device->beginCanvas(frameWidth, frameHeight);
    }

    void SceneRenderer::endFrame()
    {
        DX_TRACE_SCOPE("DX_CanvasFlush");
        device->flushCanvas();
        device->setBlend(BlendMode::Opaque);
        device->frameCounters(frameStats.drawCalls, frameStats.triangles, frameStats.lightmapUploads);
        device->canvasCounters(
            frameStats.canvasBatches,
            frameStats.canvasVerts,
            frameStats.canvasSamplerSwitches,
            frameStats.canvasScissorSwitches,
            frameStats.canvasTexSwitches,
            frameStats.canvasStateSwitches);
    }

    void SceneRenderer::applyBrightness(float brightness)
    {
        float exponent = 1.0f / (2.5f * std::max(brightness, 0.01f));
        gammaExponent = exponent;
        device->setGamma(exponent);
        device->flushCanvas();
    }

    void SceneRenderer::setOptions(const RenderOptions& newOptions)
    {
        device->setTextureOptions(newOptions.anisotropy, newOptions.trilinear, newOptions.textureRate);
        if (newOptions.smoothLightmaps != options.smoothLightmaps || newOptions.detailDistance != options.detailDistance) {
            device->setQuality(newOptions.smoothLightmaps, newOptions.detailDistance);
        }
        options = newOptions;
    }

    void SceneRenderer::readPixels(std::vector<uint8_t>& rgba, int& width, int& height)
    {
        device->flushCanvas();
        width = frameWidth;
        height = frameHeight;
        rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
        std::vector<uint8_t> raw(rgba.size());
        device->readPixels(width, height, raw.data());
        size_t stride = static_cast<size_t>(width) * 4;
        for (size_t y = 0; y < static_cast<size_t>(height); y++) {
            std::copy_n(raw.data() + y * stride, stride, rgba.data() + (static_cast<size_t>(height) - 1 - y) * stride);
        }
    }

    SceneRenderer::View SceneRenderer::makeView(const Vector& location, const Rotator& rotation, float fov, float nearPlane)
    {
        View view = makeView(location, rotationAxes(rotation), fov, nearPlane);
        view.rotation = rotation;
        return view;
    }

    SceneRenderer::View SceneRenderer::makeView(const Vector& location, const Coords& axes, float fov, float nearPlane)
    {
        View view;
        view.location = location;
        view.fov = fov;
        view.axes = axes;
        float aspect = viewAspect;
        view.tanHalfWidth = std::tan(fov * Pi / 360.0f);
        view.tanHalfHeight = view.tanHalfWidth / aspect;
        view.viewProj = mat4Multiply(projectionMatrix(fov, aspect, nearPlane, sceneFarPlane), viewMatrix(location, axes));
        return view;
    }

    UObject* SceneRenderer::zoneActor(uint8_t zone) const
    {
        if (levelData.model && zone < levelData.model->zones.size()) {
            UObject* actor = levelData.model->zones[zone].zoneActor;
            if (actor) {
                objects::ensureLoaded(actor);
                return actor;
            }
        }
        return levelData.levelInfo;
    }

    uint8_t SceneRenderer::pointZone(const Vector& p) const
    {
        UModel* model = levelData.model;
        if (!model || model->nodes.empty()) {
            return 0;
        }
        int32_t node = 0;
        uint8_t zoneIndex = 0;
        for (int guard = 0; guard < 10000 && node >= 0 && static_cast<size_t>(node) < model->nodes.size(); guard++) {
            const BspNode& current = model->nodes[static_cast<size_t>(node)];
            float distance = current.plane.x * p.x + current.plane.y * p.y + current.plane.z * p.z - current.plane.w;
            bool front = distance >= 0;
            zoneIndex = current.zone[front ? 1 : 0];
            int32_t next = front ? current.front : current.back;
            if (next <= 0) {
                break;
            }
            node = next;
        }
        return zoneIndex;
    }

    int32_t SceneRenderer::pointLeaf(const Vector& p) const
    {
        UModel* model = levelData.model;
        if (!model || model->nodes.empty()) {
            return -1;
        }
        int32_t node = 0;
        int32_t leaf = -1;
        for (int guard = 0; guard < 10000 && node >= 0 && static_cast<size_t>(node) < model->nodes.size(); guard++) {
            const BspNode& current = model->nodes[static_cast<size_t>(node)];
            float distance = current.plane.x * p.x + current.plane.y * p.y + current.plane.z * p.z - current.plane.w;
            bool front = distance >= 0;
            leaf = current.leaf[front ? 1 : 0];
            int32_t next = front ? current.front : current.back;
            if (next <= 0) {
                break;
            }
            node = next;
        }
        return leaf;
    }

    int32_t SceneRenderer::actorLeaf(UObject* actor) const
    {
        uint8_t* region = actor::Region(actor);
        if (*reinterpret_cast<UObject**>(region)) {
            int32_t leaf = *reinterpret_cast<const int32_t*>(region + sizeof(UObject*));
            if (leaf >= 0) {
                return leaf;
            }
        }
        return pointLeaf(actor::Location(actor));
    }

    uint8_t SceneRenderer::actorZone(UObject* actor) const
    {
        uint8_t* region = actor::Region(actor);
        if (*reinterpret_cast<UObject**>(region)) {
            return region[sizeof(UObject*) + sizeof(int32_t)];
        }
        return pointZone(actor::Location(actor));
    }

    UObject* SceneRenderer::zoneForActor(UObject* actor)
    {
        UObject* zone = *reinterpret_cast<UObject**>(actor::Region(actor));
        if (zone) {
            return zone;
        }
        return zoneActor(pointZone(actor::Location(actor)));
    }

    uint64_t SceneRenderer::visibleZones(uint8_t zone) const
    {
        UModel* model = levelData.model;
        if (!model || zone == 0 || zone >= model->zones.size()) {
            return ~0ull;
        }
        uint64_t mask = model->zones[zone].visibility;
        if (mask == 0) {
            return ~0ull;
        }
        return mask | 1ull | (1ull << zone);
    }

    bool SceneRenderer::inFrustum(const View& view, const Vector& center, float radius) const
    {
        Vector delta = center - view.location;
        float forward = delta.dot(view.axes.xAxis);
        if (forward < -radius) {
            return false;
        }
        if (forward > 0 && radius * static_cast<float>(frameWidth) * 0.5f < forward * view.tanHalfWidth) {
            return false;
        }
        for (const Plane& plane : view.cullPlanes) {
            if (plane.x * center.x + plane.y * center.y + plane.z * center.z + plane.w < -radius) {
                return false;
            }
        }
        return !sphereOutsideView(view, center, radius);
    }

    void SceneRenderer::occludeView(View& view, const std::vector<ScreenSpan>* open)
    {
        int32_t spanWidth = viewportWidth;
        int32_t spanHeight = viewportHeight;
#ifdef __ANDROID__
        if (spanWidth > 256 || spanHeight > 128) {
            float scale = std::min(256.0f / static_cast<float>(spanWidth), 128.0f / static_cast<float>(spanHeight));
            spanWidth = std::max(64, static_cast<int32_t>(std::round(static_cast<float>(spanWidth) * scale)));
            spanHeight = std::max(48, static_cast<int32_t>(std::round(static_cast<float>(spanHeight) * scale)));
        }
#endif
        view.spanWidth = spanWidth;
        view.spanHeight = spanHeight;
        VisibilityCacheEntry key;
        if (bspVisibilityCache) {
            const Vector& eye = view.location;
            const Coords& axes = view.axes;
            key.camera = { eye.x, eye.y, eye.z,
                axes.xAxis.x, axes.xAxis.y, axes.xAxis.z, axes.yAxis.x, axes.yAxis.y, axes.yAxis.z,
                axes.zAxis.x, axes.zAxis.y, axes.zAxis.z, view.tanHalfWidth, view.tanHalfHeight };
            for (int32_t i = 0; i < view.clipCount; ++i) {
                const Plane& plane = view.clipPlanes[static_cast<size_t>(i)];
                const size_t offset = 14 + static_cast<size_t>(i) * 4;
                key.camera[offset] = plane.x;
                key.camera[offset + 1] = plane.y;
                key.camera[offset + 2] = plane.z;
                key.camera[offset + 3] = plane.w;
            }
            key.zones = view.zoneMask;
            key.width = spanWidth;
            key.height = spanHeight;
            key.recursion = view.recursion;
            key.clipCount = view.clipCount;
            key.backdrop = levelData.hasBackdrop;
            key.restricted = open != nullptr;
            for (const auto& entry : visibilityCache) {
                if (!entry.visibility || entry.zones != key.zones || entry.width != key.width || entry.height != key.height
                    || entry.recursion != key.recursion || entry.clipCount != key.clipCount || entry.backdrop != key.backdrop
                    || entry.restricted != key.restricted || entry.camera != key.camera) {
                    continue;
                }
                if (!open || std::equal(open->begin(), open->end(), entry.open.begin(), entry.open.end(), [](const ScreenSpan& a, const ScreenSpan& b) {
                        return a.y == b.y && a.x0 == b.x0 && a.x1 == b.x1;
                    })) {
                    view.visibility = entry.visibility;
                    return;
                }
            }
        }
        std::shared_ptr<ViewVisibility> visibility;
        for (const auto& entry : visibilityPool) {
            if (entry.use_count() == 1) {
                visibility = entry;
                break;
            }
        }
        if (!visibility) {
            visibility = std::make_shared<ViewVisibility>();
            visibilityPool.push_back(visibility);
        }
        visibility->nodes.clear();
        visibility->nodeSequence.clear();
        visibility->leaves.clear();
        visibility->culled.clear();
        visibility->endSequence = 0;
        visibility->tileCols = 0;
        visibility->tileRows = 0;
        visibility->tileColumns = 0;
        visibility->tileRowCount = 0;
        for (auto& mirror : visibility->mirrorSpans) {
            mirror.clear();
        }
        visibility->backdropSpans.clear();
        view.visibility = visibility;
        visibility->mirrorSpans.resize(levelData.mirrors.size());
        UModel* model = levelData.model;
        if (!model || model->nodes.empty()) {
            return;
        }
        if (open) {
            spans.reset(spanWidth, spanHeight, *open);
        } else {
            spans.reset(spanWidth, spanHeight);
        }
        const Vector& eye = view.location;
        const Coords& axes = view.axes;
        float halfWidth = static_cast<float>(spanWidth) * 0.5f;
        float halfHeight = static_cast<float>(spanHeight) * 0.5f;
        float scaleX = halfWidth / view.tanHalfWidth;
        float scaleY = halfHeight / view.tanHalfHeight;
        float guardWidth = view.tanHalfWidth * 1.02f;
        float guardHeight = view.tanHalfHeight * 1.02f;
        struct FrustumPlane {
            float x, y, z, w;
            float ax, ay, az;
        };
        std::array<FrustumPlane, 24> planes;
        int32_t planeCount = 0;
        auto addPlane = [&](const Vector& normal, const Vector& point) {
            planes[static_cast<size_t>(planeCount++)] = { normal.x, normal.y, normal.z, -normal.dot(point),
                std::abs(normal.x), std::abs(normal.y), std::abs(normal.z) };
        };
        addPlane(axes.xAxis, eye + axes.xAxis * sceneNearPlane);
        addPlane(axes.xAxis * guardWidth - axes.yAxis, eye);
        addPlane(axes.xAxis * guardWidth + axes.yAxis, eye);
        addPlane(axes.xAxis * guardHeight - axes.zAxis, eye);
        addPlane(axes.xAxis * guardHeight + axes.zAxis, eye);
        for (int32_t i = 0; i < view.clipCount; i++) {
            const Plane& cp = view.clipPlanes[static_cast<size_t>(i)];
            planes[static_cast<size_t>(planeCount++)] = { cp.x, cp.y, cp.z, cp.w,
                std::abs(cp.x), std::abs(cp.y), std::abs(cp.z) };
        }
        const uint32_t clipOnlyMask = (1u << static_cast<uint32_t>(planeCount)) - 1u;
        if (fastPrewarm && !view.cullPlanes.empty()) {
            for (size_t i = 0; i < view.cullPlanes.size() && planeCount < 24; i++) {
                const Plane& cp = view.cullPlanes[i];
                if (view.clipCount > 0 && i + 1 == view.cullPlanes.size()
                    && cp.x == view.clipPlanes[0].x && cp.y == view.clipPlanes[0].y
                    && cp.z == view.clipPlanes[0].z && cp.w == view.clipPlanes[0].w) {
                    continue;
                }
                planes[static_cast<size_t>(planeCount++)] = { cp.x, cp.y, cp.z, cp.w,
                    std::abs(cp.x), std::abs(cp.y), std::abs(cp.z) };
            }
        }
        auto distance = [](const FrustumPlane& plane, const Vector& point) {
            return plane.x * point.x + plane.y * point.y + plane.z * point.z + plane.w;
        };
        const Vector scaledY = axes.yAxis * scaleX;
        const Vector scaledZ = axes.zAxis * scaleY;
        const float eyeDotX = eye.dot(axes.xAxis);
        const float eyeDotY = eye.dot(scaledY);
        const float eyeDotZ = eye.dot(scaledZ);
        const Vector absF { std::abs(axes.xAxis.x), std::abs(axes.xAxis.y), std::abs(axes.xAxis.z) };
        const Vector absR { std::abs(scaledY.x), std::abs(scaledY.y), std::abs(scaledY.z) };
        const Vector absU { std::abs(scaledZ.x), std::abs(scaledZ.y), std::abs(scaledZ.z) };
        auto project = [&](const Vector& point) {
            const float invF = 1.0f / (point.dot(axes.xAxis) - eyeDotX);
            return ScreenPoint { halfWidth + (point.dot(scaledY) - eyeDotY) * invF, halfHeight - (point.dot(scaledZ) - eyeDotZ) * invF };
        };
        auto boxVisible = [&](const Vector& boundCenter, const Vector& boundExtent, uint32_t& planeMask) {
            uint32_t mask = planeMask;
            uint32_t iter = mask;
            while (iter != 0) {
                const int32_t p = std::countr_zero(iter);
                const uint32_t bit = 1u << static_cast<uint32_t>(p);
                iter &= iter - 1;
                const FrustumPlane& plane = planes[static_cast<size_t>(p)];
                const float d = plane.x * boundCenter.x + plane.y * boundCenter.y + plane.z * boundCenter.z + plane.w;
                const float r = plane.ax * boundExtent.x + plane.ay * boundExtent.y + plane.az * boundExtent.z;
                if (d + r < 0.0f) {
                    return false;
                }
                if (d - r >= 0.0f) {
                    mask &= ~bit;
                }
            }
            planeMask = mask;
            if (!spans.hasCoverage()) {
                return true;
            }
            const float cx = boundCenter.x - eye.x;
            const float cy = boundCenter.y - eye.y;
            const float cz = boundCenter.z - eye.z;
            const float ex = boundExtent.x;
            const float ey = boundExtent.y;
            const float ez = boundExtent.z;
            const float midF = cx * axes.xAxis.x + cy * axes.xAxis.y + cz * axes.xAxis.z;
            const float radF = ex * absF.x + ey * absF.y + ez * absF.z;
            const float minF = midF - radF;
            if (minF < sceneNearPlane) {
                return spans.rectVisible(0, 0, spanWidth, spanHeight);
            }
            const float maxF = midF + radF;
            const float midR = cx * scaledY.x + cy * scaledY.y + cz * scaledY.z;
            const float radR = ex * absR.x + ey * absR.y + ez * absR.z;
            const float minR = midR - radR;
            const float maxR = midR + radR;
            const float midU = cx * scaledZ.x + cy * scaledZ.y + cz * scaledZ.z;
            const float radU = ex * absU.x + ey * absU.y + ez * absU.z;
            const float minU = midU - radU;
            const float maxU = midU + radU;
            const float invMinF = 1.0f / minF;
            const float invMaxF = 1.0f / maxF;
            const float minRelX = minR < 0.0f ? minR * invMinF : minR * invMaxF;
            const float maxRelX = maxR > 0.0f ? maxR * invMinF : maxR * invMaxF;
            const float minRelY = minU < 0.0f ? minU * invMinF : minU * invMaxF;
            const float maxRelY = maxU > 0.0f ? maxU * invMinF : maxU * invMaxF;
            const float left = std::clamp(halfWidth + minRelX, 0.0f, static_cast<float>(spanWidth));
            const float right = std::clamp(halfWidth + maxRelX, 0.0f, static_cast<float>(spanWidth));
            const float top = std::clamp(halfHeight - maxRelY, 0.0f, static_cast<float>(spanHeight));
            const float bottom = std::clamp(halfHeight - minRelY, 0.0f, static_cast<float>(spanHeight));
            return spans.rectVisible(static_cast<int32_t>(left) - 1, static_cast<int32_t>(top) - 1, static_cast<int32_t>(right) + 2, static_cast<int32_t>(bottom) + 2);
        };
        bool mirrorsActive = view.recursion < MaxFrameRecursion - 1;
        const OccNode* occNodes = levelData.occNodes.data();
        const size_t nodeCount = levelData.occNodes.size();
        const Vector* occPoints = levelData.occPoints.data();
        const size_t leafCount = model->leaves.size();
        int32_t sequence = 0;
        Vector clipA[64];
        Vector clipB[64];
        ScreenPoint screen[64];
        std::vector<ScreenPoint>& pendingPoints = scratchPendingPoints;
        std::vector<int32_t>& pendingCounts = scratchPendingCounts;
        pendingPoints.clear();
        pendingCounts.clear();
        auto processPolygon = [&](int32_t index, uint32_t planeMask) {
            const OccNode& node = occNodes[static_cast<size_t>(index)];
            if (node.polyCount < 3 || !(view.zoneMask & node.emitZoneMask)) {
                return;
            }
            const uint32_t flags = node.flags;
            const float side = node.plane.x * eye.x + node.plane.y * eye.y + node.plane.z * eye.z - node.plane.w;
            const bool twoSided = (flags & (PF_TwoSided | PF_Portal)) != 0;
            if (side < -1.0f && !twoSided) {
                return;
            }
            const bool backdrop = (flags & PF_FakeBackdrop) && levelData.hasBackdrop;
            const Vector* polyVerts = occPoints + node.polyStart;
            int32_t count = static_cast<int32_t>(node.polyCount);
            uint32_t iter = planeMask & clipOnlyMask;
            if (iter != 0) {
                const Vector* src = polyVerts;
                Vector* scratchDst = clipA;
                Vector* scratchAlt = clipB;
                float dists[64];
                while (iter != 0 && count >= 3) {
                    const int32_t p = std::countr_zero(iter);
                    iter &= iter - 1;
                    const FrustumPlane& plane = planes[static_cast<size_t>(p)];
                    bool allIn = true;
                    bool anyIn = false;
                    for (int32_t i = 0; i < count; i++) {
                        float d = distance(plane, src[i]);
                        dists[i] = d;
                        if (d >= 0) {
                            anyIn = true;
                        } else {
                            allIn = false;
                        }
                    }
                    if (!anyIn) {
                        return;
                    }
                    if (allIn) {
                        continue;
                    }
                    int32_t produced = 0;
                    for (int32_t i = 0; i < count; i++) {
                        int32_t nextIdx = (i + 1 < count) ? (i + 1) : 0;
                        const Vector& a = src[i];
                        const Vector& b = src[nextIdx];
                        float da = dists[i];
                        float db = dists[nextIdx];
                        if (da >= 0) {
                            scratchDst[produced++] = a;
                        }
                        if ((da >= 0) != (db >= 0) && produced < 63) {
                            scratchDst[produced++] = a + (b - a) * (da / (da - db));
                        }
                    }
                    src = scratchDst;
                    std::swap(scratchDst, scratchAlt);
                    count = produced;
                }
                if (count < 3) {
                    return;
                }
                polyVerts = src;
            }
            for (int32_t i = 0; i < count; i++) {
                screen[i] = project(polyVerts[i]);
            }
            const int32_t mirror = mirrorsActive && (flags & PF_Mirrored) ? static_cast<int32_t>(node.mirror) : -1;
            const bool occluder = mirror >= 0 || backdrop || !(flags & (PF_Masked | PF_Translucent | PF_Modulated | PF_Invisible | PF_Portal));
            scratchSpans.clear();
            if (!spans.polygonVisible(screen, count, (mirror >= 0 || backdrop) ? &scratchSpans : nullptr)) {
                return;
            }
            visibility->nodes.push_back(index);
            visibility->nodeSequence.push_back(sequence++);
            if (mirror >= 0) {
                std::vector<ScreenSpan>& target = visibility->mirrorSpans[static_cast<size_t>(mirror)];
                target.insert(target.end(), scratchSpans.begin(), scratchSpans.end());
            } else if (backdrop) {
                visibility->backdropSpans.insert(visibility->backdropSpans.end(), scratchSpans.begin(), scratchSpans.end());
            }
            if (occluder && (side > 0 || twoSided)) {
                pendingCounts.push_back(backdrop ? -count : count);
                pendingPoints.insert(pendingPoints.end(), screen, screen + count);
            }
        };
        auto visitLeaf = [&](int32_t leaf) {
            if (leaf >= 0 && static_cast<size_t>(leaf) < leafCount) {
                visibility->leaves.emplace_back(leaf, sequence);
            }
            sequence++;
        };
        const uint32_t fullPlaneMask = (1u << static_cast<uint32_t>(planeCount)) - 1u;
        std::vector<OccStackEntry>& stack = scratchOccStack;
        stack.clear();
        stack.push_back({ 0, 0, fullPlaneMask, 0, -1 });
        while (!stack.empty() && !spans.full()) {
            const OccStackEntry entry = stack.back();
            stack.pop_back();
            const int32_t index = entry.index;
            uint32_t planeMask = entry.planeMask;
            if (entry.stage == 0) {
                const OccNode& node = occNodes[static_cast<size_t>(index)];
                const bool zoneHidden = view.zoneMask != ~0ull && node.zoneMask && !(node.zoneMask & view.zoneMask);
                if (zoneHidden || (node.hasBound && !boxVisible(node.boundCenter, node.boundExtent, planeMask))) {
                    visibility->culled.emplace_back(index, sequence++);
                    continue;
                }
                const bool front = node.plane.x * eye.x + node.plane.y * eye.y + node.plane.z * eye.z - node.plane.w > 0;
                const int32_t nearChild = front ? node.front : node.back;
                const int32_t farChild = front ? node.back : node.front;
                const int32_t farLeaf = node.leaf[front ? 0 : 1];
                if (farChild > 0) {
                    __builtin_prefetch(&occNodes[static_cast<size_t>(farChild)], 0, 0);
                }
                stack.push_back({ index, 1, planeMask, farChild, farLeaf });
                if (nearChild > 0) {
                    __builtin_prefetch(&occNodes[static_cast<size_t>(nearChild)], 0, 1);
                    stack.push_back({ nearChild, 0, planeMask, 0, -1 });
                } else {
                    if (node.polyCount >= 3) {
                        __builtin_prefetch(occPoints + node.polyStart, 0, 1);
                    }
                    visitLeaf(node.leaf[front ? 1 : 0]);
                }
                continue;
            }
            pendingPoints.clear();
            pendingCounts.clear();
            const OccNode& headNode = occNodes[static_cast<size_t>(index)];
            if (headNode.polyCount >= 3) {
                __builtin_prefetch(occPoints + headNode.polyStart, 0, 1);
            }
            for (int32_t plane = index; plane >= 0 && static_cast<size_t>(plane) < nodeCount;) {
                const int32_t next = occNodes[static_cast<size_t>(plane)].iPlane;
                if (next >= 0 && next != plane && static_cast<size_t>(next) < nodeCount) {
                    __builtin_prefetch(&occNodes[static_cast<size_t>(next)], 0, 1);
                }
                processPolygon(plane, planeMask);
                if (next == plane) {
                    break;
                }
                plane = next;
            }
            size_t offset = 0;
            for (int32_t signedCount : pendingCounts) {
                const bool isBackdrop = signedCount < 0;
                const int32_t count = isBackdrop ? -signedCount : signedCount;
                spans.occlude(pendingPoints.data() + offset, count, isBackdrop ? std::numeric_limits<int32_t>::max() : sequence);
                offset += static_cast<size_t>(count);
            }
            if (entry.farChild > 0) {
                stack.push_back({ entry.farChild, 0, planeMask, 0, -1 });
            } else {
                visitLeaf(entry.farLeaf);
            }
        }
        visibility->endSequence = sequence;
        if (!open) {
            spans.exportTileCover(visibility->tileCoverSeq, visibility->tileCols, visibility->tileRows, visibility->tileColumns, visibility->tileRowCount);
        }
        if (bspVisibilityCache) {
            auto& entry = visibilityCache[nextVisibilityCache];
            std::swap(key.open, entry.open);
            if (open) {
                key.open.assign(open->begin(), open->end());
            } else {
                key.open.clear();
            }
            key.visibility = std::move(visibility);
            entry = std::move(key);
            nextVisibilityCache = (nextVisibilityCache + 1) % visibilityCache.size();
        }
    }

    void SceneRenderer::gatherVisible(const View& view)
    {
        for (int32_t batch : touchedBatches) {
            levelData.batchRanges[static_cast<size_t>(batch)].clear();
        }
        touchedBatches.clear();
        visibleStamp++;
        if (!view.visibility) {
            return;
        }
        UModel* model = levelData.model;
        const ViewVisibility& visibility = *view.visibility;
        for (size_t i = 0; i < visibility.nodes.size(); i++) {
            if (i + 4 < visibility.nodes.size()) {
                const size_t pfNode = static_cast<size_t>(visibility.nodes[i + 4]);
                __builtin_prefetch(&model->nodes[pfNode], 0, 1);
                __builtin_prefetch(&levelData.nodeEmitStart[pfNode], 0, 1);
            }
            const int32_t node = visibility.nodes[i];
            const size_t nodeIdx = static_cast<size_t>(node);
            nodeOrder[nodeIdx] = -visibility.nodeSequence[i];
            levelData.nodeStamp[nodeIdx] = visibleStamp;
            levelData.surfStamp[static_cast<size_t>(model->nodes[nodeIdx].surf)] = visibleStamp;
            for (int32_t e = levelData.nodeEmitStart[nodeIdx]; e < levelData.nodeEmitStart[nodeIdx + 1]; e++) {
                const NodeEmit& emit = levelData.nodeEmits[static_cast<size_t>(e)];
                std::vector<std::array<int32_t, 3>>& ranges = levelData.batchRanges[static_cast<size_t>(emit.batch)];
                if (ranges.empty()) {
                    touchedBatches.push_back(emit.batch);
                }
                ranges.push_back({ emit.first, emit.count, node });
            }
        }
        for (const auto& [leaf, sequence] : visibility.leaves) {
            leafOrder[static_cast<size_t>(leaf)] = -sequence;
            levelData.leafStamp[static_cast<size_t>(leaf)] = visibleStamp;
            if (fastCull && !levelData.visSubtreeStamp.empty() && static_cast<size_t>(leaf) + 1 < levelData.leafParentStart.size()) {
                const int32_t start = levelData.leafParentStart[static_cast<size_t>(leaf)];
                const int32_t end = levelData.leafParentStart[static_cast<size_t>(leaf) + 1];
                for (int32_t k = start; k < end; ++k) {
                    int32_t p = levelData.leafParents[static_cast<size_t>(k)];
                    while (p >= 0 && levelData.visSubtreeStamp[static_cast<size_t>(p)] != visibleStamp) {
                        levelData.visSubtreeStamp[static_cast<size_t>(p)] = visibleStamp;
                        p = levelData.nodeParent[static_cast<size_t>(p)];
                    }
                }
            }
        }
        for (const auto& [node, sequence] : visibility.culled) {
            levelData.cullOrder[static_cast<size_t>(node)] = -sequence;
            levelData.cullStamp[static_cast<size_t>(node)] = visibleStamp;
        }
        fallbackOrder = -visibility.endSequence - 1;
    }

    bool SceneRenderer::sphereReachesVisible(const View& view, const Vector& center, float radius, int32_t knownLeaf)
    {
        UModel* model = levelData.model;
        if (!view.visibility || !model || model->nodes.empty()) {
            return true;
        }
        int32_t leaf = knownLeaf >= 0 ? knownLeaf : pointLeaf(center);
        if (leaf >= 0 && static_cast<size_t>(leaf) < levelData.leafStamp.size() && levelData.leafStamp[static_cast<size_t>(leaf)] == visibleStamp) {
            return true;
        }
        if (fastCull && !levelData.visSubtreeStamp.empty() && levelData.visSubtreeStamp[0] != visibleStamp) {
            return false;
        }
        static thread_local std::vector<int32_t> stack;
        stack.clear();
        stack.push_back(0);
        const bool useOcc = levelData.occNodes.size() == model->nodes.size();
        const OccNode* occNodes = useOcc ? levelData.occNodes.data() : nullptr;
        for (int32_t budget = 256; !stack.empty(); budget--) {
            if (budget <= 0) {
                return true;
            }
            int32_t index = stack.back();
            stack.pop_back();
            if (levelData.cullStamp[static_cast<size_t>(index)] == visibleStamp) {
                continue;
            }
            const Plane& plane = useOcc ? occNodes[static_cast<size_t>(index)].plane : model->nodes[static_cast<size_t>(index)].plane;
            const int32_t front = useOcc ? occNodes[static_cast<size_t>(index)].front : model->nodes[static_cast<size_t>(index)].front;
            const int32_t back = useOcc ? occNodes[static_cast<size_t>(index)].back : model->nodes[static_cast<size_t>(index)].back;
            const int32_t leaf0 = useOcc ? occNodes[static_cast<size_t>(index)].leaf[0] : model->nodes[static_cast<size_t>(index)].leaf[0];
            const int32_t leaf1 = useOcc ? occNodes[static_cast<size_t>(index)].leaf[1] : model->nodes[static_cast<size_t>(index)].leaf[1];
            float distance = plane.x * center.x + plane.y * center.y + plane.z * center.z - plane.w;
            for (int32_t side = 1; side >= 0; side--) {
                if (side ? distance <= -radius : distance >= radius) {
                    continue;
                }
                int32_t child = side ? front : back;
                if (child > 0) {
                    if (fastCull && !levelData.visSubtreeStamp.empty() && levelData.visSubtreeStamp[static_cast<size_t>(child)] != visibleStamp) {
                        continue;
                    }
                    if (useOcc) {
                        __builtin_prefetch(&occNodes[static_cast<size_t>(child)], 0, 1);
                    }
                    stack.push_back(child);
                    continue;
                }
                int32_t touched = side ? leaf1 : leaf0;
                if (touched >= 0 && static_cast<size_t>(touched) < levelData.leafStamp.size() && levelData.leafStamp[static_cast<size_t>(touched)] == visibleStamp) {
                    return true;
                }
            }
        }
        return false;
    }

    bool SceneRenderer::actorOccludedBySpanTiles(UObject* actor, const View& view, int32_t knownLeaf) const
    {
        if (view.recursion != 0 || view.spanWidth <= 0 || view.spanHeight <= 0 || !view.visibility
            || view.visibility->tileCols <= 0 || view.visibility->tileRows <= 0
            || !levelData.model || levelData.model->nodes.empty() || actor::DrawType(actor) != DT_Mesh) {
            return false;
        }
        UObject* meshObject = actor::Mesh(actor);
        if (!meshObject) {
            return false;
        }
        UMesh* mesh = cast<UMesh>(meshObject);
        if (!mesh) {
            return false;
        }
        const Vector center = actor::Location(actor) + actor::PrePivot(actor);
        float radius = 0.0f;
        auto found = meshDrawCaches.find({ actor, mesh, actor, false });
        if (found != meshDrawCaches.end() && found->second.valid) {
            const MeshDrawCache& cache = found->second;
            const float cachedScale = cache.transform.x.size();
            const float drawScale = std::abs(actor::DrawScale(actor));
            if (cachedScale > 0.0f && std::abs(drawScale - cachedScale) <= cachedScale * 0.02f) {
                radius = cache.sphereRadius + (cache.sphereCenter - cache.transform.origin).size() + 32.0f;
            }
        }
        if (radius <= 0.0f) {
            if (!mesh->meshBounds.valid) {
                return false;
            }
            radius = actorRadius(actor);
        }
        if (actor->hasClassBit(CLS_Pawn) && pawn::Weapon(actor) != nullptr) {
            radius += 24.0f;
        }

        const Vector& eye = view.location;
        const Coords& axes = view.axes;
        const float dx0 = (center.x - radius) - eye.x;
        const float dx1 = (center.x + radius) - eye.x;
        const float dy0 = (center.y - radius) - eye.y;
        const float dy1 = (center.y + radius) - eye.y;
        const float dz0 = (center.z - radius) - eye.z;
        const float dz1 = (center.z + radius) - eye.z;
        const float fx0 = dx0 * axes.xAxis.x;
        const float fx1 = dx1 * axes.xAxis.x;
        const float fy0 = dy0 * axes.xAxis.y;
        const float fy1 = dy1 * axes.xAxis.y;
        const float fz0 = dz0 * axes.xAxis.z;
        const float fz1 = dz1 * axes.xAxis.z;
        const float minF = std::min(fx0, fx1) + std::min(fy0, fy1) + std::min(fz0, fz1);
        if (minF <= sceneNearPlane) {
            return false;
        }
        const float maxF = std::max(fx0, fx1) + std::max(fy0, fy1) + std::max(fz0, fz1);
        const float halfWidth = static_cast<float>(view.spanWidth) * 0.5f;
        const float halfHeight = static_cast<float>(view.spanHeight) * 0.5f;
        const Vector scaledY = axes.yAxis * (halfWidth / view.tanHalfWidth);
        const Vector scaledZ = axes.zAxis * (halfHeight / view.tanHalfHeight);
        const float rx0 = dx0 * scaledY.x;
        const float rx1 = dx1 * scaledY.x;
        const float ry0 = dy0 * scaledY.y;
        const float ry1 = dy1 * scaledY.y;
        const float rz0 = dz0 * scaledY.z;
        const float rz1 = dz1 * scaledY.z;
        const float minR = std::min(rx0, rx1) + std::min(ry0, ry1) + std::min(rz0, rz1);
        const float maxR = std::max(rx0, rx1) + std::max(ry0, ry1) + std::max(rz0, rz1);
        const float ux0 = dx0 * scaledZ.x;
        const float ux1 = dx1 * scaledZ.x;
        const float uy0 = dy0 * scaledZ.y;
        const float uy1 = dy1 * scaledZ.y;
        const float uz0 = dz0 * scaledZ.z;
        const float uz1 = dz1 * scaledZ.z;
        const float minU = std::min(ux0, ux1) + std::min(uy0, uy1) + std::min(uz0, uz1);
        const float maxU = std::max(ux0, ux1) + std::max(uy0, uy1) + std::max(uz0, uz1);
        const float invMinF = 1.0f / minF;
        const float invMaxF = 1.0f / maxF;
        const float minRelX = minR < 0.0f ? minR * invMinF : minR * invMaxF;
        const float maxRelX = maxR > 0.0f ? maxR * invMinF : maxR * invMaxF;
        const float minRelY = minU < 0.0f ? minU * invMinF : minU * invMaxF;
        const float maxRelY = maxU > 0.0f ? maxU * invMinF : maxU * invMaxF;
        const float left = std::clamp(halfWidth + minRelX, -1.0f, static_cast<float>(view.spanWidth) + 1.0f);
        const float right = std::clamp(halfWidth + maxRelX, -1.0f, static_cast<float>(view.spanWidth) + 1.0f);
        const float top = std::clamp(halfHeight - maxRelY, -1.0f, static_cast<float>(view.spanHeight) + 1.0f);
        const float bottom = std::clamp(halfHeight - minRelY, -1.0f, static_cast<float>(view.spanHeight) + 1.0f);
        const int32_t sx0 = static_cast<int32_t>(std::floor(left)) - 1;
        const int32_t sy0 = static_cast<int32_t>(std::floor(top)) - 1;
        const int32_t sx1 = static_cast<int32_t>(std::ceil(right)) + 1;
        const int32_t sy1 = static_cast<int32_t>(std::ceil(bottom)) + 1;
        const ViewVisibility& vis = *view.visibility;
        const int32_t maxCoverSeq = SpanBuffer::rectMaxCoverSeq(vis.tileCoverSeq, vis.tileCols, vis.tileRows, vis.tileColumns, vis.tileRowCount, sx0, sy0, sx1, sy1);
        if (maxCoverSeq == std::numeric_limits<int32_t>::max()) {
            return false;
        }
        if (maxCoverSeq < 0) {
            return true;
        }

        if (knownLeaf >= 0 && static_cast<size_t>(knownLeaf) < levelData.leafStamp.size()
            && levelData.leafStamp[static_cast<size_t>(knownLeaf)] == visibleStamp
            && -leafOrder[static_cast<size_t>(knownLeaf)] < maxCoverSeq) {
            return false;
        }

        if (levelData.occNodes.empty()) {
            return false;
        }
        const OccNode* occNodes = levelData.occNodes.data();
        int32_t stack[128];
        int32_t sp = 0;
        stack[sp++] = 0;
        for (int32_t budget = 256; sp > 0; budget--) {
            if (budget <= 0) {
                return false;
            }
            const int32_t index = stack[--sp];
            if (levelData.cullStamp[static_cast<size_t>(index)] == visibleStamp) {
                continue;
            }
            const OccNode& node = occNodes[static_cast<size_t>(index)];
            const float distance = node.plane.x * center.x + node.plane.y * center.y + node.plane.z * center.z - node.plane.w;
            for (int32_t side = 1; side >= 0; side--) {
                if (side ? distance <= -radius : distance >= radius) {
                    continue;
                }
                const int32_t child = side ? node.front : node.back;
                if (child > 0) {
                    if (fastCull && !levelData.visSubtreeStamp.empty() && levelData.visSubtreeStamp[static_cast<size_t>(child)] != visibleStamp) {
                        continue;
                    }
                    if (sp >= 128) {
                        return false;
                    }
                    stack[sp++] = child;
                    continue;
                }
                const int32_t touched = node.leaf[side];
                if (touched >= 0 && static_cast<size_t>(touched) < levelData.leafStamp.size()
                    && levelData.leafStamp[static_cast<size_t>(touched)] == visibleStamp
                    && -leafOrder[static_cast<size_t>(touched)] < maxCoverSeq) {
                    return false;
                }
            }
        }
        return true;
    }

    float SceneRenderer::actorRadius(UObject* actor) const
    {
        float drawScale = std::max(std::abs(actor::DrawScale(actor)), 0.01f);
        UObject* meshObject = actor::Mesh(actor);
        if (actor::DrawType(actor) == DT_Mesh && meshObject) {
            UMesh* mesh = cast<UMesh>(meshObject);
            if (mesh && mesh->meshBounds.valid) {
                if (mesh->cachedBoundRadius < 0.0f) {
                    Vector d0 = (mesh->meshBounds.min - mesh->origin) * mesh->scale;
                    Vector d1 = (mesh->meshBounds.max - mesh->origin) * mesh->scale;
                    Vector furthest {
                        std::max(std::abs(d0.x), std::abs(d1.x)),
                        std::max(std::abs(d0.y), std::abs(d1.y)),
                        std::max(std::abs(d0.z), std::abs(d1.z)),
                    };
                    mesh->cachedBoundRadius = furthest.size();
                }
                return mesh->cachedBoundRadius * drawScale + 32.0f;
            }
            return 256.0f * drawScale;
        }
        if (actor::DrawType(actor) == DT_Brush) {
            UObject* brushObject = actor::Brush(actor);
            if (brushObject) {
                objects::ensureLoaded(brushObject);
            }
            UModel* brush = brushObject ? cast<UModel>(brushObject) : nullptr;
            if (!brush || !brush->bounds.valid) {
                return 4096.0f;
            }
            Vector scale = scaleOf(brush::MainScale(actor));
            Vector prePivot = actor::PrePivot(actor);
            float radius = 0;
            for (int32_t c = 0; c < 8; c++) {
                Vector corner { (c & 1) ? brush->bounds.max.x : brush->bounds.min.x, (c & 2) ? brush->bounds.max.y : brush->bounds.min.y, (c & 4) ? brush->bounds.max.z : brush->bounds.min.z };
                radius = std::max(radius, ((corner - prePivot) * scale).size());
            }
            return radius + 32.0f;
        }
        return 128.0f * drawScale + 32.0f;
    }

    void SceneRenderer::buildLevel(ULevel* level, const std::vector<UObject*>& actors)
    {
        flushLevel();
        levelData.level = level;
        levelData.model = level->model;
        objects::ensureLoaded(level->model);
        for (UObject* actor : actors) {
            if (actor && actor->hasClassBit(CLS_LevelInfo)) {
                levelData.levelInfo = actor;
                break;
            }
        }
        UModel* model = level->model;
        if (!model) {
            return;
        }

        std::vector<int32_t> surfZone(model->surfs.size(), -1);
        for (const BspNode& node : model->nodes) {
            if (node.surf >= 0 && static_cast<size_t>(node.surf) < surfZone.size() && surfZone[static_cast<size_t>(node.surf)] < 0) {
                surfZone[static_cast<size_t>(node.surf)] = node.zone[1];
            }
        }
        std::vector<Vector> surfAmbient(model->surfs.size());
        for (size_t i = 0; i < model->surfs.size(); i++) {
            surfAmbient[i] = zoneAmbient(zoneActor(static_cast<uint8_t>(std::max(surfZone[i], 0))));
        }
        std::vector<LightmapVariant> variants;
        std::set<std::pair<int32_t, uint8_t>> variantKeys;
        for (const BspNode& node : model->nodes) {
            if (node.surf < 0 || static_cast<size_t>(node.surf) >= model->surfs.size()) {
                continue;
            }
            const BspSurf& surf = model->surfs[static_cast<size_t>(node.surf)];
            for (int side = 1; side >= 0; side--) {
                if (side == 0 && !(surf.polyFlags & (PF_TwoSided | PF_Portal))) {
                    continue;
                }
                uint8_t zone = node.zone[side];
                Vector ambient = zoneAmbient(zoneActor(zone));
                if (sameVector(ambient, surfAmbient[static_cast<size_t>(node.surf)])) {
                    continue;
                }
                if (variantKeys.insert({ node.surf, zone }).second) {
                    variants.push_back({ node.surf, zone, ambient });
                }
            }
        }
        lightmaps.build(model, surfAmbient, static_cast<float>(time), {}, nullptr, &variants);
        levelData.fogFrame.assign(model->surfs.size(), 0);
        levelData.fogCache.assign(model->surfs.size(), {});
        levelData.fogged.assign(model->surfs.size(), 0);
        levelData.surfNodes.assign(model->surfs.size(), {});
        for (size_t i = 0; i < model->nodes.size(); i++) {
            int32_t surf = model->nodes[i].surf;
            if (surf >= 0 && static_cast<size_t>(surf) < model->surfs.size()) {
                levelData.surfNodes[static_cast<size_t>(surf)].push_back(static_cast<int32_t>(i));
            }
        }
        levelData.surfFlags.assign(model->surfs.size(), 0);
        for (size_t i = 0; i < model->surfs.size(); i++) {
            UTexture* texture = asTexture(model->surfs[i].texture);
            if (!texture) {
                texture = levelData.levelInfo ? asTexture(levelinfo::DefaultTexture(levelData.levelInfo)) : nullptr;
            }
            levelData.surfFlags[i] = model->surfs[i].polyFlags | textureFlags(texture);
        }

        struct Key {
            UTexture* texture;
            uint32_t flags;
            int32_t page;
            uint8_t zone;
            bool reversed;

            bool operator<(const Key& o) const
            {
                if (texture != o.texture) {
                    return texture < o.texture;
                }
                if (flags != o.flags) {
                    return flags < o.flags;
                }
                if (page != o.page) {
                    return page < o.page;
                }
                if (zone != o.zone) {
                    return zone < o.zone;
                }
                return reversed < o.reversed;
            }
        };

        struct MirrorKey {
            int64_t nx = 0;
            int64_t ny = 0;
            int64_t nz = 0;
            int64_t dist = 0;
            uint8_t zone = 0;
            bool operator<(const MirrorKey& other) const
            {
                return std::tie(nx, ny, nz, dist, zone) < std::tie(other.nx, other.ny, other.nz, other.dist, other.zone);
            }
        };
        struct MirrorGroup {
            Vector normal;
            float distance = 0;
            uint32_t polyFlags = 0;
            std::vector<GLVertex> vertices;
        };

        std::map<Key, std::vector<GLVertex>> groups;
        std::map<UTexture*, std::pair<float, float>> texelSizes;
        std::map<Key, std::vector<GLVertex>> detailGroups;
        std::map<MirrorKey, MirrorGroup> mirrorGroups;
        std::vector<std::pair<int32_t, MirrorKey>> mirrorNodes;
        std::map<Key, std::vector<std::array<int32_t, 3>>> detailSizes;
        std::map<Key, std::vector<std::array<int32_t, 6>>> surfRanges;
        std::map<Key, std::vector<std::array<int32_t, 3>>> nodeRanges;
        for (const BspNode& node : model->nodes) {
            if (node.numVertices < 3 || node.surf < 0 || static_cast<size_t>(node.surf) >= model->surfs.size()) {
                continue;
            }
            const BspSurf& surf = model->surfs[static_cast<size_t>(node.surf)];
            if (surf.polyFlags & PF_Invisible) {
                continue;
            }
            if (surf.polyFlags & PF_FakeBackdrop) {
                levelData.hasBackdrop = true;
            }
            UTexture* texture = asTexture(surf.texture);
            if (!texture) {
                texture = levelData.levelInfo ? asTexture(levelinfo::DefaultTexture(levelData.levelInfo)) : nullptr;
            }
            float texWidth = texture && texture->width() ? static_cast<float>(texture->width()) : 64.0f;
            float texHeight = texture && texture->height() ? static_cast<float>(texture->height()) : 64.0f;
            if (texture && ProceduralTextures::isProcedural(texture)) {
                texWidth = static_cast<float>(std::max(bitmap::UClamp(texture), 1));
                texHeight = static_cast<float>(std::max(bitmap::VClamp(texture), 1));
                if (!texture->mips.empty() && texture->mips[0].width > 0) {
                    texWidth = static_cast<float>(texture->mips[0].width);
                    texHeight = static_cast<float>(texture->mips[0].height);
                }
            }
            float drawScale = texture && texture->data ? texture::DrawScale(texture) : 1.0f;
            if (drawScale <= 0) {
                drawScale = 1;
            }
            texelSizes[texture] = { texWidth * drawScale, texHeight * drawScale };
            const Vector& base = model->points.at(static_cast<size_t>(surf.pBase));
            const Vector& axisU = model->vectors.at(static_cast<size_t>(surf.vTextureU));
            const Vector& axisV = model->vectors.at(static_cast<size_t>(surf.vTextureV));
            Vector surfaceNormal = model->vectors.at(static_cast<size_t>(surf.vNormal)).normal();
            uint32_t combinedFlags = surf.polyFlags | textureFlags(texture);
            bool unlit = (combinedFlags & (PF_Unlit | PF_Modulated)) != 0;
            auto emit = [&](uint8_t zone, const Vector& sideAmbient, uint32_t flagMask, bool reversed) {
                int32_t page = -1;
                std::vector<GLVertex> polygon;
                for (uint8_t i = 0; i < node.numVertices; i++) {
                    const BspVert& vert = model->verts.at(static_cast<size_t>(node.vertPool) + i);
                    const Vector& point = model->points.at(static_cast<size_t>(vert.vertex));
                    GLVertex vertex;
                    vertex.x = point.x;
                    vertex.y = point.y;
                    vertex.z = point.z;
                    vertex.setNormal(surfaceNormal.x, surfaceNormal.y, surfaceNormal.z);
                    vertex.u = ((point - base).dot(axisU) + static_cast<float>(surf.panU)) / (texWidth * drawScale);
                    vertex.v = ((point - base).dot(axisV) + static_cast<float>(surf.panV)) / (texHeight * drawScale);
                    if (!unlit) {
                        int32_t vertexPage = -1;
                        if (lightmaps.texCoord(model, surf, point, vertex.lu, vertex.lv, vertexPage, zone)) {
                            page = vertexPage;
                        } else {
                            const Vector& zoneLight = sideAmbient;
                            Vector ambient = Vector { std::floor(zoneLight.x * 64.0f), std::floor(zoneLight.y * 64.0f), std::floor(zoneLight.z * 64.0f) } * (2.0f / 127.5f);
                            vertex.setColor(ambient.x, ambient.y, ambient.z);
                        }
                    }
                    polygon.push_back(vertex);
                }
                if (reversed) {
                    std::reverse(polygon.begin(), polygon.end());
                }
                Key key { texture, (surf.polyFlags | textureFlags(texture)) & flagMask, page, zone, reversed };
                if ((surf.polyFlags & PF_Mirrored) && !reversed) {
                    float planeDistance = surfaceNormal.dot(base);
                    MirrorKey mirrorKey {
                        static_cast<int64_t>(std::llround(surfaceNormal.x * 1000.0)),
                        static_cast<int64_t>(std::llround(surfaceNormal.y * 1000.0)),
                        static_cast<int64_t>(std::llround(surfaceNormal.z * 1000.0)),
                        static_cast<int64_t>(std::llround(planeDistance * 4.0)),
                        zone
                    };
                    MirrorGroup& mirrorGroup = mirrorGroups[mirrorKey];
                    if (mirrorGroup.vertices.empty()) {
                        mirrorGroup.normal = surfaceNormal;
                        mirrorGroup.distance = planeDistance;
                    }
                    mirrorGroup.polyFlags |= surf.polyFlags | textureFlags(texture);
                    mirrorNodes.push_back({ static_cast<int32_t>(&node - model->nodes.data()), mirrorKey });
                    for (size_t i = 1; i + 1 < polygon.size(); i++) {
                        mirrorGroup.vertices.push_back(polygon[0]);
                        mirrorGroup.vertices.push_back(polygon[i]);
                        mirrorGroup.vertices.push_back(polygon[i + 1]);
                    }
                }
                std::vector<GLVertex>& group = groups[key];
                if (polygon.size() >= 3) {
                    surfRanges[key].push_back({ static_cast<int32_t>(group.size()), static_cast<int32_t>((polygon.size() - 2) * 3), node.surf, node.zone[0], node.zone[1], static_cast<int32_t>(&node - model->nodes.data()) });
                    nodeRanges[key].push_back({ static_cast<int32_t>(group.size()), static_cast<int32_t>((polygon.size() - 2) * 3), static_cast<int32_t>(&node - model->nodes.data()) });
                }
                for (size_t i = 1; i + 1 < polygon.size(); i++) {
                    group.push_back(polygon[0]);
                    group.push_back(polygon[i]);
                    group.push_back(polygon[i + 1]);
                }
                UTexture* detail = texture && texture->data && !(surf.polyFlags & PF_Portal) ? asTexture(texture::DetailTexture(texture)) : nullptr;
                if (detail && polygon.size() >= 3) {
                    float detailScale = detail->data && texture::DrawScale(detail) > 0 ? texture::DrawScale(detail) : 1.0f;
                    float detailWidth = static_cast<float>(std::max(detail->width(), 1u)) * detailScale;
                    float detailHeight = static_cast<float>(std::max(detail->height(), 1u)) * detailScale;
                    std::vector<GLVertex>& detailGroup = detailGroups[key];
                    for (size_t i = 1; i + 1 < polygon.size(); i++) {
                        for (size_t corner : { size_t { 0 }, i, i + 1 }) {
                            GLVertex vertex = polygon[corner];
                            Vector point { vertex.x, vertex.y, vertex.z };
                            vertex.u = (point - base).dot(axisU) / detailWidth;
                            vertex.v = (point - base).dot(axisV) / detailHeight;
                            detailGroup.push_back(vertex);
                        }
                    }
                    detailSizes[key].push_back({ static_cast<int32_t>((polygon.size() - 2) * 3), node.surf, static_cast<int32_t>(&node - model->nodes.data()) });
                }
            };
            uint8_t frontZone = node.zone[1];
            uint8_t backZone = node.zone[0];
            Vector frontAmbient = zoneAmbient(zoneActor(frontZone));
            Vector backAmbient = zoneAmbient(zoneActor(backZone));
            if ((surf.polyFlags & (PF_TwoSided | PF_Portal)) && !unlit && !sameVector(frontAmbient, backAmbient)) {
                emit(frontZone, frontAmbient, ~PF_TwoSided, false);
                emit(backZone, backAmbient, ~PF_TwoSided, true);
            } else {
                emit(frontZone, frontAmbient, ~0u, false);
            }
        }

        std::vector<GLVertex> all;
        std::vector<GLVertex> detailVertices;
        for (auto& [key, vertices] : groups) {
            Batch batch;
            batch.texture = key.texture;
            batch.polyFlags = key.flags;
            batch.lightmapPage = key.page;
            batch.zone = key.zone;
            batch.reversed = key.reversed;
            auto isFogZone = [&](int32_t zone) {
                UObject* zoneObject = zoneActor(static_cast<uint8_t>(zone));
                return zoneObject && zoneObject->data && zoneObject->hasClassBit(CLS_ZoneInfo) && zoneinfo::bFogZone(zoneObject);
            };
            for (std::array<int32_t, 6> range : surfRanges[key]) {
                if (isFogZone(range[3]) || isFogZone(range[4])) {
                    batch.fogZone = true;
                }
            }
            if (batch.fogZone) {
                for (std::array<int32_t, 6> range : surfRanges[key]) {
                    range[0] += static_cast<int32_t>(all.size());
                    range[3] = isFogZone(range[3]) ? 1 : 0;
                    range[4] = isFogZone(range[4]) ? 1 : 0;
                    batch.surfPolys.push_back(range);
                }
            }
            for (std::array<int32_t, 3> range : nodeRanges[key]) {
                range[0] += static_cast<int32_t>(all.size());
                batch.nodePolys.push_back(range);
            }
            batch.uSize = texelSizes[key.texture].first;
            batch.vSize = texelSizes[key.texture].second;
            auto detailGroup = detailGroups.find(key);
            if (detailGroup != detailGroups.end()) {
                batch.detail = asTexture(texture::DetailTexture(key.texture));
                int32_t at = static_cast<int32_t>(detailVertices.size());
                for (const auto& [size, surfIndex, node] : detailSizes[key]) {
                    batch.detailPolys.push_back({ at, size, surfIndex, node });
                    at += size;
                }
                for (const GLVertex& vertex : detailGroup->second) {
                    levelData.detailPoints.push_back({ vertex.x, vertex.y, vertex.z });
                }
                detailVertices.insert(detailVertices.end(), detailGroup->second.begin(), detailGroup->second.end());
            }
            batch.first = static_cast<int32_t>(all.size());
            batch.count = static_cast<int32_t>(vertices.size());
            batch.boundsMin = { vertices[0].x, vertices[0].y, vertices[0].z };
            batch.boundsMax = batch.boundsMin;
            for (const GLVertex& vertex : vertices) {
                batch.boundsMin = { std::min(batch.boundsMin.x, vertex.x), std::min(batch.boundsMin.y, vertex.y), std::min(batch.boundsMin.z, vertex.z) };
                batch.boundsMax = { std::max(batch.boundsMax.x, vertex.x), std::max(batch.boundsMax.y, vertex.y), std::max(batch.boundsMax.z, vertex.z) };
            }
            all.insert(all.end(), vertices.begin(), vertices.end());
            levelData.batches.push_back(batch);
        }
        if (!all.empty()) {
            levelData.vao = device->createStatic(all);
        }
        levelData.vertices = all;
        for (const BspNode& node : model->nodes) {
            if (node.numVertices < 3 || node.surf < 0 || static_cast<size_t>(node.surf) >= model->surfs.size()) {
                continue;
            }
            std::vector<GLVertex> polygon;
            for (uint8_t i = 0; i < node.numVertices; i++) {
                const Vector& point = model->points.at(static_cast<size_t>(model->verts.at(static_cast<size_t>(node.vertPool) + i).vertex));
                GLVertex vertex;
                vertex.x = point.x;
                vertex.y = point.y;
                vertex.z = point.z;
                polygon.push_back(vertex);
            }
            for (size_t i = 0; i < polygon.size(); i++) {
                levelData.wireVertices.push_back(polygon[i]);
                levelData.wireVertices.push_back(polygon[(i + 1) % polygon.size()]);
            }
            if (model->surfs[static_cast<size_t>(node.surf)].polyFlags & PF_Portal) {
                for (size_t i = 1; i + 1 < polygon.size(); i++) {
                    levelData.portalVertices.push_back(polygon[0]);
                    levelData.portalVertices.push_back(polygon[i]);
                    levelData.portalVertices.push_back(polygon[i + 1]);
                }
            }
        }
        if (!detailVertices.empty()) {
            levelData.detailVao = device->createStatic(detailVertices);
            levelData.nodeDetails.assign(model->nodes.size(), {});
            for (const Batch& batch : levelData.batches) {
                for (const auto& [first, count, surfIndex, node] : batch.detailPolys) {
                    if (node < 0 || static_cast<size_t>(node) >= levelData.nodeDetails.size() || count <= 0) {
                        continue;
                    }
                    auto& nd = levelData.nodeDetails[static_cast<size_t>(node)];
                    nd.first = first;
                    nd.count = count;
                    nd.surf = surfIndex;
                    nd.bmin = levelData.detailPoints[static_cast<size_t>(first)];
                    nd.bmax = nd.bmin;
                    for (int32_t i = first + 1; i < first + count; ++i) {
                        const Vector& p = levelData.detailPoints[static_cast<size_t>(i)];
                        nd.bmin.x = std::min(nd.bmin.x, p.x);
                        nd.bmin.y = std::min(nd.bmin.y, p.y);
                        nd.bmin.z = std::min(nd.bmin.z, p.z);
                        nd.bmax.x = std::max(nd.bmax.x, p.x);
                        nd.bmax.y = std::max(nd.bmax.y, p.y);
                        nd.bmax.z = std::max(nd.bmax.z, p.z);
                    }
                }
            }
        }
        levelData.nodeEmitStart.assign(model->nodes.size() + 1, 0);
        for (const Batch& batch : levelData.batches) {
            for (const auto& [first, count, node] : batch.nodePolys) {
                levelData.nodeEmitStart[static_cast<size_t>(node) + 1]++;
            }
        }
        for (size_t i = 0; i < model->nodes.size(); i++) {
            levelData.nodeEmitStart[i + 1] += levelData.nodeEmitStart[i];
        }
        levelData.nodeEmits.resize(static_cast<size_t>(levelData.nodeEmitStart.back()));
        levelData.nodeEmitZoneMask.assign(model->nodes.size(), 0);
        std::vector<int32_t> emitFill(levelData.nodeEmitStart.begin(), levelData.nodeEmitStart.end() - 1);
        for (size_t b = 0; b < levelData.batches.size(); b++) {
            const uint64_t zoneBit = 1ull << (levelData.batches[b].zone & 63);
            for (const auto& [first, count, node] : levelData.batches[b].nodePolys) {
                levelData.nodeEmits[static_cast<size_t>(emitFill[static_cast<size_t>(node)]++)] = { static_cast<int32_t>(b), first, count };
                levelData.nodeEmitZoneMask[static_cast<size_t>(node)] |= zoneBit;
            }
        }
        levelData.nodeStamp.assign(model->nodes.size(), 0);
        levelData.transNodeStamp.assign(model->nodes.size(), 0);
        levelData.surfStamp.assign(model->surfs.size(), 0);
        levelData.leafStamp.assign(model->leaves.size(), 0);
        levelData.nodeVolumetrics.assign(model->nodes.size(), 0);
        levelData.leafVolumetrics.assign(model->leaves.size(), 0);
        for (const ConvexLeaf& leaf : model->leaves) {
            levelData.anyVolumetric = levelData.anyVolumetric || leaf.volumetric >= 0;
        }
        levelData.cullStamp.assign(model->nodes.size(), 0);
        levelData.visSubtreeStamp.assign(model->nodes.size(), 0);
        levelData.nodeParent.assign(model->nodes.size(), -1);
        levelData.leafParentStart.assign(model->leaves.size() + 1, 0);
        for (size_t i = 0; i < model->nodes.size(); ++i) {
            const BspNode& n = model->nodes[i];
            if (n.front > 0 && static_cast<size_t>(n.front) < model->nodes.size()) {
                levelData.nodeParent[static_cast<size_t>(n.front)] = static_cast<int32_t>(i);
            } else if (n.front <= 0 && n.leaf[1] >= 0 && static_cast<size_t>(n.leaf[1]) < model->leaves.size()) {
                levelData.leafParentStart[static_cast<size_t>(n.leaf[1]) + 1]++;
            }
            if (n.back > 0 && static_cast<size_t>(n.back) < model->nodes.size()) {
                levelData.nodeParent[static_cast<size_t>(n.back)] = static_cast<int32_t>(i);
            } else if (n.back <= 0 && n.leaf[0] >= 0 && static_cast<size_t>(n.leaf[0]) < model->leaves.size()) {
                levelData.leafParentStart[static_cast<size_t>(n.leaf[0]) + 1]++;
            }
        }
        for (size_t l = 0; l < model->leaves.size(); ++l) {
            levelData.leafParentStart[l + 1] += levelData.leafParentStart[l];
        }
        levelData.leafParents.assign(static_cast<size_t>(levelData.leafParentStart.back()), -1);
        std::vector<int32_t> leafFill = levelData.leafParentStart;
        for (size_t i = 0; i < model->nodes.size(); ++i) {
            const BspNode& n = model->nodes[i];
            if (n.front <= 0 && n.leaf[1] >= 0 && static_cast<size_t>(n.leaf[1]) < model->leaves.size()) {
                levelData.leafParents[static_cast<size_t>(leafFill[static_cast<size_t>(n.leaf[1])]++)] = static_cast<int32_t>(i);
            }
            if (n.back <= 0 && n.leaf[0] >= 0 && static_cast<size_t>(n.leaf[0]) < model->leaves.size()) {
                levelData.leafParents[static_cast<size_t>(leafFill[static_cast<size_t>(n.leaf[0])]++)] = static_cast<int32_t>(i);
            }
        }
        levelData.cullOrder.assign(model->nodes.size(), 0);
        nodeOrder.assign(model->nodes.size(), 0);
        leafOrder.assign(model->leaves.size(), 0);
        levelData.batchRanges.assign(levelData.batches.size(), {});
        levelData.nodeMirror.assign(model->nodes.size(), -1);
        std::map<MirrorKey, int32_t> mirrorIndex;
        std::vector<GLVertex> mirrorVertices;
        for (const auto& [key, group] : mirrorGroups) {
            mirrorIndex[key] = static_cast<int32_t>(levelData.mirrors.size());
            MirrorSurface mirror;
            mirror.normal = group.normal;
            mirror.distance = group.distance;
            mirror.zone = key.zone;
            mirror.polyFlags = group.polyFlags;
            mirror.first = static_cast<int32_t>(mirrorVertices.size());
            mirror.count = static_cast<int32_t>(group.vertices.size());
            Vector tangent = std::abs(mirror.normal.z) < 0.9f ? Vector { 0, 0, 1 }.cross(mirror.normal).normal() : Vector { 1, 0, 0 }.cross(mirror.normal).normal();
            Vector bitangent = mirror.normal.cross(tangent);
            std::vector<std::pair<std::pair<float, float>, Vector>> projected;
            projected.reserve(group.vertices.size());
            for (const GLVertex& vertex : group.vertices) {
                Vector point { vertex.x, vertex.y, vertex.z };
                projected.push_back({ { point.dot(tangent), point.dot(bitangent) }, point });
            }
            std::sort(projected.begin(), projected.end(), [](const auto& a, const auto& b) {
                return a.first < b.first;
            });
            auto turn = [](const std::pair<float, float>& o, const std::pair<float, float>& a, const std::pair<float, float>& b) {
                return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first);
            };
            std::vector<size_t> chain;
            for (int pass = 0; pass < 2; pass++) {
                size_t start = chain.size();
                for (size_t k = 0; k < projected.size(); k++) {
                    size_t i = pass == 0 ? k : projected.size() - 1 - k;
                    while (chain.size() >= start + 2 && turn(projected[chain[chain.size() - 2]].first, projected[chain.back()].first, projected[i].first) <= 0.01f) {
                        chain.pop_back();
                    }
                    chain.push_back(i);
                }
                chain.pop_back();
            }
            for (size_t i : chain) {
                mirror.hull.push_back(projected[i].second);
            }
            mirrorVertices.insert(mirrorVertices.end(), group.vertices.begin(), group.vertices.end());
            levelData.mirrors.push_back(mirror);
        }
        for (const auto& [node, key] : mirrorNodes) {
            levelData.nodeMirror[static_cast<size_t>(node)] = mirrorIndex[key];
        }
        if (!mirrorVertices.empty()) {
            levelData.mirrorVao = device->createStatic(mirrorVertices);
        }
        levelData.occNodes.resize(model->nodes.size());
        levelData.occPoints.clear();
        levelData.occPoints.reserve(model->verts.size());
        for (size_t i = 0; i < model->nodes.size(); i++) {
            const BspNode& src = model->nodes[i];
            OccNode& dst = levelData.occNodes[i];
            dst.plane = src.plane;
            dst.zoneMask = src.zoneMask;
            dst.emitZoneMask = levelData.nodeEmitZoneMask[i];
            dst.front = src.front;
            dst.back = src.back;
            dst.iPlane = src.iPlane;
            dst.leaf[0] = src.leaf[0];
            dst.leaf[1] = src.leaf[1];
            if (src.renderBound >= 0 && static_cast<size_t>(src.renderBound) < model->nodeBounds.size() && model->nodeBounds[static_cast<size_t>(src.renderBound)].valid) {
                const BoundingBox& b = model->nodeBounds[static_cast<size_t>(src.renderBound)];
                dst.boundCenter = (b.min + b.max) * 0.5f;
                dst.boundExtent = (b.max - b.min) * 0.5f;
                dst.hasBound = 1;
            } else {
                dst.hasBound = 0;
            }
            dst.flags = (src.surf >= 0 && static_cast<size_t>(src.surf) < levelData.surfFlags.size()) ? levelData.surfFlags[static_cast<size_t>(src.surf)] : 0u;
            dst.mirror = static_cast<int16_t>(levelData.nodeMirror[i]);
            if (src.numVertices >= 3 && src.surf >= 0 && static_cast<size_t>(src.surf) < levelData.surfFlags.size() && dst.emitZoneMask != 0) {
                const int32_t cnt = std::min<int32_t>(src.numVertices, 32);
                dst.polyStart = static_cast<int32_t>(levelData.occPoints.size());
                dst.polyCount = static_cast<uint16_t>(cnt);
                for (int32_t v = 0; v < cnt; v++) {
                    levelData.occPoints.push_back(model->points[static_cast<size_t>(model->verts[static_cast<size_t>(src.vertPool + v)].vertex)]);
                }
            }
        }
    }

    void SceneRenderer::applyBlend(uint32_t polyFlags, int32_t extraFlags)
    {
        int32_t flags = SHADER_Textured | extraFlags;
        if (renderMode == RenderMode::Unlit) {
            flags = (flags | SHADER_Fullbright) & ~(SHADER_Lightmap | SHADER_Dynamic);
        }
        if (polyFlags & PF_Translucent) {
            device->setBlend(BlendMode::Translucent);
        } else if (polyFlags & PF_Modulated) {
            device->setBlend(BlendMode::Modulated);
        } else if (polyFlags & PF_Masked) {
            device->setBlend(BlendMode::Masked);
            flags |= SHADER_AlphaTest;
        } else {
            device->setBlend(BlendMode::Opaque);
        }
        device->setFlags(flags);
        if (polyFlags & PF_TwoSided) {
            device->setCulling(false);
        } else {
            device->setCulling(true);
        }
    }

    void SceneRenderer::drawLevelGeometry(const View& view, bool translucentPass, const std::function<void()>& afterGather)
    {
        DX_TRACE_SCOPE("DX_BSP");
        if (!levelData.vao) {
            return;
        }
        device->useShader();
        device->setViewProj(view.viewProj);
        device->setTint(1, 1, 1, 1);
        uint32_t uploadedLights = ~0u;
        device->setDepthTest(true);
        device->setDepthFunc(DepthFunc::LessEqual);
        device->setFrontFace(!view.mirrored);
        device->bindStatic(levelData.vao);
        if (!translucentPass) {
            DX_TRACE_SCOPE("DX_BSPGather");
            gatherVisible(view);
            if (afterGather) {
                afterGather();
            }
            if (!mirrorFast || view.recursion == 0) lightmaps.animate(levelData.model, static_cast<float>(time), static_cast<uint64_t>(lightFrameCount), [&](size_t surf, uint64_t zones) {
                return (view.zoneMask & zones) && levelData.surfStamp[surf] == visibleStamp;
            });
        }
        bool skyActive = levelData.hasBackdrop;
        bool mirrorsActive = view.recursion < MaxFrameRecursion - 1;
        if (translucentPass) {
            DX_TRACE_SCOPE("DX_BSPTranslucentPrepare");
            std::vector<TranslucentSurface>& surfaces = scratchTranslucentSurfaces;
            surfaces.clear();
            for (int32_t batchIdx : touchedBatches) {
                const size_t index = static_cast<size_t>(batchIdx);
                const Batch& batch = levelData.batches[index];
                std::vector<std::array<int32_t, 3>>& ranges = levelData.batchRanges[index];
                if (ranges.empty() || !isTranslucentFlags(batch.polyFlags) || !(view.zoneMask & (1ull << (batch.zone & 63)))) {
                    continue;
                }
                if ((batch.polyFlags & PF_FakeBackdrop) && skyActive) {
                    continue;
                }
                std::sort(ranges.begin(), ranges.end());
                const bool singleSided = (batch.polyFlags & (PF_TwoSided | PF_Mirrored)) == 0;
                const std::vector<GLVertex>& verts = levelData.vertices;
                for (const auto& [first, count, node] : ranges) {
                    if (singleSided && count >= 3 && static_cast<size_t>(first + count) <= verts.size()) {
                        Vector n { 0.0f, 0.0f, 0.0f };
                        const Vector v0 { verts[static_cast<size_t>(first)].x, verts[static_cast<size_t>(first)].y, verts[static_cast<size_t>(first)].z };
                        for (int32_t i = 0; i + 2 < count; i += 3) {
                            const Vector a { verts[static_cast<size_t>(first + i)].x, verts[static_cast<size_t>(first + i)].y, verts[static_cast<size_t>(first + i)].z };
                            const Vector b { verts[static_cast<size_t>(first + i + 1)].x, verts[static_cast<size_t>(first + i + 1)].y, verts[static_cast<size_t>(first + i + 1)].z };
                            const Vector c { verts[static_cast<size_t>(first + i + 2)].x, verts[static_cast<size_t>(first + i + 2)].y, verts[static_cast<size_t>(first + i + 2)].z };
                            n += (b - a).cross(c - a);
                        }
                        const float nLenSq = n.sizeSquared();
                        if (nLenSq > 1.0f) {
                            const float d = n.dot(view.location - v0);
                            if (d < 0.0f && d * d > nLenSq) {
                                continue;
                            }
                        }
                    }
                    surfaces.push_back({ nodeOrder[static_cast<size_t>(node)], &batch, first, count, node });
                }
            }
            std::stable_sort(surfaces.begin(), surfaces.end(), [](const TranslucentSurface& a, const TranslucentSurface& b) {
                if (a.order != b.order) {
                    return a.order < b.order;
                }
                return a.batch < b.batch;
            });
            return;
        }
        auto sortRanges = [](std::vector<std::array<int32_t, 3>>& ranges) {
            const size_t n = ranges.size();
            if (n <= 1) {
                return;
            }
            if (n <= 16) {
                for (size_t i = 1; i < n; ++i) {
                    const auto key = ranges[i];
                    size_t j = i;
                    while (j > 0 && key < ranges[j - 1]) {
                        ranges[j] = ranges[j - 1];
                        --j;
                    }
                    ranges[j] = key;
                }
            } else {
                std::sort(ranges.begin(), ranges.end());
            }
        };
        auto collectRanges = [&](int32_t index) {
            std::vector<std::array<int32_t, 3>>& ranges = levelData.batchRanges[static_cast<size_t>(index)];
            sortRanges(ranges);
            scratchFirsts.clear();
            scratchCounts.clear();
            for (const auto& [first, count, node] : ranges) {
                if (!scratchFirsts.empty() && scratchFirsts.back() + scratchCounts.back() == first) {
                    scratchCounts.back() += count;
                } else {
                    scratchFirsts.push_back(first);
                    scratchCounts.push_back(count);
                }
            }
        };
        if (mirrorsActive && !levelData.mirrors.empty()) {
            device->setBlend(BlendMode::Opaque);
            device->setFlags(0);
            device->setColorWrite(false);
            device->setPolygonOffset(true, 1.0f, 1.0f);
            for (int32_t index : touchedBatches) {
                const Batch& batch = levelData.batches[static_cast<size_t>(index)];
                if (!(batch.polyFlags & PF_Mirrored) || !(view.zoneMask & (1ull << (batch.zone & 63)))) {
                    continue;
                }
                if (batch.polyFlags & PF_TwoSided) {
                    device->setCulling(false);
                } else {
                    device->setCulling(true);
                }
                collectRanges(index);
                device->drawStaticRanges(levelData.vao, scratchFirsts.data(), scratchCounts.data(), static_cast<int32_t>(scratchFirsts.size()));
            }
            device->setPolygonOffset(false, 0.0f, 0.0f);
            device->setColorWrite(true);
        }
#ifdef __ANDROID__
        const bool flatMode = renderMode == RenderMode::ZonePortal || renderMode == RenderMode::BspCuts;
        const bool joinReflected = mirrorBspBatch && view.mirrored && renderMode == RenderMode::Textured;
        scratchPreparedBatches.clear();
        scratchAllFirsts.clear();
        scratchAllCounts.clear();
        size_t totalPrebakedIndices = 0;
        {
            DX_TRACE_SCOPE("DX_BSPOpaquePrepare");
            for (int32_t index : touchedBatches) {
                const Batch& batch = levelData.batches[static_cast<size_t>(index)];
                if (isTranslucentFlags(batch.polyFlags) || !(view.zoneMask & (1ull << (batch.zone & 63)))) {
                    continue;
                }
                if (mirrorsActive && (batch.polyFlags & PF_Mirrored)) {
                    continue;
                }
                std::vector<std::array<int32_t, 3>>& ranges = levelData.batchRanges[static_cast<size_t>(index)];
                sortRanges(ranges);
                const int32_t rangeStart = static_cast<int32_t>(scratchAllFirsts.size());
                for (const auto& [first, count, node] : ranges) {
                    if (static_cast<int32_t>(scratchAllFirsts.size()) > rangeStart && scratchAllFirsts.back() + scratchAllCounts.back() == first) {
                        scratchAllCounts.back() += count;
                    } else {
                        scratchAllFirsts.push_back(first);
                        scratchAllCounts.push_back(count);
                    }
                }
                const int32_t rangeCount = static_cast<int32_t>(scratchAllFirsts.size()) - rangeStart;
                if (rangeCount <= 0) {
                    continue;
                }
                int32_t batchVerts = 0;
                const bool joinPrevious = joinReflected && !scratchPreparedBatches.empty() &&
                    sameReflectedBatchState(levelData.batches[static_cast<size_t>(scratchPreparedBatches.back().batchIndex)], batch);
                if (!flatMode && (rangeCount > 1 || joinPrevious)) {
                    for (int32_t r = 0; r < rangeCount; r++) {
                        const int32_t cnt = scratchAllCounts[static_cast<size_t>(rangeStart + r)];
                        if (cnt > 0) {
                            batchVerts += cnt;
                        }
                    }
                    totalPrebakedIndices += static_cast<size_t>(batchVerts);
                }
                if (joinPrevious) {
                    PreparedBatch& previous = scratchPreparedBatches.back();
                    if (previous.rangeCount == 1) {
                        // This draw would have used glDrawArrays; include its indices too.
                        previous.indexCount = scratchAllCounts[static_cast<size_t>(previous.rangeStart)];
                        totalPrebakedIndices += static_cast<size_t>(previous.indexCount);
                    }
                    previous.rangeCount += rangeCount;
                    previous.indexCount += batchVerts;
                    previous.joined = true;
                    ++frameStats.mirrorBspMerges;
                } else {
                    scratchPreparedBatches.push_back({ index, rangeStart, rangeCount, 0, batchVerts });
                }
            }
        }
        bool prebakedReady = false;
        if (!flatMode && totalPrebakedIndices > 0) {
            DX_TRACE_SCOPE("DX_BSPIndexUpload");
            size_t baseByteOffset = 0;
            uint32_t* mapped = device->beginStaticIndexUpload(levelData.vao, totalPrebakedIndices, baseByteOffset);
            if (mapped) {
                size_t cursor = 0;
                for (PreparedBatch& p : scratchPreparedBatches) {
                    if (p.indexCount <= 0) {
                        continue;
                    }
                    p.indexByteOffset = baseByteOffset + cursor * sizeof(uint32_t);
                    uint32_t* dst = mapped + cursor;
                    for (int32_t r = 0; r < p.rangeCount; r++) {
                        const uint32_t base = static_cast<uint32_t>(scratchAllFirsts[static_cast<size_t>(p.rangeStart + r)]);
                        const int32_t cnt = scratchAllCounts[static_cast<size_t>(p.rangeStart + r)];
                        for (int32_t j = 0; j < cnt; j++) {
                            *dst++ = base + static_cast<uint32_t>(j);
                        }
                    }
                    cursor += static_cast<size_t>(p.indexCount);
                }
                device->endStaticIndexUpload();
                prebakedReady = true;
            }
        }
        {
            DX_TRACE_SCOPE("DX_BSPOpaqueSubmit");
            for (const PreparedBatch& p : scratchPreparedBatches) {
                const Batch& batch = levelData.batches[static_cast<size_t>(p.batchIndex)];
                drawBatch(
                    batch,
                    view,
                    scratchAllFirsts.data() + p.rangeStart,
                    scratchAllCounts.data() + p.rangeStart,
                    p.rangeCount,
                    -1,
                    uploadedLights,
                    prebakedReady ? p.indexByteOffset : 0,
                    prebakedReady ? p.indexCount : 0,
                    p.joined);
            }
        }
#else
        for (int32_t index : touchedBatches) {
            const Batch& batch = levelData.batches[static_cast<size_t>(index)];
            if (isTranslucentFlags(batch.polyFlags) || !(view.zoneMask & (1ull << (batch.zone & 63)))) {
                continue;
            }
            if (mirrorsActive && (batch.polyFlags & PF_Mirrored)) {
                continue;
            }
            collectRanges(index);
            drawBatch(batch, view, scratchFirsts.data(), scratchCounts.data(), static_cast<int32_t>(scratchFirsts.size()), -1, uploadedLights);
        }
#endif
        device->setPan(0, 0);
        device->setScale(1, 1);
        if (renderMode == RenderMode::Textured) {
            if (view.fog && !volumetrics.empty()) {
                for (int32_t index : touchedBatches) {
                    const Batch& batch = levelData.batches[static_cast<size_t>(index)];
                    if (isTranslucentFlags(batch.polyFlags) || !(view.zoneMask & (1ull << (batch.zone & 63)))) {
                        continue;
                    }
                    if (mirrorsActive && (batch.polyFlags & PF_Mirrored)) {
                        continue;
                    }
                    drawFog(batch, view, -1);
                }
            }
            if (levelData.detailVao && detailFast && !levelData.nodeDetails.empty()) {
                drawDetailFastPass(view, mirrorsActive);
            } else if (levelData.detailVao) {
                for (int32_t index : touchedBatches) {
                    const Batch& batch = levelData.batches[static_cast<size_t>(index)];
                    if (isTranslucentFlags(batch.polyFlags) || !(view.zoneMask & (1ull << (batch.zone & 63)))) {
                        continue;
                    }
                    if (mirrorsActive && (batch.polyFlags & PF_Mirrored)) {
                        continue;
                    }
                    drawDetail(batch, view, -1);
                }
            }
        }
        device->setBlend(BlendMode::Opaque);
    }

    uint32_t SceneRenderer::batchLightMask(const Batch& batch) const
    {
        if ((batch.polyFlags & (PF_Unlit | PF_Modulated)) || dynamicLights.empty()) {
            return 0;
        }
        return litMask(batch.boundsMin, batch.boundsMax, (batch.polyFlags & PF_SpecialLit) != 0);
    }

    bool SceneRenderer::sameReflectedBatchState(const Batch& a, const Batch& b) const
    {
        // Geometry, UVs, vertex lighting and winding are already baked into the VAO.
        // Pan rates can vary by zone; the dynamic light selection can vary by bounds.
        constexpr uint32_t panFlags = PF_AutoUPan | PF_AutoVPan;
        constexpr uint32_t stateFlags = PF_TwoSided | PF_Masked | PF_FakeBackdrop | PF_SmallWavy | panFlags;
        return (a.texture == b.texture || cachedMatrixTexture) && a.lightmapPage == b.lightmapPage &&
            ((a.polyFlags ^ b.polyFlags) & stateFlags) == 0 && a.uSize == b.uSize && a.vSize == b.vSize &&
            (!(a.polyFlags & panFlags) || a.zone == b.zone) && batchLightMask(a) == batchLightMask(b);
    }

    void SceneRenderer::drawBatch(const Batch& batch, const View& view, const int32_t* firsts, const int32_t* counts, int32_t ranges, int32_t onlyNode, uint32_t& uploadedLights, size_t prebakedByteOffset, int32_t prebakedCount, bool joined)
    {
        bool backdropMask = (batch.polyFlags & PF_FakeBackdrop) && levelData.hasBackdrop;
        UTexture* matrix = cachedMatrixTexture;
        UTexture* texture = device->animated(matrix ? matrix : batch.texture);
        bool flat = renderMode == RenderMode::ZonePortal || renderMode == RenderMode::BspCuts;
        uint32_t geometry = flat ? flatVao() : levelData.vao;
        const GLTextureInfo* info = device->texture(texture);
        uint32_t textureId = info && !flat && renderMode != RenderMode::LightingOnly ? info->id : device->whiteTexture();
        int32_t extra = 0;
        bool batchUnlit = flat || (batch.polyFlags & (PF_Unlit | PF_Modulated)) != 0;
        uint32_t lightMask = flat ? 0u : batchLightMask(batch);
        if (lightMask) {
            extra |= SHADER_Dynamic;
            if (lightMask != uploadedLights) {
                batchLights.clear();
                for (size_t i = 0; i < dynamicLights.size(); i++) {
                    if (lightMask & (1u << i)) {
                        batchLights.push_back(dynamicLights[i]);
                    }
                }
                device->setDynamicLights(batchLights);
                uploadedLights = lightMask;
            }
        }
        if (batch.lightmapPage >= 0 && !flat) {
            extra |= SHADER_Lightmap;
            device->bindLightmap(lightmaps.texture(batch.lightmapPage));
        }
        device->setOcclusionSource((view.recursion > 0 || batchUnlit) ? OcclusionSource::None : OcclusionSource::World);
        applyBlend(flat ? batch.polyFlags & PF_TwoSided : batch.polyFlags, extra);
        float panU = 0;
        float panV = 0;
        float levelTime = static_cast<float>(time);
        if (batch.polyFlags & (PF_AutoUPan | PF_AutoVPan)) {
            UObject* zone = zoneActor(batch.zone);
            if (zone && zone->hasClassBit(CLS_ZoneInfo)) {
                if (batch.polyFlags & PF_AutoUPan) {
                    panU += autoPanTexels(levelTime, zoneinfo::TexUPanSpeed(zone));
                }
                if (batch.polyFlags & PF_AutoVPan) {
                    panV += autoPanTexels(levelTime, zoneinfo::TexVPanSpeed(zone));
                }
            }
        }
        if (batch.polyFlags & PF_SmallWavy) {
            panU += smallWavyPanU(levelTime);
            panV += smallWavyPanV(levelTime);
        }
        float uSize = batch.uSize;
        float vSize = batch.vSize;
        if (matrix && info) {
            float matrixScale = texture->data && texture::DrawScale(texture) > 0 ? texture::DrawScale(texture) : 1.0f;
            uSize = static_cast<float>(info->width) * matrixScale;
            vSize = static_cast<float>(info->height) * matrixScale;
        }
        device->setScale(batch.uSize / uSize, batch.vSize / vSize);
        device->setPan(panU / uSize, panV / vSize);
        device->bindTexture(textureId);
        auto emitDraw = [&]() {
            if (prebakedCount > 0 && !flat) {
                int32_t firstVertex = bspRangeHint ? firsts[0] : -1;
                int32_t lastVertex = bspRangeHint ? firsts[ranges - 1] + counts[ranges - 1] - 1 : -1;
                if (joined && bspRangeHint) {
                    // Individually sorted runs may start lower than the preceding batch.
                    // Keep submission order (including equal-depth triangles) intact.
                    for (int32_t r = 0; r < ranges; ++r) {
                        firstVertex = std::min(firstVertex, firsts[r]);
                        lastVertex = std::max(lastVertex, firsts[r] + counts[r] - 1);
                    }
                }
                device->drawStaticIndexed(geometry, prebakedByteOffset, prebakedCount, firstVertex, lastVertex);
            } else {
                device->drawStaticRanges(geometry, firsts, counts, ranges);
            }
        };
        if (backdropMask) {
            device->setBlend(BlendMode::Opaque);
            device->setFlags(0);
            device->setColorWrite(false);
            emitDraw();
            device->setColorWrite(true);
            return;
        }
        emitDraw();
        if (onlyNode >= 0) {
            device->setScale(1, 1);
            if (renderMode == RenderMode::Textured) {
                drawFog(batch, view, onlyNode);
                drawDetail(batch, view, onlyNode);
            }
        }
    }

    void SceneRenderer::applyClip(const View& view)
    {
        device->setClipPlanes(&view.clipPlanes[0].x, view.clipCount);
    }

    void SceneRenderer::drawFrameContent(const View& view, const std::vector<UObject*>& actors, UObject* viewActor, bool occlude)
    {
        auto nowMs = []() {
            return profNowMs();
        };
        device->useShader();
        applyClip(view);
        drawMoverMirrorDepth(view);
        float t0 = nowMs();
        bool asyncCandidates = false;
        if ((view.recursion == 0 || (parallelMirrorActors && view.mirrored)) && levelData.vao) {
            drawLevelGeometry(view, false, [&]() {
                asyncCandidates = true;
                worker.run([this, &actors, &view, viewActor, occlude]() {
                    const float tg0 = view.recursion == 0 ? profNowMs() : 0.0f;
                    gatherActorCandidates(actors, view, viewActor);
                    if (view.recursion == 0) {
                        frameStats.prewarmGatherMs = profNowMs() - tg0;
                    }
                    if (view.recursion == 0 || (mirrorParallelPrewarm && parallelPrewarm && view.mirrored)) {
                        prepareAsyncActors(view, viewActor, occlude);
                    }
                });
            });
        } else {
            drawLevelGeometry(view, false);
        }
        float t1 = nowMs();
        if (asyncCandidates) {
            DX_TRACE_SCOPE("DX_ActorWait");
            worker.wait();
        }
        float t1w = nowMs();
        drawActors(actors, view, viewActor, occlude, asyncCandidates);
        float t2 = nowMs();
        drawLevelGeometry(view, true);
        float t3 = nowMs();
        {
            DX_TRACE_SCOPE("DX_RenderTranslucent");
            flushTranslucent(view);
        }
        float t4 = nowMs();
        if (view.recursion == 0) {
            frameStats.bspMs = (t1 - t0) + (t3 - t2);
            frameStats.actorsMs = (t2 - t1) + (t4 - t3);
            frameStats.actWaitMs = t1w - t1;
            frameStats.actTransMs = t4 - t3;
        }
        if (view.clipCount) {
            View plain;
            applyClip(plain);
        }
    }

    void SceneRenderer::drawSky(const View& frame, const std::vector<UObject*>& actors, UObject* viewActor, const SkyActorSelection* selection)
    {
        UObject* skyZone = frameSkyZone(zoneActor(pointZone(frame.location)));
        if (!skyZone) {
            levelData.hasBackdrop = false;
            return;
        }
        if (!frame.visibility || frame.visibility->backdropSpans.empty()) {
            return;
        }
        Coords skyAxes = rotationAxes(actor::Rotation(skyZone));
        Coords axes;
        axes.xAxis = untransformVector(skyAxes, frame.axes.xAxis);
        axes.yAxis = untransformVector(skyAxes, frame.axes.yAxis);
        axes.zAxis = untransformVector(skyAxes, frame.axes.zAxis);
        View sky = makeView(actor::Location(skyZone), axes, frame.fov, sceneNearPlane);
        uint8_t skyIndex = pointZone(actor::Location(skyZone));
        sky.zoneMask = skyIndex != 0 ? (1ull << (skyIndex & 63)) : ~0ull;
        sky.mirrored = frame.mirrored;
        sky.recursion = frame.recursion + 1;

        std::vector<UObject*> skyActors;
        auto selectSkyActors = [this, &actors, &skyActors, skyIndex]() {
            DX_TRACE_SCOPE("DX_SkyActorSelect");
            for (UObject* actor : actors) {
                if (actor && !actor->destroyed && actorZone(actor) == skyIndex) {
                    skyActors.push_back(actor);
                }
            }
        };
        const bool preselected = selection && skyIndex != 0 && selection->zoneIndex == skyIndex;
        const bool asyncSelection = parallelSkyActors && skyIndex != 0 && !preselected;
        if (asyncSelection) {
            // These BSP passes do not move actors or change their regions.
            worker.run(selectSkyActors);
        }
        occludeView(sky, &frame.visibility->backdropSpans);
        device->useShader();
        View plain;
        applyClip(plain);
        drawLevelGeometry(sky, false);
        if (skyIndex != 0) {
            if (asyncSelection) {
                DX_TRACE_SCOPE("DX_SkyActorWait");
                worker.wait();
            } else if (!preselected) {
                selectSkyActors();
            }
            const auto& selectedActors = preselected ? selection->actors : skyActors;
            if (!selectedActors.empty()) {
                drawActors(selectedActors, sky, viewActor, false);
            }
        } else {
            drawActors(actors, sky, viewActor, false);
        }
        drawLevelGeometry(sky, true);
        flushTranslucent(sky);
    }

    void SceneRenderer::markMirror(const View& view, const MirrorSurface& mirror)
    {
        DX_TRACE_SCOPE("DX_MirrorMask");
        device->useShader();
        device->setViewProj(view.viewProj);
        applyClip(view);
        device->setBlend(BlendMode::Opaque);
        device->setFlags(0);
        device->setDepthWrite(true);
        {
            DX_TRACE_SCOPE("DX_MirrorDepthClear");
            device->clear(false, true, 0.0f);
        }
        device->setDepthTest(true);
        device->setDepthFunc(DepthFunc::Always);
        device->setDepthRange(1.0f, 1.0f);
        device->setCulling(false);
        device->setColorWrite(false);
        if (mirror.vertices.empty()) {
            device->drawStatic(levelData.mirrorVao, mirror.first, mirror.count);
        } else {
            device->draw(mirror.vertices, Primitive::Triangles);
        }
        device->setColorWrite(true);
        device->setDepthRange(0.0f, 1.0f);
        device->setDepthFunc(DepthFunc::LessEqual);
    }

    void SceneRenderer::markMirrors(const View& view, const MirrorSurface* const* mirrors, size_t count)
    {
        DX_TRACE_SCOPE("DX_MirrorMask");
        device->useShader();
        device->setViewProj(view.viewProj);
        applyClip(view);
        device->setBlend(BlendMode::Opaque);
        device->setFlags(0);
        device->setDepthWrite(true);
        {
            DX_TRACE_SCOPE("DX_MirrorDepthClear");
            device->clear(false, true, 0.0f);
        }
        device->setDepthTest(true);
        device->setDepthFunc(DepthFunc::Always);
        device->setDepthRange(1.0f, 1.0f);
        device->setCulling(false);
        device->setColorWrite(false);
        for (size_t i = 0; i < count; ++i) {
            const MirrorSurface& mirror = *mirrors[i];
            if (mirror.vertices.empty()) {
                device->drawStatic(levelData.mirrorVao, mirror.first, mirror.count);
            } else {
                device->draw(mirror.vertices, Primitive::Triangles);
            }
        }
        device->setColorWrite(true);
        device->setDepthRange(0.0f, 1.0f);
        device->setDepthFunc(DepthFunc::LessEqual);
    }

    bool SceneRenderer::drawMirrors(const View& view, const std::vector<UObject*>& actors)
    {
        if (view.recursion >= MaxFrameRecursion - 1) {
            return false;
        }
        bool drewAny = false;
        if (mirrorFast) {
            struct CoplanarGroup {
                Vector normal;
                float distance = 0.0f;
                uint64_t zoneMask = 0;
                bool hasMoving = false;
                std::vector<const MirrorSurface*> surfaces;
                std::vector<ScreenSpan> openSpans;
            };
            std::vector<CoplanarGroup> groups;
            auto appendMoverHullSpans = [&](const MirrorSurface& mirror, std::vector<ScreenSpan>& out) -> bool {
                if (mirror.hull.size() < 3 || view.spanWidth <= 0 || view.spanHeight <= 0) {
                    return false;
                }
                std::vector<Vector> clipped;
                clipped.reserve(mirror.hull.size() + 2);
                const size_t n = mirror.hull.size();
                for (size_t i = 0; i < n; ++i) {
                    const Vector& a = mirror.hull[i];
                    const Vector& b = mirror.hull[(i + 1) % n];
                    const float da = (a - view.location).dot(view.axes.xAxis) - sceneNearPlane;
                    const float db = (b - view.location).dot(view.axes.xAxis) - sceneNearPlane;
                    if (da >= 0.0f) {
                        clipped.push_back(a);
                        if (db < 0.0f) {
                            const float t = da / (da - db);
                            clipped.push_back(a + (b - a) * t);
                        }
                    } else if (db >= 0.0f) {
                        const float t = da / (da - db);
                        clipped.push_back(a + (b - a) * t);
                    }
                }
                if (clipped.size() < 3) {
                    return true;
                }
                const float halfW = static_cast<float>(view.spanWidth) * 0.5f;
                const float halfH = static_cast<float>(view.spanHeight) * 0.5f;
                const float scaleX = halfW / view.tanHalfWidth;
                const float scaleY = halfH / view.tanHalfHeight;
                float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
                for (const Vector& p : clipped) {
                    const Vector d = p - view.location;
                    const float invZ = 1.0f / std::max(d.dot(view.axes.xAxis), sceneNearPlane);
                    const float sx = halfW + d.dot(view.axes.yAxis) * scaleX * invZ;
                    const float sy = halfH - d.dot(view.axes.zAxis) * scaleY * invZ;
                    minX = std::min(minX, sx);
                    maxX = std::max(maxX, sx);
                    minY = std::min(minY, sy);
                    maxY = std::max(maxY, sy);
                }
                const int32_t x0 = std::clamp(static_cast<int32_t>(std::floor(minX)) - 2, 0, view.spanWidth);
                const int32_t x1 = std::clamp(static_cast<int32_t>(std::ceil(maxX)) + 2, 0, view.spanWidth);
                const int32_t y0 = std::clamp(static_cast<int32_t>(std::floor(minY)) - 2, 0, view.spanHeight);
                const int32_t y1 = std::clamp(static_cast<int32_t>(std::ceil(maxY)) + 2, 0, view.spanHeight);
                if (x0 < x1 && y0 < y1) {
                    out.reserve(out.size() + static_cast<size_t>(y1 - y0));
                    for (int32_t y = y0; y < y1; ++y) {
                        out.push_back(ScreenSpan { y, x0, x1 });
                    }
                }
                return true;
            };
            const size_t staticCount = levelData.mirrors.size();
            const size_t totalCount = staticCount + moverMirrors.size();
            for (size_t mirrorIndex = 0; mirrorIndex < totalCount; ++mirrorIndex) {
                const bool moving = mirrorIndex >= staticCount;
                const MirrorSurface& mirror = moving ? moverMirrors[mirrorIndex - staticCount] : levelData.mirrors[mirrorIndex];
                const std::vector<ScreenSpan>* open = moving ? nullptr : &view.visibility->mirrorSpans[mirrorIndex];
                if (moving ? !inFrustum(view, mirror.center, mirror.radius) : open->empty()) {
                    continue;
                }
                if (!(view.zoneMask & (1ull << (mirror.zone & 63)))) {
                    continue;
                }
                const float side = mirror.normal.dot(view.location) - mirror.distance;
                if (side < -1.0f && !(mirror.polyFlags & PF_TwoSided)) {
                    continue;
                }
                const Vector normal = side >= 0 ? mirror.normal : -mirror.normal;
                const float distance = side >= 0 ? mirror.distance : -mirror.distance;
                CoplanarGroup* target = nullptr;
                for (auto& g : groups) {
                    if (g.normal.dot(normal) > 0.9999f && std::abs(g.distance - distance) < 0.25f) {
                        target = &g;
                        break;
                    }
                }
                if (!target) {
                    groups.push_back({ normal, distance, 0, false, {}, {} });
                    target = &groups.back();
                }
                target->zoneMask |= visibleZones(mirror.zone);
                target->surfaces.push_back(&mirror);
                if (moving) {
                    if (moverMirrorSpans) {
                        if (!appendMoverHullSpans(mirror, target->openSpans)) {
                            target->hasMoving = true;
                        }
                    } else {
                        target->hasMoving = true;
                    }
                } else if (!target->hasMoving && open) {
                    target->openSpans.insert(target->openSpans.end(), open->begin(), open->end());
                }
            }
            for (auto& g : groups) {
                if (moverMirrorSpans && !g.hasMoving && g.openSpans.empty()) {
                    continue;
                }
                DX_TRACE_SCOPE("DX_MirrorView");
                const Vector& normal = g.normal;
                const float distance = g.distance;
                auto reflect = [&](const Vector& direction) {
                    return direction - normal * (2.0f * normal.dot(direction));
                };
                auto reflectPoint = [&](const Vector& point) {
                    return point - normal * (2.0f * (normal.dot(point) - distance));
                };
                Coords axes;
                axes.xAxis = reflect(view.axes.xAxis);
                axes.yAxis = reflect(view.axes.yAxis);
                axes.zAxis = reflect(view.axes.zAxis);
                View child = makeView(reflectPoint(view.location), axes, view.fov, sceneNearPlane);
                child.zoneMask = g.zoneMask;
                child.recursion = view.recursion + 1;
                child.mirrored = !view.mirrored;
                child.fog = false;
                child.clipPlanes[0] = { normal.x, normal.y, normal.z, -distance };
                child.clipCount = 1;
                auto pyramid = [&](const std::vector<Vector>& polygon) {
                    std::vector<Plane> planes;
                    if (polygon.size() < 3) {
                        return planes;
                    }
                    Vector middle;
                    for (const Vector& point : polygon) {
                        middle += point;
                    }
                    middle = middle / static_cast<float>(polygon.size());
                    for (size_t i = 0; i < polygon.size(); i++) {
                        Vector a = polygon[i] - child.location;
                        Vector b = polygon[(i + 1) % polygon.size()] - child.location;
                        Vector edgeNormal = a.cross(b).normal();
                        if (edgeNormal.dot(middle - child.location) < 0) {
                            edgeNormal = -edgeNormal;
                        }
                        planes.push_back({ edgeNormal.x, edgeNormal.y, edgeNormal.z, -edgeNormal.dot(child.location) });
                    }
                    return planes;
                };
                if (!view.portal.empty()) {
                    std::vector<Vector> inherited;
                    for (const Vector& point : view.portal) {
                        inherited.push_back(reflectPoint(point));
                    }
                    std::vector<Plane> planes = pyramid(inherited);
                    if (child.clipCount + static_cast<int32_t>(planes.size()) <= 8) {
                        for (const Plane& plane : planes) {
                            child.clipPlanes[static_cast<size_t>(child.clipCount++)] = plane;
                        }
                    }
                }
                std::vector<Vector> combinedHull;
                if (g.surfaces.size() == 1) {
                    combinedHull = g.surfaces[0]->hull;
                } else {
                    Vector tangent = std::abs(normal.z) < 0.9f ? Vector { 0, 0, 1 }.cross(normal).normal() : Vector { 1, 0, 0 }.cross(normal).normal();
                    Vector bitangent = normal.cross(tangent);
                    std::vector<std::pair<std::pair<float, float>, Vector>> projected;
                    for (const MirrorSurface* m : g.surfaces) {
                        for (const Vector& point : m->hull) {
                            projected.push_back({ { point.dot(tangent), point.dot(bitangent) }, point });
                        }
                    }
                    std::sort(projected.begin(), projected.end(), [](const auto& a, const auto& b) {
                        return a.first < b.first;
                    });
                    auto turn = [](const std::pair<float, float>& o, const std::pair<float, float>& a, const std::pair<float, float>& b) {
                        return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first);
                    };
                    std::vector<size_t> chain;
                    for (int pass = 0; pass < 2; pass++) {
                        size_t start = chain.size();
                        for (size_t k = 0; k < projected.size(); k++) {
                            size_t i = pass == 0 ? k : projected.size() - 1 - k;
                            while (chain.size() >= start + 2 && turn(projected[chain[chain.size() - 2]].first, projected[chain.back()].first, projected[i].first) <= 0.01f) {
                                chain.pop_back();
                            }
                            chain.push_back(i);
                        }
                        if (!chain.empty()) {
                            chain.pop_back();
                        }
                    }
                    combinedHull.reserve(chain.size());
                    for (size_t i : chain) {
                        combinedHull.push_back(projected[i].second);
                    }
                }
                child.cullPlanes = pyramid(combinedHull);
                child.cullPlanes.push_back(child.clipPlanes[0]);
                child.portal = combinedHull;
                const std::vector<ScreenSpan>* openPtr = g.hasMoving ? nullptr : &g.openSpans;
                const float occlusionStart = batchProfiling ? profNowMs() : 0.0f;
                {
                    DX_TRACE_SCOPE("DX_MirrorVisibility");
                    occludeView(child, openPtr);
                }
                const float sceneStart = batchProfiling ? profNowMs() : 0.0f;
                if (batchProfiling) {
                    frameStats.mirrorOcclusionMs += sceneStart - occlusionStart;
                    frameStats.mirrorViews++;
                }
                drawMirrors(child, actors);
                const float contentStart = batchProfiling ? profNowMs() : 0.0f;
                bool useScissor = false;
                if (!g.hasMoving && !g.openSpans.empty() && view.recursion == 0 && view.spanWidth > 0 && view.spanHeight > 0 && frameWidth > 0 && frameHeight > 0) {
                    int32_t minX = g.openSpans[0].x0;
                    int32_t maxX = g.openSpans[0].x1;
                    int32_t minY = g.openSpans[0].y;
                    int32_t maxY = g.openSpans[0].y;
                    for (const ScreenSpan& sp : g.openSpans) {
                        minX = std::min(minX, sp.x0);
                        maxX = std::max(maxX, sp.x1);
                        minY = std::min(minY, sp.y);
                        maxY = std::max(maxY, sp.y);
                    }
                    const float sx = static_cast<float>(frameWidth) / static_cast<float>(view.spanWidth);
                    const float sy = static_cast<float>(frameHeight) / static_cast<float>(view.spanHeight);
                    const int px0 = std::max(0, static_cast<int>(std::floor(static_cast<float>(minX - 2) * sx)));
                    const int px1 = std::min(frameWidth, static_cast<int>(std::ceil(static_cast<float>(maxX + 2) * sx)));
                    const int pyTop = std::max(0, static_cast<int>(std::floor(static_cast<float>(minY - 2) * sy)));
                    const int pyBot = std::min(frameHeight, static_cast<int>(std::ceil(static_cast<float>(maxY + 3) * sy)));
                    const int glW = px1 - px0;
                    const int glH = pyBot - pyTop;
                    if (glW > 0 && glH > 0 && (glW < frameWidth || glH < frameHeight)) {
                        device->enableScissor(px0, frameHeight - pyBot, glW, glH);
                        useScissor = true;
                    }
                }
                if (levelData.hasBackdrop && child.visibility && !child.visibility->backdropSpans.empty()) {
                    DX_TRACE_SCOPE("DX_MirrorSky");
                    markMirrors(view, g.surfaces.data(), g.surfaces.size());
                    drawSky(child, actors, nullptr);
                }
                markMirrors(view, g.surfaces.data(), g.surfaces.size());
                {
                    DX_TRACE_SCOPE("DX_MirrorScene");
                    drawFrameContent(child, actors, nullptr, false);
                }
                if (useScissor) {
                    device->disableScissor();
                }
                if (batchProfiling) {
                    frameStats.mirrorSceneMs += profNowMs() - contentStart;
                }
                drewAny = true;
            }
            return drewAny;
        }
        for (size_t mirrorIndex = 0; mirrorIndex < levelData.mirrors.size() + moverMirrors.size(); mirrorIndex++) {
            bool moving = mirrorIndex >= levelData.mirrors.size();
            const MirrorSurface& mirror = moving ? moverMirrors[mirrorIndex - levelData.mirrors.size()] : levelData.mirrors[mirrorIndex];
            const std::vector<ScreenSpan>* open = moving ? nullptr : &view.visibility->mirrorSpans[mirrorIndex];
            if (moving ? !inFrustum(view, mirror.center, mirror.radius) : open->empty()) {
                continue;
            }
            if (!(view.zoneMask & (1ull << (mirror.zone & 63)))) {
                continue;
            }
            float side = mirror.normal.dot(view.location) - mirror.distance;
            if (side < -1.0f && !(mirror.polyFlags & PF_TwoSided)) {
                continue;
            }
            DX_TRACE_SCOPE("DX_MirrorView");
            Vector normal = side >= 0 ? mirror.normal : -mirror.normal;
            float distance = side >= 0 ? mirror.distance : -mirror.distance;
            auto reflect = [&](const Vector& direction) {
                return direction - normal * (2.0f * normal.dot(direction));
            };
            auto reflectPoint = [&](const Vector& point) {
                return point - normal * (2.0f * (normal.dot(point) - distance));
            };
            Coords axes;
            axes.xAxis = reflect(view.axes.xAxis);
            axes.yAxis = reflect(view.axes.yAxis);
            axes.zAxis = reflect(view.axes.zAxis);
            View child = makeView(reflectPoint(view.location), axes, view.fov, sceneNearPlane);
            child.zoneMask = visibleZones(mirror.zone);
            child.recursion = view.recursion + 1;
            child.mirrored = !view.mirrored;
            child.fog = false;
            child.clipPlanes[0] = { normal.x, normal.y, normal.z, -distance };
            child.clipCount = 1;
            auto pyramid = [&](const std::vector<Vector>& polygon) {
                std::vector<Plane> planes;
                if (polygon.size() < 3) {
                    return planes;
                }
                Vector middle;
                for (const Vector& point : polygon) {
                    middle += point;
                }
                middle = middle / static_cast<float>(polygon.size());
                for (size_t i = 0; i < polygon.size(); i++) {
                    Vector a = polygon[i] - child.location;
                    Vector b = polygon[(i + 1) % polygon.size()] - child.location;
                    Vector edgeNormal = a.cross(b).normal();
                    if (edgeNormal.dot(middle - child.location) < 0) {
                        edgeNormal = -edgeNormal;
                    }
                    planes.push_back({ edgeNormal.x, edgeNormal.y, edgeNormal.z, -edgeNormal.dot(child.location) });
                }
                return planes;
            };
            if (!view.portal.empty()) {
                std::vector<Vector> inherited;
                for (const Vector& point : view.portal) {
                    inherited.push_back(reflectPoint(point));
                }
                std::vector<Plane> planes = pyramid(inherited);
                if (child.clipCount + static_cast<int32_t>(planes.size()) <= 8) {
                    for (const Plane& plane : planes) {
                        child.clipPlanes[static_cast<size_t>(child.clipCount++)] = plane;
                    }
                }
            }
            child.cullPlanes = pyramid(mirror.hull);
            child.cullPlanes.push_back(child.clipPlanes[0]);
            child.portal = mirror.hull;
            const float occlusionStart = batchProfiling ? profNowMs() : 0.0f;
            {
                DX_TRACE_SCOPE("DX_MirrorVisibility");
                occludeView(child, open);
            }
            const float sceneStart = batchProfiling ? profNowMs() : 0.0f;
            if (batchProfiling) {
                frameStats.mirrorOcclusionMs += sceneStart - occlusionStart;
                frameStats.mirrorViews++;
            }
            drawMirrors(child, actors);
            const float contentStart = batchProfiling ? profNowMs() : 0.0f;
            if (levelData.hasBackdrop && child.visibility && !child.visibility->backdropSpans.empty()) {
                DX_TRACE_SCOPE("DX_MirrorSky");
                markMirror(view, mirror);
                drawSky(child, actors, nullptr);
            }
            markMirror(view, mirror);
            {
                DX_TRACE_SCOPE("DX_MirrorScene");
                drawFrameContent(child, actors, nullptr, false);
            }
            if (batchProfiling) {
                frameStats.mirrorSceneMs += profNowMs() - contentStart;
            }
            drewAny = true;
        }
        return drewAny;
    }

    void SceneRenderer::collectMoverMirrors(const std::vector<UObject*>& actors)
    {
        moverMirrors.clear();
        const std::vector<UObject*>* candidates = &actors;
        const World* world = World::current;
        if (useMoverMirrorIndex && world && world->level == levelData.level && &actors == &world->actors) {
            if (moverMirrorActorSource != &actors || moverMirrorActorVersion != world->moverActorsVersion) {
                moverMirrorCandidates.clear();
                for (UObject* actor : actors) {
                    // Unloaded actors still take the original loading path.
                    if (!actor || actor->destroyed) {
                        continue;
                    }
                    if (!actor->hasClassBit(CLS_Mover)) {
                        continue;
                    }
                    if (!actor->loaded || !actor->data) {
                        objects::ensureLoaded(actor);
                        if (!actor->data) {
                            continue;
                        }
                    }
                    UModel* brush = cast<UModel>(actor::Brush(actor));
                    if (!brush) {
                        continue;
                    }
                    objects::ensureLoaded(brush);
                    if (!brush->polys) {
                        continue;
                    }
                    objects::ensureLoaded(brush->polys);
                    bool anyMirror = false;
                    for (const Poly& poly : brush->polys->polys) {
                        if (poly.vertices.size() >= 3) {
                            const uint32_t flags = poly.polyFlags | textureFlags(asTexture(poly.texture));
                            if ((flags & PF_Mirrored) && !(flags & (PF_Invisible | PF_Portal))) {
                                anyMirror = true;
                                break;
                            }
                        }
                    }
                    if (!anyMirror) {
                        continue;
                    }
                    moverMirrorCandidates.push_back(actor);
                }
                moverMirrorActorSource = &actors;
                moverMirrorActorVersion = world->moverActorsVersion;
            }
            candidates = &moverMirrorCandidates;
        }
        if (candidates->empty()) {
            return;
        }
        for (UObject* actor : *candidates) {
            if (!actor || actor->destroyed) {
                continue;
            }
            objects::ensureLoaded(actor);
            if (!actor->data || !actor->hasClassBit(CLS_Mover) || actor::DrawType(actor) != DT_Brush || actor::bHidden(actor)) {
                continue;
            }
            UModel* brush = cast<UModel>(actor::Brush(actor));
            if (!brush) {
                continue;
            }
            objects::ensureLoaded(brush);
            if (!brush->polys) {
                continue;
            }
            objects::ensureLoaded(brush->polys);
            LightmapTransform transform;
            transform.identity = false;
            transform.location = actor::Location(actor);
            transform.rotation = rotationAxes(actor::Rotation(actor));
            transform.scale = scaleOf(brush::MainScale(actor));
            transform.prePivot = actor::PrePivot(actor);
            for (const Poly& poly : brush->polys->polys) {
                uint32_t flags = poly.polyFlags | textureFlags(asTexture(poly.texture));
                if (!(flags & PF_Mirrored) || (flags & (PF_Invisible | PF_Portal)) || poly.vertices.size() < 3) {
                    continue;
                }
                MirrorSurface mirror;
                mirror.normal = transform.direction(poly.normal).normal();
                mirror.polyFlags = flags;
                for (const Vector& point : poly.vertices) {
                    mirror.hull.push_back(transform.point(point));
                    mirror.center += mirror.hull.back();
                }
                mirror.center = mirror.center / static_cast<float>(mirror.hull.size());
                mirror.distance = mirror.normal.dot(mirror.hull[0]);
                for (const Vector& point : mirror.hull) {
                    mirror.radius = std::max(mirror.radius, (point - mirror.center).size());
                }
                mirror.zone = pointZone(mirror.center + mirror.normal * 2.0f);
                for (size_t i = 1; i + 1 < mirror.hull.size(); i++) {
                    for (const Vector& point : { mirror.hull[0], mirror.hull[i], mirror.hull[i + 1] }) {
                        GLVertex vertex;
                        vertex.x = point.x;
                        vertex.y = point.y;
                        vertex.z = point.z;
                        mirror.vertices.push_back(vertex);
                    }
                }
                moverMirrors.push_back(std::move(mirror));
            }
        }
    }

    void SceneRenderer::drawMoverMirrorDepth(const View& view)
    {
        if (moverMirrors.empty() || view.recursion >= MaxFrameRecursion - 1) {
            return;
        }
        device->setViewProj(view.viewProj);
        device->setBlend(BlendMode::Opaque);
        device->setFlags(0);
        device->setDepthTest(true);
        device->setDepthFunc(DepthFunc::LessEqual);
        device->setFrontFace(!view.mirrored);
        device->setColorWrite(false);
        device->setPolygonOffset(true, 1.0f, 1.0f);
        for (const MirrorSurface& mirror : moverMirrors) {
            if (!(view.zoneMask & (1ull << (mirror.zone & 63)))) {
                continue;
            }
            device->setCulling(!(mirror.polyFlags & PF_TwoSided));
            device->draw(mirror.vertices, Primitive::Triangles);
        }
        device->setPolygonOffset(false, 0.0f, 0.0f);
        device->setColorWrite(true);
    }

    void SceneRenderer::collectVolumetrics(const View& view)
    {
        volumetrics.clear();
        volumetricPalettes.clear();
        volumetricColors.clear();
        volumetricSignature = 1469598103934665603ull;
        if (volumetricLightCandidates.empty() && !levelData.anyVolumetric) {
            return;
        }
        fogStamp++;
        auto mix = [&](float value) {
            uint32_t bits = std::bit_cast<uint32_t>(value);
            volumetricSignature = (volumetricSignature ^ bits) * 1099511628211ull;
        };
        std::vector<UObject*> found;
        auto outside = [&](const Vector& location, float radius) {
            return sphereOutsideView(view, location, radius);
        };
        auto add = [&](UObject* light) {
            float brightness = 0;
            Vector color = lightColor(light, static_cast<float>(time), &brightness);
            volumetrics.push_back(prepareVolumetric(actor::Location(light) - view.location, actor::VolumeRadius(light), brightness, actor::VolumeBrightness(light)));
            volumetricPalettes.push_back({ static_cast<int64_t>(std::floor(color.x * 65536.0f)), static_cast<int64_t>(std::floor(color.y * 65536.0f)), static_cast<int64_t>(std::floor(color.z * 65536.0f)) });
            volumetricColors.push_back(color);
            const Vector& location = actor::Location(light);
            mix(location.x);
            mix(location.y);
            mix(location.z);
            mix(volumetrics.back().radius);
            mix(volumetrics.back().brightness);
            mix(color.x);
            mix(color.y);
            mix(color.z);
            found.push_back(light);
        };
        std::vector<UObject*> dynamicVolumetrics;
        std::vector<int32_t> dynamicLeaves;
        for (UObject* light : volumetricLightCandidates) {
            UObject* zone = zoneForActor(light);
            if (!zone || !zone->data || !zone->hasClassBit(CLS_ZoneInfo) || !zoneinfo::bFogZone(zone)) {
                continue;
            }
            float radius = 25.0f * (static_cast<float>(actor::VolumeRadius(light)) + 1.0f);
            if (outside(actor::Location(light), radius) || outside(actor::Location(light), std::max(radius, lightRadius(light)))) {
                continue;
            }
            dynamicVolumetrics.push_back(light);
            dynamicLeaves.push_back(pointLeaf(actor::Location(light)));
        }
        UModel* model = levelData.model;
        if (!model || model->nodes.empty() || !view.visibility || (!levelData.anyVolumetric && dynamicVolumetrics.empty())) {
            return;
        }
        auto visitLeaf = [&](int32_t leafIndex) {
            if (leafIndex < 0 || static_cast<size_t>(leafIndex) >= model->leaves.size()) {
                return;
            }
            const ConvexLeaf& leaf = model->leaves[static_cast<size_t>(leafIndex)];
            if (!(view.zoneMask & (1ull << (leaf.zone & 63)))) {
                return;
            }
            if (leaf.volumetric >= 0) {
                for (size_t i = static_cast<size_t>(leaf.volumetric); i < model->lights.size() && model->lights[i]; i++) {
                    UObject* light = model->lights[i];
                    if (!light->data || light->destroyed || std::find(found.begin(), found.end(), light) != found.end()) {
                        continue;
                    }
                    float radius = 25.0f * (static_cast<float>(actor::VolumeRadius(light)) + 1.0f);
                    if ((actor::Location(light) - view.location).sizeSquared() > radius * radius && outside(actor::Location(light), radius)) {
                        continue;
                    }
                    add(light);
                }
            }
            for (size_t i = 0; i < dynamicVolumetrics.size(); i++) {
                if (dynamicLeaves[i] == leafIndex && std::find(found.begin(), found.end(), dynamicVolumetrics[i]) == found.end()) {
                    add(dynamicVolumetrics[i]);
                }
            }
            levelData.leafVolumetrics[static_cast<size_t>(leafIndex)] = static_cast<int32_t>(volumetrics.size());
        };
        const ViewVisibility& visibility = *view.visibility;
        size_t nextLeaf = 0;
        for (size_t i = 0; i <= visibility.nodes.size(); i++) {
            int32_t sequence = i < visibility.nodes.size() ? visibility.nodeSequence[i] : std::numeric_limits<int32_t>::max();
            while (nextLeaf < visibility.leaves.size() && visibility.leaves[nextLeaf].second < sequence) {
                visitLeaf(visibility.leaves[nextLeaf++].first);
            }
            if (i < visibility.nodes.size()) {
                levelData.nodeVolumetrics[static_cast<size_t>(visibility.nodes[i])] = static_cast<int32_t>(volumetrics.size());
            }
        }
        mix(static_cast<float>(volumetrics.size()));
    }

    Vector SceneRenderer::meshFog(const Vector& point, const View& view, size_t count) const
    {
        Vector fog;
        for (size_t i = 0; i < count; i++) {
            float value = 2.0f * volumetricFog(volumetrics[i], point - view.location);
            if (i > 0 && value == 0) {
                continue;
            }
            Vector local = volumetricColors[i] * value;
            local = { std::min(local.x, 1.0f), std::min(local.y, 1.0f), std::min(local.z, 1.0f) };
            if (i == 0) {
                fog = local;
            } else {
                fog = fog + local - local * fog;
            }
        }
        return fog;
    }

    bool SceneRenderer::surfaceFog(int32_t surfIndex, const View& view)
    {
        size_t index = static_cast<size_t>(surfIndex);
        if (levelData.fogFrame[index] == fogStamp) {
            return levelData.fogged[index] != 0;
        }
        levelData.fogFrame[index] = fogStamp;
        levelData.fogged[index] = 0;
        FogCache& cache = levelData.fogCache[index];
        int32_t count = 0;
        for (int32_t node : levelData.surfNodes[index]) {
            if (levelData.nodeStamp[static_cast<size_t>(node)] == visibleStamp) {
                count = std::max(count, levelData.nodeVolumetrics[static_cast<size_t>(node)]);
            }
        }
        if (cache.valid && cache.signature == volumetricSignature && cache.count == count && sameVector(cache.eye, view.location)) {
            levelData.fogged[index] = cache.fogged ? 1 : 0;
            return cache.fogged;
        }
        cache.valid = true;
        cache.fogged = false;
        cache.signature = volumetricSignature;
        cache.eye = view.location;
        cache.count = count;
        UModel* model = levelData.model;
        const BspSurf& surf = model->surfs[index];
        if (surf.lightMap < 0 || static_cast<size_t>(surf.lightMap) >= model->lightMaps.size()) {
            return false;
        }
        const LightMapIndex& lightMap = model->lightMaps[static_cast<size_t>(surf.lightMap)];
        int32_t width = std::max(lightMap.uClamp, 1);
        int32_t height = std::max(lightMap.vClamp, 1);
        std::vector<Vector>& points = levelData.fogPoints[surfIndex];
        if (points.empty()) {
            points.resize(static_cast<size_t>(width * height));
            for (int32_t y = 0; y < height; y++) {
                for (int32_t x = 0; x < width; x++) {
                    points[static_cast<size_t>(y * width + x)] = lightmapTexelPoint(model, surf, x, y);
                }
            }
        }
        if (cache.extent < 0) {
            Vector low = points[0];
            Vector high = points[0];
            for (const Vector& point : points) {
                low = { std::min(low.x, point.x), std::min(low.y, point.y), std::min(low.z, point.z) };
                high = { std::max(high.x, point.x), std::max(high.y, point.y), std::max(high.z, point.z) };
            }
            cache.center = (low + high) * 0.5f;
            cache.extent = (high - low).size() * 0.5f;
        }
        std::vector<uint8_t>& bytes = scratchFog;
        bytes.assign(points.size() * 3, 0);
        bool any = false;
        for (size_t light = 0; light < static_cast<size_t>(count); light++) {
            const VolumetricLight& info = volumetrics[light];
            const std::array<int64_t, 3>& palette = volumetricPalettes[light];
            Vector toCenter = cache.center - view.location;
            float along = std::clamp(info.location.dot(toCenter) / std::max(toCenter.sizeSquared(), 1e-6f), 0.0f, 1.0f);
            if ((info.location - toCenter * along).size() - cache.extent > info.radius) {
                continue;
            }
            for (size_t i = 0; i < points.size(); i++) {
                float value = volumetricFog(info, points[i] - view.location);
                int64_t level = static_cast<int64_t>(std::nearbyint(value * 255.0f));
                if (level <= 0) {
                    continue;
                }
                for (size_t c = 0; c < 3; c++) {
                    uint8_t add = static_cast<uint8_t>(std::min<int64_t>((level * palette[c]) >> 16, 127));
                    bytes[i * 3 + c] = fogMerge(bytes[i * 3 + c], add);
                    any = any || bytes[i * 3 + c] != 0;
                }
            }
        }
        if (!any) {
            return false;
        }
        lightmaps.uploadFog(surf, width, height, bytes);
        levelData.fogged[index] = 1;
        cache.fogged = true;
        return true;
    }

    void SceneRenderer::drawFog(const Batch& batch, const View& view, int32_t onlyNode)
    {
        if (!view.fog || !batch.fogZone || volumetrics.empty() || batch.lightmapPage < 0) {
            return;
        }
        scratchFirsts.clear();
        scratchCounts.clear();
        for (const auto& [first, count, surfIndex, backFog, frontFog, node] : batch.surfPolys) {
            if ((onlyNode >= 0 && node != onlyNode) || (onlyNode == -2 && levelData.transNodeStamp[static_cast<size_t>(node)] != transStamp) || levelData.nodeStamp[static_cast<size_t>(node)] != visibleStamp) {
                continue;
            }
            const BspSurf& surf = levelData.model->surfs[static_cast<size_t>(surfIndex)];
            const Vector& normal = levelData.model->vectors[static_cast<size_t>(surf.vNormal)];
            bool front = normal.dot(view.location - levelData.model->points[static_cast<size_t>(surf.pBase)]) > 0;
            if (!(front ? frontFog : backFog) || !surfaceFog(surfIndex, view)) {
                continue;
            }
            if (!scratchFirsts.empty() && scratchFirsts.back() + scratchCounts.back() == first) {
                scratchCounts.back() += count;
            } else {
                scratchFirsts.push_back(first);
                scratchCounts.push_back(count);
            }
        }
        if (scratchFirsts.empty()) {
            return;
        }
        device->setBlend(BlendMode::Highlight);
        device->setOcclusionSource(OcclusionSource::None);
        device->setFlags(SHADER_Fog);
        device->setCulling((batch.polyFlags & PF_TwoSided) == 0);
        device->bindLightmap(lightmaps.fogTexture(batch.lightmapPage));
        if (batch.polyFlags & PF_Masked) {
            device->setDepthFunc(DepthFunc::Equal);
        }
        device->drawStaticRanges(levelData.vao, scratchFirsts.data(), scratchCounts.data(), static_cast<int32_t>(scratchFirsts.size()));
        if (batch.polyFlags & PF_Masked) {
            device->setDepthFunc(DepthFunc::LessEqual);
        }
    }

    void SceneRenderer::drawDetailFastPass(const View& view, bool mirrorsActive)
    {
        const Vector& forward = view.axes.xAxis;
        const float maxForwardDist = view.location.dot(forward) + options.detailDistance;
        const uint8_t* foggedFlags = levelData.fogged.data();
        const uint64_t* fogFrames = levelData.fogFrame.data();
        const size_t fogSize = levelData.fogFrame.size();
        const Vector* pts = levelData.detailPoints.data();
        const auto* nodeDetails = levelData.nodeDetails.data();
        const size_t nodeDetailsSize = levelData.nodeDetails.size();

        struct DetailPrepared {
            int32_t batchIndex = 0;
            int32_t rangeStart = 0;
            int32_t rangeCount = 0;
            size_t indexByteOffset = 0;
            int32_t indexCount = 0;
            int32_t firstVertex = 0;
            int32_t lastVertex = 0;
        };
        std::vector<DetailPrepared> detailPrepared;
        scratchAllFirsts.clear();
        scratchAllCounts.clear();
        size_t totalDetailIndices = 0;

        for (int32_t index : touchedBatches) {
            const Batch& batch = levelData.batches[static_cast<size_t>(index)];
            if (!batch.detail || batch.detailPolys.empty()
                || isTranslucentFlags(batch.polyFlags)
                || !(view.zoneMask & (1ull << (batch.zone & 63)))
                || (mirrorsActive && (batch.polyFlags & PF_Mirrored))) {
                continue;
            }
            Vector nearest {
                forward.x > 0 ? batch.boundsMin.x : batch.boundsMax.x,
                forward.y > 0 ? batch.boundsMin.y : batch.boundsMax.y,
                forward.z > 0 ? batch.boundsMin.z : batch.boundsMax.z
            };
            if ((nearest - view.location).dot(forward) >= options.detailDistance) {
                continue;
            }
            const bool checkFog = batch.fogZone && view.fog && fogSize > 0;
            const int32_t rangeStart = static_cast<int32_t>(scratchAllFirsts.size());
            int32_t batchVerts = 0;
            int32_t minVert = INT32_MAX;
            int32_t maxVert = 0;
            const auto& ranges = levelData.batchRanges[static_cast<size_t>(index)];
            for (const auto& [rFirst, rCount, node] : ranges) {
                (void)rFirst;
                (void)rCount;
                if (node < 0 || static_cast<size_t>(node) >= nodeDetailsSize) {
                    continue;
                }
                const auto& nd = nodeDetails[static_cast<size_t>(node)];
                if (nd.first < 0 || nd.count <= 0) {
                    continue;
                }
                if (checkFog && static_cast<size_t>(nd.surf) < fogSize
                    && fogFrames[static_cast<size_t>(nd.surf)] == fogStamp
                    && foggedFlags[static_cast<size_t>(nd.surf)]) {
                    continue;
                }
                Vector pNearest {
                    forward.x > 0 ? nd.bmin.x : nd.bmax.x,
                    forward.y > 0 ? nd.bmin.y : nd.bmax.y,
                    forward.z > 0 ? nd.bmin.z : nd.bmax.z
                };
                if (pNearest.dot(forward) >= maxForwardDist) {
                    continue;
                }
                bool near = false;
                for (int32_t i = nd.first; i < nd.first + nd.count; ++i) {
                    if (pts[static_cast<size_t>(i)].dot(forward) < maxForwardDist) {
                        near = true;
                        break;
                    }
                }
                if (!near) {
                    continue;
                }
                if (static_cast<int32_t>(scratchAllFirsts.size()) > rangeStart
                    && scratchAllFirsts.back() + scratchAllCounts.back() == nd.first) {
                    scratchAllCounts.back() += nd.count;
                } else {
                    scratchAllFirsts.push_back(nd.first);
                    scratchAllCounts.push_back(nd.count);
                }
                batchVerts += nd.count;
                minVert = std::min(minVert, nd.first);
                maxVert = std::max(maxVert, nd.first + nd.count - 1);
            }
            const int32_t rangeCount = static_cast<int32_t>(scratchAllFirsts.size()) - rangeStart;
            if (rangeCount <= 0) {
                continue;
            }
            if (rangeCount > 1) {
                totalDetailIndices += static_cast<size_t>(batchVerts);
            }
            detailPrepared.push_back({ index, rangeStart, rangeCount, 0, rangeCount > 1 ? batchVerts : 0, minVert, maxVert });
        }

        if (detailPrepared.empty()) {
            return;
        }

        bool detailIndexedReady = false;
        if (totalDetailIndices > 0) {
            size_t baseByteOffset = 0;
            if (uint32_t* mapped = device->beginStaticIndexUpload(levelData.detailVao, totalDetailIndices, baseByteOffset)) {
                size_t cursor = 0;
                for (auto& dp : detailPrepared) {
                    if (dp.indexCount <= 0) {
                        continue;
                    }
                    dp.indexByteOffset = baseByteOffset + cursor * sizeof(uint32_t);
                    uint32_t* dst = mapped + cursor;
                    for (int32_t r = 0; r < dp.rangeCount; ++r) {
                        const uint32_t base = static_cast<uint32_t>(scratchAllFirsts[static_cast<size_t>(dp.rangeStart + r)]);
                        const int32_t cnt = scratchAllCounts[static_cast<size_t>(dp.rangeStart + r)];
                        for (int32_t j = 0; j < cnt; ++j) {
                            *dst++ = base + static_cast<uint32_t>(j);
                        }
                    }
                    cursor += static_cast<size_t>(dp.indexCount);
                }
                device->endStaticIndexUpload();
                detailIndexedReady = true;
            }
        }

        device->setBlend(BlendMode::Modulated);
        device->setOcclusionSource(OcclusionSource::None);
        device->setFlags(SHADER_Detail);
        device->setPan(0, 0);
        device->setEye(view.location, forward);
        device->setPolygonOffset(true, -1.0f, -1.0f);
        for (const auto& dp : detailPrepared) {
            const Batch& batch = levelData.batches[static_cast<size_t>(dp.batchIndex)];
            const GLTextureInfo* info = device->texture(device->animated(batch.detail));
            if (!info) {
                continue;
            }
            device->setCulling((batch.polyFlags & PF_TwoSided) == 0);
            device->bindTexture(info->id);
            if (detailIndexedReady && dp.indexCount > 0) {
                device->drawStaticIndexed(
                    levelData.detailVao,
                    dp.indexByteOffset,
                    dp.indexCount,
                    bspRangeHint ? dp.firstVertex : 0,
                    bspRangeHint ? dp.lastVertex : -1);
            } else {
                device->drawStaticRanges(
                    levelData.detailVao,
                    scratchAllFirsts.data() + dp.rangeStart,
                    scratchAllCounts.data() + dp.rangeStart,
                    dp.rangeCount);
            }
        }
        device->setPolygonOffset(false, 0.0f, 0.0f);
    }

    void SceneRenderer::drawDetail(const Batch& batch, const View& view, int32_t onlyNode)
    {
        if (!batch.detail || batch.detailPolys.empty() || !levelData.detailVao) {
            return;
        }
        const Vector& forward = view.axes.xAxis;
        Vector nearest { forward.x > 0 ? batch.boundsMin.x : batch.boundsMax.x, forward.y > 0 ? batch.boundsMin.y : batch.boundsMax.y, forward.z > 0 ? batch.boundsMin.z : batch.boundsMax.z };
        if ((nearest - view.location).dot(forward) >= options.detailDistance) {
            return;
        }
        scratchFirsts.clear();
        scratchCounts.clear();
        const float maxForwardDist = view.location.dot(forward) + options.detailDistance;
        const uint32_t* nodeStamps = levelData.nodeStamp.data();
        const uint32_t* transNodeStamps = levelData.transNodeStamp.data();
        const uint8_t* foggedFlags = levelData.fogged.data();
        const uint64_t* fogFrames = levelData.fogFrame.data();
        const size_t fogSize = levelData.fogFrame.size();
        const bool checkFog = batch.fogZone && view.fog && fogSize > 0;
        const Vector* pts = levelData.detailPoints.data();
        for (const auto& [first, count, surfIndex, node] : batch.detailPolys) {
            if (nodeStamps[static_cast<size_t>(node)] != visibleStamp) {
                continue;
            }
            if ((onlyNode >= 0 && node != onlyNode) || (onlyNode == -2 && transNodeStamps[static_cast<size_t>(node)] != transStamp)) {
                continue;
            }
            if (checkFog && static_cast<size_t>(surfIndex) < fogSize && fogFrames[static_cast<size_t>(surfIndex)] == fogStamp && foggedFlags[static_cast<size_t>(surfIndex)]) {
                continue;
            }
            bool near = false;
            for (int32_t i = first; i < first + count; i++) {
                if (pts[static_cast<size_t>(i)].dot(forward) < maxForwardDist) {
                    near = true;
                    break;
                }
            }
            if (!near) {
                continue;
            }
            if (!scratchFirsts.empty() && scratchFirsts.back() + scratchCounts.back() == first) {
                scratchCounts.back() += count;
            } else {
                scratchFirsts.push_back(first);
                scratchCounts.push_back(count);
            }
        }
        if (scratchFirsts.empty()) {
            return;
        }
        const GLTextureInfo* info = device->texture(device->animated(batch.detail));
        if (!info) {
            return;
        }
        device->setBlend(BlendMode::Modulated);
        device->setOcclusionSource(OcclusionSource::None);
        device->setFlags(SHADER_Detail);
        device->setPan(0, 0);
        device->setEye(view.location, forward);
        device->setCulling((batch.polyFlags & PF_TwoSided) == 0);
        device->bindTexture(info->id);
        device->setPolygonOffset(true, -1.0f, -1.0f);
        device->drawStaticRanges(levelData.detailVao, scratchFirsts.data(), scratchCounts.data(), static_cast<int32_t>(scratchFirsts.size()));
        device->setPolygonOffset(false, 0.0f, 0.0f);
    }

    uint32_t SceneRenderer::litMask(const Vector& low, const Vector& high, bool specialLit) const
    {
        uint32_t mask = 0;
        for (size_t i = 0; i < dynamicLights.size(); i++) {
            const DynamicLight& light = dynamicLights[i];
            if (light.specialLit != specialLit) {
                continue;
            }
            Vector closest { std::clamp(light.location.x, low.x, high.x), std::clamp(light.location.y, low.y, high.y), std::clamp(light.location.z, low.z, high.z) };
            if ((closest - light.location).sizeSquared() < light.radius * light.radius) {
                mask |= 1u << i;
            }
        }
        return mask;
    }

    void SceneRenderer::selectLights(const Vector& location, float extent)
    {
        actorLights.clear();
        actorLightPrepared.clear();
        actorLightColors.clear();
        for (size_t i = 0; i < lights.size(); i++) {
            const PreparedLight& prepared = lightPrepared[i];
            float reach = prepared.radius + extent;
            if ((prepared.location - location).sizeSquared() < reach * reach) {
                actorLights.push_back(lights[i]);
                actorLightPrepared.push_back(prepared);
                actorLightColors.push_back(lightColors[i]);
            }
        }
    }

    void SceneRenderer::selectActorLights(UObject* actor)
    {
        actorLights.clear();
        actorLightPrepared.clear();
        actorLightColors.clear();
        UModel* model = levelData.model;
        int32_t actorLeaf = *reinterpret_cast<int32_t*>(actor::Region(actor) + sizeof(UObject*));
        if (actor::bUnlit(actor) || !model || actorLeaf < 0 || model->leaves.empty() || static_cast<size_t>(actorLeaf) >= model->leaves.size()) {
            return;
        }
        auto cached = actorLightCache.find(actor);
        bool firstSee = cached == actorLightCache.end();
        std::vector<LightSender>& senders = actorLightCache[actor];
        senders.erase(std::remove_if(senders.begin(), senders.end(), [](const LightSender& sender) {
            return !sender.light || sender.light->destroyed;
        }),
            senders.end());
        lightConsider.clear();
        considerTag++;
        Vector actorLocation = actor::Location(actor);
        auto consider = [&](UObject* light, int32_t factor) {
            if (!light || light->destroyed || actor::ExtraTag(light) == considerTag) {
                return;
            }
            float distSquared = (actor::Location(light) - actorLocation).sizeSquared();
            float radius = 25.0f * (static_cast<float>(actor::LightRadius(light)) + 1.0f);
            if (((actor::bSpecialLit(actor) != 0) != (actor::bSpecialLit(light) != 0)) || radius * radius <= distSquared) {
                return;
            }
            float bright = static_cast<float>(actor::LightBrightness(light));
            if (actor::LightEffect(light) == 17) {
                bright = static_cast<float>(static_cast<double>(bright) * 0.75);
                radius = static_cast<float>(static_cast<double>(radius) * 0.75);
            }
            float tag = static_cast<float>((1.0 - static_cast<double>(std::sqrt(distSquared) / radius)) * static_cast<double>(bright) * 1024.0);
            actor::LightingTag(light) = static_cast<int32_t>(std::nearbyint(tag));
            actor::ExtraTag(light) = considerTag;
            actor::SpecialTag(light) = factor;
            lightConsider.push_back(light);
        };
        for (const LightSender& sender : senders) {
            consider(sender.light, sender.factor);
        }
        int32_t permeating = model->leaves[static_cast<size_t>(actorLeaf)].permeating;
        if (permeating >= 0) {
            for (size_t i = static_cast<size_t>(permeating); i < model->lights.size() && model->lights[i] && lightConsider.size() < 120; i++) {
                consider(model->lights[i], 0);
            }
        }
        for (UObject* light : nonStaticLights) {
            if (lightConsider.size() >= 120) {
                break;
            }
            consider(light, 255);
        }
        std::sort(lightConsider.begin(), lightConsider.end(), [](UObject* a, UObject* b) {
            return actor::LightingTag(a) > actor::LightingTag(b);
        });
        std::vector<UObject*>& accepted = scratchAccepted;
        accepted.clear();
        int32_t numVisible = 0;
        int32_t numStaticVisible = 0;
        int32_t threshold = -1;
        World* world = World::current;
        for (UObject* light : lightConsider) {
            bool isStatic = actor::bStatic(light) != 0;
            bool visible = false;
            if (actor::LightingTag(light) < threshold || (isStatic ? numStaticVisible : numVisible) >= 8) {
                visible = false;
            } else if (!isStatic && actor::bMovable(light)) {
                visible = true;
            } else if (firstSee || ((static_cast<int32_t>(light->handle) ^ lightFrameCount) & 0xf) == 0) {
                CheckResult hit;
                visible = !world || !world->bspLineCheck(hit, actorLocation, actor::Location(light), {});
                if (visible && firstSee) {
                    actor::SpecialTag(light) = 255;
                }
            } else {
                visible = (actor::SpecialTag(light) & 1) != 0;
            }
            if (visible) {
                numVisible++;
                if (isStatic) {
                    numStaticVisible++;
                }
                if (threshold == -1) {
                    threshold = actor::LightingTag(light) / 8;
                }
                accepted.push_back(light);
                actor::SpecialTag(light) = std::min(actor::SpecialTag(light) + lightDelta, 255) | 1;
            } else {
                actor::SpecialTag(light) = std::max(actor::SpecialTag(light) - lightDelta, 0) & ~1;
                if (actor::SpecialTag(light) > 0) {
                    accepted.push_back(light);
                }
            }
        }
        senders.clear();
        for (UObject* light : lightConsider) {
            if (senders.size() >= 16) {
                break;
            }
            if (actor::SpecialTag(light) > 1) {
                senders.push_back({ light, actor::SpecialTag(light) });
            }
        }
        for (UObject* light : accepted) {
            if (actor::LightType(light) == 0 || actor::LightBrightness(light) == 0 || light == actor || actorLights.size() >= 256) {
                continue;
            }
            const int32_t slot = light->renderLightSlot;
            const bool hasSlot = slot >= 0 && static_cast<size_t>(slot) < lights.size() && lights[static_cast<size_t>(slot)] == light;
            PreparedLight prepared = hasSlot ? lightPrepared[static_cast<size_t>(slot)] : prepareLight(light, actor::Location(light));
            Vector color = hasSlot ? lightColors[static_cast<size_t>(slot)] : lightColor(light, static_cast<float>(time));
            float factor = static_cast<float>(static_cast<double>(actor::SpecialTag(light)) * (1.0 / 255.0));
            actorLights.push_back(light);
            actorLightPrepared.push_back(prepared);
            actorLightColors.push_back(color * factor);
        }
    }

    void SceneRenderer::collectLights(const std::vector<UObject*>& actors, SkyActorSelection* sky)
    {
        DX_TRACE_SCOPE("DX_CollectLights");
        for (UObject* prev : lights) {
            if (prev) {
                prev->renderLightSlot = -1;
            }
        }
        lights.clear();
        nonStaticLights.clear();
        dynamicLightCandidates.clear();
        coronaLightCandidates.clear();
        volumetricLightCandidates.clear();
        lightPrepared.clear();
        lightColors.clear();
        auto collectDynamicLight = [&](UObject* actor) {
            if (isLightSource(actor)) {
                actor->renderLightSlot = static_cast<int32_t>(lights.size());
                lights.push_back(actor);
                if (!actor::bStatic(actor)) {
                    nonStaticLights.push_back(actor);
                }
                const bool dynamicCapable = !((actor::bStatic(actor) || actor::bNoDelete(actor)) && !actor::bDynamicLight(actor));
                if (dynamicCapable && actor::LightRadius(actor) != 0) {
                    dynamicLightCandidates.push_back(actor);
                    if (actor::VolumeRadius(actor) && actor::VolumeBrightness(actor)) {
                        volumetricLightCandidates.push_back(actor);
                    }
                    if (actor::bCorona(actor) && actor::Skin(actor)) {
                        coronaLightCandidates.push_back(actor);
                    }
                }
                lightPrepared.push_back(prepareLight(actor, actor::Location(actor)));
                lightColors.push_back(lightColor(actor, static_cast<float>(time)));
            }
        };
        World* world = World::current;
        const bool sameActorList = world && world->actors.data() == actors.data();
        const size_t firstDyn = sameActorList ? std::min(world->firstDynamicActor, actors.size()) : 0;
        if (firstDyn > 0) {
            const float curLevelBrightness = (levelData.levelInfo && levelData.levelInfo->data) ? levelinfo::Brightness(levelData.levelInfo) : 1.0f;
            if (staticLightLevel != levelData.level || staticLightFirstDyn != firstDyn || staticLightLevelBrightness != curLevelBrightness) {
                staticLightActors.clear();
                staticDynamicLightCandidates.clear();
                staticCoronaLightCandidates.clear();
                staticVolumetricLightCandidates.clear();
                placedDynamicActors.clear();
                staticLightPrepared.clear();
                staticLightColors.clear();
                staticAnimatedLightIndices.clear();
                for (size_t i = 0; i < firstDyn; i++) {
                    UObject* actor = actors[i];
                    if (!actor || actor->destroyed) {
                        continue;
                    }
                    if (!actor::bStatic(actor)) {
                        placedDynamicActors.push_back(actor);
                        continue;
                    }
                    if (isLightSource(actor)) {
                        const size_t idx = staticLightActors.size();
                        staticLightActors.push_back(actor);
                        staticLightPrepared.push_back(prepareLight(actor, actor::Location(actor)));
                        staticLightColors.push_back(lightColor(actor, static_cast<float>(time)));
                        if (actor::LightType(actor) != 1 || actor::LightEffect(actor) == 17) {
                            staticAnimatedLightIndices.push_back(idx);
                        }
                        const bool dynamicCapable = !((actor::bStatic(actor) || actor::bNoDelete(actor)) && !actor::bDynamicLight(actor));
                        if (dynamicCapable && actor::LightRadius(actor) != 0) {
                            staticDynamicLightCandidates.push_back(actor);
                            if (actor::VolumeRadius(actor) && actor::VolumeBrightness(actor)) {
                                staticVolumetricLightCandidates.push_back(actor);
                            }
                            if (actor::bCorona(actor) && actor::Skin(actor)) {
                                staticCoronaLightCandidates.push_back(actor);
                            }
                        }
                    }
                }
                staticLightLevel = levelData.level;
                staticLightFirstDyn = firstDyn;
                staticLightLevelBrightness = curLevelBrightness;
                staticSkyZoneIndex = 0;
            }
            if (sky && staticSkyZoneIndex != sky->zoneIndex) {
                staticSkyActors.clear();
                for (size_t i = 0; i < firstDyn; i++) {
                    UObject* actor = actors[i];
                    if (actor && !actor->destroyed && actor::bStatic(actor) && actorZone(actor) == sky->zoneIndex) {
                        staticSkyActors.push_back(actor);
                    }
                }
                staticSkyZoneIndex = sky->zoneIndex;
            }
            lights.assign(staticLightActors.begin(), staticLightActors.end());
            dynamicLightCandidates.assign(staticDynamicLightCandidates.begin(), staticDynamicLightCandidates.end());
            coronaLightCandidates.assign(staticCoronaLightCandidates.begin(), staticCoronaLightCandidates.end());
            volumetricLightCandidates.assign(staticVolumetricLightCandidates.begin(), staticVolumetricLightCandidates.end());
            lightPrepared.assign(staticLightPrepared.begin(), staticLightPrepared.end());
            lightColors.assign(staticLightColors.begin(), staticLightColors.end());
            for (size_t idx : staticAnimatedLightIndices) {
                lightColors[idx] = lightColor(lights[idx], static_cast<float>(time));
            }
            for (size_t i = 0; i < lights.size(); i++) {
                lights[i]->renderLightSlot = static_cast<int32_t>(i);
            }
            if (sky) {
                DX_TRACE_SCOPE("DX_LightSkyScan");
                sky->actors.insert(sky->actors.end(), staticSkyActors.begin(), staticSkyActors.end());
                for (UObject* actor : placedDynamicActors) {
                    if (actor && !actor->destroyed) {
                        if (actorZone(actor) == sky->zoneIndex) {
                            sky->actors.push_back(actor);
                        }
                        collectDynamicLight(actor);
                    }
                }
                for (size_t i = firstDyn; i < actors.size(); i++) {
#if defined(__ANDROID__) && defined(__aarch64__)
                    if (lightScanPrefetch && i + 12 < actors.size()) {
                        __builtin_prefetch(actors[i + 12], 0, 1);
                        UObject* ahead = actors[i + 6];
                        if (ahead && ahead->data && !ahead->destroyed) {
                            __builtin_prefetch(actor::Region(ahead), 0, 1);
                            __builtin_prefetch(&actor::LightType(ahead), 0, 1);
                        }
                    }
#endif
                    UObject* actor = actors[i];
                    if (actor && !actor->destroyed && actorZone(actor) == sky->zoneIndex) {
                        sky->actors.push_back(actor);
                    }
                    collectDynamicLight(actor);
                }
            } else {
                for (UObject* actor : placedDynamicActors) {
                    if (actor && !actor->destroyed) {
                        collectDynamicLight(actor);
                    }
                }
                for (size_t i = firstDyn; i < actors.size(); i++) {
                    collectDynamicLight(actors[i]);
                }
            }
        } else if (sky) {
            DX_TRACE_SCOPE("DX_LightSkyScan");
            for (UObject* actor : actors) {
                if (actor && !actor->destroyed && actorZone(actor) == sky->zoneIndex) {
                    sky->actors.push_back(actor);
                }
                collectDynamicLight(actor);
            }
        } else {
            for (UObject* actor : actors) {
                collectDynamicLight(actor);
            }
        }
    }

    void SceneRenderer::collectDynamicLights(const Vector& viewLocation)
    {
        std::vector<std::pair<float, UObject*>> candidates;
        for (UObject* light : dynamicLightCandidates) {
            float radius = lightRadius(light);
            float distance = (actor::Location(light) - viewLocation).size() - radius;
            candidates.emplace_back(distance, light);
        }
        std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
            return a.first < b.first;
        });
        dynamicLights.clear();
        for (const auto& [distance, light] : candidates) {
            if (dynamicLights.size() >= MaxDynamicLights) {
                break;
            }
            DynamicLight entry;
            entry.location = actor::Location(light);
            entry.radius = lightRadius(light);
            entry.color = lightColor(light, static_cast<float>(time));
            entry.specialLit = actor::bSpecialLit(light) != 0;
            uint8_t effect = actor::LightEffect(light);
            if (effect == 8 || effect == 12) {
                entry.direction = -rotationVector(actor::Rotation(light));
                entry.cone = 1.0f - static_cast<float>(actor::LightCone(light)) / 256.0f;
            }
            dynamicLights.push_back(entry);
        }
    }

    bool SceneRenderer::sphereOutsideView(const View& view, const Vector& location, float radius) const
    {
        Vector delta = location - view.location;
        float forward = delta.dot(view.axes.xAxis);
        float right = delta.dot(view.axes.yAxis);
        float up = delta.dot(view.axes.zAxis);
        float widthScale = 1.0f / std::sqrt(1.0f + view.tanHalfWidth * view.tanHalfWidth);
        float heightScale = 1.0f / std::sqrt(1.0f + view.tanHalfHeight * view.tanHalfHeight);
        return (forward * view.tanHalfWidth - right) * widthScale < -radius || (forward * view.tanHalfWidth + right) * widthScale < -radius || (forward * view.tanHalfHeight - up) * heightScale < -radius || (forward * view.tanHalfHeight + up) * heightScale < -radius;
    }

    bool SceneRenderer::sphereReachesLeaf(const Vector& center, float radius, int32_t leaf) const
    {
        UModel* model = levelData.model;
        if (!model || model->nodes.empty() || leaf < 0) {
            return false;
        }
        std::vector<int32_t> stack { 0 };
        while (!stack.empty()) {
            const BspNode& node = model->nodes[static_cast<size_t>(stack.back())];
            stack.pop_back();
            float distance = node.plane.x * center.x + node.plane.y * center.y + node.plane.z * center.z - node.plane.w;
            if (distance > -radius) {
                if (node.front > 0) {
                    stack.push_back(node.front);
                } else if (node.leaf[1] == leaf) {
                    return true;
                }
            }
            if (distance < radius) {
                if (node.back > 0) {
                    stack.push_back(node.back);
                } else if (node.leaf[0] == leaf) {
                    return true;
                }
            }
        }
        return false;
    }

    void SceneRenderer::addCorona(UObject* light, const Vector& origin, float delta, size_t& free, UObject* viewportActor)
    {
        if (!light || !light->data || light->destroyed || !actor::bCorona(light) || !actor::Skin(light) || actor::bDeleteMe(light)) {
            return;
        }
        World* world = World::current;
        if (!world) {
            return;
        }
        CheckResult hit;
        if (world->lineCheck(hit, origin, actor::Location(light), {}, nullptr, TRACE_Level | TRACE_Movers)) {
            return;
        }
        if (world->lineCheck(hit, origin, actor::Location(light), {}, nullptr, TRACE_Pawns | TRACE_Others) && hit.actor != viewportActor) {
            return;
        }
        for (CoronaLight& corona : coronas) {
            if (corona.actor == light) {
                corona.bright = std::min(corona.bright + 2.0f * delta, 1.0f);
                return;
            }
        }
        while (free < std::size(coronas) && coronas[free].actor) {
            free++;
        }
        if (free < std::size(coronas)) {
            coronas[free].actor = light;
            coronas[free].bright = std::min(2.0f * delta, 1.0f);
        }
    }

    void SceneRenderer::drawCoronas(const View& view, int x, int y, int width, int height)
    {
        UModel* model = levelData.model;
        World* world = World::current;
        UObject* viewportActor = world ? world->player() : nullptr;
        if (!model || !viewportActor || viewportActor->destroyed || !*reinterpret_cast<UObject**>(actor::Region(viewportActor))) {
            return;
        }
        int32_t leaf = *reinterpret_cast<int32_t*>(actor::Region(viewportActor) + sizeof(UObject*));
        if (leaf < 0 || static_cast<size_t>(leaf) >= model->leaves.size()) {
            return;
        }
        if (coronaTime < 0) {
            coronaTime = currentTime;
        }
        float delta = static_cast<float>(3.0 * (currentTime - coronaTime));
        coronaTime = currentTime;
        for (CoronaLight& corona : coronas) {
            if (corona.actor) {
                corona.bright -= delta;
                if (corona.bright < 0) {
                    corona.actor = nullptr;
                }
            }
        }
        size_t free = 0;
        int32_t permeating = model->leaves[static_cast<size_t>(leaf)].permeating;
        if (permeating >= 0) {
            for (size_t i = static_cast<size_t>(permeating); i < model->lights.size() && model->lights[i]; i++) {
                addCorona(model->lights[i], view.location, delta, free, viewportActor);
            }
        }
        for (UObject* light : coronaLightCandidates) {
            float maxRadius = std::max(lightRadius(light), 25.0f * (static_cast<float>(actor::VolumeRadius(light)) + 1.0f));
            if (sphereOutsideView(view, actor::Location(light), maxRadius) || !sphereReachesLeaf(actor::Location(light), lightRadius(light), leaf)) {
                continue;
            }
            addCorona(light, view.location, delta, free, viewportActor);
        }
        UObject* sprite = viewportActor->hasClassBit(CLS_PlayerPawn) ? actor::Sprite(viewportActor) : nullptr;
        float halfWidth = static_cast<float>(width) * 0.5f;
        float halfHeight = static_cast<float>(height) * 0.5f;
        float projection = halfWidth / view.tanHalfWidth;
        for (const CoronaLight& corona : coronas) {
            UObject* light = corona.actor;
            if (!light || light->destroyed) {
                continue;
            }
            Vector delta3 = actor::Location(light) - view.location;
            float depth = delta3.dot(view.axes.xAxis);
            if (depth <= 1.0f) {
                continue;
            }
            uint8_t hue = actor::LightHue(light);
            float h = static_cast<float>(hue);
            Vector base;
            if (hue < 86) {
                base = { (85.0f - h) / 85.0f, h / 85.0f, 0.0f };
            } else if (hue < 171) {
                base = { 0.0f, (170.0f - h) / 85.0f, (h - 85.0f) / 85.0f };
            } else {
                base = { (h - 170.0f) / 85.0f, 0.0f, (255.0f - h) / 84.0f };
            }
            float alpha = static_cast<float>(actor::LightSaturation(light)) / 255.0f;
            Vector color = (base + (Vector { 1, 1, 1 } - base) * alpha) * corona.bright;
            float scale = static_cast<float>(width) * actor::DrawScale(light) * 0.2f;
            float screenX = delta3.dot(view.axes.yAxis) * projection / depth + halfWidth + static_cast<float>(x);
            float screenY = -delta3.dot(view.axes.zAxis) * projection / depth + halfHeight + static_cast<float>(y);
            if (UTexture* spriteTexture = asTexture(sprite)) {
                UTexture* frame = device->animated(spriteTexture);
                actor::Skin(light) = frame ? frame : spriteTexture;
            }
            UTexture* skin = asTexture(actor::Skin(light));
            if (!skin) {
                continue;
            }
            device->canvas().drawTile(skin, screenX - scale * 0.5f, screenY - scale * 0.5f, scale, scale, 0, 0, static_cast<float>(skin->width()), static_cast<float>(skin->height()), { color.x, color.y, color.z, 1 }, BlendStyle::Translucent, true);
        }
    }

    Vector SceneRenderer::actorLight(UObject* actor, const Vector& point, const Vector& normal, const Vector& ambient, float scaleGlow, bool unlit, const Vector* eye)
    {
        if (unlit) {
            return { 1, 1, 1 };
        }
        Vector lit;
        const Vector toPoint = eye ? point - *eye : Vector {};
        const float pointSquared = eye ? toPoint.sizeSquared() : 0.0f;
        const float specScale = (eye && pointSquared > 0.0f) ? (6.0f / pointSquared) : 0.0f;
        const size_t lightCount = actorLights.size();
        for (size_t i = 0; i < lightCount; i++) {
            if (actorLights[i] == actor) {
                continue;
            }
            const PreparedLight& prepared = actorLightPrepared[i];
            const Vector delta = prepared.location - point;
            const float distSq = delta.sizeSquared();
            if (prepared.radius <= 0.0f || distSq >= prepared.radiusSquared || distSq <= 0.0f) {
                continue;
            }
            const float distance = std::sqrt(distSq);
            const float invDist = 1.0f / distance;
            const float dn = delta.dot(normal);
            const float incidence = 1.0f + dn * invDist;
            float g = std::max(incidence * incidence - 1.5f, 0.0f);
            if (specScale > 0.0f) {
                const Vector reflected = delta - normal * (2.0f * dn);
                const float specular = reflected.dot(toPoint);
                if (specular > 0.0f) {
                    g += specular * specular * specScale * (invDist * invDist);
                }
            }
            g *= 1.0f - distance * prepared.invRadius;
            if (g > 0.0f) {
                lit += actorLightColors[i] * g;
            }
        }
        Vector color = lit * (1.4f * scaleGlow) + ambient;
        return { std::min(color.x, 1.0f), std::min(color.y, 1.0f), std::min(color.z, 1.0f) };
    }

    const std::vector<MeshTriangle>& SceneRenderer::meshTriangles(UMesh* mesh)
    {
        auto it = triangleCache.find(mesh);
        if (it == triangleCache.end()) {
            it = triangleCache.emplace(mesh, mesh->triangles()).first;
        }
        return it->second;
    }

    void SceneRenderer::setActorOrder(UObject* actor, const View& view, int32_t knownLeaf)
    {
        UModel* model = levelData.model;
        Vector location = actor::Location(actor);
        currentDistance = (location - view.location).size();
        currentOrder = fallbackOrder;
        if (knownLeaf >= 0 && static_cast<size_t>(knownLeaf) < leafOrder.size() && levelData.leafStamp[static_cast<size_t>(knownLeaf)] == visibleStamp) {
            currentOrder = leafOrder[static_cast<size_t>(knownLeaf)];
            return;
        }
        int32_t index = 0;
        for (int guard = 0; model && guard < 10000 && static_cast<size_t>(index) < model->nodes.size(); guard++) {
            if (levelData.cullStamp[static_cast<size_t>(index)] == visibleStamp) {
                currentOrder = levelData.cullOrder[static_cast<size_t>(index)];
                break;
            }
            const BspNode& node = model->nodes[static_cast<size_t>(index)];
            bool front = node.plane.x * location.x + node.plane.y * location.y + node.plane.z * location.z - node.plane.w >= 0;
            int32_t next = front ? node.front : node.back;
            if (next <= 0) {
                int32_t leaf = node.leaf[front ? 1 : 0];
                if (leaf >= 0 && static_cast<size_t>(leaf) < leafOrder.size() && levelData.leafStamp[static_cast<size_t>(leaf)] == visibleStamp) {
                    currentOrder = leafOrder[static_cast<size_t>(leaf)];
                }
                break;
            }
            index = next;
        }
    }

    void SceneRenderer::queueTranslucent(uint32_t flags, uint32_t texture, const GroupExtra& extra, const std::vector<GLVertex>& vertices)
    {
        if (!orderReady && orderActor && orderView) {
            setActorOrder(orderActor, *orderView, orderLeaf >= 0 ? orderLeaf : actorLeaf(orderActor));
            orderReady = true;
        }
        if (translucentCount == translucentItems.size()) {
            translucentItems.emplace_back();
        }
        TranslucentItem& item = translucentItems[translucentCount++];
        item.order = currentOrder;
        item.distance = currentDistance;
        item.flags = flags;
        item.texture = texture;
        item.extra = extra;
        item.vertices.assign(vertices.begin(), vertices.end());
    }

    void SceneRenderer::flushTranslucent(const View& view)
    {
        std::vector<TranslucentSurface>& surfaces = scratchTranslucentSurfaces;
        if (translucentCount == 0 && surfaces.empty()) {
            return;
        }
        applyView(view);
        size_t nextSurface = 0;
        uint32_t uploadedLights = ~0u;
        bool hasState = false;
        float surfMs = 0.0f;
        int surfCalls = 0;
        auto drawSurfacesBefore = [&](int32_t limit) {
            const float ts0 = view.recursion == 0 ? profNowMs() : 0.0f;
            bool drew = false;
            while (nextSurface < surfaces.size() && surfaces[nextSurface].order <= limit) {
                const Batch* batch = surfaces[nextSurface].batch;
                size_t runStart = nextSurface;
                scratchFirsts.clear();
                scratchCounts.clear();
                while (nextSurface < surfaces.size() && surfaces[nextSurface].order <= limit && surfaces[nextSurface].batch == batch) {
                    const TranslucentSurface& s = surfaces[nextSurface++];
                    if (!scratchFirsts.empty() && scratchFirsts.back() + scratchCounts.back() == s.first) {
                        scratchCounts.back() += s.count;
                    } else {
                        scratchFirsts.push_back(s.first);
                        scratchCounts.push_back(s.count);
                    }
                }
                const size_t runCount = nextSurface - runStart;
                surfCalls++;
                if (runCount == 1) {
                    drawBatch(*batch, view, scratchFirsts.data(), scratchCounts.data(), 1, surfaces[runStart].node, uploadedLights);
                } else {
                    drawBatch(*batch, view, scratchFirsts.data(), scratchCounts.data(), static_cast<int32_t>(scratchFirsts.size()), -1, uploadedLights);
                    if (renderMode == RenderMode::Textured) {
                        const bool needFog = view.fog && batch->fogZone && !volumetrics.empty() && batch->lightmapPage >= 0;
                        const bool needDetail = batch->detail && !batch->detailPolys.empty() && levelData.detailVao;
                        if (needFog || needDetail) {
                            transStamp++;
                            for (size_t k = runStart; k < nextSurface; ++k) {
                                levelData.transNodeStamp[static_cast<size_t>(surfaces[k].node)] = transStamp;
                            }
                            if (needFog) {
                                device->setScale(1, 1);
                                drawFog(*batch, view, -2);
                            }
                            if (needDetail) {
                                drawDetail(*batch, view, -2);
                            }
                        }
                    }
                }
                drew = true;
            }
            if (drew) {
                device->setPan(0, 0);
                device->setScale(1, 1);
                device->setOcclusionSource(OcclusionSource::Mesh);
                hasState = false;
            }
            if (view.recursion == 0) {
                surfMs += profNowMs() - ts0;
            }
        };

        if (view.recursion == 0) {
            frameStats.transSurfaces = static_cast<int>(surfaces.size());
        }
        if (translucentCount == 0) {
            drawSurfacesBefore(std::numeric_limits<int32_t>::max());
            if (view.recursion == 0) {
                frameStats.transSurfMs = surfMs;
                frameStats.transSurfCalls = surfCalls;
            }
            surfaces.clear();
            device->setBlend(BlendMode::Opaque);
            return;
        }

        static std::vector<size_t> order;
        order.resize(translucentCount);
        for (size_t i = 0; i < translucentCount; i++) {
            order[i] = i;
        }
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            const TranslucentItem& first = translucentItems[a];
            const TranslucentItem& second = translucentItems[b];
            if (first.order != second.order) {
                return first.order < second.order;
            }
            return first.distance > second.distance;
        });
        struct TransDraw {
            int32_t order;
            uint32_t flags;
            uint32_t texture;
            GroupExtra extra;
            int32_t first;
            int32_t count;
        };
        static std::vector<GLVertex> combined;
        static std::vector<TransDraw> draws;
        draws.clear();
        const bool unlitMode = (renderMode == RenderMode::Unlit);
        const uint32_t overrideTex = (renderMode == RenderMode::LightingOnly) ? device->whiteTexture() : 0;
        size_t totalVerts = 0;
        for (size_t index : order) {
            const TranslucentItem& item = translucentItems[index];
            if (item.vertices.empty()) {
                continue;
            }
            GroupExtra extra = item.extra;
            if (!extra.lightmap || unlitMode) {
                extra.lightmap = 0;
                extra.lightMask = 0;
                extra.cull = false;
            }
            uint32_t tex = overrideTex ? overrideTex : item.texture;
            const int32_t first = static_cast<int32_t>(totalVerts);
            const int32_t count = static_cast<int32_t>(item.vertices.size());
            totalVerts += item.vertices.size();
            if (!draws.empty()) {
                TransDraw& prev = draws.back();
                bool surfaceBetween = false;
                if (!surfaces.empty() && prev.order != item.order) {
                    auto it = std::lower_bound(surfaces.begin(), surfaces.end(), prev.order, [](const TranslucentSurface& s, int32_t ord) {
                        return s.order < ord;
                    });
                    if (it != surfaces.end() && it->order <= item.order - 1) {
                        surfaceBetween = true;
                    }
                }
                if (!surfaceBetween && prev.flags == item.flags && prev.texture == tex &&
                    prev.extra.lightmap == extra.lightmap &&
                    prev.extra.lightMask == extra.lightMask &&
                    prev.extra.cull == extra.cull) {
                    prev.count += count;
                    continue;
                }
            }
            draws.push_back({ item.order, item.flags, tex, extra, first, count });
        }
        if (view.recursion == 0) {
            frameStats.transDraws = static_cast<int>(draws.size());
        }
        if (totalVerts == 0) {
            translucentCount = 0;
            drawSurfacesBefore(std::numeric_limits<int32_t>::max());
            if (view.recursion == 0) {
                frameStats.transSurfMs = surfMs;
                frameStats.transSurfCalls = surfCalls;
            }
            surfaces.clear();
            device->setBlend(BlendMode::Opaque);
            return;
        }
        const float tu0 = view.recursion == 0 ? profNowMs() : 0.0f;
        GLVertex* mapped = device->beginUpload(totalVerts);
        if (mapped) {
            GLVertex* dst = mapped;
            for (size_t index : order) {
                const TranslucentItem& item = translucentItems[index];
                if (!item.vertices.empty()) {
                    std::memcpy(dst, item.vertices.data(), item.vertices.size() * sizeof(GLVertex));
                    dst += item.vertices.size();
                }
            }
            device->endUpload();
        } else {
            combined.clear();
            combined.reserve(totalVerts);
            for (size_t index : order) {
                const TranslucentItem& item = translucentItems[index];
                if (!item.vertices.empty()) {
                    combined.insert(combined.end(), item.vertices.begin(), item.vertices.end());
                }
            }
            device->upload(combined);
        }
        const float tu1 = view.recursion == 0 ? profNowMs() : 0.0f;
        translucentCount = 0;
        uint32_t lastFlags = 0;
        int32_t lastShaderFlags = 0;
        uint32_t lastTexture = 0;
        uint32_t lastLightmap = 0;
        uint32_t lastLightMask = 0;
        bool lastCull = false;
        const float td0 = view.recursion == 0 ? profNowMs() : 0.0f;
        const float surfBeforeDraws = surfMs;
        for (const TransDraw& d : draws) {
            drawSurfacesBefore(d.order - 1);
            if (!d.extra.lightmap) {
                if (!hasState || d.flags != lastFlags || lastShaderFlags != 0 || lastCull) {
                    applyBlend(d.flags | PF_TwoSided, 0);
                    lastFlags = d.flags;
                    lastShaderFlags = 0;
                    lastCull = false;
                }
                if (!hasState || d.texture != lastTexture) {
                    device->bindTexture(d.texture);
                    lastTexture = d.texture;
                }
                hasState = true;
                device->drawRange(d.first, d.count);
                continue;
            }
            int32_t shaderFlags = SHADER_Lightmap;
            if (d.extra.lightMask) {
                shaderFlags |= SHADER_Dynamic;
                if (!hasState || d.extra.lightMask != lastLightMask) {
                    batchLights.clear();
                    for (size_t i = 0; i < dynamicLights.size(); i++) {
                        if (d.extra.lightMask & (1u << i)) {
                            batchLights.push_back(dynamicLights[i]);
                        }
                    }
                    device->setDynamicLights(batchLights);
                    lastLightMask = d.extra.lightMask;
                    uploadedLights = ~0u;
                }
            }
            if (!hasState || d.extra.lightmap != lastLightmap) {
                device->bindLightmap(d.extra.lightmap);
                lastLightmap = d.extra.lightmap;
            }
            if (!hasState || d.texture != lastTexture) {
                device->bindTexture(d.texture);
                lastTexture = d.texture;
            }
            if (!hasState || d.flags != lastFlags || shaderFlags != lastShaderFlags || d.extra.cull != lastCull) {
                applyBlend(d.extra.cull ? (d.flags & ~PF_TwoSided) : (d.flags | PF_TwoSided), shaderFlags);
                lastFlags = d.flags;
                lastShaderFlags = shaderFlags;
                lastCull = d.extra.cull;
            }
            hasState = true;
            device->drawRange(d.first, d.count);
        }
        drawSurfacesBefore(std::numeric_limits<int32_t>::max());
        if (view.recursion == 0) {
            frameStats.transUpMs = tu1 - tu0;
            frameStats.transSurfMs = surfMs;
            frameStats.transSurfCalls = surfCalls;
            frameStats.transDrawMs = (profNowMs() - td0) - (surfMs - surfBeforeDraws);
        }
        surfaces.clear();
        device->setBlend(BlendMode::Opaque);
    }

    int SceneRenderer::flushMeshBatches(BatchFlushStats* stats)
    {
        return flushBatches(meshBatches, stats);
    }

    void SceneRenderer::drawGroup(uint32_t flags, uint32_t texture, const GroupExtra& extra, const std::vector<GLVertex>& vertices)
    {
        if (vertices.empty()) {
            return;
        }
        device->upload(vertices);
        if (!extra.lightmap || renderMode == RenderMode::Unlit) {
            applyBlend(flags, 0);
            device->setCulling(false);
            device->bindTexture(renderMode == RenderMode::LightingOnly ? device->whiteTexture() : texture);
            device->drawRange(0, static_cast<int32_t>(vertices.size()));
            return;
        }
        int32_t shaderFlags = SHADER_Lightmap;
        if (extra.lightMask) {
            shaderFlags |= SHADER_Dynamic;
            batchLights.clear();
            for (size_t i = 0; i < dynamicLights.size(); i++) {
                if (extra.lightMask & (1u << i)) {
                    batchLights.push_back(dynamicLights[i]);
                }
            }
            device->setDynamicLights(batchLights);
        }
        device->bindLightmap(extra.lightmap);
        device->bindTexture(renderMode == RenderMode::LightingOnly ? device->whiteTexture() : texture);
        applyBlend(flags, shaderFlags);
        device->setCulling(extra.cull);
        device->drawRange(0, static_cast<int32_t>(vertices.size()));
    }

    int SceneRenderer::flushBatches(BatchQueue& queue, BatchFlushStats* stats)
    {
        if (queue.items.empty()) {
            if (stats) {
                *stats = {};
            }
            return 0;
        }
        const float prepareStart = stats ? profNowMs() : 0.0f;
        struct BatchDraw {
            uint32_t flags;
            uint32_t texture;
            GroupExtra extra;
            int32_t first;
            int32_t count;
        };
        static std::vector<GLVertex> combined;
        static std::vector<BatchDraw> draws;
        combined.clear();
        draws.clear();
        const bool unlitMode = (renderMode == RenderMode::Unlit);
        const uint32_t overrideTex = (renderMode == RenderMode::LightingOnly) ? device->whiteTexture() : 0;
        for (QueuedGroup& q : queue.items) {
            if (!q.extra.lightmap || unlitMode) {
                q.extra.lightmap = 0;
                q.extra.lightMask = 0;
                q.extra.cull = false;
            }
            if (overrideTex) {
                q.texture = overrideTex;
            }
            const uint32_t modeBits = ((q.flags & PF_Translucent) ? 1u : 0u)
                | ((q.flags & PF_Modulated) ? 2u : 0u)
                | ((q.flags & PF_Masked) ? 4u : 0u)
                | ((q.flags & PF_Unlit) ? 8u : 0u)
                | ((q.flags & PF_TwoSided) ? 16u : 0u);
            q.sortKey = (static_cast<uint64_t>(modeBits) << 56)
                | (static_cast<uint64_t>(q.texture & 0xFFFFFu) << 36)
                | (static_cast<uint64_t>(q.extra.lightmap & 0xFFFFu) << 20)
                | (static_cast<uint64_t>(q.extra.lightMask & 0xFFu) << 12)
                | static_cast<uint64_t>(q.extra.cull ? 1u : 0u);
        }
        std::sort(queue.items.begin(), queue.items.end(), [](const QueuedGroup& a, const QueuedGroup& b) {
            if (a.sortKey != b.sortKey) {
                return a.sortKey < b.sortKey;
            }
            if (a.flags != b.flags) {
                return a.flags < b.flags;
            }
            if (a.texture != b.texture) {
                return a.texture < b.texture;
            }
            if (a.extra.lightmap != b.extra.lightmap) {
                return a.extra.lightmap < b.extra.lightmap;
            }
            if (a.extra.lightMask != b.extra.lightMask) {
                return a.extra.lightMask < b.extra.lightMask;
            }
            return a.extra.cull < b.extra.cull;
        });
        size_t totalVerts = 0;
        for (const QueuedGroup& q : queue.items) {
            const int32_t first = static_cast<int32_t>(totalVerts);
            const int32_t count = q.ref ? static_cast<int32_t>(q.ref->size()) : static_cast<int32_t>(q.tempCount);
            if (count <= 0) {
                continue;
            }
            totalVerts += static_cast<size_t>(count);
            if (!draws.empty()) {
                BatchDraw& prev = draws.back();
                if (prev.flags == q.flags &&
                    prev.texture == q.texture &&
                    prev.extra.lightmap == q.extra.lightmap &&
                    prev.extra.lightMask == q.extra.lightMask &&
                    prev.extra.cull == q.extra.cull) {
                    prev.count += count;
                    continue;
                }
            }
            draws.push_back({ q.flags, q.texture, q.extra, first, count });
        }
        if (totalVerts == 0) {
            queue.clear();
            if (stats) {
                *stats = { profNowMs() - prepareStart, 0.0f, 0.0f };
            }
            return 0;
        }
        const float uploadStart = stats ? profNowMs() : 0.0f;
        GLVertex* mapped = device->beginUpload(totalVerts);
        if (mapped) {
            GLVertex* dst = mapped;
            for (const QueuedGroup& q : queue.items) {
                if (q.ref) {
                    const size_t n = q.ref->size();
                    if (n > 0) {
                        std::memcpy(dst, q.ref->data(), n * sizeof(GLVertex));
                        dst += n;
                    }
                } else if (q.tempCount > 0) {
                    std::memcpy(dst, queue.tempVertices.data() + q.tempOffset, static_cast<size_t>(q.tempCount) * sizeof(GLVertex));
                    dst += q.tempCount;
                }
            }
            device->endUpload();
        } else {
            combined.clear();
            combined.reserve(totalVerts);
            for (const QueuedGroup& q : queue.items) {
                if (q.ref) {
                    combined.insert(combined.end(), q.ref->begin(), q.ref->end());
                } else if (q.tempCount > 0) {
                    const auto beginIt = queue.tempVertices.begin() + static_cast<ptrdiff_t>(q.tempOffset);
                    combined.insert(combined.end(), beginIt, beginIt + static_cast<ptrdiff_t>(q.tempCount));
                }
            }
            device->upload(combined);
        }
        queue.clear();
        const float submitStart = stats ? profNowMs() : 0.0f;
        bool hasState = false;
        uint32_t lastFlags = 0;
        int32_t lastShaderFlags = 0;
        uint32_t lastTexture = 0;
        uint32_t lastLightmap = 0;
        uint32_t lastLightMask = 0;
        bool lastCull = false;
        size_t mergedDraws = 0;
        for (size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex) {
            const BatchDraw& d = draws[drawIndex];
            if (!d.extra.lightmap) {
                if (!hasState || d.flags != lastFlags || lastShaderFlags != 0 || lastCull) {
                    applyBlend(d.flags | PF_TwoSided, 0);
                    lastFlags = d.flags;
                    lastShaderFlags = 0;
                    lastCull = false;
                }
                if (!hasState || d.texture != lastTexture) {
                    device->bindTexture(d.texture);
                    lastTexture = d.texture;
                }
                hasState = true;
                if (actorMultiTexture && renderMode == RenderMode::Textured && !(d.flags & (PF_Modulated | PF_Translucent))) {
                    int32_t firsts[4] = { d.first };
                    uint32_t textures[4] = { d.texture };
                    int32_t ranges = 1;
                    int32_t vertices = d.count;
                    for (size_t j = drawIndex + 1; j < draws.size() && ranges < 4; ++j) {
                        const BatchDraw& next = draws[j];
                        if (next.extra.lightmap || (next.flags & (PF_Modulated | PF_Translucent))
                            || ((next.flags ^ d.flags) & PF_Masked) || next.first != d.first + vertices
                            || vertices % 3 != 0) break;
                        firsts[ranges] = next.first;
                        textures[ranges++] = next.texture;
                        vertices += next.count;
                    }
                    if (ranges > 1 && device->drawActorTextures(firsts, textures, ranges, vertices)) {
                        const auto skipped = static_cast<size_t>(ranges - 1);
                        drawIndex += skipped;
                        mergedDraws += skipped;
                        continue;
                    }
                }
                device->drawRange(d.first, d.count);
                continue;
            }
            int32_t shaderFlags = SHADER_Lightmap;
            if (d.extra.lightMask) {
                shaderFlags |= SHADER_Dynamic;
                if (!hasState || d.extra.lightMask != lastLightMask) {
                    batchLights.clear();
                    for (size_t i = 0; i < dynamicLights.size(); i++) {
                        if (d.extra.lightMask & (1u << i)) {
                            batchLights.push_back(dynamicLights[i]);
                        }
                    }
                    device->setDynamicLights(batchLights);
                    lastLightMask = d.extra.lightMask;
                }
            }
            if (!hasState || d.extra.lightmap != lastLightmap) {
                device->bindLightmap(d.extra.lightmap);
                lastLightmap = d.extra.lightmap;
            }
            if (!hasState || d.texture != lastTexture) {
                device->bindTexture(d.texture);
                lastTexture = d.texture;
            }
            if (!hasState || d.flags != lastFlags || shaderFlags != lastShaderFlags || d.extra.cull != lastCull) {
                applyBlend(d.extra.cull ? (d.flags & ~PF_TwoSided) : (d.flags | PF_TwoSided), shaderFlags);
                lastFlags = d.flags;
                lastShaderFlags = shaderFlags;
                lastCull = d.extra.cull;
            }
            hasState = true;
            device->drawRange(d.first, d.count);
        }
        device->setBlend(BlendMode::Opaque);
        if (stats) {
            stats->prepareMs = uploadStart - prepareStart;
            stats->uploadMs = submitStart - uploadStart;
            stats->submitMs = profNowMs() - submitStart;
        }
        return static_cast<int>(draws.size() - mergedDraws);
    }

    bool SceneRenderer::sameLights(const LightState& state) const
    {
        if (state.actors.size() != actorLights.size()) {
            return false;
        }
        for (size_t i = 0; i < actorLights.size(); i++) {
            if (state.actors[i] != actorLights[i] || !sameVector(state.colors[i], actorLightColors[i]) || !samePrepared(state.prepared[i], actorLightPrepared[i])) {
                return false;
            }
        }
        return true;
    }

    void SceneRenderer::storeLights(LightState& state) const
    {
        state.actors = actorLights;
        state.prepared = actorLightPrepared;
        state.colors = actorLightColors;
    }

    void SceneRenderer::appendGroups(const std::vector<EmittedGroup>& groups, BatchQueue& opaque, bool persistent)
    {
        for (const EmittedGroup& group : groups) {
            if (group.translucent) {
                queueTranslucent(group.flags, group.texture, { group.lightmap, group.lightMask, group.cull }, group.vertices);
                continue;
            }
            if (group.vertices.empty()) {
                continue;
            }
            QueuedGroup q;
            q.flags = group.flags;
            q.texture = group.texture;
            q.extra = { group.lightmap, group.lightMask, group.cull };
            if (persistent) {
                q.ref = &group.vertices;
            } else {
                q.tempOffset = static_cast<uint32_t>(opaque.tempVertices.size());
                q.tempCount = static_cast<uint32_t>(group.vertices.size());
                opaque.tempVertices.insert(opaque.tempVertices.end(), group.vertices.begin(), group.vertices.end());
            }
            opaque.items.push_back(q);
        }
    }

    void SceneRenderer::drawMesh(UObject* actor, const View& view)
    {
        UObject* meshObject = actor::Mesh(actor);
        if (!meshObject) {
            return;
        }
        objects::ensureLoaded(meshObject);
        UMesh* mesh = cast<UMesh>(meshObject);
        if (!mesh || mesh->frameVerts <= 0) {
            return;
        }
        UObject* animSource = actor;
        UObject* owner = actor::Owner(actor);
        if (actor::bAnimByOwner(actor) && owner && owner->data) {
            animSource = owner;
        }
        const Vector location = actor::Location(actor);
        const Vector prePivot = actor::PrePivot(actor);
        const Rotator rot = actor::Rotation(actor);
        const float drawScale = actor::DrawScale(actor);
        MeshDrawCache& actorCache = meshDrawCaches[{ actor, mesh, actor, view.recursion > 0 }];
        MeshTransform transform;
        if (actorCache.valid && actorCache.hasRawTransform && sameVector(actorCache.rawLocation, location) && sameVector(actorCache.rawPrePivot, prePivot) && actorCache.rawRotation.pitch == rot.pitch && actorCache.rawRotation.yaw == rot.yaw && actorCache.rawRotation.roll == rot.roll && actorCache.rawDrawScale == drawScale) {
            transform = actorCache.transform;
        } else {
            Coords rotation = rotationAxes(rot);
            transform.origin = location + prePivot;
            transform.x = rotation.xAxis * drawScale;
            transform.y = rotation.yAxis * drawScale;
            transform.z = rotation.zAxis * drawScale;
            actorCache.rawLocation = location;
            actorCache.rawPrePivot = prePivot;
            actorCache.rawRotation = rot;
            actorCache.rawDrawScale = drawScale;
            actorCache.hasRawTransform = true;
        }
        ULodMesh* lodMesh = cast<ULodMesh>(mesh);
        UObject* weapon = nullptr;
        UMesh* weaponMesh = nullptr;
        if (lodMesh && !lodMesh->specialFaces.empty() && actor->hasClassBit(CLS_Pawn)) {
            weapon = pawn::Weapon(actor);
            if (weapon && weapon->data && !weapon->destroyed) {
                UObject* weaponMeshObject = inventory::ThirdPersonMesh(weapon);
                if (weaponMeshObject) {
                    objects::ensureLoaded(weaponMeshObject);
                    UMesh* candidate = cast<UMesh>(weaponMeshObject);
                    if (candidate && candidate->frameVerts > 0) {
                        weaponMesh = candidate;
                    }
                }
            }
        }
        drawMeshWith(actor, actor, mesh, animSource, transform, view, &actorCache);
        if (!weaponMesh) {
            return;
        }
        const std::vector<Vector>& attachWorld = actorCache.world;
        const MeshFace& face = lodMesh->specialFaces.front();
        Vector corners[3];
        for (int i = 0; i < 3; i++) {
            size_t index = face.wedge[i];
            if (!lodMesh->remapAnimVerts.empty() && index < lodMesh->remapAnimVerts.size()) {
                index = lodMesh->remapAnimVerts[index];
            }
            if (index >= attachWorld.size()) {
                return;
            }
            corners[i] = attachWorld[index];
        }
        float scale = inventory::ThirdPersonScale(weapon);
        if (scale <= 0) {
            scale = 1;
        }
        Vector axisX = (corners[1] - corners[0]).normal();
        Vector axisY = axisX.cross(corners[2] - corners[0]).normal();
        Vector axisZ = axisX.cross(axisY).normal();
        MeshTransform attach;
        attach.origin = (corners[0] + corners[2]) * 0.5f;
        attach.x = axisX * scale;
        attach.y = axisY * scale;
        attach.z = axisZ * scale;
        drawMeshWith(weapon, actor, weaponMesh, weapon, attach, view);
    }

    void SceneRenderer::drawMeshWith(UObject* actor, UObject* lightActor, UMesh* mesh, UObject* animSource, const MeshTransform& transform, const View& view, MeshDrawCache* preResolvedCache)
    {
        MeshAnimState animState;
        animState.sequence = actor::AnimSequence(animSource);
        animState.frame = actor::AnimFrame(animSource);
        for (int slot = 0; slot < 4; slot++) {
            animState.blendSequences[slot] = actor::BlendAnimSequence(animSource, slot);
            animState.blendFrames[slot] = actor::BlendAnimFrame(animSource, slot);
        }
        MeshDrawCache& cache = preResolvedCache ? *preResolvedCache : meshDrawCaches[{ actor, mesh, lightActor, view.recursion > 0 }];
        if (parallelMeshEmit && cache.workerGroupsFrame == sceneFrame && !cache.groupsDirty) {
            if (view.recursion == 0) {
                frameStats.meshFast++;
            }
            appendGroups(cache.groups, meshBatches, true);
            return;
        }
        bool sameGeometry = cache.valid && sameVector(cache.transform.origin, transform.origin) && sameVector(cache.transform.x, transform.x) && sameVector(cache.transform.y, transform.y) && sameVector(cache.transform.z, transform.z) && cache.sequence == animState.sequence && cache.frame == animState.frame;
        for (int slot = 0; slot < 4 && sameGeometry; slot++) {
            sameGeometry = cache.blendSequences[slot] == animState.blendSequences[slot] && cache.blendFrames[slot] == animState.blendFrames[slot];
        }
#ifdef __ANDROID__
        if (!sameGeometry && cache.valid && !cache.groups.empty() && view.recursion == 0) {
            const float distSq = (transform.origin - view.location).sizeSquared();
            if (distSq > 900.0f * 900.0f) {
                const float moveSq = (cache.transform.origin - transform.origin).sizeSquared();
                if (moveSq < 16.0f) {
                    const uint64_t animMask = distSq > 1600.0f * 1600.0f ? 3u : 1u;
                    if (((sceneFrame + actor->handle) & animMask) != 0) {
                        sameGeometry = true;
                    }
                }
            }
        }
#endif
        float eyeLimit = cache.hasEnvironment ? 4.0f : std::max(100.0f, (transform.origin - view.location).sizeSquared() * 0.004f);
        const uint64_t cacheAge = sceneFrame - cache.lastFullFrame;
        const uint64_t staggerMask = cache.steadyLights ? 63u : 15u;
        const bool staggerValid = cacheAge == 0 || (cacheAge <= staggerMask && ((sceneFrame + actor->handle) & staggerMask) != 0);
        if (sameGeometry && !cache.groupsDirty && cache.cacheable && !cache.hasAnimatedSkin &&
            staggerValid &&
            (cache.eye - view.location).sizeSquared() <= eyeLimit &&
            actor::AmbientGlow(actor) == cache.rawGlow &&
            actor::ScaleGlow(actor) == cache.scaleGlow &&
            (actor::bUnlit(actor) != 0) == cache.unlitActor &&
            actor::Style(actor) == cache.rawStyle &&
            actor::Skin(actor) == cache.rawSkin &&
            actor::Texture(actor) == cache.rawTexture &&
            !cachedMatrixTexture) {
            bool dynNear = false;
            for (const DynamicLight& dl : dynamicLights) {
                float reach = dl.radius + cache.sphereRadius + 64.0f;
                if ((dl.location - cache.sphereCenter).sizeSquared() < reach * reach) {
                    dynNear = true;
                    break;
                }
            }
            if (!dynNear) {
                if (view.recursion == 0) {
                    frameStats.meshFast++;
                }
                appendGroups(cache.groups, meshBatches, true);
                return;
            }
        }

        ULodMesh* lodMesh = cast<ULodMesh>(mesh);
        bool doLod = lodMesh && lodMesh->lodStrength != 0.0f && !lodMesh->collapsePointThus.empty();
        bool doMorph = false;
        float targetSubset = -1;
        int32_t vertexSubset = 0;
        int32_t nonMorph = 0;
        if (doLod) {
            int32_t modelVerts = static_cast<int32_t>(lodMesh->modelVerts);
            doMorph = lodMesh->lodMorph > 0.0f;
            static float cachedFov = -1.0f;
            static float cachedFovBias = 1.0f;
            if (view.fov != cachedFov) {
                cachedFov = view.fov;
                cachedFovBias = static_cast<float>(std::tan(static_cast<double>(view.fov) * 0.008726646259971648));
            }
            float fovBias = cachedFovBias;
            float meshVertLod = static_cast<float>(lodMesh->modelVerts) * 0.003f + 0.25f;
            float resFactor = static_cast<float>(static_cast<double>(frameWidth) * 0.00109375 + 0.3);
            float z = (actor::Location(actor) - view.location).dot(view.axes.xAxis);
            float dist = std::max(z - lodMesh->lodZDisplace, 1.0f);
            float den = 0.25f * lodMesh->lodStrength * dist * meshVertLod * fovBias;
            float num = lodMesh->meshScaleMax * actor::DrawScale(actor) * actor::LODBias(actor) * resFactor * 430.0f;
            float target = num / den * static_cast<float>(modelVerts);
            targetSubset = std::max(static_cast<float>(lodMesh->lodMinVerts), target);
            vertexSubset = std::min(static_cast<int32_t>(std::nearbyint(targetSubset)), modelVerts);
            if (doMorph) {
                nonMorph = static_cast<int32_t>(std::nearbyint((1.0f - lodMesh->lodMorph) * targetSubset));
                if (nonMorph >= vertexSubset) {
                    doMorph = false;
                }
            }
            if (!doMorph && vertexSubset >= modelVerts) {
                targetSubset = -1;
            }
        }
        const bool lodChanged = (fastTick && !doMorph)
            ? (cache.lodMorph || (doLod ? (!cache.lodTriangles || cache.lodVertexSubset != vertexSubset) : cache.lodTriangles))
            : (cache.lodTarget != targetSubset);
        if (lodChanged) {
            sameGeometry = false;
        }
        const std::vector<MeshTriangle>* triangleSource = &meshTriangles(mesh);
        std::vector<MeshTriangle>& lodTriangles = scratchLodTriangles;
        std::vector<float>& lodAlphas = scratchLodAlphas;
        std::vector<Vector>& pose = scratchPose;
        std::vector<Vector>& normals = scratchNormals;
        std::vector<Vector>& world = scratchWorld;
        std::vector<Vector>& worldNormals = scratchWorldNormals;
        auto computeGeometry = [&]() {
            int32_t requested = lodMesh && doLod ? vertexSubset + static_cast<int32_t>(lodMesh->specialVerts) : mesh->frameVerts;
            int32_t returned = mesh->animatedPose(animState, poseCaches[{ animSource, mesh }], pose, requested);
            if (lodMesh && doLod) {
                vertexSubset = std::max(returned - static_cast<int32_t>(lodMesh->specialVerts), 0);
                if (doMorph && nonMorph >= vertexSubset) {
                    doMorph = false;
                }
                if (!doMorph && vertexSubset >= static_cast<int32_t>(lodMesh->modelVerts)) {
                    doLod = false;
                }
            }
            bool reusedLodTriangles = false;
            if (doLod) {
                lodAlphas.assign(lodMesh->modelVerts, 0.0f);
                if (doMorph) {
                    float inverse = 1.0f / (targetSubset * lodMesh->lodMorph);
                    for (int32_t i = vertexSubset - 1; i > nonMorph; i--) {
                        float alpha = std::min(1.0f, static_cast<float>(i - nonMorph) * inverse);
                        int32_t target = static_cast<size_t>(i) < lodMesh->collapsePointThus.size() ? lodMesh->collapsePointThus[static_cast<size_t>(i)] : 0;
                        size_t from = static_cast<size_t>(lodMesh->poseVertex(i));
                        size_t to = static_cast<size_t>(lodMesh->poseVertex(target));
                        if (target > 0 && from < pose.size() && to < pose.size()) {
                            pose[from] += (pose[to] - pose[from]) * alpha;
                        } else {
                            alpha = 0.0f;
                        }
                        lodAlphas[static_cast<size_t>(i)] = alpha;
                    }
                }
                if (cache.valid && cache.lodTriangles && cache.lodVertexSubset == vertexSubset && cache.lodNonMorph == nonMorph && cache.lodMorph == doMorph && ((fastTick && !doMorph) || cache.lodTarget == targetSubset)) {
                    triangleSource = &cache.triangles;
                    reusedLodTriangles = true;
                } else {
                    lodMesh->lodTriangles(vertexSubset, doMorph, nonMorph, lodAlphas, lodTriangles);
                    triangleSource = &lodTriangles;
                }
            }
            normals.assign(pose.size(), Vector {});
            for (const MeshTriangle& triangle : *triangleSource) {
                if (static_cast<size_t>(triangle.vertex[0]) >= pose.size() || static_cast<size_t>(triangle.vertex[1]) >= pose.size() || static_cast<size_t>(triangle.vertex[2]) >= pose.size()) {
                    continue;
                }
                const Vector& a = pose[static_cast<size_t>(triangle.vertex[0])];
                const Vector& b = pose[static_cast<size_t>(triangle.vertex[1])];
                const Vector& c = pose[static_cast<size_t>(triangle.vertex[2])];
                Vector normal = (b - a).cross(c - a);
                for (int i = 0; i < 3; i++) {
                    normals[static_cast<size_t>(triangle.vertex[i])] += normal;
                }
            }
            world.resize(pose.size());
            worldNormals.resize(pose.size());
            for (size_t i = 0; i < pose.size(); i++) {
                world[i] = transform.origin + transform.x * pose[i].x + transform.y * pose[i].y + transform.z * pose[i].z;
                worldNormals[i] = (transform.x * normals[i].x + transform.y * normals[i].y + transform.z * normals[i].z).normal();
            }
            return reusedLodTriangles;
        };
        if (!sameGeometry) {
            bool reusedLodTriangles = computeGeometry();
            boundingSphere(world, cache.sphereCenter, cache.sphereRadius);
            cache.valid = true;
            cache.transform = transform;
            cache.sequence = animState.sequence;
            cache.frame = animState.frame;
            for (int slot = 0; slot < 4; slot++) {
                cache.blendSequences[slot] = animState.blendSequences[slot];
                cache.blendFrames[slot] = animState.blendFrames[slot];
            }
            cache.lodTarget = targetSubset;
            cache.lodVertexSubset = vertexSubset;
            cache.lodNonMorph = nonMorph;
            cache.lodMorph = doMorph;
            cache.world.swap(world);
            cache.worldNormals.swap(worldNormals);
            cache.lodTriangles = doLod;
            if (doLod && !reusedLodTriangles) {
                cache.triangles.swap(lodTriangles);
            }
        }
        triangleSource = cache.lodTriangles ? &cache.triangles : &meshTriangles(mesh);
        const std::vector<Vector>& meshWorld = cache.world;
        const std::vector<Vector>& meshNormals = cache.worldNormals;

        if (cache.workerLightsFrame == sceneFrame) {
            actorLights = cache.workerLights.actors;
            actorLightPrepared = cache.workerLights.prepared;
            actorLightColors = cache.workerLights.colors;
        } else {
            selectActorLights(lightActor);
        }
        UObject* zone = zoneForActor(lightActor);
        Vector ambient = zoneAmbient(zone);
        uint8_t glow = actor::AmbientGlow(actor);
        float glowAmount = glow == 255 ? static_cast<float>(0.25 + 0.2 * std::sin(8.0 * currentTime)) : static_cast<float>(glow) / 255.0f;
        ambient += Vector { glowAmount, glowAmount, glowAmount };
        float scaleGlow = actor::ScaleGlow(actor);
        uint32_t actorFlags = styleFlags(actor);
        bool unlitActor = actor::bUnlit(actor) != 0;
        float clampedGlow = std::clamp(0.5f * actor::ScaleGlow(actor) + static_cast<float>(glow) / 256.0f, 0.0f, 1.0f);

        std::vector<UTexture*>& skins = scratchSkins;
        skins.assign(std::max<size_t>(mesh->textures.size(), 8), nullptr);
        UTexture* matrix = cachedMatrixTexture;
        for (size_t i = 0; i < skins.size(); i++) {
            skins[i] = matrix && i < mesh->textures.size() ? matrix : meshSkin(actor, mesh, i);
        }
        size_t environmentSlot = skins.size();
        UObject* actorZoneObj = (lightActor == actor) ? zone : zoneForActor(actor);
        skins.push_back(meshEnvironmentMap(actor, mesh, actorZoneObj, levelData.levelInfo, matrix));

        std::vector<const GLTextureInfo*>& slotInfo = scratchSlotInfo;
        std::vector<uint32_t>& slotFlags = scratchSlotFlags;
        slotInfo.assign(skins.size(), nullptr);
        slotFlags.assign(skins.size(), 0);
        bool hasAnimatedSkin = false;
        for (size_t i = 0; i < skins.size(); i++) {
            UTexture* texture = device->animated(skins[i]);
            if (texture) {
                if (texture != skins[i]) {
                    hasAnimatedSkin = true;
                }
                slotInfo[i] = device->texture(texture);
                slotFlags[i] = textureFlags(texture) & (PF_Masked | PF_Unlit);
            }
        }

        bool cacheHit = sameGeometry && !cache.groupsDirty && cache.cacheable && (cache.eye - view.location).sizeSquared() <= eyeLimit && cache.slotInfo == slotInfo && cache.slotFlags == slotFlags && cache.actorFlags == actorFlags && cache.unlitActor == unlitActor && cache.scaleGlow == scaleGlow && cache.glowScale == clampedGlow && sameVector(cache.ambient, ambient) && sameLights(cache.lights);
        if (cacheHit) {
            if (view.recursion == 0) {
                frameStats.meshFull++;
            }
            cache.lastFullFrame = sceneFrame;
            cache.hasAnimatedSkin = hasAnimatedSkin;
            cache.rawGlow = glow;
            cache.rawStyle = actor::Style(actor);
            cache.rawSkin = actor::Skin(actor);
            cache.rawTexture = actor::Texture(actor);
            appendGroups(cache.groups, meshBatches, true);
            return;
        }

        bool cacheable = glow != 255;
        bool steadyLights = cacheable;
        for (size_t i = 0; i < actorLightPrepared.size(); i++) {
            if (timeDependentEffect(actorLightPrepared[i].effect)) {
                cacheable = false;
                steadyLights = false;
            }
            if (steadyLights) {
                UObject* light = actorLights[i];
                if (!actor::bStatic(light) || actor::LightType(light) > 1 || actor::SpecialTag(light) < 254 || lightEffectSpatialDynamic(actorLightPrepared[i].effect)) {
                    steadyLights = false;
                }
            }
        }
        if (steadyLights) {
            auto sendersIt = actorLightCache.find(lightActor);
            if (sendersIt != actorLightCache.end() && sendersIt->second.size() != actorLights.size()) {
                steadyLights = false;
            }
        }
        size_t fogCount = 0;
        if (view.fog && !volumetrics.empty()) {
            int32_t leaf = *reinterpret_cast<int32_t*>(actor::Region(lightActor) + sizeof(UObject*));
            if (leaf < 0) {
                leaf = pointLeaf(actor::Location(lightActor));
            }
            fogCount = leaf >= 0 && static_cast<size_t>(leaf) < levelData.leafVolumetrics.size() && levelData.leafStamp[static_cast<size_t>(leaf)] == visibleStamp
                ? static_cast<size_t>(levelData.leafVolumetrics[static_cast<size_t>(leaf)])
                : volumetrics.size();
        }
        bool fogged = fogCount > 0;
        if (view.recursion == 0) {
            frameStats.meshRebuild++;
            if (fogged) {
                frameStats.meshFog++;
            }
            if (!sameGeometry || cache.groupsDirty) {
                frameStats.meshRebGeom++;
            } else if (!cache.cacheable) {
                frameStats.meshRebUncache++;
            } else if (!sameLights(cache.lights)) {
                frameStats.meshRebLight++;
            }
        }
        if (fogged) {
            cacheable = false;
        }
        bool hasEnvironment = false;
        cache.cacheable = cacheable;
        cache.slotInfo = slotInfo;
        cache.slotFlags = slotFlags;
        cache.actorFlags = actorFlags;
        cache.unlitActor = unlitActor;
        cache.scaleGlow = scaleGlow;
        cache.glowScale = clampedGlow;
        cache.ambient = ambient;
        cache.eye = view.location;
        storeLights(cache.lights);
        scratchOldGroups.clear();
        scratchOldGroups.swap(cache.groups);
        size_t recycledIndex = 0;

        std::vector<size_t>& slotGroups = scratchSlotGroups;
        slotGroups.assign(skins.size() * 4, 0);
        std::vector<Vector>& lit = scratchLit;
        std::vector<uint8_t>& litDone = scratchLitDone;
        lit.resize(meshWorld.size());
        litDone.assign(meshWorld.size(), 0);
        std::vector<Vector>& fogAt = scratchFogLit;
        if (fogged) {
            fogAt.resize(meshWorld.size());
            for (size_t i = 0; i < meshWorld.size(); i++) {
                fogAt[i] = meshFog(meshWorld[i], view, fogCount);
            }
        }
        const bool usePrelit = cache.prelitFrame == sceneFrame
            && sameVector(cache.prelitAmbient, ambient)
            && cache.prelitScaleGlow == scaleGlow
            && cache.prelit.size() == meshWorld.size()
            && cache.prelitDone.size() == meshWorld.size();
        for (const MeshTriangle& triangle : *triangleSource) {
            uint32_t flags = triangle.polyFlags | actorFlags;
            if (flags & PF_Invisible) {
                continue;
            }
            if (triangle.textureIndex < 0 || static_cast<size_t>(triangle.textureIndex) >= environmentSlot) {
                continue;
            }
            size_t slot = static_cast<size_t>(triangle.textureIndex);
            if ((flags & PF_Environment) || !skins[slot]) {
                slot = environmentSlot;
            }
            const GLTextureInfo* info = slotInfo[slot];
            if (!info) {
                continue;
            }
            flags |= slotFlags[slot];
            if (flags & PF_Environment) {
                hasEnvironment = true;
            }
            bool translucent = isTranslucentFlags(flags);
            bool unlit = unlitActor || (flags & PF_Unlit);
            uint32_t mode = (flags & PF_Translucent) ? 1u : ((flags & PF_Modulated) ? 2u : ((flags & PF_Masked) ? 3u : 0u));
            size_t& groupNumber = slotGroups[slot * 4 + mode];
            if (!groupNumber) {
                EmittedGroup group;
                if (recycledIndex < scratchOldGroups.size()) {
                    group.vertices.swap(scratchOldGroups[recycledIndex++].vertices);
                    group.vertices.clear();
                }
                group.key = (static_cast<uint64_t>(info->id) << 8) | mode;
                group.flags = flags & (PF_Translucent | PF_Modulated | PF_Masked);
                group.texture = info->id;
                group.translucent = translucent;
                cache.groups.push_back(std::move(group));
                groupNumber = cache.groups.size();
            }
            std::vector<GLVertex>& out = cache.groups[groupNumber - 1].vertices;
            for (int i = 0; i < 3; i++) {
                size_t index = static_cast<size_t>(triangle.vertex[i]);
                if (index >= meshWorld.size()) {
                    break;
                }
                if (!unlit && !(flags & PF_Modulated) && !litDone[index]) {
                    if (usePrelit && cache.prelitDone[index]) {
                        lit[index] = cache.prelit[index];
                    } else {
                        lit[index] = actorLight(lightActor, meshWorld[index], meshNormals[index], ambient, scaleGlow, false, &view.location);
                    }
                    litDone[index] = 1;
                }
                GLVertex vertex;
                vertex.x = meshWorld[index].x;
                vertex.y = meshWorld[index].y;
                vertex.z = meshWorld[index].z;
                vertex.u = triangle.u[i] / 256.0f;
                vertex.v = triangle.v[i] / 256.0f;
                if (flags & PF_Environment) {
                    environmentCoords(meshWorld[index] - view.location, meshNormals[index], vertex.u, vertex.v);
                }
                Vector color = unlit ? Vector { clampedGlow, clampedGlow, clampedGlow } : lit[index];
                if (flags & PF_Modulated) {
                    color = { 1, 1, 1 };
                }
                vertex.setColor(color.x, color.y, color.z);
                if (fogged) {
                    vertex.setFog(fogAt[index].x, fogAt[index].y, fogAt[index].z);
                }
                out.push_back(vertex);
            }
        }
        cache.cacheable = cacheable;
        cache.hasEnvironment = hasEnvironment;
        cache.steadyLights = steadyLights && cacheable;
        cache.lastFullFrame = sceneFrame;
        cache.hasAnimatedSkin = hasAnimatedSkin;
        cache.rawGlow = glow;
        cache.rawStyle = actor::Style(actor);
        cache.rawSkin = actor::Skin(actor);
        cache.rawTexture = actor::Texture(actor);
        cache.groupsDirty = false;
        appendGroups(cache.groups, meshBatches, true);
    }

    void SceneRenderer::drawSprite(UObject* actor, const View& view)
    {
        UTexture* texture = asTexture(actor::Texture(actor));
        if (!texture) {
            return;
        }
        texture = actor::DrawType(actor) == DT_SpriteAnimOnce ? spriteAnimOnceFrame(actor, texture) : device->animated(texture);
        if (!texture || actor::Style(actor) == STY_None) {
            return;
        }
        UTexture* matrix = cachedMatrixTexture;
        UTexture* drawn = matrix ? device->animated(matrix) : texture;
        uint32_t flags = styleFlags(actor) | (textureFlags(drawn) & (PF_Masked | PF_Translucent | PF_Modulated));
        const GLTextureInfo* info = device->texture(drawn);
        if (!info) {
            return;
        }
        float drawScale = actor::DrawScale(actor);
        float halfWidth = static_cast<float>(texture->width()) * drawScale * 0.5f;
        float halfHeight = static_cast<float>(texture->height()) * drawScale * 0.5f;
        Vector center = actor::Location(actor) + actor::PrePivot(actor);
        Vector right = view.axes.yAxis;
        Vector up = view.axes.zAxis;
        float glow = std::min(actor::ScaleGlow(actor), 1.0f);
        Vector corners[4] = {
            center - right * halfWidth + up * halfHeight,
            center + right * halfWidth + up * halfHeight,
            center + right * halfWidth - up * halfHeight,
            center - right * halfWidth - up * halfHeight,
        };
        float us[4] = { 0, 1, 1, 0 };
        float vs[4] = { 0, 0, 1, 1 };
        std::vector<GLVertex>& vertices = scratchSpriteVertices;
        vertices.clear();
        const int order[6] = { 0, 1, 2, 0, 2, 3 };
        for (int index : order) {
            GLVertex vertex;
            vertex.x = corners[index].x;
            vertex.y = corners[index].y;
            vertex.z = corners[index].z;
            vertex.u = us[index];
            vertex.v = vs[index];
            vertex.setColor(glow, glow, glow);
            vertices.push_back(vertex);
        }
        if (isTranslucentFlags(flags)) {
            queueTranslucent(flags & (PF_Translucent | PF_Modulated | PF_Masked), info->id, {}, vertices);
            return;
        }
        device->setOcclusionSource(OcclusionSource::None);
        applyBlend(flags, 0);
        device->setCulling(false);
        device->bindTexture(info->id);
        device->draw(vertices, Primitive::Triangles);
        device->setBlend(BlendMode::Opaque);
    }

    void SceneRenderer::drawMoverSurfaces(UObject* actor, UModel* brush)
    {
        BrushDrawCache& cache = brushDrawCaches[actor];
        if (!cache.frameModel || cache.brush != brush) {
            cache.frameModel = std::make_shared<UModel>();
            UModel& frame = *cache.frameModel;
            frame.lightMaps = brush->lightMaps;
            frame.lightBits = brush->lightBits;
            frame.lights = brush->lights;
            for (const Poly& poly : brush->polys->polys) {
                BspSurf surf;
                surf.pBase = static_cast<int32_t>(frame.points.size());
                frame.points.push_back(poly.base);
                surf.vNormal = static_cast<int32_t>(frame.vectors.size());
                frame.vectors.push_back(poly.normal);
                surf.vTextureU = static_cast<int32_t>(frame.vectors.size());
                frame.vectors.push_back(poly.textureU);
                surf.vTextureV = static_cast<int32_t>(frame.vectors.size());
                frame.vectors.push_back(poly.textureV);
                surf.lightMap = poly.brushPoly >= 0 && static_cast<size_t>(poly.brushPoly) < brush->lightMaps.size() ? poly.brushPoly : -1;
                surf.texture = poly.texture;
                surf.polyFlags = poly.polyFlags;
                surf.panU = poly.panU;
                surf.panV = poly.panV;
                frame.surfs.push_back(surf);
            }
            cache.atlas.reset();
            cache.valid = false;
        }
        UModel* frame = cache.frameModel.get();
        LightmapTransform transform;
        transform.identity = false;
        transform.location = actor::Location(actor);
        transform.rotation = rotationAxes(actor::Rotation(actor));
        transform.scale = scaleOf(brush::MainScale(actor));
        transform.prePivot = actor::PrePivot(actor);
        Rotator actorRotation = actor::Rotation(actor);
        UTexture* matrix = cachedMatrixTexture;
        bool moved = cache.textureOverride != matrix || !cache.valid || cache.brush != brush || !sameVector(cache.location, transform.location) || cache.rotation.pitch != actorRotation.pitch || cache.rotation.yaw != actorRotation.yaw || cache.rotation.roll != actorRotation.roll || !sameVector(cache.scale, transform.scale) || !sameVector(cache.prePivot, transform.prePivot);
        bool dynamicMover = actor->hasClassBit(CLS_Mover) && mover::bDynamicLightMover(actor);
        const std::vector<Poly>& polys = brush->polys->polys;
        if (!cache.atlas) {
            cache.atlas = std::make_shared<LightmapAtlas>(*device, 256);
        }
        std::vector<Vector> surfAmbient;
        if (moved || !cache.atlas->built()) {
            surfAmbient.resize(polys.size());
            for (size_t i = 0; i < polys.size(); i++) {
                if (polys[i].vertices.empty()) {
                    continue;
                }
                Vector center;
                for (const Vector& point : polys[i].vertices) {
                    center += point;
                }
                center = transform.point(center / static_cast<float>(polys[i].vertices.size()));
                surfAmbient[i] = zoneAmbient(zoneActor(pointZone(center + transform.direction(polys[i].normal) * 2.0f)));
            }
        }
        if (!cache.atlas->built() || (dynamicMover && moved)) {
            if (dynamicMover) {
                std::vector<UObject*> moverLights;
                UModel* model = levelData.model;
                int32_t leaf = *reinterpret_cast<int32_t*>(actor::Region(actor) + sizeof(UObject*));
                if (leaf < 0) {
                    leaf = pointLeaf(transform.location);
                }
                if (model && leaf >= 0 && static_cast<size_t>(leaf) < model->leaves.size() && model->leaves[static_cast<size_t>(leaf)].permeating >= 0) {
                    for (size_t i = static_cast<size_t>(model->leaves[static_cast<size_t>(leaf)].permeating); i < model->lights.size() && model->lights[i]; i++) {
                        UObject* light = model->lights[i];
                        if (light->data && (actor::bSpecialLit(light) != 0) == (actor::bSpecialLit(actor) != 0)) {
                            moverLights.push_back(light);
                        }
                    }
                }
                cache.atlas->build(frame, surfAmbient, static_cast<float>(time), transform, &moverLights);
            } else {
                cache.atlas->build(frame, surfAmbient, static_cast<float>(time), transform, nullptr);
            }
            moved = true;
        }
        if (cache.litFrame != static_cast<uint64_t>(lightFrameCount)) {
            cache.litFrame = static_cast<uint64_t>(lightFrameCount);
            cache.atlas->animate(frame, static_cast<float>(time), static_cast<uint64_t>(lightFrameCount), [](size_t, uint64_t) {
                return true;
            });
        }
        if (moved) {
            cache.valid = true;
            cache.textureOverride = matrix;
            cache.brush = brush;
            cache.location = transform.location;
            cache.rotation = actorRotation;
            cache.scale = transform.scale;
            cache.prePivot = transform.prePivot;
            cache.groups.clear();
            std::unordered_map<uint64_t, size_t> groupIndex;
            std::vector<GLVertex> polygon;
            for (size_t polyNumber = 0; polyNumber < polys.size(); polyNumber++) {
                const Poly& poly = polys[polyNumber];
                const BspSurf& surf = frame->surfs[polyNumber];
                if (poly.vertices.size() < 3) {
                    continue;
                }
                UTexture* texture = matrix ? matrix : asTexture(poly.texture);
                uint32_t flags = poly.polyFlags | textureFlags(texture);
                if (flags & (PF_Invisible | PF_Portal)) {
                    continue;
                }
                const GLTextureInfo* info = device->texture(device->animated(texture));
                float texWidth = texture && texture->width() ? static_cast<float>(texture->width()) : 64.0f;
                float texHeight = texture && texture->height() ? static_cast<float>(texture->height()) : 64.0f;
                float drawScale = texture && texture->data && texture::DrawScale(texture) > 0 ? texture::DrawScale(texture) : 1.0f;
                Vector normal = transform.direction(poly.normal);
                bool unlit = (flags & (PF_Unlit | PF_Modulated)) != 0;
                int32_t page = -1;
                polygon.clear();
                for (const Vector& point : poly.vertices) {
                    Vector world = transform.point(point);
                    GLVertex vertex;
                    vertex.x = world.x;
                    vertex.y = world.y;
                    vertex.z = world.z;
                    vertex.setNormal(normal.x, normal.y, normal.z);
                    vertex.u = ((point - poly.base).dot(poly.textureU) + static_cast<float>(poly.panU)) / (texWidth * drawScale);
                    vertex.v = ((point - poly.base).dot(poly.textureV) + static_cast<float>(poly.panV)) / (texHeight * drawScale);
                    if (!unlit) {
                        int32_t vertexPage = -1;
                        if (cache.atlas->texCoord(frame, surf, point, vertex.lu, vertex.lv, vertexPage)) {
                            page = vertexPage;
                        } else {
                            const Vector& surfaceAmbient = surfAmbient[polyNumber];
                            Vector level = Vector { std::floor(surfaceAmbient.x * 64.0f), std::floor(surfaceAmbient.y * 64.0f), std::floor(surfaceAmbient.z * 64.0f) } * (2.0f / 127.5f);
                            vertex.setColor(level.x, level.y, level.z);
                        }
                    }
                    polygon.push_back(vertex);
                }
                uint32_t textureId = info ? info->id : device->whiteTexture();
                uint32_t lightmapId = page >= 0 ? cache.atlas->texture(page) : 0;
                bool translucent = isTranslucentFlags(flags);
                uint32_t mode = translucent ? ((flags & PF_Translucent) ? 1u : 2u) : ((flags & PF_Masked) ? 3u : 0u);
                uint64_t key = (1ull << 63) | (static_cast<uint64_t>(textureId) << 32) | (static_cast<uint64_t>(lightmapId) << 8) | mode | ((flags & PF_TwoSided) ? 4u : 0u) | ((flags & PF_SpecialLit) ? 8u : 0u);
                auto found = groupIndex.find(key);
                if (found == groupIndex.end()) {
                    EmittedGroup group;
                    group.key = key;
                    group.flags = flags & (PF_Translucent | PF_Modulated | PF_Masked | PF_SpecialLit);
                    group.texture = textureId;
                    group.translucent = translucent;
                    group.lightmap = lightmapId;
                    group.cull = !(flags & PF_TwoSided);
                    cache.groups.push_back(std::move(group));
                    found = groupIndex.emplace(key, cache.groups.size() - 1).first;
                }
                std::vector<GLVertex>& out = cache.groups[found->second].vertices;
                for (size_t i = 1; i + 1 < polygon.size(); i++) {
                    out.push_back(polygon[0]);
                    out.push_back(polygon[i]);
                    out.push_back(polygon[i + 1]);
                }
            }
            for (EmittedGroup& group : cache.groups) {
                group.low = { group.vertices[0].x, group.vertices[0].y, group.vertices[0].z };
                group.high = group.low;
                for (const GLVertex& vertex : group.vertices) {
                    group.low = { std::min(group.low.x, vertex.x), std::min(group.low.y, vertex.y), std::min(group.low.z, vertex.z) };
                    group.high = { std::max(group.high.x, vertex.x), std::max(group.high.y, vertex.y), std::max(group.high.z, vertex.z) };
                }
            }
        }
        for (EmittedGroup& group : cache.groups) {
            group.lightMask = group.lightmap ? litMask(group.low, group.high, (group.flags & PF_SpecialLit) != 0) : 0;
        }
        appendGroups(cache.groups, brushBatches, true);
    }

    void SceneRenderer::drawBrush(UObject* actor, const View&)
    {
        UObject* brushObject = actor::Brush(actor);
        if (!brushObject) {
            return;
        }
        objects::ensureLoaded(brushObject);
        UModel* brush = cast<UModel>(brushObject);
        if (!brush) {
            return;
        }
        if (!brush->polys) {
            return;
        }
        objects::ensureLoaded(brush->polys);
        if (!brush->lightMaps.empty()) {
            drawMoverSurfaces(actor, brush);
            return;
        }
        objects::ensureLoaded(brush->polys);
        Rotator actorRotation = actor::Rotation(actor);
        Vector scale = scaleOf(brush::MainScale(actor));
        Vector location = actor::Location(actor);
        Vector prePivot = actor::PrePivot(actor);
        BrushDrawCache& cache = brushDrawCaches[actor];
        bool sameGeometry = cache.valid && cache.brush == brush && sameVector(cache.location, location) && cache.rotation.pitch == actorRotation.pitch && cache.rotation.yaw == actorRotation.yaw && cache.rotation.roll == actorRotation.roll && sameVector(cache.scale, scale) && sameVector(cache.prePivot, prePivot);
        Coords rotation = rotationAxes(actorRotation);
        std::vector<Vector>& world = scratchWorld;
        auto computePoints = [&]() {
            world.clear();
            for (const Poly& poly : brush->polys->polys) {
                for (const Vector& point : poly.vertices) {
                    world.push_back(location + untransformVector(rotation, (point - prePivot) * scale));
                }
            }
        };
        Vector sphereCenter = cache.sphereCenter;
        float sphereRadius = cache.sphereRadius;
        if (!sameGeometry) {
            computePoints();
            boundingSphere(world, sphereCenter, sphereRadius);
        }
        selectLights(sphereCenter, sphereRadius);
        UObject* zone = zoneForActor(actor);
        Vector ambient = zoneAmbient(zone);

        UTexture* matrix = cachedMatrixTexture;
        std::vector<const GLTextureInfo*>& polyInfo = scratchSlotInfo;
        std::vector<uint32_t>& polyFlags = scratchSlotFlags;
        polyInfo.assign(brush->polys->polys.size(), nullptr);
        polyFlags.assign(brush->polys->polys.size(), 0);
        for (size_t i = 0; i < brush->polys->polys.size(); i++) {
            const Poly& poly = brush->polys->polys[i];
            if (poly.vertices.size() < 3) {
                continue;
            }
            UTexture* texture = device->animated(matrix ? matrix : asTexture(poly.texture));
            polyFlags[i] = poly.polyFlags | textureFlags(texture);
            if (polyFlags[i] & (PF_Invisible | PF_Portal)) {
                continue;
            }
            polyInfo[i] = device->texture(texture);
        }

        bool cacheable = true;
        for (const PreparedLight& prepared : actorLightPrepared) {
            if (timeDependentEffect(prepared.effect)) {
                cacheable = false;
            }
        }
        if (cacheable && sameGeometry && cache.polyInfo == polyInfo && cache.polyFlags == polyFlags && sameVector(cache.ambient, ambient) && sameLights(cache.lights)) {
            appendGroups(cache.groups, brushBatches, true);
            return;
        }
        if (sameGeometry) {
            computePoints();
        }
        cache.valid = cacheable;
        cache.location = location;
        cache.rotation = actorRotation;
        cache.scale = scale;
        cache.prePivot = prePivot;
        cache.brush = brush;
        cache.sphereCenter = sphereCenter;
        cache.sphereRadius = sphereRadius;
        cache.polyInfo = polyInfo;
        cache.polyFlags = polyFlags;
        cache.ambient = ambient;
        storeLights(cache.lights);
        cache.groups.clear();
        std::unordered_map<uint64_t, size_t> groupIndex;

        size_t pointIndex = 0;
        std::vector<GLVertex> polygon;
        for (size_t polyNumber = 0; polyNumber < brush->polys->polys.size(); polyNumber++) {
            const Poly& poly = brush->polys->polys[polyNumber];
            size_t firstPoint = pointIndex;
            pointIndex += poly.vertices.size();
            if (poly.vertices.size() < 3) {
                continue;
            }
            uint32_t flags = polyFlags[polyNumber];
            if (flags & (PF_Invisible | PF_Portal)) {
                continue;
            }
            const GLTextureInfo* info = polyInfo[polyNumber];
            float width = info ? static_cast<float>(info->width) : 64.0f;
            float height = info ? static_cast<float>(info->height) : 64.0f;
            UTexture* texture = device->animated(matrix ? matrix : asTexture(poly.texture));
            float drawScale = texture && texture->data ? std::max(texture::DrawScale(texture), 0.01f) : 1.0f;
            Vector normal = untransformVector(rotation, poly.normal * Vector { 1.0f / scale.x, 1.0f / scale.y, 1.0f / scale.z }).normal();
            bool translucent = isTranslucentFlags(flags);
            bool unlit = (flags & PF_Unlit) || translucent;
            polygon.clear();
            for (size_t i = 0; i < poly.vertices.size(); i++) {
                const Vector& point = poly.vertices[i];
                const Vector& worldPoint = world[firstPoint + i];
                GLVertex vertex;
                vertex.x = worldPoint.x;
                vertex.y = worldPoint.y;
                vertex.z = worldPoint.z;
                vertex.u = ((point - poly.base).dot(poly.textureU) + static_cast<float>(poly.panU)) / (width * drawScale);
                vertex.v = ((point - poly.base).dot(poly.textureV) + static_cast<float>(poly.panV)) / (height * drawScale);
                Vector color = actorLight(actor, worldPoint, normal, ambient, 1.0f, unlit, nullptr);
                vertex.setColor(color.x, color.y, color.z);
                polygon.push_back(vertex);
            }
            uint32_t textureId = info ? info->id : device->whiteTexture();
            uint32_t mode = translucent ? ((flags & PF_Translucent) ? 1u : 2u) : ((flags & PF_Masked) ? 3u : 0u);
            uint64_t key = (static_cast<uint64_t>(textureId) << 8) | mode;
            auto found = groupIndex.find(key);
            if (found == groupIndex.end()) {
                EmittedGroup group;
                group.key = key;
                group.flags = flags & (PF_Translucent | PF_Modulated | PF_Masked);
                group.texture = textureId;
                group.translucent = translucent;
                cache.groups.push_back(std::move(group));
                found = groupIndex.emplace(key, cache.groups.size() - 1).first;
            }
            std::vector<GLVertex>& out = cache.groups[found->second].vertices;
            for (size_t i = 1; i + 1 < polygon.size(); i++) {
                out.push_back(polygon[0]);
                out.push_back(polygon[i]);
                out.push_back(polygon[i + 1]);
            }
        }
        appendGroups(cache.groups, brushBatches, true);
    }

    void SceneRenderer::drawDecal(UObject* actor, const View& view)
    {
        World* world = World::current;
        UModel* model = levelData.model;
        if (!world || !model || world->level != levelData.level) {
            return;
        }
        auto found = world->decals.pieces.find(actor);
        if (found == world->decals.pieces.end()) {
            return;
        }
        UTexture* texture = asTexture(actor::Texture(actor));
        if (!texture && levelData.levelInfo) {
            texture = asTexture(levelinfo::DefaultTexture(levelData.levelInfo));
        }
        if (UTexture* matrix = cachedMatrixTexture) {
            texture = matrix;
        }
        texture = device->animated(texture);
        const GLTextureInfo* info = device->texture(texture);
        if (!info) {
            return;
        }
        float textureScale = texture->data && texture::DrawScale(texture) > 0 ? texture::DrawScale(texture) : 1.0f;
        float uSize = static_cast<float>(info->width) * textureScale * actor::DrawScale(actor);
        float vSize = static_cast<float>(info->height) * textureScale * actor::DrawScale(actor);
        std::vector<GLVertex>& vertices = scratchDecalVertices;
        vertices.clear();
        std::vector<Vector>& polygon = scratchDecalPolygon;
        polygon.clear();
        for (DecalPiece& piece : found->second) {
            if (piece.surf < 0 || static_cast<size_t>(piece.surf) >= model->surfs.size()) {
                continue;
            }
            const BspSurf& surf = model->surfs[static_cast<size_t>(piece.surf)];
            Vector lift = model->vectors[static_cast<size_t>(surf.vNormal)].normal() * 0.75f;
            Vector uAxis = (piece.vertices[1] - piece.vertices[0]).normal();
            Vector vAxis = (piece.vertices[3] - piece.vertices[0]).normal();
            const std::vector<int32_t>& nodes = piece.nodes.empty() ? levelData.surfNodes[static_cast<size_t>(piece.surf)] : piece.nodes;
            if (decalClipCache && piece.clippedNodes.size() != nodes.size()) {
                piece.clippedNodes.assign(nodes.size(), std::nullopt);
            }
            for (size_t nodeIndex = 0; nodeIndex < nodes.size(); nodeIndex++) {
                const int32_t node = nodes[nodeIndex];
                if (renderMode != RenderMode::Wireframe && static_cast<size_t>(node) < levelData.nodeStamp.size() && levelData.nodeStamp[static_cast<size_t>(node)] != visibleStamp) {
                    continue;
                }
                const BspNode& bspNode = model->nodes[static_cast<size_t>(node)];
                if (bspNode.numVertices < 3 || !(view.zoneMask & (1ull << (bspNode.zone[1] & 63)))) {
                    continue;
                }
                auto* cached = decalClipCache ? &piece.clippedNodes[nodeIndex] : nullptr;
                if (!cached || !cached->has_value()) {
                    polygon.assign(piece.vertices.begin(), piece.vertices.end());
                    clipDecalToNode(model, node, polygon);
                    if (cached) {
                        cached->emplace();
                        if (polygon.size() >= 3) {
                            cached->value().assign(polygon.begin(), polygon.end());
                        }
                    }
                }
                const auto& clipped = cached ? cached->value() : polygon;
                if (clipped.size() < 3) {
                    continue;
                }
                for (size_t i = 1; i + 1 < clipped.size(); i++) {
                    for (size_t corner : { size_t { 0 }, i, i + 1 }) {
                        const Vector& point = clipped[corner];
                        GLVertex vertex;
                        vertex.x = point.x + lift.x;
                        vertex.y = point.y + lift.y;
                        vertex.z = point.z + lift.z;
                        vertex.u = (point - piece.vertices[0]).dot(uAxis) / uSize;
                        vertex.v = (point - piece.vertices[0]).dot(vAxis) / vSize;
                        vertex.setColor(1.0f, 1.0f, 1.0f);
                        vertices.push_back(vertex);
                    }
                }
            }
        }
        if (vertices.empty()) {
            return;
        }
        if (levelData.levelInfo) {
            decal::LastRenderedTime(actor) = levelinfo::TimeSeconds(levelData.levelInfo);
        }
        QueuedGroup q;
        q.flags = PF_Modulated;
        q.texture = info->id;
        q.extra = { 0, 0, false };
        q.tempOffset = static_cast<uint32_t>(decalBatches.tempVertices.size());
        q.tempCount = static_cast<uint32_t>(vertices.size());
        decalBatches.tempVertices.insert(decalBatches.tempVertices.end(), vertices.begin(), vertices.end());
        decalBatches.items.push_back(q);
    }

    void SceneRenderer::drawActor(UObject* actor, const View& view, bool profileEmission)
    {
        if (actor->hasClassBit(CLS_Decal)) {
            drawDecal(actor, view);
            return;
        }
        switch (actor::DrawType(actor)) {
        case DT_Mesh: {
            const float start = profileEmission ? profNowMs() : 0.0f;
            drawMesh(actor, view);
            if (profileEmission) {
                frameStats.actMeshEmitMs += profNowMs() - start;
            }
            break;
        }
        case DT_Brush:
            if (actor->hasClassBit(CLS_Mover)) {
                const float start = profileEmission ? profNowMs() : 0.0f;
                drawBrush(actor, view);
                if (profileEmission) {
                    frameStats.actBrushEmitMs += profNowMs() - start;
                }
            }
            break;
        default:
            if (drawnAsSprite(actor::DrawType(actor))) {
                drawSprite(actor, view);
            }
            break;
        }
    }

    void SceneRenderer::applyView(const View& view)
    {
        device->useShader();
        device->setViewProj(view.viewProj);
        device->setPan(0, 0);
        device->setTint(1, 1, 1, 1);
        device->setDepthTest(true);
        device->setDepthFunc(DepthFunc::LessEqual);
        device->setFrontFace(!view.mirrored);
    }

    bool SceneRenderer::actorBounds(UObject* actor, Vector& center, float& radius) const
    {
        UObject* meshObject = actor::Mesh(actor);
        if (!meshObject) {
            return false;
        }
        UMesh* mesh = cast<UMesh>(meshObject);
        auto found = meshDrawCaches.find({ actor, mesh, actor, false });
        if (found == meshDrawCaches.end() || !found->second.valid) {
            return false;
        }
        const MeshDrawCache& cache = found->second;
        if (cache.world.size() < 64) {
            return false;
        }
        float scale = std::abs(actor::DrawScale(actor));
        float cachedScale = cache.transform.x.size();
        if (cachedScale <= 0 || std::abs(scale - cachedScale) > cachedScale * 0.01f) {
            return false;
        }
        center = actor::Location(actor) + actor::PrePivot(actor);
        radius = cache.sphereRadius + (cache.sphereCenter - cache.transform.origin).size();
        return true;
    }

    void SceneRenderer::cullOccluded(std::vector<UObject*>& candidates, const View& view)
    {
        occlusionBoxes.clear();
        occlusionIssued.clear();
        occlusionUnconfirmed.clear();
        size_t kept = 0;
        for (UObject* actor : candidates) {
            bool keep = true;
            Vector center;
            float radius = 0;
            if (actor::DrawType(actor) == DT_Mesh && !actorBounds(actor, center, radius)) {
                occlusionUnconfirmed.insert(actor);
            } else if (actor::DrawType(actor) == DT_Mesh) {
                float extent = radius + 48.0f;
                Vector delta = view.location - center;
                float near = extent + 32.0f;
                bool inside = std::abs(delta.x) < near && std::abs(delta.y) < near && std::abs(delta.z) < near;
                if (!inside) {
                    OcclusionState& state = occlusion[actor];
                    if (state.pending) {
                        bool visible = false;
                        if (device->queryResult(state.query, visible)) {
                            state.pending = false;
                            state.known = true;
                            state.visible = visible;
                            state.resultFrame = state.issuedFrame;
                        }
                    }
                    keep = !state.known || state.visible || sceneFrame - state.resultFrame > 2;
                    if (keep && !(state.known && state.visible)) {
                        occlusionUnconfirmed.insert(actor);
                    }
                    if (!state.pending) {
                        if (!state.query) {
                            state.query = device->createQuery();
                        }
                        Vector low = center - Vector { extent, extent, extent };
                        Vector high = center + Vector { extent, extent, extent };
                        Vector corners[8];
                        for (int c = 0; c < 8; c++) {
                            corners[c] = { (c & 1) ? high.x : low.x, (c & 2) ? high.y : low.y, (c & 4) ? high.z : low.z };
                        }
                        static const int faces[36] = { 0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3 };
                        for (int index : faces) {
                            GLVertex vertex;
                            vertex.x = corners[index].x;
                            vertex.y = corners[index].y;
                            vertex.z = corners[index].z;
                            occlusionBoxes.push_back(vertex);
                        }
                        state.issuedFrame = sceneFrame;
                        state.pending = true;
                        occlusionIssued.push_back(&state);
                    }
                }
            }
            if (keep) {
                candidates[kept++] = actor;
            }
        }
        candidates.resize(kept);
        if (occlusionIssued.empty()) {
            return;
        }
        device->setBlend(BlendMode::Opaque);
        device->setFlags(0);
        device->setDepthWrite(false);
        device->setColorWrite(false);
        device->setCulling(false);
        device->upload(occlusionBoxes);
        for (size_t i = 0; i < occlusionIssued.size(); i++) {
            device->beginQuery(occlusionIssued[i]->query);
            device->drawRange(static_cast<int32_t>(i * 36), 36);
            device->endQuery();
        }
        device->setColorWrite(true);
        device->setDepthWrite(true);
    }

    void SceneRenderer::gatherActorCandidates(const std::vector<UObject*>& actors, const View& view, UObject* viewActor)
    {
        DX_TRACE_SCOPE("DX_ActorGather");
        bool behindView = false;
        if (viewActor && viewActor->data && viewActor->hasClassBit(CLS_Pawn)) {
            behindView = pawn::bBehindView(viewActor) != 0;
        }
        std::vector<UObject*>& candidates = scratchCandidates;
        std::vector<UObject*>& deferred = scratchIterated;
        candidates.clear();
        deferred.clear();
        auto considerActorInto = [&](UObject* actor, std::vector<UObject*>& outCand, std::vector<UObject*>& outDef) {
            if (!actor || actor->destroyed) {
                return;
            }
            if (!actor->data) {
                outDef.push_back(actor);
                return;
            }
            if (!actor->hasClassBit(CLS_Actor)) {
                return;
            }
            if (actor::bHidden(actor) || actor::bDeleteMe(actor)) {
                return;
            }
            uint8_t drawType = actor::DrawType(actor);
            if (drawType != DT_Mesh && !(drawType == DT_Brush && actor->hasClassBit(CLS_Mover)) && !drawnAsSprite(drawType) && !actor->hasClassBit(CLS_Decal)) {
                if (iteratorHook && (actor::RenderIteratorClass(actor) || actor::RenderInterface(actor))) {
                    outDef.push_back(actor);
                }
                return;
            }
            if (actor == viewActor && !behindView) {
                return;
            }
            UObject* owner = actor::Owner(actor);
            if (actor::bOnlyOwnerSee(actor) && (owner != viewActor || behindView)) {
                return;
            }
            if (actor::bOwnerNoSee(actor) && owner == viewActor && viewActor && !behindView) {
                return;
            }
            if (iteratorHook && (actor::RenderIteratorClass(actor) || actor::RenderInterface(actor))) {
                outDef.push_back(actor);
                return;
            }
            if (drawType == DT_Mesh) {
                UObject* meshObj = actor::Mesh(actor);
                if (meshObj && !meshObj->data && !cast<UMesh>(meshObj)) {
                    outDef.push_back(actor);
                    return;
                }
            } else if (drawType == DT_Brush) {
                UObject* brushObj = actor::Brush(actor);
                if (brushObj && ((!brushObj->loaded && !brushObj->data) || !cast<UModel>(brushObj))) {
                    outDef.push_back(actor);
                    return;
                }
            } else if (false) {
                UObject* meshObj = actor::Mesh(actor);
                if (meshObj && !meshObj->data && !cast<UMesh>(meshObj)) {
                    deferred.push_back(actor);
                    return;
                }
            }
            if (false) {
                UObject* brushObj = actor::Brush(actor);
                if (brushObj && !cast<UModel>(brushObj)) {
                    deferred.push_back(actor);
                    return;
                }
            }
            uint8_t zone = actorZone(actor);
            if (zone != 0 && !(view.zoneMask & (1ull << (zone & 63)))) {
                return;
            }
            float radius = actorRadius(actor);
            Vector loc = actor::Location(actor);
            if (!inFrustum(view, loc, radius)) {
                return;
            }
            int32_t leaf = actorLeaf(actor);
            if (!sphereReachesVisible(view, loc, radius, leaf)) {
                return;
            }
#ifdef __ANDROID__
            if (actorOccludedBySpanTiles(actor, view, leaf)) {
                return;
            }
#endif
            outCand.push_back(actor);
        };
        auto considerActor = [&](UObject* actor) {
            considerActorInto(actor, candidates, deferred);
        };
        World* world = World::current;
        const bool sameActorList = world && world->actors.data() == actors.data();
        const size_t firstDyn = sameActorList ? std::min(world->firstDynamicActor, actors.size()) : 0;
        if (firstDyn > 0) {
            if (staticGatherLevel != levelData.level || staticGatherFirstDyn != firstDyn) {
                staticGatherActors.clear();
                placedDynamicGatherActors.clear();
                for (size_t i = 0; i < firstDyn; i++) {
                    UObject* actor = actors[i];
                    if (!actor || actor->destroyed) {
                        continue;
                    }
                    if (!actor->data) {
                        placedDynamicGatherActors.push_back(actor);
                        continue;
                    }
                    if (!actor->hasClassBit(CLS_Actor)) {
                        continue;
                    }
                    if (!actor::bStatic(actor)) {
                        placedDynamicGatherActors.push_back(actor);
                        continue;
                    }
                    if (actor::bHidden(actor) || actor::bDeleteMe(actor)) {
                        continue;
                    }
                    uint8_t drawType = actor::DrawType(actor);
                    const bool hasIter = iteratorHook && (actor::RenderIteratorClass(actor) || actor::RenderInterface(actor));
                    if (drawType == DT_Mesh || (drawType == DT_Brush && actor->hasClassBit(CLS_Mover)) || drawnAsSprite(drawType) || actor->hasClassBit(CLS_Decal) || hasIter) {
                        staticGatherActors.push_back({
                            actor,
                            actor::Location(actor),
                            actorRadius(actor),
                            actorLeaf(actor),
                            actorZone(actor),
                            drawType,
                            static_cast<uint8_t>(hasIter ? 1 : 0),
                        });
                    }
                }
                staticGatherLevel = levelData.level;
                staticGatherFirstDyn = firstDyn;
            }
            if (parallelGather && (staticGatherActors.size() + placedDynamicGatherActors.size() + (actors.size() - firstDyn)) >= 128) {
                static std::vector<UObject*> sCand[3], pCand[3], dCand[3];
                static std::vector<UObject*> sDef[3], pDef[3], dDef[3];
                const size_t sN = staticGatherActors.size();
                const size_t pN = placedDynamicGatherActors.size();
                const size_t dN = actors.size() - firstDyn;
                auto runSlice = [&](int t) {
                    sCand[t].clear(); pCand[t].clear(); dCand[t].clear();
                    sDef[t].clear(); pDef[t].clear(); dDef[t].clear();
                    const size_t sBegin = (sN * static_cast<size_t>(t)) / 3;
                    const size_t sEnd = (sN * static_cast<size_t>(t + 1)) / 3;
                    for (size_t i = sBegin; i < sEnd; ++i) {
                        const StaticGatherEntry& e = staticGatherActors[i];
                        if (e.zone != 0 && !(view.zoneMask & (1ull << (e.zone & 63)))) {
                            continue;
                        }
                        if (!inFrustum(view, e.loc, e.radius) || !sphereReachesVisible(view, e.loc, e.radius, e.leaf)) {
                            continue;
                        }
                        UObject* actor = e.actor;
                        if (!actor || actor->destroyed) {
                            continue;
                        }
                        if (!actor->data || e.hasIterator) {
                            sDef[t].push_back(actor);
                            continue;
                        }
                        if (actor::bHidden(actor) || actor::bDeleteMe(actor)) {
                            continue;
                        }
                        if (actor == viewActor && !behindView) {
                            continue;
                        }
                        UObject* owner = actor::Owner(actor);
                        if (actor::bOnlyOwnerSee(actor) && (owner != viewActor || behindView)) {
                            continue;
                        }
                        if (actor::bOwnerNoSee(actor) && owner == viewActor && viewActor && !behindView) {
                            continue;
                        }
                        if (e.drawType == DT_Mesh) {
                            UObject* meshObj = actor::Mesh(actor);
                            if (meshObj && !meshObj->data && !cast<UMesh>(meshObj)) {
                                sDef[t].push_back(actor);
                                continue;
                            }
                        } else if (e.drawType == DT_Brush) {
                            UObject* brushObj = actor::Brush(actor);
                            if (brushObj && ((!brushObj->loaded && !brushObj->data) || !cast<UModel>(brushObj))) {
                                sDef[t].push_back(actor);
                                continue;
                            }
                        }
#ifdef __ANDROID__
                        if (actorOccludedBySpanTiles(actor, view, e.leaf)) {
                            continue;
                        }
#endif
                        sCand[t].push_back(actor);
                    }
                    const size_t pBegin = (pN * static_cast<size_t>(t)) / 3;
                    const size_t pEnd = (pN * static_cast<size_t>(t + 1)) / 3;
                    for (size_t i = pBegin; i < pEnd; ++i) {
                        if (i + 3 < pEnd && placedDynamicGatherActors[i + 3] && placedDynamicGatherActors[i + 3]->data) {
                            const uint8_t* pdata = placedDynamicGatherActors[i + 3]->data;
                            __builtin_prefetch(pdata, 0, 1);
                            __builtin_prefetch(pdata + offsets_actor.Location, 0, 1);
                            __builtin_prefetch(pdata + offsets_actor.bHidden, 0, 1);
                        }
                        considerActorInto(placedDynamicGatherActors[i], pCand[t], pDef[t]);
                    }
                    const size_t dBegin = firstDyn + (dN * static_cast<size_t>(t)) / 3;
                    const size_t dEnd = firstDyn + (dN * static_cast<size_t>(t + 1)) / 3;
                    for (size_t i = dBegin; i < dEnd; ++i) {
                        if (i + 3 < dEnd && actors[i + 3] && actors[i + 3]->data) {
                            const uint8_t* pdata = actors[i + 3]->data;
                            __builtin_prefetch(pdata, 0, 1);
                            __builtin_prefetch(pdata + offsets_actor.Location, 0, 1);
                            __builtin_prefetch(pdata + offsets_actor.bHidden, 0, 1);
                        }
                        considerActorInto(actors[i], dCand[t], dDef[t]);
                    }
                };
                prewarmHelpers[0].run([&]() { runSlice(1); });
                prewarmHelpers[1].run([&]() { runSlice(2); });
                runSlice(0);
                prewarmHelpers[0].wait();
                prewarmHelpers[1].wait();
                for (int t = 0; t < 3; ++t) {
                    candidates.insert(candidates.end(), sCand[t].begin(), sCand[t].end());
                    deferred.insert(deferred.end(), sDef[t].begin(), sDef[t].end());
                }
                for (int t = 0; t < 3; ++t) {
                    candidates.insert(candidates.end(), pCand[t].begin(), pCand[t].end());
                    deferred.insert(deferred.end(), pDef[t].begin(), pDef[t].end());
                }
                for (int t = 0; t < 3; ++t) {
                    candidates.insert(candidates.end(), dCand[t].begin(), dCand[t].end());
                    deferred.insert(deferred.end(), dDef[t].begin(), dDef[t].end());
                }
                return;
            }
            for (const StaticGatherEntry& e : staticGatherActors) {
                if (e.zone != 0 && !(view.zoneMask & (1ull << (e.zone & 63)))) {
                    continue;
                }
                if (!inFrustum(view, e.loc, e.radius) || !sphereReachesVisible(view, e.loc, e.radius, e.leaf)) {
                    continue;
                }
                UObject* actor = e.actor;
                if (!actor || actor->destroyed) {
                    continue;
                }
                if (!actor->data) {
                    deferred.push_back(actor);
                    continue;
                }
                if (e.hasIterator) {
                    deferred.push_back(actor);
                    continue;
                }
                if (actor::bHidden(actor) || actor::bDeleteMe(actor)) {
                    continue;
                }
                if (actor == viewActor && !behindView) {
                    continue;
                }
                UObject* owner = actor::Owner(actor);
                if (actor::bOnlyOwnerSee(actor) && (owner != viewActor || behindView)) {
                    continue;
                }
                if (actor::bOwnerNoSee(actor) && owner == viewActor && viewActor && !behindView) {
                    continue;
                }
                if (e.drawType == DT_Mesh) {
                    UObject* meshObj = actor::Mesh(actor);
                    if (meshObj && !meshObj->data && !cast<UMesh>(meshObj)) {
                        deferred.push_back(actor);
                        continue;
                    }
                } else if (e.drawType == DT_Brush) {
                    UObject* brushObj = actor::Brush(actor);
                    if (brushObj && !cast<UModel>(brushObj)) {
                        deferred.push_back(actor);
                        continue;
                    }
                }
#ifdef __ANDROID__
                if (actorOccludedBySpanTiles(actor, view, e.leaf)) {
                    continue;
                }
#endif
                candidates.push_back(actor);
            }
            for (size_t i = 0; i < placedDynamicGatherActors.size(); i++) {
                if (i + 4 < placedDynamicGatherActors.size() && placedDynamicGatherActors[i + 4]) {
                    __builtin_prefetch(placedDynamicGatherActors[i + 4], 0, 1);
                }
                if (i + 3 < placedDynamicGatherActors.size() && placedDynamicGatherActors[i + 3] && placedDynamicGatherActors[i + 3]->data) {
                    const uint8_t* pdata = placedDynamicGatherActors[i + 3]->data;
                    __builtin_prefetch(pdata, 0, 1);
                    __builtin_prefetch(pdata + offsets_actor.Location, 0, 1);
                    __builtin_prefetch(pdata + offsets_actor.bHidden, 0, 1);
                }
                considerActor(placedDynamicGatherActors[i]);
            }
            for (size_t i = firstDyn; i < actors.size(); i++) {
                if (i + 4 < actors.size() && actors[i + 4]) {
                    __builtin_prefetch(actors[i + 4], 0, 1);
                }
                if (i + 3 < actors.size() && actors[i + 3] && actors[i + 3]->data) {
                    const uint8_t* pdata = actors[i + 3]->data;
                    __builtin_prefetch(pdata, 0, 1);
                    __builtin_prefetch(pdata + offsets_actor.Location, 0, 1);
                    __builtin_prefetch(pdata + offsets_actor.bHidden, 0, 1);
                }
                considerActor(actors[i]);
            }
        } else {
            for (UObject* actor : actors) {
                considerActor(actor);
            }
        }
    }

    void SceneRenderer::prewarmMesh(UObject* actor, UObject* lightActor, UMesh* mesh, UObject* animSource, const MeshTransform& transform, const View& view, MeshDrawCache* preResolvedCache)
    {
        MeshAnimState animState;
        animState.sequence = actor::AnimSequence(animSource);
        animState.frame = actor::AnimFrame(animSource);
        for (int slot = 0; slot < 4; slot++) {
            animState.blendSequences[slot] = actor::BlendAnimSequence(animSource, slot);
            animState.blendFrames[slot] = actor::BlendAnimFrame(animSource, slot);
        }
        MeshDrawCache& cache = preResolvedCache ? *preResolvedCache : meshDrawCaches[{ actor, mesh, lightActor, view.recursion > 0 }];
        bool sameGeometry = cache.valid && sameVector(cache.transform.origin, transform.origin) && sameVector(cache.transform.x, transform.x) && sameVector(cache.transform.y, transform.y) && sameVector(cache.transform.z, transform.z) && cache.sequence == animState.sequence && cache.frame == animState.frame;
        for (int slot = 0; slot < 4 && sameGeometry; slot++) {
            sameGeometry = cache.blendSequences[slot] == animState.blendSequences[slot] && cache.blendFrames[slot] == animState.blendFrames[slot];
        }
        if (!sameGeometry && cache.valid && !cache.groups.empty() && view.recursion == 0) {
            const float distSq = (transform.origin - view.location).sizeSquared();
            if (distSq > 900.0f * 900.0f) {
                const float moveSq = (cache.transform.origin - transform.origin).sizeSquared();
                if (moveSq < 16.0f) {
                    const uint64_t animMask = distSq > 1600.0f * 1600.0f ? 3u : 1u;
                    if (((sceneFrame + actor->handle) & animMask) != 0) {
                        sameGeometry = true;
                    }
                }
            }
        }
        float eyeLimit = cache.hasEnvironment ? 4.0f : std::max(100.0f, (transform.origin - view.location).sizeSquared() * 0.004f);
        const uint64_t cacheAge = sceneFrame - cache.lastFullFrame;
        const uint64_t staggerMask = cache.steadyLights ? 63u : 15u;
        const bool staggerValid = cacheAge == 0 || (cacheAge <= staggerMask && ((sceneFrame + actor->handle) & staggerMask) != 0);
        if (sameGeometry && !cache.groupsDirty && cache.cacheable && !cache.hasAnimatedSkin &&
            staggerValid &&
            (cache.eye - view.location).sizeSquared() <= eyeLimit &&
            actor::AmbientGlow(actor) == cache.rawGlow &&
            actor::ScaleGlow(actor) == cache.scaleGlow &&
            (actor::bUnlit(actor) != 0) == cache.unlitActor &&
            actor::Style(actor) == cache.rawStyle &&
            actor::Skin(actor) == cache.rawSkin &&
            actor::Texture(actor) == cache.rawTexture &&
            !cachedMatrixTexture) {
            bool dynNear = false;
            for (const DynamicLight& dl : dynamicLights) {
                float reach = dl.radius + cache.sphereRadius + 64.0f;
                if ((dl.location - cache.sphereCenter).sizeSquared() < reach * reach) {
                    dynNear = true;
                    break;
                }
            }
            if (!dynNear) {
                return;
            }
        }

        ULodMesh* lodMesh = cast<ULodMesh>(mesh);
        bool doLod = lodMesh && lodMesh->lodStrength != 0.0f && !lodMesh->collapsePointThus.empty();
        bool doMorph = false;
        float targetSubset = -1;
        int32_t vertexSubset = 0;
        int32_t nonMorph = 0;
        if (doLod) {
            int32_t modelVerts = static_cast<int32_t>(lodMesh->modelVerts);
            doMorph = lodMesh->lodMorph > 0.0f;
            float fovBias = static_cast<float>(std::tan(static_cast<double>(view.fov) * 0.008726646259971648));
            float meshVertLod = static_cast<float>(lodMesh->modelVerts) * 0.003f + 0.25f;
            float resFactor = static_cast<float>(static_cast<double>(frameWidth) * 0.00109375 + 0.3);
            float z = (actor::Location(actor) - view.location).dot(view.axes.xAxis);
            float dist = std::max(z - lodMesh->lodZDisplace, 1.0f);
            float den = 0.25f * lodMesh->lodStrength * dist * meshVertLod * fovBias;
            float num = lodMesh->meshScaleMax * actor::DrawScale(actor) * actor::LODBias(actor) * resFactor * 430.0f;
            float target = num / den * static_cast<float>(modelVerts);
            targetSubset = std::max(static_cast<float>(lodMesh->lodMinVerts), target);
            vertexSubset = std::min(static_cast<int32_t>(std::nearbyint(targetSubset)), modelVerts);
            if (doMorph) {
                nonMorph = static_cast<int32_t>(std::nearbyint((1.0f - lodMesh->lodMorph) * targetSubset));
                if (nonMorph >= vertexSubset) {
                    doMorph = false;
                }
            }
            if (!doMorph && vertexSubset >= modelVerts) {
                targetSubset = -1;
            }
        }
        const bool lodChanged = (fastTick && !doMorph)
            ? (cache.lodMorph || (doLod ? (!cache.lodTriangles || cache.lodVertexSubset != vertexSubset) : cache.lodTriangles))
            : (cache.lodTarget != targetSubset);
        if (lodChanged) {
            sameGeometry = false;
        }
        const std::vector<MeshTriangle>* triangleSource = &meshTriangles(mesh);
        std::vector<MeshTriangle>& lodTriangles = scratchLodTriangles;
        std::vector<float>& lodAlphas = scratchLodAlphas;
        std::vector<Vector>& pose = scratchPose;
        std::vector<Vector>& normals = scratchNormals;
        std::vector<Vector>& world = scratchWorld;
        std::vector<Vector>& worldNormals = scratchWorldNormals;
        if (!sameGeometry) {
            int32_t requested = lodMesh && doLod ? vertexSubset + static_cast<int32_t>(lodMesh->specialVerts) : mesh->frameVerts;
            int32_t returned = mesh->animatedPose(animState, poseCaches[{ animSource, mesh }], pose, requested);
            if (lodMesh && doLod) {
                vertexSubset = std::max(returned - static_cast<int32_t>(lodMesh->specialVerts), 0);
                if (doMorph && nonMorph >= vertexSubset) {
                    doMorph = false;
                }
                if (vertexSubset >= static_cast<int32_t>(lodMesh->modelVerts)) {
                    doLod = false;
                    targetSubset = -1;
                }
            }
            bool reusedLodTriangles = false;
            if (doLod) {
                lodAlphas.assign(lodMesh->modelVerts, 0.0f);
                if (doMorph) {
                    float inverse = 1.0f / (targetSubset * lodMesh->lodMorph);
                    for (int32_t i = vertexSubset - 1; i > nonMorph; i--) {
                        float alpha = std::min(1.0f, static_cast<float>(i - nonMorph) * inverse);
                        int32_t target = static_cast<size_t>(i) < lodMesh->collapsePointThus.size() ? lodMesh->collapsePointThus[static_cast<size_t>(i)] : 0;
                        size_t from = static_cast<size_t>(lodMesh->poseVertex(i));
                        size_t to = static_cast<size_t>(lodMesh->poseVertex(target));
                        if (target > 0 && from < pose.size() && to < pose.size()) {
                            pose[from] += (pose[to] - pose[from]) * alpha;
                        } else {
                            alpha = 0.0f;
                        }
                        lodAlphas[static_cast<size_t>(i)] = alpha;
                    }
                }
                if (cache.valid && cache.lodTriangles && cache.lodVertexSubset == vertexSubset && cache.lodNonMorph == nonMorph && cache.lodMorph == doMorph && ((fastTick && !doMorph) || cache.lodTarget == targetSubset)) {
                    triangleSource = &cache.triangles;
                    reusedLodTriangles = true;
                } else {
                    lodMesh->lodTriangles(vertexSubset, doMorph, nonMorph, lodAlphas, lodTriangles);
                    triangleSource = &lodTriangles;
                }
            }
            normals.assign(pose.size(), Vector {});
            for (const MeshTriangle& triangle : *triangleSource) {
                if (static_cast<size_t>(triangle.vertex[0]) >= pose.size() || static_cast<size_t>(triangle.vertex[1]) >= pose.size() || static_cast<size_t>(triangle.vertex[2]) >= pose.size()) {
                    continue;
                }
                const Vector& a = pose[static_cast<size_t>(triangle.vertex[0])];
                const Vector& b = pose[static_cast<size_t>(triangle.vertex[1])];
                const Vector& c = pose[static_cast<size_t>(triangle.vertex[2])];
                Vector normal = (b - a).cross(c - a);
                for (int i = 0; i < 3; i++) {
                    normals[static_cast<size_t>(triangle.vertex[i])] += normal;
                }
            }
            world.resize(pose.size());
            worldNormals.resize(pose.size());
            for (size_t i = 0; i < pose.size(); i++) {
                world[i] = transform.origin + transform.x * pose[i].x + transform.y * pose[i].y + transform.z * pose[i].z;
                worldNormals[i] = (transform.x * normals[i].x + transform.y * normals[i].y + transform.z * normals[i].z).normal();
            }
            boundingSphere(world, cache.sphereCenter, cache.sphereRadius);
            cache.valid = true;
            cache.transform = transform;
            cache.sequence = animState.sequence;
            cache.frame = animState.frame;
            for (int slot = 0; slot < 4; slot++) {
                cache.blendSequences[slot] = animState.blendSequences[slot];
                cache.blendFrames[slot] = animState.blendFrames[slot];
            }
            cache.lodTarget = targetSubset;
            cache.lodVertexSubset = vertexSubset;
            cache.lodNonMorph = nonMorph;
            cache.lodMorph = doMorph;
            cache.world.swap(world);
            cache.worldNormals.swap(worldNormals);
            cache.lodTriangles = doLod;
            if (doLod && !reusedLodTriangles) {
                cache.triangles.swap(lodTriangles);
            }
            cache.groupsDirty = true;
        }
        triangleSource = cache.lodTriangles ? &cache.triangles : &meshTriangles(mesh);

        selectActorLights(lightActor);
        storeLights(cache.workerLights);
        cache.workerLightsFrame = sceneFrame;

        UObject* zone = zoneForActor(lightActor);
        Vector ambient = zoneAmbient(zone);
        uint8_t glow = actor::AmbientGlow(actor);
        float glowAmount = glow == 255 ? static_cast<float>(0.25 + 0.2 * std::sin(8.0 * currentTime)) : static_cast<float>(glow) / 255.0f;
        ambient += Vector { glowAmount, glowAmount, glowAmount };
        float scaleGlow = actor::ScaleGlow(actor);
        bool unlitActor = actor::bUnlit(actor) != 0;
        uint32_t actorFlags = styleFlags(actor);
        if (unlitActor || (actorFlags & PF_Modulated)) {
            return;
        }
        float clampedGlow = std::clamp(0.5f * scaleGlow + static_cast<float>(glow) / 256.0f, 0.0f, 1.0f);
        if (sameGeometry && !cache.groupsDirty && cache.cacheable && (cache.eye - view.location).sizeSquared() <= eyeLimit && cache.actorFlags == actorFlags && cache.unlitActor == unlitActor && cache.scaleGlow == scaleGlow && cache.glowScale == clampedGlow && sameVector(cache.ambient, ambient) && sameLights(cache.lights)) {
            return;
        }
        const std::vector<Vector>& meshWorld = cache.world;
        const std::vector<Vector>& meshNormals = cache.worldNormals;
        cache.prelit.resize(meshWorld.size());
        cache.prelitDone.assign(meshWorld.size(), 0);
        for (const MeshTriangle& triangle : *triangleSource) {
            uint32_t flags = triangle.polyFlags | actorFlags;
            if (flags & (PF_Invisible | PF_Unlit | PF_Modulated)) {
                continue;
            }
            for (int i = 0; i < 3; i++) {
                size_t index = static_cast<size_t>(triangle.vertex[i]);
                if (index >= meshWorld.size()) {
                    break;
                }
                if (!cache.prelitDone[index]) {
                    cache.prelit[index] = actorLight(lightActor, meshWorld[index], meshNormals[index], ambient, scaleGlow, false, &view.location);
                    cache.prelitDone[index] = 1;
                }
            }
        }
        cache.prelitAmbient = ambient;
        cache.prelitScaleGlow = scaleGlow;
        cache.prelitFrame = sceneFrame;
    }

    void SceneRenderer::prepareAsyncActors(const View& view, UObject* viewActor, bool occlude)
    {
        DX_TRACE_SCOPE("DX_ActorPrewarm");
        World* world = World::current;
        bool levelTicked = !world || world->level != levelData.level || world->frame > 0;
        if (parallelPrewarm) {
            const float p1Start = view.recursion == 0 ? profNowMs() : 0.0f;
            struct PrewarmJob {
                UObject* actor;
                UMesh* mesh;
                MeshDrawCache* cache;
                MeshPoseCaches* poseCache;
                const std::vector<MeshTriangle>* baseTriangles;
                MeshTransform transform;
                MeshAnimState animState;
                Vector ambient;
                float scaleGlow;
                uint32_t actorFlags;
                bool sameGeometry;
                bool needLit;
                float eyeLimit;
                float clampedGlow;
                uint8_t rawGlow;
                bool unlitActor;
                bool cacheable;
                bool steadyLights;
                bool canEmitGroups;
            };
            std::vector<PrewarmJob> jobs;
            jobs.reserve(scratchCandidates.size());
            std::vector<std::pair<UObject*, MeshDrawCache*>> pawnWeapons;

            auto sameLightsFrom = [](const LightState& a, const LightState& b) -> bool {
                if (a.actors.size() != b.actors.size()) {
                    return false;
                }
                for (size_t i = 0; i < b.actors.size(); i++) {
                    if (a.actors[i] != b.actors[i] || !sameVector(a.colors[i], b.colors[i]) || !samePrepared(a.prepared[i], b.prepared[i])) {
                        return false;
                    }
                }
                return true;
            };

            struct ActiveMeshLight {
                Vector location;
                float radiusSquared;
                float invRadius;
                Vector scaledColor;
            };

            auto actorLightFromActive = [](const ActiveMeshLight* active, size_t activeCount, const Vector& point, const Vector& normal, const Vector& ambient, const Vector& eye) -> Vector {
                if (activeCount == 0) {
                    return { std::min(ambient.x, 1.0f), std::min(ambient.y, 1.0f), std::min(ambient.z, 1.0f) };
                }
                Vector lit;
                const Vector toPoint = point - eye;
                const float pointSquared = toPoint.sizeSquared();
                const float specScale = pointSquared > 0.0f ? (6.0f / pointSquared) : 0.0f;
                for (size_t i = 0; i < activeCount; i++) {
                    const ActiveMeshLight& l = active[i];
                    const Vector delta = l.location - point;
                    const float distSq = delta.sizeSquared();
                    if (distSq >= l.radiusSquared || distSq <= 0.0f) {
                        continue;
                    }
                    const float invDist = 1.0f / std::sqrt(distSq);
                    const float distance = distSq * invDist;
                    const float dn = delta.dot(normal);
                    const float incidence = 1.0f + dn * invDist;
                    float g = std::max(incidence * incidence - 1.5f, 0.0f);
                    if (specScale > 0.0f) {
                        const Vector reflected = delta - normal * (2.0f * dn);
                        const float specular = reflected.dot(toPoint);
                        if (specular > 0.0f) {
                            g += specular * specular * specScale * (invDist * invDist);
                        }
                    }
                    g *= 1.0f - distance * l.invRadius;
                    if (g > 0.0f) {
                        lit += l.scaledColor * g;
                    }
                }
                const Vector color = lit + ambient;
                return { std::min(color.x, 1.0f), std::min(color.y, 1.0f), std::min(color.z, 1.0f) };
            };

            auto buildActiveMeshLights = [](UObject* actor, const LightState& lightState, const Vector& sphereCenter, float sphereRadius, float scaleGlow, ActiveMeshLight* out, size_t maxOut, size_t& outCount) -> bool {
                const size_t n = lightState.actors.size();
                if (n > maxOut) {
                    return false;
                }
                size_t count = 0;
                const float glowMult = 1.4f * scaleGlow;
                for (size_t i = 0; i < n; i++) {
                    if (lightState.actors[i] == actor) {
                        continue;
                    }
                    const PreparedLight& p = lightState.prepared[i];
                    if (p.radius <= 0.0f) {
                        continue;
                    }
                    const float reach = p.radius + sphereRadius;
                    if ((p.location - sphereCenter).sizeSquared() >= reach * reach) {
                        continue;
                    }
                    out[count++] = { p.location, p.radiusSquared, p.invRadius, lightState.colors[i] * glowMult };
                }
                outCount = count;
                return true;
            };

            auto actorLightFromState = [](UObject* actor, const LightState& lightState, const Vector& point, const Vector& normal, const Vector& ambient, float scaleGlow, const Vector* eye) -> Vector {
                Vector lit;
                const Vector toPoint = eye ? point - *eye : Vector {};
                const float pointSquared = eye ? toPoint.sizeSquared() : 0.0f;
                const float specScale = (eye && pointSquared > 0.0f) ? (6.0f / pointSquared) : 0.0f;
                const size_t lightCount = lightState.actors.size();
                for (size_t i = 0; i < lightCount; i++) {
                    if (lightState.actors[i] == actor) {
                        continue;
                    }
                    const PreparedLight& prepared = lightState.prepared[i];
                    const Vector delta = prepared.location - point;
                    const float distSq = delta.sizeSquared();
                    if (prepared.radius <= 0.0f || distSq >= prepared.radiusSquared || distSq <= 0.0f) {
                        continue;
                    }
                    const float invDist = 1.0f / std::sqrt(distSq);
                    const float distance = distSq * invDist;
                    const float dn = delta.dot(normal);
                    const float incidence = 1.0f + dn * invDist;
                    float g = std::max(incidence * incidence - 1.5f, 0.0f);
                    if (specScale > 0.0f) {
                        const Vector reflected = delta - normal * (2.0f * dn);
                        const float specular = reflected.dot(toPoint);
                        if (specular > 0.0f) {
                            g += specular * specular * specScale * (invDist * invDist);
                        }
                    }
                    g *= 1.0f - distance * prepared.invRadius;
                    if (g > 0.0f) {
                        lit += lightState.colors[i] * g;
                    }
                }
                Vector color = lit * (1.4f * scaleGlow) + ambient;
                return { std::min(color.x, 1.0f), std::min(color.y, 1.0f), std::min(color.z, 1.0f) };
            };

            const float fovBias = static_cast<float>(std::tan(static_cast<double>(view.fov) * 0.008726646259971648));
            const float resFactor = static_cast<float>(static_cast<double>(frameWidth) * 0.00109375 + 0.3);

            for (UObject* actor : scratchCandidates) {
                if (!actor || actor->destroyed || actor->hasClassBit(CLS_Decal)) {
                    continue;
                }
                if (occlude && levelData.levelInfo && levelTicked && world && world->level == levelData.level && !occlusionUnconfirmed.count(actor) && actor->hasClassBit(CLS_Pawn) && actor != viewActor) {
                    Vector target = actor::Location(actor);
                    OcclusionState& los = occlusion[actor];
                    if (los.losFrame == 0
                        || (sceneFrame - los.losFrame) >= 6
                        || (target - los.losPawnLoc).sizeSquared() > 16.0f
                        || (view.location - los.losViewLoc).sizeSquared() > 16.0f) {
                        float halfH = actor::CollisionHeight(actor) * 0.75f;
                        bool visible = world->fastLineCheck(target, view.location);
                        if (!visible && halfH > 1.0f) {
                            visible = world->fastLineCheck(Vector { target.x, target.y, target.z + halfH }, view.location)
                                || world->fastLineCheck(Vector { target.x, target.y, target.z - halfH }, view.location);
                        }
                        los.losPawnLoc = target;
                        los.losViewLoc = view.location;
                        los.losFrame = sceneFrame;
                        los.losVisible = visible;
                    }
                }
                if (actor::DrawType(actor) != DT_Mesh) {
                    continue;
                }
                UObject* meshObject = actor::Mesh(actor);
                if (!meshObject || !meshObject->loaded || !meshObject->data) {
                    continue;
                }
                UMesh* mesh = cast<UMesh>(meshObject);
                if (!mesh || mesh->frameVerts <= 0) {
                    continue;
                }
                UObject* animSource = actor;
                UObject* owner = actor::Owner(actor);
                if (actor::bAnimByOwner(actor) && owner && owner->data) {
                    animSource = owner;
                }
                const Vector location = actor::Location(actor);
                const Vector prePivot = actor::PrePivot(actor);
                const Rotator rot = actor::Rotation(actor);
                const float drawScale = actor::DrawScale(actor);
                MeshDrawCache& cache = meshDrawCaches[{ actor, mesh, actor, view.recursion > 0 }];
                MeshTransform transform;
                if (cache.valid && cache.hasRawTransform && sameVector(cache.rawLocation, location) && sameVector(cache.rawPrePivot, prePivot) && cache.rawRotation.pitch == rot.pitch && cache.rawRotation.yaw == rot.yaw && cache.rawRotation.roll == rot.roll && cache.rawDrawScale == drawScale) {
                    transform = cache.transform;
                } else {
                    Coords rotation = rotationAxes(rot);
                    transform.origin = location + prePivot;
                    transform.x = rotation.xAxis * drawScale;
                    transform.y = rotation.yAxis * drawScale;
                    transform.z = rotation.zAxis * drawScale;
                    cache.rawLocation = location;
                    cache.rawPrePivot = prePivot;
                    cache.rawRotation = rot;
                    cache.rawDrawScale = drawScale;
                    cache.hasRawTransform = true;
                }
                ULodMesh* lodMesh = cast<ULodMesh>(mesh);
                if (lodMesh && !lodMesh->specialFaces.empty() && actor->hasClassBit(CLS_Pawn)) {
                    pawnWeapons.push_back({ actor, &cache });
                }

                MeshAnimState animState;
                animState.sequence = actor::AnimSequence(animSource);
                animState.frame = actor::AnimFrame(animSource);
                for (int slot = 0; slot < 4; slot++) {
                    animState.blendSequences[slot] = actor::BlendAnimSequence(animSource, slot);
                    animState.blendFrames[slot] = actor::BlendAnimFrame(animSource, slot);
                }
                bool sameGeometry = cache.valid && sameVector(cache.transform.origin, transform.origin) && sameVector(cache.transform.x, transform.x) && sameVector(cache.transform.y, transform.y) && sameVector(cache.transform.z, transform.z) && cache.sequence == animState.sequence && cache.frame == animState.frame;
                for (int slot = 0; slot < 4 && sameGeometry; slot++) {
                    sameGeometry = cache.blendSequences[slot] == animState.blendSequences[slot] && cache.blendFrames[slot] == animState.blendFrames[slot];
                }
                if (!sameGeometry && cache.valid && !cache.groups.empty() && view.recursion == 0) {
                    const float distSq = (transform.origin - view.location).sizeSquared();
                    if (distSq > 900.0f * 900.0f) {
                        const float moveSq = (cache.transform.origin - transform.origin).sizeSquared();
                        if (moveSq < 16.0f) {
                            const uint64_t animMask = distSq > 1600.0f * 1600.0f ? 3u : 1u;
                            if (((sceneFrame + actor->handle) & animMask) != 0) {
                                sameGeometry = true;
                            }
                        }
                    }
                }
                float eyeLimit = cache.hasEnvironment ? 4.0f : std::max(100.0f, (transform.origin - view.location).sizeSquared() * 0.004f);
                const uint64_t cacheAge = sceneFrame - cache.lastFullFrame;
                const uint64_t staggerMask = cache.steadyLights ? 63u : 15u;
                const bool staggerValid = cacheAge == 0 || (cacheAge <= staggerMask && ((sceneFrame + actor->handle) & staggerMask) != 0);
                if (sameGeometry && !cache.groupsDirty && cache.cacheable && !cache.hasAnimatedSkin &&
                    staggerValid &&
                    (cache.eye - view.location).sizeSquared() <= eyeLimit &&
                    actor::AmbientGlow(actor) == cache.rawGlow &&
                    actor::ScaleGlow(actor) == cache.scaleGlow &&
                    (actor::bUnlit(actor) != 0) == cache.unlitActor &&
                    actor::Style(actor) == cache.rawStyle &&
                    actor::Skin(actor) == cache.rawSkin &&
                    actor::Texture(actor) == cache.rawTexture &&
                    !cachedMatrixTexture) {
                    bool dynNear = false;
                    for (const DynamicLight& dl : dynamicLights) {
                        float reach = dl.radius + cache.sphereRadius + 64.0f;
                        if ((dl.location - cache.sphereCenter).sizeSquared() < reach * reach) {
                            dynNear = true;
                            break;
                        }
                    }
                    if (!dynNear) {
                        continue;
                    }
                }

                MeshPoseCaches* poseCache = &poseCaches[{ animSource, mesh }];
                bool sharedPose = false;
                for (const PrewarmJob& existing : jobs) {
                    if (existing.poseCache == poseCache) {
                        sharedPose = true;
                        break;
                    }
                }
                if (sharedPose) {
                    prewarmMesh(actor, actor, mesh, animSource, transform, view, &cache);
                    continue;
                }
                const std::vector<MeshTriangle>* baseTriangles = &meshTriangles(mesh);

                selectActorLights(actor);
                storeLights(cache.workerLights);
                cache.workerLightsFrame = sceneFrame;

                UObject* zone = zoneForActor(actor);
                Vector ambient = zoneAmbient(zone);
                uint8_t glow = actor::AmbientGlow(actor);
                float glowAmount = glow == 255 ? static_cast<float>(0.25 + 0.2 * std::sin(8.0 * currentTime)) : static_cast<float>(glow) / 255.0f;
                ambient += Vector { glowAmount, glowAmount, glowAmount };
                float scaleGlow = actor::ScaleGlow(actor);
                bool unlitActor = actor::bUnlit(actor) != 0;
                uint32_t actorFlags = styleFlags(actor);
                float clampedGlow = std::clamp(0.5f * scaleGlow + static_cast<float>(glow) / 256.0f, 0.0f, 1.0f);
                const bool needLit = !unlitActor && !(actorFlags & PF_Modulated);

                bool cacheable = glow != 255;
                bool steadyLights = cacheable;
                for (size_t i = 0; i < actorLightPrepared.size(); i++) {
                    if (timeDependentEffect(actorLightPrepared[i].effect)) {
                        cacheable = false;
                        steadyLights = false;
                    }
                    if (steadyLights) {
                        UObject* light = actorLights[i];
                        if (!actor::bStatic(light) || actor::LightType(light) > 1 || actor::SpecialTag(light) < 254 || lightEffectSpatialDynamic(actorLightPrepared[i].effect)) {
                            steadyLights = false;
                        }
                    }
                }
                if (steadyLights) {
                    auto sendersIt = actorLightCache.find(actor);
                    if (sendersIt != actorLightCache.end() && sendersIt->second.size() != actorLights.size()) {
                        steadyLights = false;
                    }
                }
                const bool fogged = view.fog && !volumetrics.empty();
                const size_t minSlots = std::max<size_t>(mesh->textures.size(), 8) + 1;
                const bool canEmitGroups = parallelMeshEmit
                    && !fogged
                    && cache.valid
                    && !cache.hasAnimatedSkin
                    && !cachedMatrixTexture
                    && cache.slotInfo.size() >= minSlots
                    && cache.slotFlags.size() == cache.slotInfo.size()
                    && actor::Skin(actor) == cache.rawSkin
                    && actor::Texture(actor) == cache.rawTexture
                    && actor::Style(actor) == cache.rawStyle
                    && unlitActor == cache.unlitActor;

                jobs.push_back({ actor, mesh, &cache, poseCache, baseTriangles, transform, animState, ambient, scaleGlow, actorFlags, sameGeometry, needLit, eyeLimit, clampedGlow, glow, unlitActor, cacheable, steadyLights, canEmitGroups });
            }

            const float p2Start = view.recursion == 0 ? profNowMs() : 0.0f;
            if (!jobs.empty()) {
                std::atomic<size_t> nextJob { 0 };
                auto runWorkerLoop = [&]() {
                    static thread_local std::vector<MeshTriangle> tlLodTriangles;
                    static thread_local std::vector<float> tlLodAlphas;
                    static thread_local std::vector<Vector> tlPose;
                    static thread_local std::vector<Vector> tlNormals;
                    static thread_local std::vector<Vector> tlWorld;
                    static thread_local std::vector<Vector> tlWorldNormals;

                    static thread_local std::vector<EmittedGroup> tlOldGroups;
                    static thread_local std::vector<size_t> tlSlotGroups;
                    static thread_local std::vector<Vector> tlLit;
                    static thread_local std::vector<uint8_t> tlLitDone;

                    for (size_t idx = nextJob.fetch_add(1, std::memory_order_relaxed); idx < jobs.size(); idx = nextJob.fetch_add(1, std::memory_order_relaxed)) {
                        const PrewarmJob& job = jobs[idx];
                        UObject* actor = job.actor;
                        UMesh* mesh = job.mesh;
                        MeshDrawCache& cache = *job.cache;
                        bool sameGeometry = job.sameGeometry;

                        ULodMesh* lodMesh = cast<ULodMesh>(mesh);
                        bool doLod = lodMesh && lodMesh->lodStrength != 0.0f && !lodMesh->collapsePointThus.empty();
                        bool doMorph = false;
                        float targetSubset = -1;
                        int32_t vertexSubset = 0;
                        int32_t nonMorph = 0;
                        if (doLod) {
                            int32_t modelVerts = static_cast<int32_t>(lodMesh->modelVerts);
                            doMorph = lodMesh->lodMorph > 0.0f;
                            float meshVertLod = static_cast<float>(lodMesh->modelVerts) * 0.003f + 0.25f;
                            float z = (actor::Location(actor) - view.location).dot(view.axes.xAxis);
                            float dist = std::max(z - lodMesh->lodZDisplace, 1.0f);
                            float den = 0.25f * lodMesh->lodStrength * dist * meshVertLod * fovBias;
                            float num = lodMesh->meshScaleMax * actor::DrawScale(actor) * actor::LODBias(actor) * resFactor * 430.0f;
                            float target = num / den * static_cast<float>(modelVerts);
                            targetSubset = std::max(static_cast<float>(lodMesh->lodMinVerts), target);
                            vertexSubset = std::min(static_cast<int32_t>(std::nearbyint(targetSubset)), modelVerts);
                            if (doMorph) {
                                nonMorph = static_cast<int32_t>(std::nearbyint((1.0f - lodMesh->lodMorph) * targetSubset));
                                if (nonMorph >= vertexSubset) {
                                    doMorph = false;
                                }
                            }
                            if (!doMorph && vertexSubset >= modelVerts) {
                                targetSubset = -1;
                            }
                        }
                        const bool lodChanged = (fastTick && !doMorph)
                            ? (cache.lodMorph || (doLod ? (!cache.lodTriangles || cache.lodVertexSubset != vertexSubset) : cache.lodTriangles))
                            : (cache.lodTarget != targetSubset);
                        if (lodChanged) {
                            sameGeometry = false;
                        }
                        const std::vector<MeshTriangle>* triangleSource = job.baseTriangles;
                        if (!sameGeometry) {
                            int32_t requested = lodMesh && doLod ? vertexSubset + static_cast<int32_t>(lodMesh->specialVerts) : mesh->frameVerts;
                            int32_t returned = mesh->animatedPose(job.animState, *job.poseCache, tlPose, requested);
                            if (lodMesh && doLod) {
                                vertexSubset = std::max(returned - static_cast<int32_t>(lodMesh->specialVerts), 0);
                                if (doMorph && nonMorph >= vertexSubset) {
                                    doMorph = false;
                                }
                                if (vertexSubset >= static_cast<int32_t>(lodMesh->modelVerts)) {
                                    doLod = false;
                                    targetSubset = -1;
                                }
                            }
                            bool reusedLodTriangles = false;
                            if (doLod) {
                                tlLodAlphas.assign(lodMesh->modelVerts, 0.0f);
                                if (doMorph) {
                                    float inverse = 1.0f / (targetSubset * lodMesh->lodMorph);
                                    for (int32_t i = vertexSubset - 1; i > nonMorph; i--) {
                                        float alpha = std::min(1.0f, static_cast<float>(i - nonMorph) * inverse);
                                        int32_t target = static_cast<size_t>(i) < lodMesh->collapsePointThus.size() ? lodMesh->collapsePointThus[static_cast<size_t>(i)] : 0;
                                        size_t from = static_cast<size_t>(lodMesh->poseVertex(i));
                                        size_t to = static_cast<size_t>(lodMesh->poseVertex(target));
                                        if (target > 0 && from < tlPose.size() && to < tlPose.size()) {
                                            tlPose[from] += (tlPose[to] - tlPose[from]) * alpha;
                                        } else {
                                            alpha = 0.0f;
                                        }
                                        tlLodAlphas[static_cast<size_t>(i)] = alpha;
                                    }
                                }
                                if (cache.valid && cache.lodTriangles && cache.lodVertexSubset == vertexSubset && cache.lodNonMorph == nonMorph && cache.lodMorph == doMorph && ((fastTick && !doMorph) || cache.lodTarget == targetSubset)) {
                                    triangleSource = &cache.triangles;
                                    reusedLodTriangles = true;
                                } else {
                                    lodMesh->lodTriangles(vertexSubset, doMorph, nonMorph, tlLodAlphas, tlLodTriangles);
                                    triangleSource = &tlLodTriangles;
                                }
                            }
                            tlNormals.assign(tlPose.size(), Vector {});
                            for (const MeshTriangle& triangle : *triangleSource) {
                                if (static_cast<size_t>(triangle.vertex[0]) >= tlPose.size() || static_cast<size_t>(triangle.vertex[1]) >= tlPose.size() || static_cast<size_t>(triangle.vertex[2]) >= tlPose.size()) {
                                    continue;
                                }
                                const Vector& a = tlPose[static_cast<size_t>(triangle.vertex[0])];
                                const Vector& b = tlPose[static_cast<size_t>(triangle.vertex[1])];
                                const Vector& c = tlPose[static_cast<size_t>(triangle.vertex[2])];
                                Vector normal = (b - a).cross(c - a);
                                for (int i = 0; i < 3; i++) {
                                    tlNormals[static_cast<size_t>(triangle.vertex[i])] += normal;
                                }
                            }
                            tlWorld.resize(tlPose.size());
                            tlWorldNormals.resize(tlPose.size());
                            for (size_t i = 0; i < tlPose.size(); i++) {
                                tlWorld[i] = job.transform.origin + job.transform.x * tlPose[i].x + job.transform.y * tlPose[i].y + job.transform.z * tlPose[i].z;
                                if (fastPrewarm && tlNormals[i].x == 0.0f && tlNormals[i].y == 0.0f && tlNormals[i].z == 0.0f) {
                                    tlWorldNormals[i] = {};
                                } else {
                                    tlWorldNormals[i] = (job.transform.x * tlNormals[i].x + job.transform.y * tlNormals[i].y + job.transform.z * tlNormals[i].z).normal();
                                }
                            }
                            boundingSphere(tlWorld, cache.sphereCenter, cache.sphereRadius);
                            cache.valid = true;
                            cache.transform = job.transform;
                            cache.sequence = job.animState.sequence;
                            cache.frame = job.animState.frame;
                            for (int slot = 0; slot < 4; slot++) {
                                cache.blendSequences[slot] = job.animState.blendSequences[slot];
                                cache.blendFrames[slot] = job.animState.blendFrames[slot];
                            }
                            cache.lodTarget = targetSubset;
                            cache.lodVertexSubset = vertexSubset;
                            cache.lodNonMorph = nonMorph;
                            cache.lodMorph = doMorph;
                            cache.world.swap(tlWorld);
                            cache.worldNormals.swap(tlWorldNormals);
                            cache.lodTriangles = doLod;
                            if (doLod && !reusedLodTriangles) {
                                cache.triangles.swap(tlLodTriangles);
                            }
                            cache.groupsDirty = true;
                        }
                        if (!(fastPrewarm && job.canEmitGroups) && job.needLit && !(sameGeometry && !cache.groupsDirty && cache.cacheable && (cache.eye - view.location).sizeSquared() <= job.eyeLimit && cache.actorFlags == job.actorFlags && !cache.unlitActor && cache.scaleGlow == job.scaleGlow && cache.glowScale == job.clampedGlow && sameVector(cache.ambient, job.ambient) && sameLightsFrom(cache.lights, cache.workerLights))) {
                            ActiveMeshLight prelitActive[16];
                            size_t prelitActiveCount = 0;
                            const bool usePrelitActive = fastPrewarm && buildActiveMeshLights(actor, cache.workerLights, cache.sphereCenter, cache.sphereRadius, job.scaleGlow, prelitActive, 16, prelitActiveCount);
                            triangleSource = cache.lodTriangles ? &cache.triangles : job.baseTriangles;
                            const std::vector<Vector>& meshWorld = cache.world;
                            const std::vector<Vector>& meshNormals = cache.worldNormals;
                            cache.prelit.resize(meshWorld.size());
                            cache.prelitDone.assign(meshWorld.size(), 0);
                            for (const MeshTriangle& triangle : *triangleSource) {
                                uint32_t flags = triangle.polyFlags | job.actorFlags;
                                if (flags & (PF_Invisible | PF_Unlit | PF_Modulated)) {
                                    continue;
                                }
                                for (int i = 0; i < 3; i++) {
                                    size_t index = static_cast<size_t>(triangle.vertex[i]);
                                    if (index >= meshWorld.size()) {
                                        break;
                                    }
                                    if (!cache.prelitDone[index]) {
                                        if (usePrelitActive) {
                                            cache.prelit[index] = actorLightFromActive(prelitActive, prelitActiveCount, meshWorld[index], meshNormals[index], job.ambient, view.location);
                                        } else {
                                            cache.prelit[index] = actorLightFromState(actor, cache.workerLights, meshWorld[index], meshNormals[index], job.ambient, job.scaleGlow, &view.location);
                                        }
                                        cache.prelitDone[index] = 1;
                                    }
                                }
                            }
                            cache.prelitAmbient = job.ambient;
                            cache.prelitScaleGlow = job.scaleGlow;
                            cache.prelitFrame = sceneFrame;
                        }
                        if (!job.canEmitGroups) {
                            continue;
                        }
                        if (sameGeometry && !cache.groupsDirty && cache.cacheable && (cache.eye - view.location).sizeSquared() <= job.eyeLimit && cache.actorFlags == job.actorFlags && cache.unlitActor == job.unlitActor && cache.scaleGlow == job.scaleGlow && cache.glowScale == job.clampedGlow && sameVector(cache.ambient, job.ambient) && sameLightsFrom(cache.lights, cache.workerLights)) {
                            cache.lastFullFrame = sceneFrame;
                            cache.rawGlow = job.rawGlow;
                            cache.workerGroupsFrame = sceneFrame;
                            continue;
                        }
                        triangleSource = cache.lodTriangles ? &cache.triangles : job.baseTriangles;
                        const std::vector<Vector>& meshWorld = cache.world;
                        const std::vector<Vector>& meshNormals = cache.worldNormals;
                        const size_t slotCount = cache.slotInfo.size();
                        const size_t environmentSlot = slotCount - 1;
                        bool hasEnvironment = false;
                        cache.cacheable = job.cacheable;
                        cache.actorFlags = job.actorFlags;
                        cache.unlitActor = job.unlitActor;
                        cache.scaleGlow = job.scaleGlow;
                        cache.glowScale = job.clampedGlow;
                        cache.ambient = job.ambient;
                        cache.eye = view.location;
                        cache.lights = cache.workerLights;
                        tlOldGroups.clear();
                        tlOldGroups.swap(cache.groups);
                        size_t recycledIndex = 0;
                        tlSlotGroups.assign(slotCount * 4, 0);
                        tlLit.resize(meshWorld.size());
                        tlLitDone.assign(meshWorld.size(), 0);
                        const bool usePrelit = cache.prelitFrame == sceneFrame
                            && sameVector(cache.prelitAmbient, job.ambient)
                            && cache.prelitScaleGlow == job.scaleGlow
                            && cache.prelit.size() == meshWorld.size()
                            && cache.prelitDone.size() == meshWorld.size();
                        ActiveMeshLight activeLights[16];
                        size_t activeLightCount = 0;
                        const bool useActiveLights = fastPrewarm && job.needLit && !usePrelit
                            && buildActiveMeshLights(actor, cache.workerLights, cache.sphereCenter, cache.sphereRadius, job.scaleGlow, activeLights, 16, activeLightCount);
                        for (const MeshTriangle& triangle : *triangleSource) {
                            uint32_t flags = triangle.polyFlags | job.actorFlags;
                            if (flags & PF_Invisible) {
                                continue;
                            }
                            if (triangle.textureIndex < 0 || static_cast<size_t>(triangle.textureIndex) >= environmentSlot) {
                                continue;
                            }
                            size_t slot = static_cast<size_t>(triangle.textureIndex);
                            if ((flags & PF_Environment) || !cache.slotInfo[slot]) {
                                slot = environmentSlot;
                            }
                            const GLTextureInfo* info = cache.slotInfo[slot];
                            if (!info) {
                                continue;
                            }
                            flags |= cache.slotFlags[slot];
                            if (flags & PF_Environment) {
                                hasEnvironment = true;
                            }
                            bool translucent = isTranslucentFlags(flags);
                            bool unlit = job.unlitActor || (flags & PF_Unlit);
                            uint32_t mode = (flags & PF_Translucent) ? 1u : ((flags & PF_Modulated) ? 2u : ((flags & PF_Masked) ? 3u : 0u));
                            size_t& groupNumber = tlSlotGroups[slot * 4 + mode];
                            if (!groupNumber) {
                                EmittedGroup group;
                                if (recycledIndex < tlOldGroups.size()) {
                                    group.vertices.swap(tlOldGroups[recycledIndex++].vertices);
                                    group.vertices.clear();
                                }
                                group.key = (static_cast<uint64_t>(info->id) << 8) | mode;
                                group.flags = flags & (PF_Translucent | PF_Modulated | PF_Masked);
                                group.texture = info->id;
                                group.translucent = translucent;
                                cache.groups.push_back(std::move(group));
                                groupNumber = cache.groups.size();
                            }
                            std::vector<GLVertex>& out = cache.groups[groupNumber - 1].vertices;
                            for (int i = 0; i < 3; i++) {
                                size_t index = static_cast<size_t>(triangle.vertex[i]);
                                if (index >= meshWorld.size()) {
                                    break;
                                }
                                if (!unlit && !(flags & PF_Modulated) && !tlLitDone[index]) {
                                    if (usePrelit && cache.prelitDone[index]) {
                                        tlLit[index] = cache.prelit[index];
                                    } else if (useActiveLights) {
                                        tlLit[index] = actorLightFromActive(activeLights, activeLightCount, meshWorld[index], meshNormals[index], job.ambient, view.location);
                                    } else {
                                        tlLit[index] = actorLightFromState(actor, cache.workerLights, meshWorld[index], meshNormals[index], job.ambient, job.scaleGlow, &view.location);
                                    }
                                    tlLitDone[index] = 1;
                                }
                                GLVertex vertex;
                                vertex.x = meshWorld[index].x;
                                vertex.y = meshWorld[index].y;
                                vertex.z = meshWorld[index].z;
                                vertex.u = triangle.u[i] / 256.0f;
                                vertex.v = triangle.v[i] / 256.0f;
                                if (flags & PF_Environment) {
                                    environmentCoords(meshWorld[index] - view.location, meshNormals[index], vertex.u, vertex.v);
                                }
                                Vector color = unlit ? Vector { job.clampedGlow, job.clampedGlow, job.clampedGlow } : tlLit[index];
                                if (flags & PF_Modulated) {
                                    color = { 1, 1, 1 };
                                }
                                vertex.setColor(color.x, color.y, color.z);
                                out.push_back(vertex);
                            }
                        }
                        cache.cacheable = job.cacheable;
                        cache.hasEnvironment = hasEnvironment;
                        cache.steadyLights = job.steadyLights && job.cacheable;
                        cache.lastFullFrame = sceneFrame;
                        cache.rawGlow = job.rawGlow;
                        cache.groupsDirty = false;
                        cache.workerGroupsFrame = sceneFrame;
                    }
                };

                if (jobs.size() >= 3) {
                    prewarmHelpers[0].run(runWorkerLoop);
                    prewarmHelpers[1].run(runWorkerLoop);
                    runWorkerLoop();
                    prewarmHelpers[0].wait();
                    prewarmHelpers[1].wait();
                } else if (jobs.size() == 2) {
                    prewarmHelpers[0].run(runWorkerLoop);
                    runWorkerLoop();
                    prewarmHelpers[0].wait();
                } else {
                    runWorkerLoop();
                }
            }

            const float p3Start = view.recursion == 0 ? profNowMs() : 0.0f;
            struct PrewarmTimingCommit {
                bool active;
                float p1Start, p2Start, p3Start;
                RenderStats& stats;
                ~PrewarmTimingCommit()
                {
                    if (active) {
                        const float pEnd = profNowMs();
                        stats.prewarmP1Ms = p2Start - p1Start;
                        stats.prewarmP2Ms = p3Start - p2Start;
                        stats.prewarmP3Ms = pEnd - p3Start;
                    }
                }
            } prewarmTimingCommit { view.recursion == 0, p1Start, p2Start, p3Start, frameStats };
            for (const auto& pw : pawnWeapons) {
                UObject* actor = pw.first;
                MeshDrawCache& actorCache = *pw.second;
                ULodMesh* lodMesh = cast<ULodMesh>(actor::Mesh(actor));
                UObject* weapon = pawn::Weapon(actor);
                if (lodMesh && !lodMesh->specialFaces.empty() && weapon && weapon->data && !weapon->destroyed) {
                    UObject* weaponMeshObject = inventory::ThirdPersonMesh(weapon);
                    if (weaponMeshObject && weaponMeshObject->loaded && weaponMeshObject->data) {
                        UMesh* weaponMesh = cast<UMesh>(weaponMeshObject);
                        if (weaponMesh && weaponMesh->frameVerts > 0) {
                            const std::vector<Vector>& attachWorld = actorCache.world;
                            const MeshFace& face = lodMesh->specialFaces.front();
                            Vector corners[3];
                            bool validAttach = true;
                            for (int i = 0; i < 3; i++) {
                                size_t index = face.wedge[i];
                                if (!lodMesh->remapAnimVerts.empty() && index < lodMesh->remapAnimVerts.size()) {
                                    index = lodMesh->remapAnimVerts[index];
                                }
                                if (index >= attachWorld.size()) {
                                    validAttach = false;
                                    break;
                                }
                                corners[i] = attachWorld[index];
                            }
                            if (validAttach) {
                                float scale = inventory::ThirdPersonScale(weapon);
                                if (scale <= 0) {
                                    scale = 1;
                                }
                                Vector axisX = (corners[1] - corners[0]).normal();
                                Vector axisY = axisX.cross(corners[2] - corners[0]).normal();
                                Vector axisZ = axisX.cross(axisY).normal();
                                MeshTransform attach;
                                attach.origin = (corners[0] + corners[2]) * 0.5f;
                                attach.x = axisX * scale;
                                attach.y = axisY * scale;
                                attach.z = axisZ * scale;
                                prewarmMesh(weapon, actor, weaponMesh, weapon, attach, view, nullptr);
                            }
                        }
                    }
                }
            }
            return;
        }
        for (UObject* actor : scratchCandidates) {
            if (!actor || actor->destroyed || actor->hasClassBit(CLS_Decal)) {
                continue;
            }
            if (occlude && levelData.levelInfo && levelTicked && world && world->level == levelData.level && !occlusionUnconfirmed.count(actor) && actor->hasClassBit(CLS_Pawn) && actor != viewActor) {
                Vector target = actor::Location(actor);
                OcclusionState& los = occlusion[actor];
                if (los.losFrame == 0
                    || (sceneFrame - los.losFrame) >= 6
                    || (target - los.losPawnLoc).sizeSquared() > 16.0f
                    || (view.location - los.losViewLoc).sizeSquared() > 16.0f) {
                    float halfH = actor::CollisionHeight(actor) * 0.75f;
                    bool visible = world->fastLineCheck(target, view.location);
                    if (!visible && halfH > 1.0f) {
                        visible = world->fastLineCheck(Vector { target.x, target.y, target.z + halfH }, view.location)
                            || world->fastLineCheck(Vector { target.x, target.y, target.z - halfH }, view.location);
                    }
                    los.losPawnLoc = target;
                    los.losViewLoc = view.location;
                    los.losFrame = sceneFrame;
                    los.losVisible = visible;
                }
            }
            if (actor::DrawType(actor) != DT_Mesh) {
                continue;
            }
            UObject* meshObject = actor::Mesh(actor);
            if (!meshObject || !meshObject->loaded || !meshObject->data) {
                continue;
            }
            UMesh* mesh = cast<UMesh>(meshObject);
            if (!mesh || mesh->frameVerts <= 0) {
                continue;
            }
            UObject* animSource = actor;
            UObject* owner = actor::Owner(actor);
            if (actor::bAnimByOwner(actor) && owner && owner->data) {
                animSource = owner;
            }
            const Vector location = actor::Location(actor);
            const Vector prePivot = actor::PrePivot(actor);
            const Rotator rot = actor::Rotation(actor);
            const float drawScale = actor::DrawScale(actor);
            MeshDrawCache& actorCache = meshDrawCaches[{ actor, mesh, actor, false }];
            MeshTransform transform;
            if (actorCache.valid && actorCache.hasRawTransform && sameVector(actorCache.rawLocation, location) && sameVector(actorCache.rawPrePivot, prePivot) && actorCache.rawRotation.pitch == rot.pitch && actorCache.rawRotation.yaw == rot.yaw && actorCache.rawRotation.roll == rot.roll && actorCache.rawDrawScale == drawScale) {
                transform = actorCache.transform;
            } else {
                Coords rotation = rotationAxes(rot);
                transform.origin = location + prePivot;
                transform.x = rotation.xAxis * drawScale;
                transform.y = rotation.yAxis * drawScale;
                transform.z = rotation.zAxis * drawScale;
                actorCache.rawLocation = location;
                actorCache.rawPrePivot = prePivot;
                actorCache.rawRotation = rot;
                actorCache.rawDrawScale = drawScale;
                actorCache.hasRawTransform = true;
            }
            prewarmMesh(actor, actor, mesh, animSource, transform, view, &actorCache);
            ULodMesh* lodMesh = cast<ULodMesh>(mesh);
            if (lodMesh && !lodMesh->specialFaces.empty() && actor->hasClassBit(CLS_Pawn)) {
                UObject* weapon = pawn::Weapon(actor);
                if (weapon && weapon->data && !weapon->destroyed) {
                    UObject* weaponMeshObject = inventory::ThirdPersonMesh(weapon);
                    if (weaponMeshObject && weaponMeshObject->loaded && weaponMeshObject->data) {
                        UMesh* weaponMesh = cast<UMesh>(weaponMeshObject);
                        if (weaponMesh && weaponMesh->frameVerts > 0) {
                            const std::vector<Vector>& attachWorld = actorCache.world;
                            const MeshFace& face = lodMesh->specialFaces.front();
                            Vector corners[3];
                            bool validAttach = true;
                            for (int i = 0; i < 3; i++) {
                                size_t index = face.wedge[i];
                                if (!lodMesh->remapAnimVerts.empty() && index < lodMesh->remapAnimVerts.size()) {
                                    index = lodMesh->remapAnimVerts[index];
                                }
                                if (index >= attachWorld.size()) {
                                    validAttach = false;
                                    break;
                                }
                                corners[i] = attachWorld[index];
                            }
                            if (validAttach) {
                                float scale = inventory::ThirdPersonScale(weapon);
                                if (scale <= 0) {
                                    scale = 1;
                                }
                                Vector axisX = (corners[1] - corners[0]).normal();
                                Vector axisY = axisX.cross(corners[2] - corners[0]).normal();
                                Vector axisZ = axisX.cross(axisY).normal();
                                MeshTransform attach;
                                attach.origin = (corners[0] + corners[2]) * 0.5f;
                                attach.x = axisX * scale;
                                attach.y = axisY * scale;
                                attach.z = axisZ * scale;
                                prewarmMesh(weapon, actor, weaponMesh, weapon, attach, view, nullptr);
                            }
                        }
                    }
                }
            }
        }
    }

    void SceneRenderer::drawActors(const std::vector<UObject*>& actors, const View& view, UObject* viewActor, bool occlude, bool preGathered)
    {
        DX_TRACE_SCOPE("DX_Actors");
        auto nowMs = []() {
            return profNowMs();
        };
        float ta0 = nowMs();
        device->useShader();
        device->setViewProj(view.viewProj);
        device->setPan(0, 0);
        device->setTint(1, 1, 1, 1);
        device->setDepthTest(true);
        device->setDepthFunc(DepthFunc::LessEqual);
        device->setFrontFace(!view.mirrored);
        bool behindView = false;
        if (viewActor && viewActor->data && viewActor->hasClassBit(CLS_Pawn)) {
            behindView = pawn::bBehindView(viewActor) != 0;
        }
        std::vector<UObject*>& candidates = scratchCandidates;
        if (!preGathered) {
            gatherActorCandidates(actors, view, viewActor);
        }
        World* world = World::current;
        bool levelTicked = !world || world->level != levelData.level || world->frame > 0;
        for (UObject* actor : scratchIterated) {
            if (!actor || actor->destroyed) {
                continue;
            }
            if (!actor->data) {
                objects::ensureLoaded(actor);
                if (!actor->data) {
                    continue;
                }
            }
            if (!actor->hasClassBit(CLS_Actor) || actor::bHidden(actor) || actor::bDeleteMe(actor)) {
                continue;
            }
            if (actor == viewActor && !behindView) {
                continue;
            }
            UObject* owner = actor::Owner(actor);
            if (actor::bOnlyOwnerSee(actor) && (owner != viewActor || behindView)) {
                continue;
            }
            if (actor::bOwnerNoSee(actor) && owner == viewActor && viewActor && !behindView) {
                continue;
            }
            bool iterated = iteratorHook && (actor::RenderIteratorClass(actor) || actor::RenderInterface(actor)) && iteratorHook(actor, [&](UObject* item) {
                uint8_t itemZone = actorZone(item);
                if (itemZone != 0 && !(view.zoneMask & (1ull << (itemZone & 63)))) {
                    return;
                }
                float itemRadius = actorRadius(item);
                Vector itemLoc = actor::Location(item);
                int32_t itemLeaf = actorLeaf(item);
                if (!inFrustum(view, itemLoc, itemRadius) || !sphereReachesVisible(view, itemLoc, itemRadius, itemLeaf)) {
                    return;
                }
                if (levelData.levelInfo && levelTicked) {
                    actor::LastRenderTime(item) = levelinfo::TimeSeconds(levelData.levelInfo);
                }
                orderActor = item;
                orderView = &view;
                orderLeaf = itemLeaf;
                orderReady = false;
                drawActor(item, view);
            });
            if (iterated) {
                continue;
            }
            uint8_t drawType = actor::DrawType(actor);
            if (drawType != DT_Mesh && !(drawType == DT_Brush && actor->hasClassBit(CLS_Mover)) && !drawnAsSprite(drawType) && !actor->hasClassBit(CLS_Decal)) {
                continue;
            }
            uint8_t zone = actorZone(actor);
            if (zone != 0 && !(view.zoneMask & (1ull << (zone & 63)))) {
                continue;
            }
            float radius = actorRadius(actor);
            Vector loc = actor::Location(actor);
            int32_t leaf = actorLeaf(actor);
            if (!inFrustum(view, loc, radius) || !sphereReachesVisible(view, loc, radius, leaf)) {
                continue;
            }
#ifdef __ANDROID__
            if (actorOccludedBySpanTiles(actor, view, leaf)) {
                continue;
            }
#endif
            candidates.push_back(actor);
        }
#ifndef __ANDROID__
        if (occlude) {
            cullOccluded(candidates, view);
        }
#endif
        float ta1 = nowMs();
        const bool profileBatches = batchProfiling && view.recursion == 0;
        std::vector<UObject*>& decals = scratchDecals;
        decals.clear();
        for (UObject* actor : candidates) {
            if (actor->hasClassBit(CLS_Decal)) {
                decals.push_back(actor);
                continue;
            }
            const float visibilityStart = profileBatches ? nowMs() : 0.0f;
            bool allowRenderTime = levelData.levelInfo && levelTicked && !(occlude && occlusionUnconfirmed.count(actor));
#ifdef __ANDROID__
            if (allowRenderTime && world && world->level == levelData.level && actor->hasClassBit(CLS_Pawn) && actor != viewActor) {
                Vector target = actor::Location(actor);
                OcclusionState& los = occlusion[actor];
                bool visible = los.losVisible;
                if (los.losFrame == 0
                    || (sceneFrame - los.losFrame) >= 6
                    || (target - los.losPawnLoc).sizeSquared() > 16.0f
                    || (view.location - los.losViewLoc).sizeSquared() > 16.0f) {
                    float halfH = actor::CollisionHeight(actor) * 0.75f;
                    visible = world->fastLineCheck(target, view.location);
                    if (!visible && halfH > 1.0f) {
                        visible = world->fastLineCheck(Vector { target.x, target.y, target.z + halfH }, view.location)
                            || world->fastLineCheck(Vector { target.x, target.y, target.z - halfH }, view.location);
                    }
                    los.losPawnLoc = target;
                    los.losViewLoc = view.location;
                    los.losFrame = sceneFrame;
                    los.losVisible = visible;
                }
                if (!visible) {
                    allowRenderTime = false;
                }
            }
#endif
            if (allowRenderTime) {
                actor::LastRenderTime(actor) = levelinfo::TimeSeconds(levelData.levelInfo);
            }
            if (profileBatches) {
                frameStats.actVisibilityMs += nowMs() - visibilityStart;
            }
            orderActor = actor;
            orderView = &view;
            orderLeaf = -1;
            orderReady = false;
            drawActor(actor, view, profileBatches);
        }
        orderActor = nullptr;
        orderView = nullptr;
        orderLeaf = -1;
        orderReady = false;
        float ta2 = nowMs();
        device->setOcclusionSource(view.recursion > 0 ? OcclusionSource::None : OcclusionSource::World);
        flushBatches(brushBatches);
        const float brushEnd = profileBatches ? nowMs() : 0.0f;
        for (UObject* actor : decals) {
            drawDecal(actor, view);
        }
        if (!decalBatches.items.empty()) {
            device->setDepthWrite(false);
            flushBatches(decalBatches);
            device->setDepthWrite(true);
        }
        device->setOcclusionSource(view.recursion > 0 ? OcclusionSource::None : OcclusionSource::Mesh);
        const float decalEnd = profileBatches ? nowMs() : 0.0f;
        int batchesCount = flushMeshBatches(profileBatches ? &frameStats.actMeshFlush : nullptr);
        float ta3 = nowMs();
        if (profileBatches) {
            frameStats.actBrushFlushMs = brushEnd - ta2;
            frameStats.actDecalFlushMs = decalEnd - brushEnd;
        }
        if (view.recursion == 0) {
            frameStats.actCandMs = ta1 - ta0;
            frameStats.actEmitMs = ta2 - ta1;
            frameStats.actFlushMs = ta3 - ta2;
            frameStats.actBatches = batchesCount;
            frameStats.actActors = static_cast<int>(candidates.size());
        }
    }

    void SceneRenderer::drawScene(ULevel* level, const std::vector<UObject*>& actors, const Vector& location, const Rotator& rotation, float fov, UObject* viewActor)
    {
        device->flushCanvas();
        device->beginScene(frameWidth, frameHeight, options.multisample, renderMode == RenderMode::Textured ? options.ambientOcclusion : OcclusionQuality::Off);
        drawSceneRect(level, actors, location, rotation, fov, viewActor, 0, 0, frameWidth, frameHeight);
        {
            DX_TRACE_SCOPE("DX_FXAA");
            float tfx0 = profNowMs();
            device->endScene(frameWidth, frameHeight, options.fxaa);
            frameStats.fxaaMs = profNowMs() - tfx0;
        }
        device->useShader();
    }

    void SceneRenderer::drawSceneRect(ULevel* level, const std::vector<UObject*>& actors, const Vector& location, const Rotator& rotation, float fov, UObject* viewActor, int x, int y, int width, int height)
    {
        device->flushCanvas();
        if (!level || width <= 0 || height <= 0) {
            return;
        }
        if (levelData.level != level) {
            buildLevel(level, actors);
        }
        bool fullFrame = x == 0 && y == 0 && width == frameWidth && height == frameHeight;
        auto nowMs = []() {
            return profNowMs();
        };
        if (fullFrame) {
            frameStats = {};
        }
        sceneFrame++;
        cachedMatrixTexture = matrixTexture(World::current ? World::current->player() : nullptr);
        int bottom = frameHeight - y - height;
        device->setViewport(x, bottom, width, height);
        viewAspect = static_cast<float>(width) / static_cast<float>(height);
        if (!fullFrame) {
            device->enableScissor(x, bottom, width, height);
            device->setDepthWrite(true);
            device->clear(true, true, 1.0f);
        }

        viewportWidth = width;
        viewportHeight = height;
        View view = makeView(location, rotation, fov, sceneNearPlane);
        bool wireframe = renderMode == RenderMode::Wireframe;
        const uint8_t viewZone = wireframe ? 0 : pointZone(location);
        view.zoneMask = wireframe ? ~0ull : visibleZones(viewZone);
        if (levelData.model && levelData.levelInfo) {
            for (size_t zone = 0; zone < levelData.model->zones.size(); zone++) {
                if (view.zoneMask & (1ull << (zone & 63))) {
                    levelData.model->zones[zone].lastRenderTime = levelinfo::TimeSeconds(levelData.levelInfo);
                }
            }
        }
        view.fog = true;
        const float moverStart = batchProfiling ? nowMs() : 0.0f;
        {
            DX_TRACE_SCOPE("DX_RenderMoverMirrors");
            collectMoverMirrors(actors);
        }
        if (batchProfiling && fullFrame) {
            frameStats.moverMirrorsMs = nowMs() - moverStart;
        }
        SkyActorSelection skySelection;
        if (skyActorsWithLights && levelData.hasBackdrop && !wireframe) {
            if (UObject* skyZone = frameSkyZone(zoneActor(viewZone))) {
                skySelection.zoneIndex = pointZone(actor::Location(skyZone));
            }
        }
        if (!wireframe) {
            float lightsAsyncMs = 0.0f;
            worker.run([this, &actors, &location, &lightsAsyncMs, &skySelection]() {
                float tl0 = profNowMs();
                collectLights(actors, skySelection.zoneIndex != 0 ? &skySelection : nullptr);
                collectDynamicLights(location);
                lightsAsyncMs = profNowMs() - tl0;
            });
            {
                DX_TRACE_SCOPE("DX_OccludeView");
                float to0 = nowMs();
                occludeView(view, nullptr);
                if (fullFrame) {
                    frameStats.occludeMs = nowMs() - to0;
                }
            }
            {
                DX_TRACE_SCOPE("DX_RenderLightWait");
                worker.wait();
            }
            if (fullFrame) {
                frameStats.lightsMs = lightsAsyncMs;
            }
        } else {
            DX_TRACE_SCOPE("DX_Lights");
            float tl0 = nowMs();
            collectLights(actors);
            collectDynamicLights(location);
            if (fullFrame) {
                frameStats.lightsMs = nowMs() - tl0;
            }
        }
        if (levelData.hasBackdrop && !wireframe) {
            DX_TRACE_SCOPE("DX_Sky");
            float ts0 = nowMs();
            drawSky(view, actors, viewActor, &skySelection);
            device->setDepthWrite(true);
            device->clear(false, true, 1.0f);
            if (fullFrame) {
                frameStats.skyMs = nowMs() - ts0;
            }
        }
        if ((!levelData.mirrors.empty() || !moverMirrors.empty()) && !wireframe && view.visibility) {
            const float mirrorStart = batchProfiling ? nowMs() : 0.0f;
            if (drawMirrors(view, actors)) {
                device->setDepthWrite(true);
                device->clear(false, true, 1.0f);
            }
            if (batchProfiling && fullFrame) {
                frameStats.mirrorsMs = nowMs() - mirrorStart;
            }
        }
        {
            DX_TRACE_SCOPE("DX_RenderVolumetrics");
            collectVolumetrics(view);
        }
        if (wireframe) {
            drawWireframe(view, actors, viewActor);
        } else {
            device->beginOcclusion();
            drawFrameContent(view, actors, viewActor, fullFrame);
            {
                DX_TRACE_SCOPE("DX_SSAO");
                float tss0 = nowMs();
                device->applyOcclusion(sceneNearPlane, sceneFarPlane, view.tanHalfWidth, view.tanHalfHeight);
                if (fullFrame) {
                    frameStats.ssaoMs = nowMs() - tss0;
                }
            }
            float tc0 = nowMs();
            {
                DX_TRACE_SCOPE("DX_RenderCoronas");
                drawCoronas(view, x, y, width, height);
            }
            if (fullFrame) {
                frameStats.coronasMs = nowMs() - tc0;
            }
        }
        if (renderMode == RenderMode::ZonePortal) {
            drawPortals(view);
        }
        device->setCulling(false);
        device->setDepthTest(false);
        if (!fullFrame) {
            device->disableScissor();
            device->setViewport(0, 0, frameWidth, frameHeight);
        }
        viewAspect = static_cast<float>(frameWidth) / static_cast<float>(frameHeight);
    }

    void SceneRenderer::drawActorOverlay(UObject* actor, const Vector& viewLocation, const Rotator& viewRotation, float fov, bool clearZ)
    {
        device->flushCanvas();
        if (!actor || !actor->data) {
            return;
        }
        device->setViewport(0, 0, frameWidth, frameHeight);
        if (clearZ) {
            device->setDepthWrite(true);
            device->clear(false, true, 1.0f);
        }
        orderActor = nullptr;
        orderView = nullptr;
        orderLeaf = -1;
        orderReady = false;
        View view = makeView(viewLocation, viewRotation, fov, clearZ ? overlayNearPlane : sceneNearPlane);
        device->useShader();
        device->setViewProj(view.viewProj);
        device->setPan(0, 0);
        device->setTint(1, 1, 1, 1);
        device->setDepthTest(true);
        device->setDepthFunc(DepthFunc::LessEqual);
        drawActor(actor, view);
        if (!decalBatches.items.empty()) {
            device->setDepthWrite(false);
            flushBatches(decalBatches);
            device->setDepthWrite(true);
        }
        flushMeshBatches();
        flushTranslucent(view);
        device->setCulling(false);
        device->setDepthTest(false);
    }

    void SceneRenderer::drawScreenFlash(const Vector& flashScale, const Vector& flashFog)
    {
        const float scale = std::clamp(flashScale.x, 0.0f, 1.0f);
        const float fogR = std::clamp(flashFog.x, 0.0f, 1.0f);
        const float fogG = std::clamp(flashFog.y, 0.0f, 1.0f);
        const float fogB = std::clamp(flashFog.z, 0.0f, 1.0f);
        const float alpha = 1.0f - scale;
        if (alpha <= 0.001f && fogR <= 0.001f && fogG <= 0.001f && fogB <= 0.001f) {
            return;
        }
        device->flushCanvas();
        device->setViewport(0, 0, frameWidth, frameHeight);
        device->useShader();
        device->setViewProj(orthoMatrix(static_cast<float>(frameWidth), static_cast<float>(frameHeight)));
        device->setPan(0, 0);
        device->setScale(1, 1);
        device->setTint(1, 1, 1, 1);
        device->setClipPlanes(nullptr, 0);
        device->setDepthTest(false);
        device->setDepthWrite(false);
        device->setCulling(false);
        device->setFlags(0);
        device->setBlend(BlendMode::Highlight);
        const float w = static_cast<float>(frameWidth);
        const float h = static_cast<float>(frameHeight);
        std::vector<GLVertex> quad(6);
        quad[0].x = 0; quad[0].y = 0;
        quad[1].x = w; quad[1].y = 0;
        quad[2].x = w; quad[2].y = h;
        quad[3].x = 0; quad[3].y = 0;
        quad[4].x = w; quad[4].y = h;
        quad[5].x = 0; quad[5].y = h;
        for (GLVertex& v : quad) {
            v.setColor(fogR, fogG, fogB, alpha);
        }
        device->draw(quad, Primitive::Triangles);
        device->setBlend(BlendMode::Opaque);
        device->setDepthWrite(true);
    }

    uint32_t SceneRenderer::flatVao()
    {
        size_t index = renderMode == RenderMode::ZonePortal ? 0 : 1;
        if (levelData.flatVaos[index] || levelData.vertices.empty()) {
            return levelData.flatVaos[index];
        }
        std::vector<GLVertex> vertices = levelData.vertices;
        for (const Batch& batch : levelData.batches) {
            Vector textureColor { 0.5f, 0.5f, 0.5f };
            if (batch.texture && batch.texture->data) {
                Color mip = bitmap::MipZero(batch.texture);
                if (mip.r || mip.g || mip.b) {
                    textureColor = Vector { static_cast<float>(mip.r), static_cast<float>(mip.g), static_cast<float>(mip.b) } / 255.0f;
                }
            }
            for (const auto& [first, count, node] : batch.nodePolys) {
                Vector color = index == 0 ? zoneColor(batch.zone, node, textureColor) : bspCutColor(node);
                for (int32_t i = first; i < first + count; i++) {
                    vertices[static_cast<size_t>(i)].setColor(color.x, color.y, color.z);
                }
            }
        }
        levelData.flatVaos[index] = device->createStatic(vertices);
        return levelData.flatVaos[index];
    }

    void SceneRenderer::drawWireframe(const View& view, const std::vector<UObject*>& actors, UObject* viewActor)
    {
        device->useShader();
        applyClip(view);
        applyView(view);
        device->setScale(1, 1);
        device->setTint(0.6f, 0.6f, 0.6f, 1);
        device->setBlend(BlendMode::Opaque);
        device->setFlags(0);
        device->setDepthTest(false);
        device->draw(levelData.wireVertices, Primitive::Lines);
        device->setTint(1, 1, 1, 1);
        device->setWireframe(true);
        drawActors(actors, view, viewActor, false);
        flushTranslucent(view);
        device->setWireframe(false);
    }

    void SceneRenderer::drawPortals(const View& view)
    {
        applyView(view);
        device->setScale(1, 1);
        device->setTint(1.0f, 0.25f, 0.9f, 0.45f);
        device->setBlend(BlendMode::Alpha);
        device->setFlags(0);
        device->setCulling(false);
        device->draw(levelData.portalVertices, Primitive::Triangles);
        device->setTint(1, 1, 1, 1);
        device->setBlend(BlendMode::Opaque);
    }
}
