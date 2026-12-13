#include "engine/world.h"
#include "render/scene_renderer.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string_view>

namespace {
    const char* testDirectory;
    constexpr int width = 640;
    constexpr int height = 480;

    bool initPbuffer()
    {
        EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (!eglInitialize(display, nullptr, nullptr)) {
            return false;
        }
        const EGLint format[] = {
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
            EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8, EGL_NONE
        };
        EGLConfig config;
        EGLint count = 0;
        if (!eglChooseConfig(display, format, &config, 1, &count) || count == 0) {
            return false;
        }
        const EGLint surfaceAttrs[] = { EGL_WIDTH, width, EGL_HEIGHT, height, EGL_NONE };
        const EGLint contextAttrs[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
        EGLSurface surface = eglCreatePbufferSurface(display, config, surfaceAttrs);
        EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttrs);
        return surface != EGL_NO_SURFACE && context != EGL_NO_CONTEXT && eglMakeCurrent(display, surface, surface, context);
    }
}

extern "C" const char* SDL_GetAndroidExternalStoragePath()
{
    return testDirectory;
}

int main(int argc, char** argv)
{
    if (argc != 5 && argc != 6) {
        std::fputs("Usage: scene_pixels GAME_ROOT TEST_DIRECTORY island|water|00_Training|00_Intro record|candidate|repeat [renderer|staticlightshader|litlightmapshader|bakedlightmapshader|streamrangehint|groupedlightupload|streamrangehint+groupedlightupload|actormultitex|streamrangehint+groupedlightupload+actormultitex|baked-over-range-grouped-actor|combined|all]\n", stderr);
        return 2;
    }
    const std::string scene = argv[3];
    const std::string_view mode = argv[4];
    if ((scene != "island" && scene != "water" && scene != "00_Training" && scene != "00_Intro")
        || (mode != "record" && mode != "candidate" && mode != "repeat")) {
        return 2;
    }
    testDirectory = argv[2];
    const std::filesystem::path work(testDirectory);
    dx::engine::initialize(argv[1], work / "System.ini", work / "User.ini");
    if (!initPbuffer()) {
        std::fprintf(stderr, "EGL initialization failed: 0x%x\n", eglGetError());
        return 1;
    }
    dx::World world;
    if (!world.loadMap(scene == "island" || scene == "water" ? "01_NYC_UNATCOIsland" : scene)) {
        return 1;
    }
    dx::SceneRenderer renderer;
    const std::string_view option = argc == 6 ? argv[5] : "renderer";
    const bool compareLit = option == "litlightmapshader";
    const bool fixedThree = option == "baked-over-range-grouped-actor";
    const bool compareBaked = option == "bakedlightmapshader" || fixedThree;
    const bool compareThree = option == "streamrangehint+groupedlightupload+actormultitex";
    const bool compareBoth = option == "streamrangehint+groupedlightupload" || compareThree;
    const bool compareRange = option == "streamrangehint" || compareBoth;
    const bool compareGrouped = option == "groupedlightupload" || compareBoth;
    const bool compareActorTextures = option == "actormultitex" || compareThree;
    const bool fixedShaders = compareActorTextures || compareGrouped || compareRange || compareBaked;
    if (option != "renderer" && option != "staticlightshader" && option != "combined" && option != "all" && !compareLit && !fixedShaders) return 2;
    const bool sceneOptions = fixedShaders || compareLit || option == "staticlightshader" || mode == "candidate";
    renderer.setBspRangeHint(sceneOptions);
    renderer.setLightScanPrefetch(sceneOptions);
    renderer.setStaticLightShader(fixedShaders || compareLit || (option != "renderer" && mode == "candidate"));
    if (fixedShaders || compareLit || option == "all") renderer.setLitLightmapShader(fixedShaders || mode == "candidate");
    if (compareBaked) renderer.setBakedLightmapShader(mode == "candidate");
    if (compareRange || fixedThree) renderer.setStreamRangeHint(fixedThree || mode == "candidate");
    if (compareGrouped || fixedThree) renderer.setGroupedLightUpload(fixedThree || mode == "candidate");
    if (compareActorTextures || fixedThree) renderer.setActorMultiTexture(fixedThree || mode == "candidate");
    dx::Vector camera;
    dx::Rotator rotation;
    float fov = 90.0f;
    if (!world.calcView(camera, rotation, fov)) {
        return 1;
    }
    if (scene == "island") {
        camera = { -4717.8f, 10461.1f, -256.2f };
        rotation = { 853, 57332, 0 };
    } else if (scene == "water") {
        camera = { -4717.8f, 11200.0f, -518.0f };
        rotation = { 3000, 50000, 0 };
    } else if (scene == "00_Intro") {
        camera = { 0.0f, -3040.0f, -84.0f };
        rotation = { -2048, 16384, 0 };
    }
    const int frames = scene == "00_Intro" ? 16 : 1;
    const bool record = mode == "record";
    std::fstream reference(work / (scene + ".rgba"), std::ios::binary | (record ? std::ios::out | std::ios::trunc : std::ios::in));
    if (!reference) {
        return 1;
    }
    std::vector<uint8_t> rgba;
    std::vector<uint8_t> expected(width * height * 4);
    for (int frame = -1; frame < frames; ++frame) {
        // Warm the resources, then render without ticking the world. Move the
        // intro camera across the coplanar reflective floor on successive frames.
        dx::Vector eye = camera;
        if (scene == "00_Intro" && frame > 0) {
            eye.x += static_cast<float>(frame);
        }
        renderer.setTime(1.0);
        renderer.setViewportTime(1.0);
        renderer.beginFrame(width, height);
        renderer.drawScene(world.level, world.actors, eye, rotation, fov, world.player());
        renderer.endFrame();
        if (frame < 0) {
            continue;
        }
        int w = 0;
        int h = 0;
        renderer.readPixels(rgba, w, h);
        if (w != width || h != height || rgba.size() != expected.size() || !renderer.stats().triangles || glGetError() != GL_NO_ERROR) {
            std::fprintf(stderr, "Invalid framebuffer: %s frame %d\n", scene.c_str(), frame);
            return 1;
        }
        if (record) {
            bool hasImage = false;
            for (size_t i = 4; i < rgba.size(); i += 4) {
                if (!std::equal(rgba.begin(), rgba.begin() + 3, rgba.begin() + i)) {
                    hasImage = true;
                    break;
                }
            }
            if (!hasImage || !reference.write(reinterpret_cast<const char*>(rgba.data()), rgba.size())) {
                std::fprintf(stderr, "Empty scene or failed reference write: %s frame %d\n", scene.c_str(), frame);
                return 1;
            }
        } else if (!reference.read(reinterpret_cast<char*>(expected.data()), expected.size()) || expected != rgba) {
            std::fprintf(stderr, "Reference mismatch: %s frame %d\n", scene.c_str(), frame);
            return 1;
        }
    }
    reference.close();
    if (reference.fail()) {
        return 1;
    }
    std::printf("scene=%s mode=%s frames=%d result=PASS\n", scene.c_str(), argv[4], frames);
    return 0;
}
