#include "audio/audio.h"
#include "core/config.h"
#include "core/objects.h"
#include "core/prof_clock.h"
#include "core/url.h"
#include "core/vm.h"
#include "deusex/deusex.h"
#include "engine/actor.h"
#include "engine/canvas_hooks.h"
#include "engine/console.h"
#include "engine/input.h"
#include "engine/props_deusex.h"
#include "engine/resources.h"
#include "engine/rumble_hooks.h"
#include "engine/savegame.h"
#include "engine/world.h"
#include "extension/extension.h"
#include "game/gyro_aim.h"
#include "game/perf_overlay.h"
#include "game/rumble.h"
#include "game/touch_overlay.h"
#ifdef OPENDEX_HAS_DXLAUNCHER
#include "launcher/opende_launcher.h"
#endif
#include "render/lighting.h"
#include "render/scene_renderer.h"

#ifdef OPENDE_PGO_GEN
#include <cerrno>
extern "C" int __llvm_profile_write_file(void);
extern "C" void __llvm_profile_set_filename(const char* Name);
#endif

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <glad/gl.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/html5.h>
#endif
#ifdef __ANDROID__
#include <jni.h>
#include <sys/stat.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {
#ifdef __EMSCRIPTEN__
    constexpr bool browser = true;
#else
    constexpr bool browser = false;
#endif

    uint8_t translateKey(SDL_Keycode key)
    {
        if (key >= SDLK_A && key <= SDLK_Z) {
            return static_cast<uint8_t>(dx::IK_A + (key - SDLK_A));
        }
        if (key >= SDLK_0 && key <= SDLK_9) {
            return static_cast<uint8_t>(dx::IK_0 + (key - SDLK_0));
        }
        if (key >= SDLK_F1 && key <= SDLK_F12) {
            return static_cast<uint8_t>(dx::IK_F1 + (key - SDLK_F1));
        }
        if (key >= SDLK_KP_1 && key <= SDLK_KP_9) {
            return static_cast<uint8_t>(dx::IK_NumPad0 + 1 + (key - SDLK_KP_1));
        }
        switch (key) {
        case SDLK_KP_0:
            return dx::IK_NumPad0;
        case SDLK_BACKSPACE:
            return dx::IK_Backspace;
        case SDLK_TAB:
            return dx::IK_Tab;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
        case SDLK_SELECT:
            return dx::IK_Enter;
        case SDLK_LSHIFT:
        case SDLK_RSHIFT:
            return dx::IK_Shift;
        case SDLK_LCTRL:
        case SDLK_RCTRL:
            return dx::IK_Ctrl;
        case SDLK_LALT:
        case SDLK_RALT:
            return dx::IK_Alt;
        case SDLK_PAUSE:
            return dx::IK_Pause;
        case SDLK_CAPSLOCK:
            return dx::IK_CapsLock;
        case SDLK_ESCAPE:
        case SDLK_AC_BACK:
            return dx::IK_Escape;
        case SDLK_SPACE:
            return dx::IK_Space;
        case SDLK_PAGEUP:
            return dx::IK_PageUp;
        case SDLK_PAGEDOWN:
            return dx::IK_PageDown;
        case SDLK_END:
            return dx::IK_End;
        case SDLK_HOME:
            return dx::IK_Home;
        case SDLK_LEFT:
            return dx::IK_Left;
        case SDLK_UP:
            return dx::IK_Up;
        case SDLK_RIGHT:
            return dx::IK_Right;
        case SDLK_DOWN:
            return dx::IK_Down;
        case SDLK_INSERT:
            return dx::IK_Insert;
        case SDLK_DELETE:
            return dx::IK_Delete;
        case SDLK_KP_MULTIPLY:
            return dx::IK_GreyStar;
        case SDLK_KP_PLUS:
            return dx::IK_GreyPlus;
        case SDLK_KP_MINUS:
            return dx::IK_GreyMinus;
        case SDLK_KP_PERIOD:
            return dx::IK_NumPadPeriod;
        case SDLK_KP_DIVIDE:
            return dx::IK_GreySlash;
        case SDLK_NUMLOCKCLEAR:
            return dx::IK_NumLock;
        case SDLK_SCROLLLOCK:
            return dx::IK_ScrollLock;
        case SDLK_SEMICOLON:
            return dx::IK_Semicolon;
        case SDLK_EQUALS:
            return dx::IK_Equals;
        case SDLK_COMMA:
            return dx::IK_Comma;
        case SDLK_MINUS:
            return dx::IK_Minus;
        case SDLK_PERIOD:
            return dx::IK_Period;
        case SDLK_SLASH:
            return dx::IK_Slash;
        case SDLK_GRAVE:
            return dx::IK_Tilde;
        case SDLK_LEFTBRACKET:
            return dx::IK_LeftBracket;
        case SDLK_BACKSLASH:
            return dx::IK_Backslash;
        case SDLK_RIGHTBRACKET:
            return dx::IK_RightBracket;
        case SDLK_APOSTROPHE:
            return dx::IK_SingleQuote;
        default:
            return dx::IK_None;
        }
    }

    uint8_t translateButton(uint8_t button)
    {
        switch (button) {
        case SDL_BUTTON_LEFT:
            return dx::IK_LeftMouse;
        case SDL_BUTTON_RIGHT:
            return dx::IK_RightMouse;
        case SDL_BUTTON_MIDDLE:
            return dx::IK_MiddleMouse;
        default:
            return dx::IK_None;
        }
    }

    struct Options {
        std::string map;
        std::string screenshot;
        std::string ini;
        std::string userIni;
        std::string mod;
        std::string gameDir;
        std::string launcherFonts;
        int frames = -1;
        int width = 1280;
        int height = 720;
        bool sizeGiven = false;
        bool noLauncher = false;
        std::vector<std::string> commands;
        std::vector<std::pair<int, std::string>> actions;
    };

    Options parseOptions(int argc, char** argv)
    {
        Options options;
        for (int i = 1; i < argc; i++) {
            std::string arg = argv[i];
            if (arg == "--screenshot" && i + 1 < argc) {
                options.screenshot = argv[++i];
            } else if (arg == "--frames" && i + 1 < argc) {
                options.frames = std::atoi(argv[++i]);
            } else if (arg == "--width" && i + 1 < argc) {
                options.width = std::atoi(argv[++i]);
                options.sizeGiven = true;
            } else if (arg == "--height" && i + 1 < argc) {
                options.height = std::atoi(argv[++i]);
                options.sizeGiven = true;
            } else if (arg == "--ini" && i + 1 < argc) {
                options.ini = argv[++i];
            } else if (arg == "--userini" && i + 1 < argc) {
                options.userIni = argv[++i];
            } else if (arg == "--mod" && i + 1 < argc) {
                options.mod = argv[++i];
            } else if (arg == "--game" && i + 1 < argc) {
                options.gameDir = argv[++i];
            } else if (arg == "--launcher-fonts" && i + 1 < argc) {
                options.launcherFonts = argv[++i];
            } else if (arg == "--no-launcher") {
                options.noLauncher = true;
            } else if (arg == "--exec" && i + 1 < argc) {
                options.commands.push_back(argv[++i]);
            } else if (arg == "--at" && i + 1 < argc) {
                std::string spec = argv[++i];
                size_t colon = spec.find(':');
                if (colon != std::string::npos) {
                    options.actions.emplace_back(std::atoi(spec.substr(0, colon).c_str()), spec.substr(colon + 1));
                }
            } else {
                options.map = arg;
            }
        }
        return options;
    }

#ifdef __ANDROID__
    void callOpenDEActivityVoidMethod(const char* methodName)
    {
        JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
        jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
        if (!env || !activity) {
            return;
        }
        jclass cls = env->GetObjectClass(activity);
        if (cls) {
            jmethodID mid = env->GetStaticMethodID(cls, methodName, "()V");
            if (mid) {
                env->CallStaticVoidMethod(cls, mid);
            }
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            env->DeleteLocalRef(cls);
        }
        env->DeleteLocalRef(activity);
    }
#endif

    void saveBmp(const std::string& path, const std::vector<uint8_t>& rgba, int width, int height)
    {
        std::vector<uint8_t> pixels = rgba;
        SDL_Surface* surface = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_ABGR8888, pixels.data(), width * 4);
        SDL_SaveBMP(surface, path.c_str());
        SDL_DestroySurface(surface);
    }

    class Game {
    public:
        Game(SDL_Window* target, const Options& settings)
            : window(target)
            , options(settings)
        {
        }

        ~Game()
        {
            audioWorker.wait();
            rumble.shutdown();
            gyroAim.shutdown();
            closeController();
        }

        std::string videoSection()
        {
            return dx::config::system().get("Engine.Engine", "ViewportManager").value_or("WinDrv.WindowsClient");
        }

        int videoSetting(const char* key, int fallback)
        {
            std::optional<std::string> value = dx::config::system().get(videoSection(), key);
            if (!value) {
                return fallback;
            }
            if (*value == "True" || *value == "true" || *value == "Verdadeiro" || *value == "verdadeiro") {
                return 1;
            }
            if (*value == "False" || *value == "false" || *value == "Falso" || *value == "falso") {
                return 0;
            }
            return std::atoi(value->c_str());
        }

        void saveVideoMode(bool fullscreen, int width, int height)
        {
            dx::Ini& ini = dx::config::system();
            std::string section = videoSection();
            ini.set(section, fullscreen ? "FullscreenViewportX" : "WindowedViewportX", std::to_string(width));
            ini.set(section, fullscreen ? "FullscreenViewportY" : "WindowedViewportY", std::to_string(height));
            ini.set(section, "StartupFullscreen", fullscreen ? "True" : "False");
            ini.save();
        }

        void applyVideoMode(bool fullscreen, int width, int height)
        {
            if (fullscreen && browser) {
                SDL_SetWindowFullscreenMode(window, nullptr);
                SDL_SetWindowFullscreen(window, true);
            } else if (fullscreen) {
                SDL_DisplayID display = SDL_GetDisplayForWindow(window);
                if (!display) {
                    display = SDL_GetPrimaryDisplay();
                }
                SDL_DisplayMode mode {};
                if (SDL_GetClosestFullscreenDisplayMode(display, width, height, 0.0f, true, &mode)) {
                    SDL_SetWindowFullscreenMode(window, &mode);
                } else {
                    SDL_SetWindowFullscreenMode(window, nullptr);
                }
                SDL_SetWindowFullscreen(window, true);
            } else {
                SDL_SetWindowFullscreen(window, false);
                SDL_SetWindowSize(window, width, height);
            }
        }

        std::string availableResolutions()
        {
            SDL_DisplayID display = SDL_GetDisplayForWindow(window);
            if (!display) {
                display = SDL_GetPrimaryDisplay();
            }
            std::vector<std::pair<int, int>> sizes;
            int modeCount = 0;
            if (SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(display, &modeCount)) {
                for (int i = 0; i < modeCount; i++) {
                    if (modes[i] && modes[i]->w >= 800 && modes[i]->h >= 600) {
                        sizes.emplace_back(modes[i]->w, modes[i]->h);
                    }
                }
                SDL_free(modes);
            }
            std::pair<int, int> current;
            SDL_GetWindowSize(window, &current.first, &current.second);
            sizes.push_back(current);
            std::sort(sizes.begin(), sizes.end());
            sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
            while (sizes.size() > 16) {
                sizes.erase(sizes.front() == current ? sizes.begin() + 1 : sizes.begin());
            }
            std::string text;
            for (const auto& [width, height] : sizes) {
                if (!text.empty()) {
                    text += " ";
                }
                text += std::to_string(width) + "x" + std::to_string(height);
            }
            return text;
        }

        float displayFov(float fov, int width, int height)
        {
            int index = std::clamp(videoSetting("FieldOfViewIndex", 3), 0, 12);
            float wanted = 60.0f + 5.0f * static_cast<float>(index);
            float adjusted = fov + (wanted - 75.0f) * std::clamp((fov - 25.0f) / 50.0f, 0.0f, 1.0f);
            float aspect = static_cast<float>(width) / static_cast<float>(height) * 0.75f;
            return std::atan(std::tan(adjusted * dx::Pi / 360.0f) * aspect) * 360.0f / dx::Pi;
        }

        void loadPackageClasses(const std::string& package)
        {
            dx::Linker* linker = dx::objects::loadPackage(dx::Name(package));
            if (!linker) {
                return;
            }
            const dx::Package& file = linker->file();
            for (size_t i = 0; i < file.exports().size(); i++) {
                if (file.exports()[i].classRef == 0) {
                    dx::objects::ensureLoaded(linker->object(static_cast<int32_t>(i + 1)));
                }
            }
            dx::objects::flushLoads();
        }

        dx::UClass* extraGameplayScreen = nullptr;
        dx::UClass* extraGraphicsScreen = nullptr;
        dx::UClass* languageChoiceClass = nullptr;
        bool hasDxControllerMenu = false;

        void setStringProp(dx::UObject* obj, const char* propName, std::string_view utf8, int index = 0)
        {
            if (uint8_t* addr = obj ? obj->propertyAddress(dx::Name(propName), index) : nullptr) {
                *reinterpret_cast<std::string*>(addr) = dx::deusex::utf8ToCp1252(utf8);
            }
        }

        void syncExtraMenusLocalization()
        {
            const bool pt = dx::iequals(dx::config::language(), "ptb");
            if (extraGameplayScreen && extraGameplayScreen->defaultObject) {
                setStringProp(extraGameplayScreen->defaultObject, "Title", pt ? "Opções Extras de Jogo" : "Extra Gameplay Options");
            }
            if (extraGraphicsScreen && extraGraphicsScreen->defaultObject) {
                setStringProp(extraGraphicsScreen->defaultObject, "Title", pt ? "Opções Extras de Vídeo" : "Extra Graphics Options");
            }
            if (dx::UClass* uiWindow = dx::objects::findClass("DeusEx.MenuUIWindow")) {
                if (dx::UObject* uiDef = uiWindow->defaultObject) {
                    for (dx::UClass* extraScreen : { extraGameplayScreen, extraGraphicsScreen }) {
                        if (!extraScreen || !extraScreen->defaultObject) {
                            continue;
                        }
                        for (const char* propName : { "btnLabelOK", "btnLabelCancel", "btnLabelPrevious", "btnLabelResetToDefaults" }) {
                            uint8_t* dst = extraScreen->defaultObject->propertyAddress(dx::Name(propName));
                            uint8_t* src = uiDef->propertyAddress(dx::Name(propName));
                            if (dst && src) {
                                *reinterpret_cast<std::string*>(dst) = *reinterpret_cast<const std::string*>(src);
                            }
                        }
                    }
                }
            }

            struct ChoiceTextSpec {
                const char* classPath;
                const char* actionEn;
                const char* actionPt;
                const char* helpEn;
                const char* helpPt;
                std::vector<const char*> enumEn;
                std::vector<const char*> enumPt;
            };
            static const std::vector<ChoiceTextSpec> specs = {
                { "DeusEx.MenuChoice_Language", "|&Language", "I|&dioma",
                  "Game text, subtitles, menus, and controller interface language. Changes apply immediately.",
                  "Idioma dos textos, legendas, menus e interface do controle. A alteração é aplicada na hora.",
                  { "English", "Português (BR)" }, { "English", "Português (BR)" } },
                { "DeusEx.MenuChoice_PlayerSpeed", "Player Sp|&eed", "Velocidade do |&Jogador",
                  "Player movement speed in percent of normal speed.",
                  "Velocidade de movimento do jogador em porcentagem da velocidade normal.",
                  {}, {} },
                { "DeusEx.MenuChoice_TouchOverlaysEnabled", "|&Touch Overlays", "|&Overlays Touch",
                  "Shows configurable on-screen touch controls when you tap the screen, and hides them immediately when using a controller or keyboard. On + Haptics adds a subtle vibration click on touch buttons.",
                  "Exibe controles virtuais na tela ao tocar e os oculta na hora ao usar controle ou teclado. Lig. + Tátil adiciona vibração sutil nos botões.",
                  { "Off", "On", "On + Haptics" }, { "Desl.", "Lig.", "Lig. + Tátil" } },
                { "DeusEx.MenuChoice_TouchOverlayOpacity", "Touch |&Opacity", "O|&pacidade do Touch",
                  "Transparency of the on-screen touch controls during gameplay.",
                  "Transparência dos controles virtuais na tela durante o jogo.",
                  { "25%", "40%", "55%", "75%", "95%" }, { "25%", "40%", "55%", "75%", "95%" } },
                { "DeusEx.MenuChoice_TouchOverlayScale", "|&Touch Button Size", "|&Tamanho do Touch",
                  "Global size multiplier applied to all on-screen touch buttons.",
                  "Multiplicador global de tamanho aplicado aos botões touch na tela.",
                  { "75%", "100%", "125%", "150%" }, { "75%", "100%", "125%", "150%" } },
                { "DeusEx.MenuChoice_TouchLookSensitivity", "Touch |&Look Speed", "|&Sensib. Câmera Touch",
                  "Camera rotation speed when dragging the right side of the screen.",
                  "Velocidade de rotação da câmera ao arrastar o dedo na tela.",
                  { "0.5x", "0.75x", "1.0x", "1.5x", "2.0x" }, { "0.5x", "0.75x", "1.0x", "1.5x", "2.0x" } },
                { "DeusEx.MenuChoice_TouchLayout", "Customize Touch |&Layout", "Editar |&Layout Touch",
                  "Opens the visual Touch Layout Editor to move, resize, show, or hide each on-screen control.",
                  "Abre o Editor de Layout Touch para mover, redimensionar, mostrar ou ocultar cada botão.",
                  { "Open Editor", "Open Editor" }, { "Abrir Editor", "Abrir Editor" } },
                { "DeusEx.MenuChoice_TouchCompassAction", "Compass |&Tap Action", "Toque na |&Bússola",
                  "Chooses which screen opens when tapping the HUD compass.",
                  "Define qual tela abre ao tocar na bússola do HUD.",
                  { "Goals / Notes", "Images" }, { "Objetivos / Notas", "Imagens" } },
                { "DeusEx.MenuChoice_TouchSmartContext", "|&Smart Touch Controls", "Touch |&Inteligente",
                  "Automatically shows or hides context-specific touch buttons (Scope, Laser, Reload, Drop/Throw) and highlights Use on interactive targets.",
                  "Exibe ou oculta automaticamente botões conforme o contexto (Mira, Laser, Recarregar, Soltar/Jogar) e destaca Usar em alvos interativos.",
                  { "Off", "On" }, { "Desl.", "Lig." } },
                { "DeusEx.MenuChoice_TouchHaptics", "Touch Button |&Haptics", "Toque Tátil |&Touch",
                  "Adds a subtle vibration click when pressing on-screen touch buttons.",
                  "Adiciona uma vibração sutil ao pressionar os botões touch na tela.",
                  { "Off", "On" }, { "Desl.", "Lig." } },
                { "DeusEx.MenuChoice_RumbleStrength", "|&Vibration / Rumble", "|&Vibração (Rumble)",
                  "Tactile vibration intensity for weapons, explosions, damage, impacts, and tools.",
                  "Intensidade da vibração tátil para armas, explosões, dano, quedas e ferramentas.",
                  { "Off", "Low (40%)", "Medium (75%)", "High (100%)" }, { "Desl.", "Suave (40%)", "Médio (75%)", "Forte (100%)" } },
                { "DeusEx.MenuChoice_RumbleTarget", "Rumble |&Output", "|&Saída da Vibração",
                  "Chooses where vibration plays. Auto uses controller rumble when available and falls back to the device vibrator.",
                  "Escolhe onde a vibração toca. Auto usa o controle quando disponível e o vibrador do aparelho como alternativa.",
                  { "Auto", "Gamepad Only", "Device Only", "Both" }, { "Auto", "Só Controle", "Só Aparelho", "Ambos" } },
                { "DeusEx.MenuChoice_GyroAimMode", "|&Gyroscope Aim", "Mira |&Giroscópio",
                  "Enables camera aiming with the device or controller gyroscope. Aim / Scope activates gyro while scoping or firing.",
                  "Ativa a mira por movimento usando o giroscópio do aparelho ou controle. Ao Mirar ativa só com mira ou disparo.",
                  { "Off", "Always On", "Aim / Scope" }, { "Desl.", "Sempre Lig.", "Ao Mirar" } },
                { "DeusEx.MenuChoice_GyroSensitivity", "Gyro |&Sensitivity", "|&Sensib. Giroscópio",
                  "Camera rotation speed from gyroscope motion.",
                  "Velocidade de rotação da câmera pelo giroscópio.",
                  { "0.5x", "0.75x", "1.0x", "1.5x", "2.0x", "3.0x" }, { "0.5x", "0.75x", "1.0x", "1.5x", "2.0x", "3.0x" } },
                { "DeusEx.MenuChoice_GyroAxisMode", "Gyro |&Yaw Axis", "|&Eixo Horiz. Gyro",
                  "Chooses horizontal turning motion. Auto uses gravity so turning works smoothly regardless of how tilted you hold the device.",
                  "Escolhe o movimento horizontal. Auto usa gravidade para girar naturalmente independente da inclinação do aparelho.",
                  { "Auto (Gravity)", "Yaw (Turn)", "Roll (Steer)" }, { "Auto (Gravid.)", "Girar (Yaw)", "Volante (Roll)" } },
                { "DeusEx.MenuChoice_GyroInvertY", "|&Invert Gyro Y", "|&Inverter Y Gyro",
                  "Inverts vertical pitch direction for gyroscope aiming.",
                  "Inverte o eixo vertical da mira por giroscópio.",
                  { "Off", "On" }, { "Desl.", "Lig." } },
                { "DeusEx.MenuChoice_FieldOfView", "Field of |&View", "Campo de |&Visão",
                  "Horizontal field of view on a 4:3 screen. Wider screens show more at the sides.",
                  "Campo de visão horizontal em tela 4:3. Telas mais largas mostram mais nas laterais.",
                  {}, {} },
                { "DeusEx.MenuChoice_Anisotropy", "|&Anisotropic Filtering", "Filtragem |&Anisotrópica",
                  "Sharpens textures seen at a steep angle, such as floors in the distance.",
                  "Deixa texturas vistas em ângulos inclinados mais nítidas, como pisos à distância.",
                  { "Off", "2x", "4x", "8x", "16x" }, { "Desl.", "2x", "4x", "8x", "16x" } },
                { "DeusEx.MenuChoice_Trilinear", "|&Trilinear Filtering", "Filtragem |&Trilinear",
                  "Blends between texture detail levels to remove visible bands on floors and walls.",
                  "Suaviza a transição entre níveis de detalhe para remover faixas visíveis em pisos e paredes.",
                  { "Off", "On" }, { "Desl.", "Lig." } },
                { "DeusEx.MenuChoice_Multisampling", "Multi|&sample AA", "Anti-Aliasing |&MSAA",
                  "Smooths the edges of world geometry. Higher values cost more performance.",
                  "Suaviza as bordas da geometria do cenário. Valores mais altos reduzem o desempenho.",
                  { "Off", "2x", "4x", "8x" }, { "Desl.", "2x", "4x", "8x" } },
                { "DeusEx.MenuChoice_FXAA", "|&FXAA", "|&FXAA",
                  "Fast edge smoothing of the 3D view that also covers masked textures such as fences.",
                  "Suavização rápida de bordas na visão 3D que também cobre texturas vazadas, como grades.",
                  { "Off", "On" }, { "Desl.", "Lig." } },
                { "DeusEx.MenuChoice_SmoothLighting", "Smooth |&Lighting", "Iluminação |&Suave",
                  "Filters lightmaps with a bicubic filter to soften blocky shadow edges.",
                  "Aplica filtro bicúbico nos mapas de luz para suavizar bordas quadradas de sombras.",
                  { "Off", "On" }, { "Desl.", "Lig." } },
                { "DeusEx.MenuChoice_DetailDistance", "|&Detail Distance", "Distância de |&Detalhe",
                  "How far away detail textures stay visible. Normal matches the original game.",
                  "Até que distância as texturas de detalhe ficam visíveis. Normal corresponde ao jogo original.",
                  { "Normal", "Far", "Very Far" }, { "Normal", "Longe", "Muito Longe" } },
                { "DeusEx.MenuChoice_VSync", "|&Vertical Sync", "Sincronização |&Vertical",
                  "Waits for the display refresh. Adaptive skips the wait when a frame is late.",
                  "Aguarda a atualização da tela. Adaptativo evita a espera quando um quadro atrasa.",
                  { "Off", "On", "Adaptive" }, { "Desl.", "Lig.", "Adaptativo" } },
                { "DeusEx.MenuChoice_FrameRateLimit", "Frame Rate L|&imit", "L|&imite de Quadros",
                  "Caps the frame rate to save power and reduce heat.",
                  "Limita a taxa de quadros para economizar bateria e reduzir o aquecimento.",
                  { "Off", "30", "60", "75", "120", "144", "165", "240" }, { "Desl.", "30", "60", "75", "120", "144", "165", "240" } },
                { "DeusEx.MenuChoice_LimitTextureAnimation", "Limit Texture A|&nimation", "Limitar Anim. |&Textura",
                  "Keeps water and fire textures at 60 updates per second. Off matches the original game.",
                  "Mantém texturas de água e fogo a 60 atualizações por segundo. Desligado segue o original.",
                  { "Off", "On" }, { "Desl.", "Lig." } },
                { "DeusEx.MenuChoice_AmbientOcclusion", "Ambient |&Occlusion", "Oclusão de |&Ambiente",
                  "Adds soft contact shadows under characters and objects. Higher levels are smoother and cost more performance. Off matches the original game.",
                  "Adiciona sombras suaves de contato sob personagens e objetos. Níveis maiores reduzem o desempenho.",
                  { "Off", "Low", "Medium", "High" }, { "Desl.", "Baixo", "Médio", "Alto" } },
                { "DeusEx.MenuChoice_UIScale", "|&UI Scale", "Escala da |&Interface",
                  "Size of menus and the HUD. Auto keeps the whole interface on screen. Larger scales can push long conversations and some menus off the screen.",
                  "Tamanho dos menus e do HUD. Auto mantém toda a interface na tela.",
                  { "Auto", "1x", "2x", "3x", "4x" }, { "Auto", "1x", "2x", "3x", "4x" } },
                { "DeusEx.MenuChoice_PerformanceHUD", "Performance |&HUD", "HUD de |&Desempenho",
                  "Shows an on-screen FPS counter, frame time graph, and real-time CPU/GPU render stats.",
                  "Exibe contador de FPS, gráfico de frame time e estatísticas de CPU/GPU em tempo real na tela.",
                  { "Off", "Compact", "Full Debug" }, { "Desl.", "Compacto", "Debug Completo" } },
            };

            for (const ChoiceTextSpec& spec : specs) {
                dx::UClass* cls = dx::objects::findClass(spec.classPath);
                if (!cls || !cls->defaultObject) {
                    continue;
                }
                dx::UObject* def = cls->defaultObject;
                setStringProp(def, "actionText", pt ? spec.actionPt : spec.actionEn);
                setStringProp(def, "helpText", pt ? spec.helpPt : spec.helpEn);
                const auto& enums = pt ? spec.enumPt : spec.enumEn;
                for (size_t i = 0; i < enums.size(); i++) {
                    setStringProp(def, "enumText", enums[i], static_cast<int>(i));
                }
            }
            if (dx::UClass* choiceBase = dx::objects::findClass("DeusEx.MenuUIChoice"); choiceBase && choiceBase->defaultObject) {
                setStringProp(choiceBase->defaultObject, "FalseTrue", "False", 0);
                setStringProp(choiceBase->defaultObject, "FalseTrue", "True", 1);
            }
        }

        dx::UClass* createExtraOptionsScreen(const char* name, const char* title)
        {
            dx::UClass* screen = dx::objects::createSubclass(dx::objects::findClass("DeusEx.MenuScreenOptions"), dx::Name(name));
            dx::UObject* defaults = screen->defaultObject;
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("Title"))) = title;
            for (int i = 0; i < screen->findProperty(dx::Name("choices"))->arrayDim; i++) {
                *reinterpret_cast<dx::UObject**>(defaults->propertyAddress(dx::Name("choices"), i)) = nullptr;
            }
            return screen;
        }

        dx::UClass* addChoice(dx::UClass* screen, int index, const char* parentPath, const char* name, const char* action, const char* help, const char* key, const std::vector<const char*>& values, int fallback, const std::string& seed)
        {
            dx::UClass* choice = dx::objects::createSubclass(dx::objects::findClass(parentPath), dx::Name(name));
            dx::UObject* defaults = choice->defaultObject;
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("actionText"))) = action;
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("helpText"))) = help;
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("configSetting"))) = key[0] ? (std::string("ini:Engine.Engine.ViewportManager ") + key) : std::string();
            *reinterpret_cast<int32_t*>(defaults->propertyAddress(dx::Name("defaultValue"))) = fallback;
            *reinterpret_cast<int32_t*>(defaults->propertyAddress(dx::Name("defaultInfoWidth"))) = 88;
            *reinterpret_cast<int32_t*>(defaults->propertyAddress(dx::Name("defaultInfoPosX"))) = 270;
            for (size_t i = 0; i < 40; i++) {
                *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("enumText"), static_cast<int32_t>(i))) = i < values.size() ? values[i] : "";
            }
            *reinterpret_cast<dx::UObject**>(screen->defaultObject->propertyAddress(dx::Name("choices"), index)) = choice;
            if (key[0] && !dx::config::system().get(videoSection(), key)) {
                dx::config::system().set(videoSection(), key, seed);
            }
            return choice;
        }

        void addEnumChoice(dx::UClass* screen, int index, const char* name, const char* action, const char* help, const char* key, const std::vector<const char*>& values, int fallback)
        {
            addChoice(screen, index, "DeusEx.MenuUIChoiceEnum", name, action, help, key, values, fallback, std::to_string(fallback));
        }

        void addSwitchChoice(dx::UClass* screen, int index, const char* name, const char* action, const char* help, const char* key, bool fallback)
        {
            addChoice(screen, index, "DeusEx.MenuChoice_DetailTextures", name, action, help, key, { "Off", "On" }, fallback ? 1 : 0, fallback ? "True" : "False");
        }

        void applyLiveLanguageChange(std::string_view newLanguage)
        {
            dx::config::setLanguage(newLanguage);
            dx::deusex::reloadWorldLocalization(world.get());
            syncExtraMenusLocalization();
            dx::UObject* settings = dx::objects::findClass("DeusEx.MenuSettings")->defaultObject;
            if (hasDxControllerMenu) {
                dx::deusex::refreshControllerSettingsMenu(settings, extraGameplayScreen, extraGraphicsScreen);
            } else if (settings) {
                const bool pt = dx::iequals(dx::config::language(), "ptb");
                setStringProp(settings, "ButtonNames", pt ? "Jogabilidade Extra" : "Extra Gameplay", 3);
                setStringProp(settings, "ButtonNames", pt ? "Gráficos Extras" : "Extra Graphics", 5);
            }
            dx::deusex::refreshOpenMenus();
        }

        void addExtraOptions()
        {
            hasDxControllerMenu = dx::objects::findClass("DXController.ControllerConsole") != nullptr;
            dx::UClass* gameplay = createExtraOptionsScreen("MenuScreenExtraGameplayOptions", "Extra Gameplay Options");
            dx::UClass* screen = createExtraOptionsScreen("MenuScreenExtraGraphicsOptions", "Extra Graphics Options");
            extraGameplayScreen = gameplay;
            extraGraphicsScreen = screen;
            std::string trilinearStr = dx::config::system().get("OpenGLDrv.OpenGLRenderDevice", "UseTrilinear").value_or("False");
            bool trilinear = trilinearStr == "True" || trilinearStr == "true" || trilinearStr == "Verdadeiro" || trilinearStr == "verdadeiro";
            addEnumChoice(screen, 0, "MenuChoice_Anisotropy", "|&Anisotropic Filtering", "Sharpens textures seen at a steep angle, such as floors in the distance.", "Anisotropy", { "Off", "2x", "4x", "8x", "16x" }, 0);
            addSwitchChoice(screen, 1, "MenuChoice_Trilinear", "|&Trilinear Filtering", "Blends between texture detail levels to remove visible bands on floors and walls.", "UseTrilinear", trilinear);
            addEnumChoice(screen, 2, "MenuChoice_Multisampling", "Multi|&sample AA", "Smooths the edges of world geometry. Higher values cost more performance.", "Multisampling", { "Off", "2x", "4x", "8x" }, 0);
            addSwitchChoice(screen, 3, "MenuChoice_FXAA", "|&FXAA", "Fast edge smoothing of the 3D view that also covers masked textures such as fences.", "FXAA", false);
            addSwitchChoice(screen, 4, "MenuChoice_SmoothLighting", "Smooth |&Lighting", "Filters lightmaps with a bicubic filter to soften blocky shadow edges.", "SmoothLightmaps", false);
            addEnumChoice(screen, 5, "MenuChoice_DetailDistance", "|&Detail Distance", "How far away detail textures stay visible. Normal matches the original game.", "DetailDistance", { "Normal", "Far", "Very Far" }, 0);
            int next = 6;
            if (!browser) {
                addEnumChoice(screen, 6, "MenuChoice_VSync", "|&Vertical Sync", "Waits for the display refresh. Adaptive skips the wait when a frame is late.", "VSync", { "Off", "On", "Adaptive" }, 1);
                addEnumChoice(screen, 7, "MenuChoice_FrameRateLimit", "Frame Rate L|&imit", "Caps the frame rate to save power and reduce heat.", "FrameRateLimit", { "Off", "30", "60", "75", "120", "144", "165", "240" }, 0);
                next = 8;
            }
            addSwitchChoice(screen, next, "MenuChoice_LimitTextureAnimation", "Limit Texture A|&nimation", "Keeps water and fire textures at 60 updates per second. Off matches the original game.", "LimitTextureAnimation", true);
            addEnumChoice(screen, next + 1, "MenuChoice_AmbientOcclusion", "Ambient |&Occlusion", "Adds soft contact shadows under characters and objects. Higher levels are smoother and cost more performance. Off matches the original game.", "AmbientOcclusion", { "Off", "Low", "Medium", "High" }, 0);
            addEnumChoice(screen, next + 2, "MenuChoice_UIScale", "|&UI Scale", "Size of menus and the HUD. Auto keeps the whole interface on screen. Larger scales can push long conversations and some menus off the screen.", "UIScale", { "Auto", "1x", "1.25x", "1.5x", "1.75x", "2x", "2.25x", "2.5x", "2.75x", "3x", "3.5x", "4x" }, 0);
            addEnumChoice(screen, next + 3, "MenuChoice_PerformanceHUD", "Performance |&HUD", "Shows an on-screen FPS counter, frame time graph, and real-time CPU/GPU render stats.", "PerformanceHUD", { "Off", "Compact", "Full Debug" }, 0);
            dx::UObject* graphicsDefaults = screen->defaultObject;
            int gap = *reinterpret_cast<int32_t*>(graphicsDefaults->propertyAddress(dx::Name("choiceVerticalGap")));
            int sliderRow = *reinterpret_cast<int32_t*>(graphicsDefaults->propertyAddress(dx::Name("choiceStartY"))) + 8 * gap;
            int32_t& clientHeight = *reinterpret_cast<int32_t*>(graphicsDefaults->propertyAddress(dx::Name("ClientHeight")));
            int extraRows = browser ? 1 : 3;
            dx::deusex::spliceMenuBackground(graphicsDefaults, clientHeight, *reinterpret_cast<int32_t*>(graphicsDefaults->propertyAddress(dx::Name("textureRows"))) * 256);
            dx::deusex::spliceMenuBackground(graphicsDefaults, sliderRow, sliderRow + gap);
            dx::deusex::spliceMenuBackground(graphicsDefaults, sliderRow, sliderRow - gap);
            for (int i = 0; i < extraRows; i++) {
                dx::deusex::spliceMenuBackground(graphicsDefaults, sliderRow + gap, sliderRow);
            }
            clientHeight += extraRows * gap;
            *reinterpret_cast<int32_t*>(graphicsDefaults->propertyAddress(dx::Name("helpPosY"))) += extraRows * gap;

            languageChoiceClass = addChoice(
                gameplay, 0, "DeusEx.MenuUIChoiceEnum", "MenuChoice_Language", "|&Language",
                "Game text, subtitles, menus, and controller interface language. Changes apply immediately.",
                "", { "English", "Português (BR)" }, 0, "0");
            if (languageChoiceClass && languageChoiceClass->defaultObject) {
                *reinterpret_cast<int32_t*>(languageChoiceClass->defaultObject->propertyAddress(dx::Name("defaultInfoWidth"))) = 140;
            }
            dx::deusex::configureLanguageChoice(languageChoiceClass, [this](std::string_view lang) {
                applyLiveLanguageChange(lang);
            });
            addPlayerSpeedChoice(gameplay, 1);
#ifdef __ANDROID__
            constexpr bool defaultTouchOverlays = true;
#else
            constexpr bool defaultTouchOverlays = false;
#endif
            dx::UClass* touchEnabledChoice = addChoice(
                gameplay, 2, "DeusEx.MenuUIChoiceEnum", "MenuChoice_TouchOverlaysEnabled", "|&Touch Overlays",
                "Shows configurable on-screen touch controls when you tap the screen, and hides them immediately when using a controller or keyboard. On + Haptics adds a subtle vibration click on touch buttons.",
                "TouchOverlaysEnabled", { "Off", "On", "On + Haptics" }, defaultTouchOverlays ? 1 : 0, defaultTouchOverlays ? "1" : "0");
            if (touchEnabledChoice && touchEnabledChoice->defaultObject) {
                *reinterpret_cast<int32_t*>(touchEnabledChoice->defaultObject->propertyAddress(dx::Name("defaultInfoWidth"))) = 140;
            }
            addEnumChoice(gameplay, 3, "MenuChoice_TouchOverlayOpacity", "Touch |&Opacity",
                "Transparency of the on-screen touch controls during gameplay.",
                "TouchOverlayOpacity", { "25%", "40%", "55%", "75%", "95%" }, 2);
            addEnumChoice(gameplay, 4, "MenuChoice_TouchOverlayScale", "|&Touch Button Size",
                "Global size multiplier applied to all on-screen touch buttons.",
                "TouchOverlayScale", { "75%", "100%", "125%", "150%" }, 1);
            addEnumChoice(gameplay, 5, "MenuChoice_TouchLookSensitivity", "Touch |&Look Speed",
                "Camera rotation speed when dragging the right side of the screen.",
                "TouchLookSensitivity", { "0.5x", "0.75x", "1.0x", "1.5x", "2.0x" }, 2);
            touchEditorChoiceClass = addChoice(
                gameplay, 6, "DeusEx.MenuUIChoiceEnum", "MenuChoice_TouchLayout", "Customize Touch |&Layout",
                "Opens the visual Touch Layout Editor to move, resize, show, or hide each on-screen control.",
                "", { "Open Editor", "Open Editor" }, 0, "0");
            if (touchEditorChoiceClass && touchEditorChoiceClass->defaultObject) {
                *reinterpret_cast<int32_t*>(touchEditorChoiceClass->defaultObject->propertyAddress(dx::Name("defaultInfoWidth"))) = 140;
            }
            dx::deusex::configureTouchEditorChoice(touchEditorChoiceClass, [this]() {
                touchOverlay.openEditor();
            });
            dx::UClass* compassTouchChoice = addChoice(
                gameplay, 7, "DeusEx.MenuUIChoiceEnum", "MenuChoice_TouchCompassAction", "Compass |&Tap Action",
                "Chooses which screen opens when tapping the HUD compass.",
                "TouchCompassAction", { "Goals / Notes", "Images" }, 0, "0");
            if (compassTouchChoice && compassTouchChoice->defaultObject) {
                *reinterpret_cast<int32_t*>(compassTouchChoice->defaultObject->propertyAddress(dx::Name("defaultInfoWidth"))) = 140;
            }
            addEnumChoice(gameplay, 8, "MenuChoice_TouchSmartContext", "|&Smart Touch Controls",
                "Automatically shows or hides context-specific touch buttons (Scope, Laser, Reload, Drop/Throw) and highlights Use on interactive targets.",
                "TouchSmartContext", { "Off", "On" }, 1);
            addFixVanillaBugsChoice(gameplay, 9);
            dx::UClass* gyroModeChoice = addChoice(
                gameplay, 10, "DeusEx.MenuUIChoiceEnum", "MenuChoice_GyroAimMode", "|&Gyroscope Aim",
                "Enables camera aiming with the device or controller gyroscope. Aim / Scope activates gyro while scoping or firing.",
                "GyroAimMode", { "Off", "Always On", "Aim / Scope" }, 0, "0");
            if (gyroModeChoice && gyroModeChoice->defaultObject) {
                *reinterpret_cast<int32_t*>(gyroModeChoice->defaultObject->propertyAddress(dx::Name("defaultInfoWidth"))) = 140;
            }
            addEnumChoice(gameplay, 11, "MenuChoice_GyroSensitivity", "Gyro |&Sensitivity",
                "Camera rotation speed from gyroscope motion.",
                "GyroSensitivity", { "0.5x", "0.75x", "1.0x", "1.5x", "2.0x", "3.0x" }, 2);
            dx::UClass* gyroAxisChoice = addChoice(
                gameplay, 12, "DeusEx.MenuUIChoiceEnum", "MenuChoice_GyroAxisMode", "Gyro |&Yaw Axis",
                "Chooses horizontal turning motion. Auto uses gravity so turning works smoothly regardless of how tilted you hold the device.",
                "GyroAxisMode", { "Auto (Gravity)", "Yaw (Turn)", "Roll (Steer)" }, 0, "0");
            if (gyroAxisChoice && gyroAxisChoice->defaultObject) {
                *reinterpret_cast<int32_t*>(gyroAxisChoice->defaultObject->propertyAddress(dx::Name("defaultInfoWidth"))) = 140;
            }

            dx::UObject* gameplayDefaults = gameplay->defaultObject;
            int gameplayGap = *reinterpret_cast<int32_t*>(gameplayDefaults->propertyAddress(dx::Name("choiceVerticalGap")));
            int gameplaySliderRow = *reinterpret_cast<int32_t*>(gameplayDefaults->propertyAddress(dx::Name("choiceStartY"))) + 8 * gameplayGap;
            int32_t& gameplayClientHeight = *reinterpret_cast<int32_t*>(gameplayDefaults->propertyAddress(dx::Name("ClientHeight")));
            constexpr int gameplayExtraRows = 4;
            dx::deusex::spliceMenuBackground(gameplayDefaults, gameplayClientHeight, *reinterpret_cast<int32_t*>(gameplayDefaults->propertyAddress(dx::Name("textureRows"))) * 256);
            dx::deusex::spliceMenuBackground(gameplayDefaults, gameplaySliderRow, gameplaySliderRow + gameplayGap);
            dx::deusex::spliceMenuBackground(gameplayDefaults, gameplaySliderRow, gameplaySliderRow - gameplayGap);
            for (int i = 0; i < gameplayExtraRows; i++) {
                dx::deusex::spliceMenuBackground(gameplayDefaults, gameplaySliderRow + gameplayGap, gameplaySliderRow);
            }
            gameplayClientHeight += gameplayExtraRows * gameplayGap;
            *reinterpret_cast<int32_t*>(gameplayDefaults->propertyAddress(dx::Name("helpPosY"))) += gameplayExtraRows * gameplayGap;

            // Add Vibration / Rumble options directly to Settings -> Controls (plenty of spare slots & height).
            if (dx::UClass* controlsScreen = dx::objects::findClass("DeusEx.MenuScreenControls"); controlsScreen && controlsScreen->defaultObject) {
                dx::UObject* ctrlDef = controlsScreen->defaultObject;
                dx::UProperty* choicesProp = controlsScreen->findProperty(dx::Name("choices"));
                int firstFree = -1;
                if (choicesProp) {
                    for (int i = 0; i < choicesProp->arrayDim; ++i) {
                        if (*reinterpret_cast<dx::UObject**>(ctrlDef->propertyAddress(dx::Name("choices"), i)) == nullptr) {
                            firstFree = i;
                            break;
                        }
                    }
                }
                if (firstFree >= 0 && choicesProp && firstFree + 2 < choicesProp->arrayDim) {
                    dx::UClass* rumbleStrengthChoice = addChoice(
                        controlsScreen, firstFree, "DeusEx.MenuUIChoiceEnum", "MenuChoice_RumbleStrength", "|&Vibration / Rumble",
                        "Tactile vibration intensity for weapons, explosions, damage, impacts, and tools.",
                        "RumbleStrength", { "Off", "Low (40%)", "Medium (75%)", "High (100%)" }, 2, "2");
                    if (rumbleStrengthChoice && rumbleStrengthChoice->defaultObject) {
                        *reinterpret_cast<int32_t*>(rumbleStrengthChoice->defaultObject->propertyAddress(dx::Name("defaultInfoWidth"))) = 140;
                    }
                    dx::UClass* rumbleTargetChoice = addChoice(
                        controlsScreen, firstFree + 1, "DeusEx.MenuUIChoiceEnum", "MenuChoice_RumbleTarget", "Rumble |&Output",
                        "Chooses where vibration plays. Auto uses controller rumble when available and falls back to the device vibrator.",
                        "RumbleTarget", { "Auto", "Gamepad Only", "Device Only", "Both" }, 0, "0");
                    if (rumbleTargetChoice && rumbleTargetChoice->defaultObject) {
                        *reinterpret_cast<int32_t*>(rumbleTargetChoice->defaultObject->propertyAddress(dx::Name("defaultInfoWidth"))) = 140;
                    }
                    addEnumChoice(controlsScreen, firstFree + 2, "MenuChoice_GyroInvertY", "|&Invert Gyro Y",
                        "Inverts vertical pitch direction for gyroscope aiming.",
                        "GyroInvertY", { "Off", "On" }, 0);
                    int ctrlGap = *reinterpret_cast<int32_t*>(ctrlDef->propertyAddress(dx::Name("choiceVerticalGap")));
                    int ctrlStartY = *reinterpret_cast<int32_t*>(ctrlDef->propertyAddress(dx::Name("choiceStartY")));
                    int32_t& ctrlClientHeight = *reinterpret_cast<int32_t*>(ctrlDef->propertyAddress(dx::Name("ClientHeight")));
                    int spliceY = ctrlStartY + std::max(1, firstFree - 1) * ctrlGap;
                    for (int i = 0; i < 3; ++i) {
                        dx::deusex::spliceMenuBackground(ctrlDef, spliceY + ctrlGap, spliceY);
                    }
                    ctrlClientHeight += 3 * ctrlGap;
                    *reinterpret_cast<int32_t*>(ctrlDef->propertyAddress(dx::Name("helpPosY"))) += 3 * ctrlGap;
                }
            }

            syncExtraMenusLocalization();
            if (hasDxControllerMenu) {
                dx::UObject* settings = dx::objects::findClass("DeusEx.MenuSettings")->defaultObject;
                dx::deusex::configureControllerSettingsMenu(settings, gameplay, screen);
            } else {
                const bool pt = dx::iequals(dx::config::language(), "ptb");
                dx::UClass* settingsClass = dx::objects::findClass("DeusEx.MenuSettings");
                std::vector<dx::UClass*> menus;
                for (dx::UObject* object : dx::objects::all()) {
                    dx::UClass* cls = dx::cast<dx::UClass>(object);
                    if (cls && cls->defaultObject && cls->isChildOf(settingsClass)) {
                        menus.push_back(cls);
                    }
                }
                for (dx::UClass* menu : menus) {
                    dx::deusex::insertMenuButton(menu->defaultObject, 3, dx::deusex::utf8ToCp1252(pt ? "Jogabilidade Extra" : "Extra Gameplay"), gameplay);
                    dx::deusex::insertMenuButton(menu->defaultObject, 5, dx::deusex::utf8ToCp1252(pt ? "Gráficos Extras" : "Extra Graphics"), screen);
                }
            }
        }

        void addPlayerSpeedChoice(dx::UClass* screen, int index)
        {
            dx::UClass* choice = dx::objects::createSubclass(dx::objects::findClass("DeusEx.MenuUIChoiceSlider"), dx::Name("MenuChoice_PlayerSpeed"));
            *reinterpret_cast<dx::UObject**>(screen->defaultObject->propertyAddress(dx::Name("choices"), index)) = choice;
            dx::UObject* defaults = choice->defaultObject;
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("actionText"))) = "Player Sp|&eed";
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("helpText"))) = "Player movement speed in percent of normal speed.";
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("configSetting"))) = "ini:Engine.Engine.GameEngine PlayerSpeed";
            *reinterpret_cast<int32_t*>(defaults->propertyAddress(dx::Name("numTicks"))) = 16;
            *reinterpret_cast<float*>(defaults->propertyAddress(dx::Name("startValue"))) = 50.0f;
            *reinterpret_cast<float*>(defaults->propertyAddress(dx::Name("endValue"))) = 200.0f;
            *reinterpret_cast<float*>(defaults->propertyAddress(dx::Name("defaultValue"))) = 100.0f;
            std::string section = dx::config::system().get("Engine.Engine", "GameEngine").value_or("DeusEx.DeusExGameEngine");
            if (!dx::config::system().get(section, "PlayerSpeed")) {
                dx::config::system().set(section, "PlayerSpeed", "100");
            }
        }

        void addFixVanillaBugsChoice(dx::UClass* screen, int index)
        {
            dx::UClass* choice = dx::objects::createSubclass(dx::objects::findClass("DeusEx.MenuChoice_DetailTextures"), dx::Name("MenuChoice_FixVanillaBugs"));
            *reinterpret_cast<dx::UObject**>(screen->defaultObject->propertyAddress(dx::Name("choices"), index)) = choice;
            dx::UObject* defaults = choice->defaultObject;
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("actionText"))) = "Fix |&Vanilla Bugs";
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("helpText"))) = "Fixes bugs of the original game, such as stunned or gassed enemies attacking as soon as they are hit. Off matches the original game.";
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("configSetting"))) = "ini:Engine.Engine.GameEngine FixVanillaBugs";
            *reinterpret_cast<int32_t*>(defaults->propertyAddress(dx::Name("defaultValue"))) = 1;
            std::string section = dx::config::system().get("Engine.Engine", "GameEngine").value_or("DeusEx.DeusExGameEngine");
            if (!dx::config::system().get(section, "FixVanillaBugs")) {
                dx::config::system().set(section, "FixVanillaBugs", "True");
            }
        }

        void applyPlayerSpeed()
        {
            std::string section = dx::config::system().get("Engine.Engine", "GameEngine").value_or("DeusEx.DeusExGameEngine");
            float speed = static_cast<float>(std::atof(dx::config::system().get(section, "PlayerSpeed").value_or("100").c_str())) / 100.0f;
            if (speed == appliedPlayerSpeed) {
                return;
            }
            appliedPlayerSpeed = speed;
            dx::UClass* playerPawn = dx::objects::findClass("Engine.PlayerPawn");
            for (dx::UObject* object : dx::objects::all()) {
                dx::UClass* cls = dx::cast<dx::UClass>(object);
                if (!cls || !cls->defaultObject || !cls->isChildOf(playerPawn)) {
                    continue;
                }
                float* ground = reinterpret_cast<float*>(cls->defaultObject->propertyAddress(dx::Name("GroundSpeed")));
                float* water = reinterpret_cast<float*>(cls->defaultObject->propertyAddress(dx::Name("WaterSpeed")));
                const std::pair<float, float>& base = basePlayerSpeeds.try_emplace(cls, *ground, *water).first->second;
                *ground = base.first * speed;
                *water = base.second * speed;
            }
        }

        void applyRenderOptions()
        {
            dx::RenderOptions render;
            render.anisotropy = static_cast<float>(1 << std::clamp(videoSetting("Anisotropy", 0), 0, 4));
            render.trilinear = videoSetting("UseTrilinear", 0) != 0;
            int multisample = std::clamp(videoSetting("Multisampling", 0), 0, 3);
            render.multisample = multisample > 0 ? 1 << multisample : 0;
            render.fxaa = videoSetting("FXAA", 0) != 0;
            render.smoothLightmaps = videoSetting("SmoothLightmaps", 0) != 0;
            const float detailDistances[] = { 380.0f, 1024.0f, 2048.0f };
            render.detailDistance = detailDistances[std::clamp(videoSetting("DetailDistance", 0), 0, 2)];
#ifdef __ANDROID__
            render.textureRate = videoSetting("LimitTextureAnimation", 1) != 0 ? 12.0f : 0.0f;
#else
            render.textureRate = videoSetting("LimitTextureAnimation", 1) != 0 ? 60.0f : 0.0f;
#endif
            render.ambientOcclusion = static_cast<dx::OcclusionQuality>(std::clamp(videoSetting("AmbientOcclusion", 0), 0, 3));
            renderer->setOptions(render);
            constexpr float kUIScaleValues[] = { 0.0f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.25f, 2.5f, 2.75f, 3.0f, 3.5f, 4.0f };
            dx::extension::setUIScale(kUIScaleValues[std::clamp(videoSetting("UIScale", 0), 0, 11)]);
            perfOverlay.setMode(static_cast<game::PerfOverlayMode>(std::clamp(videoSetting("PerformanceHUD", 0), 0, 2)));
            applyTouchOptions();
            applyGyroOptions();
            applyRumbleOptions();
            constexpr int kFrameLimits[] = { 0, 30, 60, 75, 120, 144, 165, 240 };
            appliedFrameRateLimit = kFrameLimits[std::clamp(videoSetting("FrameRateLimit", 0), 0, 7)];
            if (browser || options.frames >= 0) {
                return;
            }
            if (appliedVSync == -1) {
                SDL_DisplayID display = SDL_GetDisplayForWindow(window);
                if (!display) {
                    display = SDL_GetPrimaryDisplay();
                }
                if (const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display)) {
                    if (mode->refresh_rate >= 30.0f && mode->refresh_rate <= 240.0f) {
                        displayRefreshRate = static_cast<int>(std::lround(mode->refresh_rate));
                    }
                }
            }
            int vsync = std::clamp(videoSetting("VSync", 1), 0, 2);
            if (vsync != appliedVSync) {
                appliedVSync = vsync;
                if (vsync != 2 || !SDL_GL_SetSwapInterval(-1)) {
                    SDL_GL_SetSwapInterval(std::min(vsync, 1));
                }
            }
        }

        void limitFrameRate()
        {
            if (browser || options.frames >= 0 || benchFrames > 0) {
                frameDeadline = 0;
                return;
            }
            int limit = appliedFrameRateLimit;
            if (limit == 0 && appliedVSync == 0 && guiMode) {
                limit = displayRefreshRate;
            }
            if (limit <= 0) {
                frameDeadline = 0;
                return;
            }
            const uint64_t frequency = SDL_GetPerformanceFrequency();
            const uint64_t frameTicks = frequency / static_cast<uint64_t>(limit);
            const uint64_t now = SDL_GetPerformanceCounter();
            if (frameDeadline == 0) {
                frameDeadline = now;
                return;
            }
            const uint64_t deadline = frameDeadline + frameTicks;
            if (now >= deadline) {
                frameDeadline = now;
                return;
            }
            const uint64_t remainUs = ((deadline - now) * 1000000ULL) / frequency;
            if (remainUs > 0) {
                std::this_thread::sleep_for(std::chrono::microseconds(static_cast<int64_t>(remainUs)));
            }
            frameDeadline = deadline;
        }

        void addFieldOfViewChoice()
        {
            dx::UClass* screen = dx::objects::findClass("DeusEx.MenuScreenDisplay");
            dx::UClass* choice = dx::objects::createSubclass(dx::objects::findClass("DeusEx.MenuUIChoiceEnum"), dx::Name("MenuChoice_FieldOfView"));
            *reinterpret_cast<dx::UObject**>(screen->defaultObject->propertyAddress(dx::Name("choices"), 2)) = choice;
            dx::UObject* defaults = choice->defaultObject;
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("actionText"))) = "Field of |&View";
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("helpText"))) = "Horizontal field of view on a 4:3 screen. Wider screens show more at the sides.";
            *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("configSetting"))) = "ini:Engine.Engine.ViewportManager FieldOfViewIndex";
            *reinterpret_cast<int32_t*>(defaults->propertyAddress(dx::Name("defaultValue"))) = 3;
            *reinterpret_cast<int32_t*>(defaults->propertyAddress(dx::Name("defaultInfoWidth"))) = 98;
            for (int i = 0; i <= 12; i++) {
                *reinterpret_cast<std::string*>(defaults->propertyAddress(dx::Name("enumText"), i)) = std::to_string(60 + 5 * i);
            }
            if (!dx::config::system().get(videoSection(), "FieldOfViewIndex")) {
                dx::config::system().set(videoSection(), "FieldOfViewIndex", "3");
            }
        }

        bool start()
        {
            std::filesystem::path root = !options.gameDir.empty()
                ? std::filesystem::path(options.gameDir)
                : dx::config::findGameRoot(DEUSEX_GAME_DATA);
            if (!options.mod.empty()) {
                std::filesystem::path mod = (root / "..").lexically_normal() / "mods" / options.mod;
                if (!std::filesystem::is_directory(mod)) {
                    std::fprintf(stderr, "mod %s not found in %s\n", options.mod.c_str(), mod.parent_path().string().c_str());
                    return false;
                }
                dx::config::useMod(mod);
            }
            dx::engine::initialize(root.string(), options.ini, options.userIni);
            dx::audio::initialize();
            dx::audio::setLightRandom(dx::lightRandomBase);
            renderer = std::make_unique<dx::SceneRenderer>();
            renderer->iteratorHook = [this](dx::UObject* actor, const std::function<void(dx::UObject*)>& emit) {
                return world && dx::deusex::renderIterate(*world, actor, emit);
            };
            dx::console::openMapHook = [this](const std::string& url, int32_t travelType) {
                pendingMap = url;
                pendingTravelType = travelType;
            };
            dx::console::quitHook = [this]() {
                running = false;
            };
            dx::console::currentResHook = [this]() {
                int width = 0;
                int height = 0;
                SDL_GetWindowSize(window, &width, &height);
                return std::to_string(width) + "x" + std::to_string(height);
            };
            dx::console::resolutionsHook = [this]() {
                return availableResolutions();
            };
            dx::console::setResHook = [this](int width, int height) {
                bool fullscreen = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
                applyVideoMode(fullscreen, width, height);
                saveVideoMode(fullscreen, width, height);
            };
            dx::console::toggleFullscreenHook = [this]() {
                bool fullscreen = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) == 0;
                int width = videoSetting(fullscreen ? "FullscreenViewportX" : "WindowedViewportX", 640);
                int height = videoSetting(fullscreen ? "FullscreenViewportY" : "WindowedViewportY", 480);
                applyVideoMode(fullscreen, width, height);
                saveVideoMode(fullscreen, width, height);
            };
            dx::console::screenshotHook = [this]() {
                std::filesystem::path directory = dx::config::system().path.parent_path() / "Screenshots";
                std::filesystem::create_directories(directory);
                int index = 0;
                std::filesystem::path file;
                do {
                    char name[32];
                    std::snprintf(name, sizeof(name), "Shot%04d.bmp", index++);
                    file = directory / name;
                } while (std::filesystem::exists(file));
                pendingShot = file.string();
            };
            dx::console::applyAudioSettings();
            if (options.frames < 0 && !options.sizeGiven) {
                bool fullscreen = videoSetting("StartupFullscreen", 0) != 0;
                applyVideoMode(fullscreen, videoSetting(fullscreen ? "FullscreenViewportX" : "WindowedViewportX", options.width), videoSetting(fullscreen ? "FullscreenViewportY" : "WindowedViewportY", options.height));
            }
            dx::CanvasHooks& hooks = dx::canvasHooks();
            hooks.target = &renderer->canvas();
            hooks.drawActor = [this](dx::UObject* actor, bool) {
                // Keep first-person viewmodels at a natural FOV so wide or narrow
                // world FOV settings never shrink the weapon or clip it into the camera.
                float vmFov = std::clamp(viewFov, 85.0f, 95.0f);
                renderer->drawActorOverlay(actor, viewLocation, viewRotation, vmFov, true);
            };
            hooks.clipboardCopy = [](const std::string& text) {
                SDL_SetClipboardText(text.c_str());
            };
            hooks.clipboardPaste = []() {
                char* text = SDL_GetClipboardText();
                std::string result = text ? text : "";
                SDL_free(text);
                return result;
            };
            hooks.snapshot = [this](int width, int height) {
                return captureScene(width, height);
            };
            dx::extension::setFrameCanvas(&renderer->canvas());
            dx::extension::setProjector([this](const dx::Vector& location, float& pixelX, float& pixelY) {
                return project(location, pixelX, pixelY);
            });
            dx::extension::setActorDrawer([this](dx::Canvas2D&, const dx::extension::ActorDrawRequest& request) {
                if (request.actor) {
                    renderer->drawActorOverlay(request.actor, viewLocation, viewRotation, viewFov, request.clearZ);
                }
            });
            dx::extension::setViewportDrawer([this](dx::Canvas2D&, const dx::extension::ViewportRequest& request) {
                if (!world || !world->level) {
                    return;
                }
                dx::UObject* hidden = request.showActor ? nullptr : request.originActor;
                int x = static_cast<int>(std::lround(request.x));
                int y = static_cast<int>(std::lround(request.y));
                int width = static_cast<int>(std::lround(request.width));
                int height = static_cast<int>(std::lround(request.height));
                renderer->drawSceneRect(world->level, world->actors, request.location, request.rotation, request.fov, hidden, x, y, width, height);
            });
            loadPackageClasses("DeusEx");
            std::string rootClass = dx::config::system().get("Engine.Engine", "Root").value_or("DeusEx.DeusExRootWindow");
            loadPackageClasses(rootClass.substr(0, rootClass.find('.')));
            dx::deusex::registerUiTextTranslator();
            addFieldOfViewChoice();
            addExtraOptions();
            gyroAim.initialize();
            rumble.initialize();
            dx::rumbleHooks().onPlayerLanded = [this](dx::UObject* player, float impactSpeedZ) {
                bool speedAug = false;
                if (player && !player->destroyed && player->data && dx::offsets_deusexplayer.AugmentationSystem != 0 &&
                    player->cls && player->cls->isChildOf(dx::objects::findClass("DeusEx.DeusExPlayer"))) {
                    dx::UObject* augMgr = dx::deusexplayer::AugmentationSystem(player);
                    if (augMgr && !augMgr->destroyed && augMgr->cls) {
                        static const dx::Name nameFirstAug("FirstAug");
                        static const dx::Name nameNext("next");
                        static const dx::Name nameIsActive("bIsActive");
                        dx::UProperty* firstProp = augMgr->cls->findProperty(nameFirstAug);
                        dx::UObject* aug = (firstProp && firstProp->type == dx::PropType::Object)
                            ? *reinterpret_cast<dx::UObject* const*>(augMgr->data + firstProp->offset)
                            : nullptr;
                        for (int guard = 0; aug && !aug->destroyed && aug->cls && guard < 24; ++guard) {
                            if (aug->cls->name == dx::Name("AugSpeed")) {
                                dx::UProperty* pAct = aug->cls->findProperty(nameIsActive);
                                if (pAct && pAct->type == dx::PropType::Bool && *reinterpret_cast<const uint32_t*>(aug->data + pAct->offset) != 0) {
                                    speedAug = true;
                                }
                                break;
                            }
                            dx::UProperty* nextProp = aug->cls->findProperty(nameNext);
                            aug = (nextProp && nextProp->type == dx::PropType::Object)
                                ? *reinterpret_cast<dx::UObject* const*>(aug->data + nextProp->offset)
                                : nullptr;
                        }
                    }
                }
                rumble.playLanding(impactSpeedZ, speedAug);
            };
            dx::rumbleHooks().onHearSound = [this](std::string_view soundName, float distance, float radius, bool fromPlayerOrOwned) {
                rumble.onHearSound(soundName, distance, radius, fromPlayerOrOwned);
            };
            initControllers();
            touchOverlay.load(videoSection());
            applyTouchOptions();
            applyGyroOptions();
            applyRumbleOptions();
            std::string map = options.map;
            std::filesystem::path mapFile = map;
            if (mapFile.has_parent_path() && std::filesystem::is_regular_file(mapFile)) {
                map = mapFile.stem().string();
                dx::objects::loadPackageFile(dx::Name(map), mapFile, false);
            }
            if (map.empty()) {
                auto local = dx::config::system().get("URL", "LocalMap");
                map = local ? *local : "DX.dx";
            }
            return openMap(map);
        }

        bool project(const dx::Vector& location, float& pixelX, float& pixelY)
        {
            dx::Coords axes = dx::rotationAxes(viewRotation);
            dx::Vector delta = location - viewLocation;
            float forward = delta.dot(axes.xAxis);
            if (forward <= 1.0f) {
                return false;
            }
            float right = delta.dot(axes.yAxis);
            float up = delta.dot(axes.zAxis);
            float halfWidth = static_cast<float>(frameWidth) * 0.5f;
            float halfHeight = static_cast<float>(frameHeight) * 0.5f;
            float scale = halfWidth / std::tan(viewFov * dx::Pi / 360.0f);
            pixelX = halfWidth + right / forward * scale;
            pixelY = halfHeight - up / forward * scale;
            return true;
        }

        bool openMap(const std::string& url, bool carryItems = false)
        {
            rumble.stopAll();
            rumble.resetPlayerTracking();
            std::vector<dx::TravelActor> travel;
            std::vector<std::pair<std::string, std::string>> travelInfo;
            if (carryItems && world) {
                travel = world->collectTravel();
                dx::UObject* player = world->player();
                if (player) {
                    dx::UObject* replication = dx::pawn::PlayerReplicationInfo(player);
                    std::string key = replication ? dx::playerreplicationinfo::PlayerName(replication) : std::string("Player");
                    travelInfo.emplace_back(key, world->travelString(player));
                }
            }
            std::string target = url;
            if (world && !target.empty() && target[0] == '?') {
                target = world->url.substr(0, world->url.find('?')) + target;
            }
            int32_t loadIndex = 0;
            bool loading = dx::savegame::loadRequested(target, loadIndex);
            if (loading) {
                std::string map;
                if (!dx::savegame::prepareLoad(loadIndex, map)) {
                    std::fprintf(stderr, "cannot load saved game %d\n", loadIndex);
                    dx::World::releaseTravel(travel);
                    return false;
                }
                target = map + "?loadgame=" + std::to_string(loadIndex);
            } else if (world) {
                dx::savegame::storeDepartingLevel(*world, target);
            }
            if (loading || world) {
                dx::savegame::selectLevel(target);
            }
            dx::extension::reset();
            renderer->flushLevel();
            std::vector<std::pair<std::string, std::string>> previousTravelInfo;
            if (world && world->level) {
                previousTravelInfo = world->level->travelInfo;
            }
            if (world && world->level) {
                dx::objects::unloadPackage(world->level->outermost()->name);
            }
            world.reset();
            canvasObject = nullptr;
            world = std::make_unique<dx::World>();
#ifdef __ANDROID__
            // The previous frame's audio work joins after swap; this worker is idle during tick.
            world->runScrubPair = [this](std::function<void()> background, std::function<void()> foreground) {
                audioWorker.run(std::move(background));
                foreground();
                audioWorker.wait();
            };
#endif
            world->incomingTravel = std::move(travel);
            if (!loading) {
                bool restart = target.find("?restart") != std::string::npos || target.find("?RESTART") != std::string::npos;
                if (restart) {
                    travelInfo = previousTravelInfo;
                }
                world->arrivalTravelInfo = std::move(travelInfo);
                world->replaceTravelInfo = true;
            }
            world->inputHook = [](dx::UObject* player, float delta) {
                dx::console::readInput(player, delta);
            };
            if (!world->loadMap(target)) {
                return false;
            }
            // Guard against invalid MenuThemeName / HUDThemeName in User.ini (e.g. HUD-only theme "Amber"
            // assigned as menu theme), which otherwise leaves currentMenuTheme == None and renders all menus black.
            if (dx::UObject* p = world->player(); p && !p->destroyed && p->cls && p->data
                && dx::offsets_deusexplayer.ThemeManager != 0
                && p->cls->isChildOf(dx::objects::findClass("DeusEx.DeusExPlayer"))) {
                dx::UObject* tm = dx::deusexplayer::ThemeManager(p);
                if (tm && !tm->destroyed && tm->cls && tm->data) {
                    bool healed = false;
                    if (dx::UProperty* cp = tm->cls->findProperty(dx::Name("currentMenuTheme")); cp && cp->type == dx::PropType::Object) {
                        dx::UObject* curMenu = *reinterpret_cast<dx::UObject* const*>(tm->data + cp->offset);
                        if (!curMenu) {
                            dx::vm::Call(tm, dx::Name("SetMenuThemeByName")).s("Default").run();
                            curMenu = *reinterpret_cast<dx::UObject* const*>(tm->data + cp->offset);
                            if (!curMenu) {
                                dx::vm::Call firstCall(tm, dx::Name("GetFirstTheme"));
                                firstCall.i(0).run();
                                dx::UObject* firstMenu = firstCall.returnValue() ? *reinterpret_cast<dx::UObject**>(firstCall.returnValue()) : nullptr;
                                if (firstMenu) {
                                    dx::vm::Call(tm, dx::Name("SetCurrentMenuColorTheme")).obj(firstMenu).run();
                                }
                            }
                            if (dx::offsets_deusexplayer.MenuThemeName != 0) {
                                dx::deusexplayer::MenuThemeName(p) = "Default";
                            }
                            dx::config::user().set("DeusEx.DeusExPlayer", "MenuThemeName", "Default");
                            healed = true;
                        }
                    }
                    if (dx::UProperty* cp = tm->cls->findProperty(dx::Name("currentHUDTheme")); cp && cp->type == dx::PropType::Object) {
                        dx::UObject* curHud = *reinterpret_cast<dx::UObject* const*>(tm->data + cp->offset);
                        if (!curHud) {
                            dx::vm::Call(tm, dx::Name("SetHUDThemeByName")).s("Default").run();
                            curHud = *reinterpret_cast<dx::UObject* const*>(tm->data + cp->offset);
                            if (!curHud) {
                                dx::vm::Call firstCall(tm, dx::Name("GetFirstTheme"));
                                firstCall.i(1).run();
                                dx::UObject* firstHud = firstCall.returnValue() ? *reinterpret_cast<dx::UObject**>(firstCall.returnValue()) : nullptr;
                                if (firstHud) {
                                    dx::vm::Call(tm, dx::Name("SetCurrentHUDColorTheme")).obj(firstHud).run();
                                }
                            }
                            if (dx::offsets_deusexplayer.HUDThemeName != 0) {
                                dx::deusexplayer::HUDThemeName(p) = "Default";
                            }
                            dx::config::user().set("DeusEx.DeusExPlayer", "HUDThemeName", "Default");
                            healed = true;
                        }
                    }
                    if (healed) {
                        dx::config::user().save();
                        if (dx::UObject* root = dx::extension::rootWindow(); root && !root->destroyed) {
                            dx::vm::Call(root, dx::Name("ChangeStyle")).run();
                        }
                    }
                }
            }
            if (loading) {
                world->url = world->level->url;
            }
            dx::console::resetInput(world->player());
            return true;
        }

        dx::UObject* canvas(int width, int height)
        {
            if (!canvasObject) {
                canvasObject = dx::objects::newObject(dx::engineClasses().canvas, dx::objects::packageObject(dx::Name("Transient")), dx::Name("Canvas0"), 0);
                dx::canvas::Viewport(canvasObject) = world->viewport;
            }
            dx::vm::event(canvasObject, dx::Name("Reset"));
            dx::canvas::SizeX(canvasObject) = width;
            dx::canvas::SizeY(canvasObject) = height;
            dx::canvas::ClipX(canvasObject) = static_cast<float>(width);
            dx::canvas::ClipY(canvasObject) = static_cast<float>(height);
            return canvasObject;
        }

        dx::UObject* scriptConsole()
        {
            if (!world || !world->viewport || !world->player()) {
                return nullptr;
            }
            return dx::player::Console(world->viewport);
        }

        bool consoleKeyEvent(uint8_t key, uint8_t action, float delta)
        {
            dx::UObject* console = scriptConsole();
            if (!console) {
                return false;
            }
            dx::vm::Call call(console, dx::Name("KeyEvent"));
            if (!call.valid()) {
                return false;
            }
            call.byte(key).byte(action).f(delta).run();
            return call.returnValue() && *reinterpret_cast<uint32_t*>(call.returnValue());
        }

        void charEvent(char c)
        {
            dx::UObject* console = scriptConsole();
            if (console) {
                dx::vm::Call call(console, dx::Name("KeyType"));
                if (call.valid()) {
                    call.byte(static_cast<uint8_t>(c)).run();
                    if (call.returnValue() && *reinterpret_cast<uint32_t*>(call.returnValue())) {
                        return;
                    }
                }
            }
            dx::extension::charEvent(c);
        }

        void handleKey(uint8_t key, bool pressed)
        {
            if (key == dx::IK_None) {
                return;
            }
            uint8_t action = pressed ? dx::IST_Press : dx::IST_Release;
            if (consoleKeyEvent(key, action, 0)) {
                if (!pressed) {
                    dx::extension::keyEvent(key, action, 0);
                    dx::console::key(key, action, 0);
                }
                return;
            }
            if (dx::extension::keyEvent(key, action, 0)) {
                if (!pressed) {
                    dx::console::key(key, action, 0);
                }
                return;
            }
            dx::console::key(key, action, 0);
        }

        void handleAxis(uint8_t key, float delta)
        {
            if (consoleKeyEvent(key, dx::IST_Axis, delta)) {
                return;
            }
            if (dx::extension::keyEvent(key, dx::IST_Axis, delta)) {
                return;
            }
            dx::console::key(key, dx::IST_Axis, delta);
        }

        static constexpr std::array<std::pair<SDL_GamepadButton, uint8_t>, 20> kControllerButtons {{
            { SDL_GAMEPAD_BUTTON_SOUTH, dx::IK_Joy1 },
            { SDL_GAMEPAD_BUTTON_EAST, dx::IK_Joy2 },
            { SDL_GAMEPAD_BUTTON_WEST, dx::IK_Joy3 },
            { SDL_GAMEPAD_BUTTON_NORTH, dx::IK_Joy4 },
            { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, dx::IK_Joy5 },
            { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, dx::IK_Joy6 },
            { SDL_GAMEPAD_BUTTON_BACK, dx::IK_Joy7 },
            { SDL_GAMEPAD_BUTTON_START, dx::IK_Joy8 },
            { SDL_GAMEPAD_BUTTON_LEFT_STICK, dx::IK_Joy9 },
            { SDL_GAMEPAD_BUTTON_RIGHT_STICK, dx::IK_Joy10 },
            { SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, dx::IK_Joy11 },
            { SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, dx::IK_Joy12 },
            { SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, dx::IK_Joy13 },
            { SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, dx::IK_Joy14 },
            { SDL_GAMEPAD_BUTTON_MISC1, dx::IK_Joy15 },
            { SDL_GAMEPAD_BUTTON_TOUCHPAD, dx::IK_Joy16 },
            { SDL_GAMEPAD_BUTTON_DPAD_UP, dx::IK_JoyPovUp },
            { SDL_GAMEPAD_BUTTON_DPAD_DOWN, dx::IK_JoyPovDown },
            { SDL_GAMEPAD_BUTTON_DPAD_LEFT, dx::IK_JoyPovLeft },
            { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, dx::IK_JoyPovRight },
        }};

        void updateGamepadInfo()
        {
            if (!controller) {
                dx::console::setGamepadInfo("None");
                return;
            }
            SDL_GamepadType padType = SDL_GetGamepadType(controller);
            if (padType == SDL_GAMEPAD_TYPE_XBOXONE) {
                dx::console::setGamepadInfo("XboxOne");
            } else if (padType == SDL_GAMEPAD_TYPE_XBOX360) {
                dx::console::setGamepadInfo("Xbox360");
            } else if (padType == SDL_GAMEPAD_TYPE_PS4) {
                dx::console::setGamepadInfo("PS4");
            } else if (padType == SDL_GAMEPAD_TYPE_PS5) {
                dx::console::setGamepadInfo("PS5");
            } else if (padType == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO) {
                dx::console::setGamepadInfo("SwitchPro");
            } else {
                dx::console::setGamepadInfo("Unknown");
            }
        }

        void closeController()
        {
            rumble.setController(nullptr);
            gyroAim.setController(nullptr);
            if (controller) {
                SDL_CloseGamepad(controller);
                controller = nullptr;
                controllerId = 0;
            }
        }

        void emitAxisWithZeroEdge(uint8_t key, float value, float& prevValue)
        {
            if (value != 0.0f || prevValue != 0.0f) {
                handleAxis(key, value);
                prevValue = value;
            }
        }

        void releaseGamepadInputs()
        {
            for (size_t i = 0; i < kControllerButtons.size(); i++) {
                uint32_t bit = 1u << static_cast<uint32_t>(i);
                if (prevControllerButtons & bit) {
                    handleKey(kControllerButtons[i].second, false);
                }
            }
            prevControllerButtons = 0;
            if (prevStickRepeatKey != dx::IK_None) {
                handleKey(prevStickRepeatKey, false);
                prevStickRepeatKey = dx::IK_None;
            }
            repeatKey = dx::IK_None;
            repeatTimer = 0.0f;
            emitAxisWithZeroEdge(dx::IK_JoyX, 0.0f, prevLeftStickX);
            emitAxisWithZeroEdge(dx::IK_JoyY, 0.0f, prevLeftStickY);
            emitAxisWithZeroEdge(dx::IK_JoyU, 0.0f, prevRightStickX);
            emitAxisWithZeroEdge(dx::IK_JoyV, 0.0f, prevRightStickY);
            emitAxisWithZeroEdge(dx::IK_JoyZ, 0.0f, prevLeftTrigger);
            emitAxisWithZeroEdge(dx::IK_JoyR, 0.0f, prevRightTrigger);
            dx::console::setGamepadRawMags(0.0f, 0.0f);
        }

        void openControllerById(SDL_JoystickID jid)
        {
            if (jid == 0 || (controller && jid == controllerId)) {
                return;
            }
            if (!SDL_IsGamepad(jid)) {
                return;
            }
            SDL_Gamepad* opened = SDL_OpenGamepad(jid);
            if (!opened) {
                return;
            }
            releaseGamepadInputs();
            closeController();
            controller = opened;
            controllerId = SDL_GetGamepadID(controller);
            updateGamepadInfo();
            gyroAim.setController(controller);
            rumble.setController(controller);
        }

        void initControllers()
        {
            int count = 0;
            if (SDL_JoystickID* gamepads = SDL_GetGamepads(&count)) {
                for (int i = 0; i < count; i++) {
                    openControllerById(gamepads[i]);
                    if (controller) {
                        break;
                    }
                }
                SDL_free(gamepads);
            }
            if (!controller) {
                updateGamepadInfo();
            }
        }

        game::TouchInputCallbacks touchCallbacks()
        {
            return {
                [this](uint8_t key, bool pressed) {
                    handleKey(key, pressed);
                },
                [](uint8_t key, float value) {
                    dx::console::key(key, dx::IST_Axis, value);
                },
                [](float dxVal, float dyVal) {
                    dx::console::key(dx::IK_MouseX, dx::IST_Axis, dxVal);
                    dx::console::key(dx::IK_MouseY, dx::IST_Axis, dyVal);
                },
                [this]() {
                    handleKey(dx::IK_RightMouse, true);
                    handleKey(dx::IK_RightMouse, false);
                },
                [this](float sx, float sy) -> game::TouchHudAction {
                    dx::extension::HudTouchHit hit = dx::extension::hitTestHudTouch(sx, sy, touchCompassOpensImages);
                    return { hit.key, hit.command };
                },
                [this](const char* command) {
                    if (command && command[0] && world && world->player()) {
                        dx::console::execute(world->player(), command);
                    }
                },
                [this](bool softDrop) {
                    if (!world || !world->player()) {
                        return;
                    }
                    dx::UObject* player = world->player();
                    dx::UObject* carried = (dx::offsets_pawn.carriedDecoration != 0)
                        ? dx::pawn::carriedDecoration(player)
                        : nullptr;
                    if (carried && !carried->destroyed) {
                        dx::console::execute(player, "DropItem");
                        if (softDrop && !carried->destroyed && dx::offsets_actor.Velocity != 0) {
                            dx::UObject* stillCarried = dx::pawn::carriedDecoration(player);
                            if (!stillCarried) {
                                dx::actor::Velocity(carried) = dx::Vector { 0.0f, 0.0f, 0.0f };
                            }
                        }
                        return;
                    }
                    dx::console::execute(player, softDrop ? "DropItem None True" : "DropItem");
                },
                [this]() {
                    rumble.playTouchButton();
                },
            };
        }

        void applyTouchOptions()
        {
            static constexpr float opacities[] = { 0.25f, 0.40f, 0.55f, 0.75f, 0.95f };
            static constexpr float scales[] = { 0.75f, 1.00f, 1.25f, 1.50f };
            static constexpr float lookSens[] = { 0.50f, 0.75f, 1.00f, 1.50f, 2.00f };
#ifdef __ANDROID__
            constexpr int defaultEnabled = 1;
#else
            constexpr int defaultEnabled = 0;
#endif
            game::TouchOverlaySettings ts;
            bool nextEnabled = videoSetting("TouchOverlaysEnabled", defaultEnabled) != 0;
            if (!nextEnabled && touchOverlay.settings().enabled) {
                touchOverlay.releaseGameplayInputs(touchCallbacks());
            }
            ts.enabled = nextEnabled;
            ts.smartContext = videoSetting("TouchSmartContext", 1) != 0;
            ts.opacity = opacities[std::clamp(videoSetting("TouchOverlayOpacity", 2), 0, 4)];
            ts.scale = scales[std::clamp(videoSetting("TouchOverlayScale", 1), 0, 3)];
            ts.lookSensitivity = lookSens[std::clamp(videoSetting("TouchLookSensitivity", 2), 0, 4)];
            touchCompassOpensImages = videoSetting("TouchCompassAction", 0) == 1;
            touchOverlay.setSettings(ts);
        }

        void applyGyroOptions()
        {
            static constexpr float gyroSens[] = { 0.50f, 0.75f, 1.00f, 1.50f, 2.00f, 3.00f };
            game::GyroSettings gs;
            gs.mode = static_cast<game::GyroAimMode>(std::clamp(videoSetting("GyroAimMode", 0), 0, 2));
            gs.sensitivity = gyroSens[std::clamp(videoSetting("GyroSensitivity", 2), 0, 5)];
            gs.axis = static_cast<game::GyroAxisMode>(std::clamp(videoSetting("GyroAxisMode", 0), 0, 2));
            gs.invertY = videoSetting("GyroInvertY", 0) != 0;
            gyroAim.setSettings(gs);
        }

        void applyRumbleOptions()
        {
            game::RumbleSettings rs;
            rs.strength = static_cast<game::RumbleStrength>(std::clamp(videoSetting("RumbleStrength", 2), 0, 3));
            rs.target = static_cast<game::RumbleTarget>(std::clamp(videoSetting("RumbleTarget", 0), 0, 3));
            rs.touchButtonHaptics = videoSetting("TouchHapticsEnabled", 0) != 0 || videoSetting("TouchOverlaysEnabled", 1) == 2;
            rumble.setSettings(rs);
        }

        void pollGyro(bool gui)
        {
            if (gyroAim.settings().mode != game::GyroAimMode::Off && (++gyroRotationPollCounter % 30) == 0) {
                gyroAim.refreshDisplayRotation();
            }

            dx::UObject* player = (world && !inBackground) ? world->player() : nullptr;
            bool allow = false;
            if (player && !player->destroyed && dx::isPlayerPawn(player) && !gui && !dx::actor::bInterpolating(player)
                && dx::vm::stateName(player) != dx::Name("Interpolating")) {
                float defFov = dx::playerpawn::DefaultFOV(player);
                float curFov = dx::pawn::FovAngle(player);
                float desFov = dx::playerpawn::DesiredFOV(player);
                bool scoped = defFov > 1.0f && (curFov < defFov - 1.0f || desFov < defFov - 1.0f);
                bool aiming = scoped || prevLeftTrigger > 0.0f || touchOverlay.isFireHeld();
                allow = gyroAim.settings().mode == game::GyroAimMode::AlwaysOn || aiming;
            }

            game::GyroDelta gd = gyroAim.poll(allow);
            if (!allow || (gd.yawRad == 0.0f && gd.pitchRad == 0.0f)) {
                return;
            }

            constexpr float kBaseMouseUnitsPerRadian = 905.4f;
            float mouseSens = std::max(0.25f, dx::playerpawn::MouseSensitivity(player));
            float normScale = (3.0f / mouseSens) * kBaseMouseUnitsPerRadian;
            float pitchSign = dx::playerpawn::bInvertMouse(player) ? -1.0f : 1.0f;
            dx::console::key(dx::IK_MouseX, dx::IST_Axis, gd.yawRad * normScale);
            dx::console::key(dx::IK_MouseY, dx::IST_Axis, gd.pitchRad * normScale * pitchSign);
        }

        void resetTouchControls()
        {
            if (hasMenuFinger) {
                dx::extension::mouseButton(dx::IK_LeftMouse, false);
                hasMenuFinger = false;
            }
            touchOverlay.releaseGameplayInputs(touchCallbacks());
        }

        void handleTouchEvent(const SDL_Event& event)
        {
            int drawWidth = 0;
            int drawHeight = 0;
            SDL_GetWindowSizeInPixels(window, &drawWidth, &drawHeight);
            if (drawWidth <= 0 || drawHeight <= 0) {
                return;
            }
            lastInputWasGamepad = false;
            dx::extension::setTouchInputActive(true);
            if (touchOverlay.isEditorOpen()) {
                touchOverlay.handleTouchEvent(event, drawWidth, drawHeight, touchCallbacks());
                return;
            }
            SDL_FingerID fid = event.tfinger.fingerID;
            if (dx::extension::wantsMouse() || dx::extension::isModalOpen()) {
                dx::extension::setTouchInputActive(true);
                if (event.type == SDL_EVENT_FINGER_DOWN) {
                    touchOverlay.markTouchActive();
                }
                float kx = 0.0f;
                float ky = 0.0f;
                float kw = 0.0f;
                float kh = 0.0f;
                if (dx::extension::keypadScreenRect(kx, ky, kw, kh) &&
                    touchOverlay.handleKeypadExitTouch(event, drawWidth, drawHeight, kx, ky, kw, kh, []() { dx::extension::closeKeypad(); })) {
                    return;
                }
                float px = event.tfinger.x * static_cast<float>(drawWidth);
                float py = event.tfinger.y * static_cast<float>(drawHeight);
                if (event.type == SDL_EVENT_FINGER_DOWN) {
                    if (hasMenuFinger && fid != menuFinger) {
                        dx::extension::mouseButton(dx::IK_LeftMouse, false);
                    }
                    hasMenuFinger = true;
                    menuFinger = fid;
                    dx::extension::mouseMove(px, py);
                    dx::extension::mouseButton(dx::IK_LeftMouse, true);
#ifdef __ANDROID__
                    if (dx::extension::isEditFocused()) {
                        SDL_StartTextInput(window);
                        textInputRequested = true;
                    }
#endif
                } else if (event.type == SDL_EVENT_FINGER_MOTION && hasMenuFinger && fid == menuFinger) {
                    dx::extension::mouseMove(px, py);
                } else if (event.type == SDL_EVENT_FINGER_UP && hasMenuFinger && fid == menuFinger) {
                    dx::extension::mouseMove(px, py);
                    dx::extension::mouseButton(dx::IK_LeftMouse, false);
                    hasMenuFinger = false;
                }
                return;
            }

            touchOverlay.handleTouchEvent(event, drawWidth, drawHeight, touchCallbacks());
        }

        void pollGamepad(float delta)
        {
            if (!controller) {
                return;
            }
            uint32_t buttonsNow = 0;
            bool padActivity = false;
            for (size_t i = 0; i < kControllerButtons.size(); i++) {
                bool nowDown = SDL_GetGamepadButton(controller, kControllerButtons[i].first);
                uint32_t bit = 1u << static_cast<uint32_t>(i);
                if (nowDown) {
                    buttonsNow |= bit;
                    padActivity = true;
                }
                bool wasDown = (prevControllerButtons & bit) != 0;
                if (nowDown != wasDown) {
                    if (touchOverlay.isEditorOpen()) {
                        touchOverlay.handleEditorControllerButton(kControllerButtons[i].first, nowDown);
                    } else {
                        handleKey(kControllerButtons[i].second, nowDown);
                    }
                }
            }
            prevControllerButtons = buttonsNow;
            if (touchOverlay.isEditorOpen()) {
                return;
            }

            auto clampX = [](Sint16 raw) {
                return std::clamp(static_cast<int>(raw), -32767, 32767);
            };
            auto negateY = [](Sint16 raw) {
                return std::clamp(-static_cast<int>(raw), -32767, 32767);
            };

            int lx = clampX(SDL_GetGamepadAxis(controller, SDL_GAMEPAD_AXIS_LEFTX));
            int ly = negateY(SDL_GetGamepadAxis(controller, SDL_GAMEPAD_AXIS_LEFTY));
            int rx = clampX(SDL_GetGamepadAxis(controller, SDL_GAMEPAD_AXIS_RIGHTX));
            int ry = negateY(SDL_GetGamepadAxis(controller, SDL_GAMEPAD_AXIS_RIGHTY));
            int trigL = std::clamp(static_cast<int>(SDL_GetGamepadAxis(controller, SDL_GAMEPAD_AXIS_LEFT_TRIGGER)), 0, 32767);
            int trigR = std::clamp(static_cast<int>(SDL_GetGamepadAxis(controller, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)), 0, 32767);

            float rawLMag = std::min(1.0f, std::hypot(static_cast<float>(lx), static_cast<float>(ly)) / 32767.0f);
            float rawRMag = std::min(1.0f, std::hypot(static_cast<float>(rx), static_cast<float>(ry)) / 32767.0f);
            dx::console::setGamepadRawMags(rawLMag, rawRMag);

            const dx::console::GamepadSettings& gs = dx::console::gamepadSettings();
            float outLX = 0.0f;
            float outLY = 0.0f;
            dx::console::shapeStick(lx, ly, gs.leftDeadzone, gs.leftCurve, 1.0f, outLX, outLY);

            int ryForEmit = gs.invertLookY ? -ry : ry;
            float outRX = 0.0f;
            float outRY = 0.0f;
            dx::console::shapeStick(rx, ryForEmit, gs.rightDeadzone, gs.rightCurve, gs.rightScale, outRX, outRY);

            float outLT = dx::console::shapeTrigger(trigL, gs.triggerThreshold);
            float outRT = dx::console::shapeTrigger(trigR, gs.triggerThreshold);

            if (padActivity || outLX != 0.0f || outLY != 0.0f || outRX != 0.0f || outRY != 0.0f || outLT != 0.0f || outRT != 0.0f) {
                lastInputWasGamepad = true;
                touchOverlay.onPhysicalInput(touchCallbacks());
            }

            emitAxisWithZeroEdge(dx::IK_JoyX, outLX, prevLeftStickX);
            emitAxisWithZeroEdge(dx::IK_JoyY, outLY, prevLeftStickY);
            emitAxisWithZeroEdge(dx::IK_JoyU, outRX, prevRightStickX);
            emitAxisWithZeroEdge(dx::IK_JoyV, outRY, prevRightStickY);
            emitAxisWithZeroEdge(dx::IK_JoyZ, outLT, prevLeftTrigger);
            emitAxisWithZeroEdge(dx::IK_JoyR, outRT, prevRightTrigger);

            if (dx::extension::isModalOpen()) {
                uint8_t dpadDir = dx::IK_None;
                if (SDL_GetGamepadButton(controller, SDL_GAMEPAD_BUTTON_DPAD_UP)) {
                    dpadDir = dx::IK_JoyPovUp;
                } else if (SDL_GetGamepadButton(controller, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) {
                    dpadDir = dx::IK_JoyPovDown;
                } else if (SDL_GetGamepadButton(controller, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) {
                    dpadDir = dx::IK_JoyPovLeft;
                } else if (SDL_GetGamepadButton(controller, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) {
                    dpadDir = dx::IK_JoyPovRight;
                }
                uint8_t stickDir = dx::IK_None;
                if (dpadDir == dx::IK_None && (outLX * outLX + outLY * outLY) > (500.0f * 500.0f)) {
                    if (std::fabs(outLY) >= std::fabs(outLX)) {
                        stickDir = outLY > 0.0f ? dx::IK_JoyPovUp : dx::IK_JoyPovDown;
                    } else {
                        stickDir = outLX > 0.0f ? dx::IK_JoyPovRight : dx::IK_JoyPovLeft;
                    }
                }
                if (stickDir != prevStickRepeatKey) {
                    if (prevStickRepeatKey != dx::IK_None) {
                        handleKey(prevStickRepeatKey, false);
                    }
                    if (stickDir != dx::IK_None) {
                        handleKey(stickDir, true);
                    }
                    prevStickRepeatKey = stickDir;
                }
                uint8_t activeDir = dpadDir != dx::IK_None ? dpadDir : stickDir;
                if (activeDir != dx::IK_None) {
                    if (activeDir != repeatKey) {
                        repeatKey = activeDir;
                        repeatTimer = 0.40f;
                    } else {
                        repeatTimer -= delta;
                        if (repeatTimer <= 0.0f) {
                            repeatTimer = 0.09f;
                            if (!consoleKeyEvent(repeatKey, dx::IST_Hold, 0)) {
                                dx::extension::keyEvent(repeatKey, dx::IST_Hold, 0);
                            }
                        }
                    }
                } else {
                    repeatKey = dx::IK_None;
                    repeatTimer = 0.0f;
                }
            } else {
                if (prevStickRepeatKey != dx::IK_None) {
                    handleKey(prevStickRepeatKey, false);
                    prevStickRepeatKey = dx::IK_None;
                }
                repeatKey = dx::IK_None;
                repeatTimer = 0.0f;
            }
        }

        void processEvents()
        {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                switch (event.type) {
                case SDL_EVENT_QUIT:
                    running = false;
                    break;
                case SDL_EVENT_WILL_ENTER_BACKGROUND:
                    inBackground = true;
                    rumble.stopAll();
                    gyroAim.setSuspended(true);
                    dx::audio::suspend();
                    dx::config::system().save();
                    dx::config::user().save();
                    break;
                case SDL_EVENT_DID_ENTER_FOREGROUND:
                    inBackground = false;
                    last = SDL_GetPerformanceCounter();
                    frameDeadline = 0;
                    gyroAim.setSuspended(false);
                    gyroAim.refreshDisplayRotation();
                    dx::audio::resume();
                    break;
                case SDL_EVENT_WINDOW_RESIZED:
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                    gyroAim.refreshDisplayRotation();
                    break;
                case SDL_EVENT_DISPLAY_ORIENTATION:
                    gyroAim.refreshDisplayRotation();
                    break;
                case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
                    if (controller && event.gsensor.which == controllerId) {
                        gyroAim.handleControllerSensorEvent(event.gsensor);
                    }
                    break;
                case SDL_EVENT_GAMEPAD_ADDED:
                    if (!controller) {
                        openControllerById(event.gdevice.which);
                    }
                    break;
                case SDL_EVENT_GAMEPAD_REMOVED:
                    if (controller && event.gdevice.which == controllerId) {
                        releaseGamepadInputs();
                        closeController();
                        initControllers();
                    }
                    break;
                case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                    openControllerById(event.gbutton.which);
                    break;
                case SDL_EVENT_FINGER_DOWN:
                case SDL_EVENT_FINGER_MOTION:
                case SDL_EVENT_FINGER_UP:
                    handleTouchEvent(event);
                    break;
                case SDL_EVENT_KEY_DOWN:
                    if (touchOverlay.handleEditorPhysicalKey(event.key.key, true)) {
                        break;
                    }
                    if (event.key.key != SDLK_VOLUMEUP && event.key.key != SDLK_VOLUMEDOWN && event.key.key != SDLK_AC_BACK) {
                        touchOverlay.onPhysicalInput(touchCallbacks());
                    }
                    if (!event.key.repeat) {
                        handleKey(translateKey(event.key.key), true);
                    } else if (!consoleKeyEvent(translateKey(event.key.key), dx::IST_Hold, 0)) {
                        dx::extension::keyEvent(translateKey(event.key.key), dx::IST_Hold, 0);
                    }
                    break;
                case SDL_EVENT_KEY_UP:
                    if (touchOverlay.handleEditorPhysicalKey(event.key.key, false)) {
                        break;
                    }
                    handleKey(translateKey(event.key.key), false);
                    break;
                case SDL_EVENT_TEXT_INPUT:
                    if (touchOverlay.isEditorOpen()) {
                        break;
                    }
                    for (const char* c = event.text.text; *c; c++) {
                        charEvent(*c);
                    }
                    break;
                case SDL_EVENT_MOUSE_MOTION:
                    if (event.motion.which == SDL_TOUCH_MOUSEID || touchOverlay.isEditorOpen()) {
                        break;
                    }
                    touchOverlay.onPhysicalInput(touchCallbacks());
                    dx::extension::setTouchInputActive(false);
                    if (dx::extension::wantsMouse() || dx::extension::isModalOpen()) {
                        int width = 0;
                        int height = 0;
                        SDL_GetWindowSize(window, &width, &height);
                        int drawWidth = 0;
                        int drawHeight = 0;
                        SDL_GetWindowSizeInPixels(window, &drawWidth, &drawHeight);
                        float scaleX = width > 0 ? static_cast<float>(drawWidth) / static_cast<float>(width) : 1.0f;
                        float scaleY = height > 0 ? static_cast<float>(drawHeight) / static_cast<float>(height) : 1.0f;
                        dx::extension::mouseMove(event.motion.x * scaleX, event.motion.y * scaleY);
                    } else {
                        dx::console::key(dx::IK_MouseX, dx::IST_Axis, event.motion.xrel);
                        dx::console::key(dx::IK_MouseY, dx::IST_Axis, -event.motion.yrel);
                    }
                    break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                case SDL_EVENT_MOUSE_BUTTON_UP: {
                    if (event.button.which == SDL_TOUCH_MOUSEID || touchOverlay.isEditorOpen()) {
                        break;
                    }
                    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                        touchOverlay.onPhysicalInput(touchCallbacks());
                    }
                    dx::extension::setTouchInputActive(false);
                    uint8_t key = translateButton(event.button.button);
                    bool pressed = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                    if ((dx::extension::wantsMouse() || dx::extension::isModalOpen()) && dx::extension::mouseButton(key, pressed)) {
                        break;
                    }
                    handleKey(key, pressed);
                    break;
                }
                case SDL_EVENT_MOUSE_WHEEL: {
                    if (event.wheel.which == SDL_TOUCH_MOUSEID || touchOverlay.isEditorOpen()) {
                        break;
                    }
                    touchOverlay.onPhysicalInput(touchCallbacks());
                    if (event.wheel.y != 0.0f) {
                        uint8_t key = event.wheel.y > 0.0f ? dx::IK_MouseWheelUp : dx::IK_MouseWheelDown;
                        dx::console::key(dx::IK_MouseW, dx::IST_Axis, event.wheel.y * 120.0f);
                        handleKey(key, true);
                        handleKey(key, false);
                    }
                    break;
                }
                default:
                    break;
                }
            }
        }

        void handleTravel()
        {
            if (!pendingMap.empty()) {
                std::string url = dx::travelUrl(world ? world->url : std::string(), pendingMap, pendingTravelType);
                pendingMap.clear();
                openMap(url);
                return;
            }
            if (world && world->travelPending) {
                std::string url = dx::travelUrl(world->url, world->travelUrl, world->travelType);
                bool items = world->travelItems;
                world->travelPending = false;
                openMap(url, items);
            }
        }

        void render(int width, int height)
        {
            profHudMs = 0.0f;
            frameWidth = width;
            frameHeight = height;
            dx::extension::setViewportSize(static_cast<float>(width), static_cast<float>(height));
            if (world) {
                renderer->setTime(world->timeSeconds);
            }
            renderer->setViewportTime(viewportTime);
            {
                DX_TRACE_SCOPE("DX_RenderBeginFrame");
                renderer->beginFrame(width, height);
            }
            viewLocation = {};
            viewRotation = {};
            viewFov = 90;
            bool hasView;
            {
                DX_TRACE_SCOPE("DX_RenderCalcView");
                hasView = world && world->calcView(viewLocation, viewRotation, viewFov);
            }
            if (hasView) {
                viewFov = displayFov(viewFov, width, height);
                dx::UObject* player = world->player();
                dx::UObject* viewActor = nullptr;
                if (player && !dx::pawn::bBehindView(player)) {
                    viewActor = dx::playerpawn::ViewTarget(player) ? dx::playerpawn::ViewTarget(player) : player;
                }
                renderer->drawScene(world->level, world->actors, viewLocation, viewRotation, viewFov, viewActor);
                DX_TRACE_SCOPE("DX_RenderScriptHUD");
                float tHud0 = dx::profNowMs();
                dx::UObject* canvasActor = canvas(width, height);
                if (player && !player->destroyed) {
                    static const dx::Name namePreRender("PreRender");
                    static const dx::Name nameRenderOverlays("RenderOverlays");
                    static const dx::Name namePostRenderFlash("PostRenderFlash");
                    static const dx::Name namePostRender("PostRender");
                    dx::vm::Call(player, namePreRender).obj(canvasActor).run();
                    if (viewActor) {
                        dx::vm::Call(viewActor, nameRenderOverlays).obj(canvasActor).run();
                    }
                    dx::vm::Call(player, namePostRenderFlash).obj(canvasActor).run();
                    if (player->data && player->hasClassBit(dx::CLS_PlayerPawn)) {
                        renderer->drawScreenFlash(dx::playerpawn::FlashScale(player), dx::playerpawn::FlashFog(player));
                    }
                    dx::vm::Call(player, namePostRender).obj(canvasActor).run();
                    dx::UObject* console = scriptConsole();
                    if (console) {
                        dx::console::FrameX(console) = static_cast<float>(width);
                        dx::console::FrameY(console) = static_cast<float>(height);
                        dx::vm::Call(console, namePostRender).obj(canvasActor).run();
                    }
                }
                profHudMs = dx::profNowMs() - tHud0;
            }
            float tOvl0 = dx::profNowMs();
            if (touchOverlay.isVisible() && world && world->player()) {
                DX_TRACE_SCOPE("DX_RenderTouchContext");
                game::TouchGameContext ctx {};
                dx::UObject* player = world->player();
                if (player && !player->destroyed && player->cls && player->data && dx::isPlayerPawn(player)) {
                    dx::UClass* clsDxPlayer = dx::objects::findClass("DeusEx.DeusExPlayer");
                    dx::UClass* clsDxWeapon = dx::objects::findClass("DeusEx.DeusExWeapon");
                    dx::UClass* clsDxMover = dx::objects::findClass("DeusEx.DeusExMover");
                    dx::UClass* clsScriptedPawn = dx::objects::findClass("DeusEx.ScriptedPawn");
                    dx::UClass* clsCarcass = dx::objects::findClass("DeusEx.DeusExCarcass");
                    dx::UClass* clsThrownProj = dx::objects::findClass("DeusEx.ThrownProjectile");
                    dx::UClass* clsDecoration = dx::objects::findClass("Engine.Decoration");
                    dx::UClass* clsInventory = dx::objects::findClass("Engine.Inventory");
                    dx::UClass* clsNanoKey = dx::objects::findClass("DeusEx.NanoKey");
                    dx::UClass* clsPovCorpse = dx::objects::findClass("DeusEx.POVCorpse");
                    dx::UClass* clsBinoculars = dx::objects::findClass("DeusEx.Binoculars");
                    dx::UClass* clsLockpick = dx::objects::findClass("DeusEx.Lockpick");
                    dx::UClass* clsNanoKeyRing = dx::objects::findClass("DeusEx.NanoKeyRing");
                    dx::UClass* clsMultitool = dx::objects::findClass("DeusEx.Multitool");
                    dx::UClass* clsHackable = dx::objects::findClass("DeusEx.HackableDevices");
                    dx::UClass* clsAugLight = dx::objects::findClass("DeusEx.AugLight");

                    const bool isDxPlayer = clsDxPlayer && player->cls->isChildOf(clsDxPlayer);
                    ctx.valid = true;

                    const uint8_t phys = (dx::offsets_actor.Physics != 0) ? dx::actor::Physics(player) : 0;
                    ctx.isSwimming = (phys == dx::PHYS_Swimming);

                    static const dx::Name nameOnLadder("bOnLadder");
                    if (dx::UProperty* pLadder = player->cls->findProperty(nameOnLadder); pLadder && pLadder->type == dx::PropType::Bool) {
                        ctx.onLadder = (*reinterpret_cast<const uint32_t*>(player->data + pLadder->offset) != 0);
                    }

                    ctx.isCrouching = (dx::offsets_playerpawn.bIsCrouching != 0 && dx::playerpawn::bIsCrouching(player) != 0)
                        || (dx::offsets_pawn.bDuck != 0 && dx::pawn::bDuck(player) != 0);
                    if (isDxPlayer) {
                        if (dx::offsets_deusexplayer.bForceDuck != 0 && dx::deusexplayer::bForceDuck(player) != 0) {
                            ctx.isCrouching = true;
                        }
                        if (dx::offsets_deusexplayer.bToggleCrouch != 0) {
                            ctx.gameToggleCrouch = (dx::deusexplayer::bToggleCrouch(player) != 0);
                        }
                        if (dx::offsets_deusexplayer.bCanLean != 0) {
                            ctx.canLean = (dx::deusexplayer::bCanLean(player) != 0);
                        }
                        if (dx::offsets_deusexplayer.bSpyDroneActive != 0) {
                            ctx.spyDroneActive = (dx::deusexplayer::bSpyDroneActive(player) != 0);
                        }
                    }

                    dx::UObject* carried = (dx::offsets_pawn.carriedDecoration != 0) ? dx::pawn::carriedDecoration(player) : nullptr;
                    if (carried && carried->destroyed) {
                        carried = nullptr;
                    }
                    dx::UObject* inHand = (isDxPlayer && dx::offsets_deusexplayer.inHand != 0)
                        ? dx::deusexplayer::inHand(player)
                        : nullptr;
                    if (!inHand && dx::offsets_pawn.Weapon != 0) {
                        inHand = dx::pawn::Weapon(player);
                    }
                    if (inHand && (inHand->destroyed || !inHand->cls || !inHand->data)) {
                        inHand = nullptr;
                    }

                    ctx.carryingCorpse = inHand && clsPovCorpse && inHand->cls->isChildOf(clsPovCorpse);
                    ctx.carryingObject = (carried != nullptr) || ctx.carryingCorpse;
                    ctx.hasItemInHand = (inHand != nullptr);

                    dx::UObject* frob = (isDxPlayer && dx::offsets_deusexplayer.FrobTarget != 0)
                        ? dx::deusexplayer::FrobTarget(player)
                        : nullptr;
                    if (frob && (frob->destroyed || !frob->cls || !frob->data)) {
                        frob = nullptr;
                    }
                    if (frob) {
                        if ((clsNanoKey && frob->cls->isChildOf(clsNanoKey)) || (clsInventory && frob->cls->isChildOf(clsInventory))) {
                            ctx.frobKind = game::TouchFrobKind::Pickup;
                        } else if (clsDxMover && frob->cls->isChildOf(clsDxMover)) {
                            const bool locked = (dx::offsets_deusexmover.bLocked != 0 && dx::deusexmover::bLocked(frob) != 0);
                            ctx.frobKind = locked ? game::TouchFrobKind::DoorLocked : game::TouchFrobKind::Door;
                        } else if (clsScriptedPawn && frob->cls->isChildOf(clsScriptedPawn)) {
                            ctx.frobKind = game::TouchFrobKind::Talk;
                        } else if (clsCarcass && frob->cls->isChildOf(clsCarcass)) {
                            ctx.frobKind = game::TouchFrobKind::Corpse;
                        } else if (clsThrownProj && frob->cls->isChildOf(clsThrownProj)) {
                            ctx.frobKind = game::TouchFrobKind::Disarm;
                        } else if (clsDecoration && frob->cls->isChildOf(clsDecoration) && dx::offsets_decoration.bPushable != 0 && dx::decoration::bPushable(frob) != 0) {
                            ctx.frobKind = game::TouchFrobKind::Grab;
                        } else {
                            ctx.frobKind = game::TouchFrobKind::Generic;
                        }
                    }

                    if (ctx.spyDroneActive) {
                        ctx.fireKind = game::TouchFireKind::DetonateDrone;
                    } else if (ctx.carryingObject) {
                        ctx.fireKind = game::TouchFireKind::None;
                    } else if (inHand && clsDxWeapon && inHand->cls->isChildOf(clsDxWeapon)) {
                        ctx.hasScope = (dx::offsets_deusexweapon.bHasScope != 0 && dx::deusexweapon::bHasScope(inHand) != 0);
                        ctx.isScoped = (dx::offsets_deusexweapon.bZoomed != 0 && dx::deusexweapon::bZoomed(inHand) != 0);
                        ctx.hasLaser = (dx::offsets_deusexweapon.bHasLaser != 0 && dx::deusexweapon::bHasLaser(inHand) != 0);
                        ctx.isLaserOn = (dx::offsets_deusexweapon.bLasing != 0 && dx::deusexweapon::bLasing(inHand) != 0);
                        const bool h2h = (dx::offsets_deusexweapon.bHandToHand != 0 && dx::deusexweapon::bHandToHand(inHand) != 0);
                        const int32_t reloadCnt = (dx::offsets_weapon.ReloadCount != 0) ? static_cast<int32_t>(dx::weapon::ReloadCount(inHand)) : 0;
                        const int32_t clipCnt = (dx::offsets_deusexweapon.ClipCount != 0) ? dx::deusexweapon::ClipCount(inHand) : 0;
                        const int32_t lowWater = (dx::offsets_deusexweapon.LowAmmoWaterMark != 0) ? dx::deusexweapon::LowAmmoWaterMark(inHand) : 0;
                        ctx.canReload = !h2h && reloadCnt > 0;
                        ctx.needsReload = ctx.canReload && clipCnt > 0;
                        ctx.lowOrEmptyClip = ctx.canReload && (clipCnt >= reloadCnt || (reloadCnt - clipCnt) <= std::max(1, lowWater));
                        ctx.hasMultiAmmo = (dx::offsets_deusexweapon.AmmoNames != 0 && dx::deusexweapon::AmmoNames(inHand, 1) != nullptr);

                        const bool nearWall = (dx::offsets_deusexweapon.bNearWall != 0 && dx::deusexweapon::bNearWall(inHand) != 0);
                        if (nearWall) {
                            ctx.fireKind = game::TouchFireKind::Plant;
                        } else if (h2h) {
                            const std::string& wName = inHand->cls->name.str();
                            const bool isThrown = (wName.find("Grenade") != std::string::npos ||
                                                   wName.find("LAM") != std::string::npos ||
                                                   wName.find("Shuriken") != std::string::npos);
                            ctx.fireKind = isThrown ? game::TouchFireKind::Throw : game::TouchFireKind::Melee;
                        } else {
                            ctx.fireKind = game::TouchFireKind::Fire;
                        }
                    } else if (inHand && clsBinoculars && inHand->cls->isChildOf(clsBinoculars)) {
                        const bool active = (dx::offsets_inventory.bActive != 0 && dx::inventory::bActive(inHand) != 0);
                        ctx.hasScope = true;
                        ctx.scopeIsBinoculars = true;
                        ctx.isScoped = active;
                        ctx.fireKind = active ? game::TouchFireKind::DeactivateItem : game::TouchFireKind::UseItem;
                    } else if (inHand) {
                        const bool activatable = (dx::offsets_inventory.bActivatable != 0 && dx::inventory::bActivatable(inHand) != 0);
                        const bool active = (dx::offsets_inventory.bActive != 0 && dx::inventory::bActive(inHand) != 0);
                        if (activatable) {
                            ctx.fireKind = active ? game::TouchFireKind::DeactivateItem : game::TouchFireKind::UseItem;
                        } else if (frob && clsDxMover && frob->cls->isChildOf(clsDxMover)
                            && ((clsLockpick && inHand->cls->isChildOf(clsLockpick)) || (clsNanoKeyRing && inHand->cls->isChildOf(clsNanoKeyRing)))) {
                            ctx.fireKind = game::TouchFireKind::Pick;
                        } else if (frob && clsHackable && frob->cls->isChildOf(clsHackable)
                            && clsMultitool && inHand->cls->isChildOf(clsMultitool)) {
                            ctx.fireKind = game::TouchFireKind::Hack;
                        } else {
                            ctx.fireKind = game::TouchFireKind::None;
                        }
                    }

                    // Scan player's AugmentationSystem once for both context indicators and Aug drawer
                    std::vector<game::TouchAugEntry> augs;
                    const bool collectDrawer = touchOverlay.isAugDrawerOpen();
                    static const dx::Name nameAugSystem("AugmentationSystem");
                    dx::UProperty* augSysProp = player->cls->findProperty(nameAugSystem);
                    dx::UObject* augMgr = (augSysProp && augSysProp->type == dx::PropType::Object)
                        ? *reinterpret_cast<dx::UObject* const*>(player->data + augSysProp->offset)
                        : nullptr;
                    if (augMgr && !augMgr->destroyed && augMgr->cls) {
                        static const dx::Name nameFirstAug("FirstAug");
                        static const dx::Name nameNext("next");
                        static const dx::Name nameHasIt("bHasIt");
                        static const dx::Name nameAlwaysActive("bAlwaysActive");
                        static const dx::Name nameIsActive("bIsActive");
                        static const dx::Name nameHotKeyNum("HotKeyNum");
                        static const dx::Name nameAugName("AugmentationName");
                        dx::UProperty* firstProp = augMgr->cls->findProperty(nameFirstAug);
                        dx::UObject* aug = (firstProp && firstProp->type == dx::PropType::Object)
                            ? *reinterpret_cast<dx::UObject* const*>(augMgr->data + firstProp->offset)
                            : nullptr;
                        for (int guard = 0; aug && !aug->destroyed && aug->cls && guard < 32; ++guard) {
                            auto readBool = [aug](dx::Name propName, bool fallback) {
                                dx::UProperty* p = aug->cls->findProperty(propName);
                                return (p && p->type == dx::PropType::Bool)
                                    ? (*reinterpret_cast<const uint32_t*>(aug->data + p->offset) != 0)
                                    : fallback;
                            };
                            bool hasIt = readBool(nameHasIt, false);
                            bool alwaysActive = readBool(nameAlwaysActive, false);
                            bool isActive = readBool(nameIsActive, false);
                            dx::UProperty* hkProp = aug->cls->findProperty(nameHotKeyNum);
                            int32_t hotKey = (hkProp && hkProp->type == dx::PropType::Int)
                                ? *reinterpret_cast<const int32_t*>(aug->data + hkProp->offset)
                                : 0;
                            if (hasIt && !alwaysActive && hotKey >= 1 && hotKey <= 12) {
                                ctx.hasAnyAug = true;
                                if (isActive) {
                                    ctx.anyAugActive = true;
                                }
                                if (clsAugLight && aug->cls->isChildOf(clsAugLight)) {
                                    ctx.hasLightAug = true;
                                    ctx.lightAugActive = isActive;
                                }
                                if (collectDrawer) {
                                    dx::UProperty* nProp = aug->cls->findProperty(nameAugName);
                                    std::string label;
                                    if (nProp && (nProp->type == dx::PropType::Str || nProp->type == dx::PropType::String)) {
                                        label = *reinterpret_cast<const std::string*>(aug->data + nProp->offset);
                                    }
                                    if (label.empty()) {
                                        label = aug->name.str();
                                    }
                                    if (label.size() > 10) {
                                        label.resize(10);
                                    }
                                    augs.push_back(game::TouchAugEntry {
                                        std::move(label),
                                        static_cast<uint8_t>(dx::IK_F1 + (hotKey - 1)),
                                        hotKey,
                                        isActive,
                                    });
                                }
                            }
                            dx::UProperty* nextProp = aug->cls->findProperty(nameNext);
                            aug = (nextProp && nextProp->type == dx::PropType::Object)
                                ? *reinterpret_cast<dx::UObject* const*>(aug->data + nextProp->offset)
                                : nullptr;
                        }
                        if (collectDrawer) {
                            std::sort(augs.begin(), augs.end(), [](const game::TouchAugEntry& a, const game::TouchAugEntry& b) {
                                return a.hotKeyNum < b.hotKeyNum;
                            });
                            touchOverlay.setAugEntries(std::move(augs));
                        }
                    } else if (collectDrawer) {
                        touchOverlay.setAugEntries({});
                    }
                }
                touchOverlay.setGameContext(ctx);
            } else {
                touchOverlay.setGameContext(game::TouchGameContext {});
            }
            {
                DX_TRACE_SCOPE("DX_RenderOverlay");
                float kx = 0.0f;
                float ky = 0.0f;
                float kw = 0.0f;
                float kh = 0.0f;
                bool keypadOpen = dx::extension::keypadScreenRect(kx, ky, kw, kh);
                touchOverlay.render(
                    renderer->canvas(),
                    dx::iequals(dx::config::language(), "ptb"),
                    dx::extension::wantsMouse() || dx::extension::isModalOpen(),
                    keypadOpen, kx, ky, kw, kh);
                perfOverlay.render(renderer->canvas(), width, height);
            }
            float tCf0 = dx::profNowMs();
            renderer->endFrame();
            float tOvl1 = dx::profNowMs();
            profOvlUiMs = tCf0 - tOvl0;
            profOvlCfMs = tOvl1 - tCf0;
            profOvlMs = tOvl1 - tOvl0;
        }

        std::vector<uint8_t> captureScene(int width, int height)
        {
            dx::Vector location;
            dx::Rotator rotation;
            float fov = 90.0f;
            if (!world || !world->calcView(location, rotation, fov) || width <= 0 || height <= 0) {
                return {};
            }
            int frameW = 0;
            int frameH = 0;
            SDL_GetWindowSizeInPixels(window, &frameW, &frameH);
            if (frameW <= 0 || frameH <= 0) {
                return {};
            }
            renderer->beginFrame(frameW, frameH);
            dx::UObject* player = world->player();
            dx::UObject* viewActor = nullptr;
            if (player && !dx::pawn::bBehindView(player)) {
                viewActor = dx::playerpawn::ViewTarget(player) ? dx::playerpawn::ViewTarget(player) : player;
            }
            renderer->drawScene(world->level, world->actors, location, rotation, displayFov(fov, frameW, frameH), viewActor);
            renderer->endFrame();
            renderer->applyBrightness(static_cast<float>(std::atof(dx::config::system().get(videoSection(), "Brightness").value_or("0.5").c_str())));
            std::vector<uint8_t> pixels;
            int shotWidth = 0;
            int shotHeight = 0;
            renderer->readPixels(pixels, shotWidth, shotHeight);
            if (shotWidth <= 0 || shotHeight <= 0 || pixels.size() < static_cast<size_t>(shotWidth) * static_cast<size_t>(shotHeight) * 4) {
                return {};
            }
            int cropWidth = std::min(shotWidth, shotHeight * width / height);
            int cropHeight = std::min(shotHeight, shotWidth * height / width);
            int left = (shotWidth - cropWidth) / 2;
            int top = (shotHeight - cropHeight) / 2;
            std::vector<uint8_t> out(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
            for (int y = 0; y < height; y++) {
                int y0 = top + y * cropHeight / height;
                int y1 = std::max(top + (y + 1) * cropHeight / height, y0 + 1);
                for (int x = 0; x < width; x++) {
                    int x0 = left + x * cropWidth / width;
                    int x1 = std::max(left + (x + 1) * cropWidth / width, x0 + 1);
                    uint32_t sum[3] = {};
                    for (int sy = y0; sy < y1; sy++) {
                        for (int sx = x0; sx < x1; sx++) {
                            const uint8_t* pixel = pixels.data() + (static_cast<size_t>(sy) * static_cast<size_t>(shotWidth) + static_cast<size_t>(sx)) * 4;
                            sum[0] += pixel[0];
                            sum[1] += pixel[1];
                            sum[2] += pixel[2];
                        }
                    }
                    uint32_t count = static_cast<uint32_t>((y1 - y0) * (x1 - x0));
                    uint8_t* target = out.data() + (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4;
                    target[0] = static_cast<uint8_t>(sum[0] / count);
                    target[1] = static_cast<uint8_t>(sum[1] / count);
                    target[2] = static_cast<uint8_t>(sum[2] / count);
                    target[3] = 255;
                }
            }
            return out;
        }

        void scriptedAction(const std::string& action)
        {
            size_t space = action.find(' ');
            std::string verb = action.substr(0, space);
            std::string rest = space == std::string::npos ? std::string() : action.substr(space + 1);
            if (verb == "press" || verb == "release") {
                uint8_t key = dx::console::keyFromName(rest);
                if (dx::extension::wantsMouse() && (key == dx::IK_LeftMouse || key == dx::IK_RightMouse)) {
                    dx::extension::mouseButton(key, verb == "press");
                } else {
                    handleKey(key, verb == "press");
                }
            } else if (verb == "cursor") {
                float x = 0;
                float y = 0;
                std::sscanf(rest.c_str(), "%f %f", &x, &y);
                dx::extension::mouseMove(x, y);
            } else if (verb == "type") {
                for (char c : rest) {
                    charEvent(c);
                }
            } else if (verb == "ccursor") {
                float x = 0;
                float y = 0;
                std::sscanf(rest.c_str(), "%f %f", &x, &y);
                x += std::floor(static_cast<float>(frameWidth - options.width) * 0.5f);
                y += std::floor(static_cast<float>(frameHeight - options.height) * 0.5f);
                dx::extension::mouseMove(x, y);
            } else if (verb == "mouse") {
                float dx = 0;
                float dy = 0;
                std::sscanf(rest.c_str(), "%f %f", &dx, &dy);
                dx::console::key(dx::IK_MouseX, dx::IST_Axis, dx);
                dx::console::key(dx::IK_MouseY, dx::IST_Axis, -dy);
            } else if (verb == "exec") {
                std::string output = dx::console::execute(world ? world->player() : nullptr, rest);
                if (!output.empty()) {
                    std::printf("%s\n", output.c_str());
                }
            } else if (verb == "shot") {
                pendingShot = rest;
            } else if (verb == "bench") {
                int warm = 300;
                int count = 900;
                char label[64] = {};
                std::sscanf(rest.c_str(), "%d %d %63s", &warm, &count, label);
                benchWarmup = std::max(warm, 0);
                benchFrames = std::max(count, 1);
                benchLabel = label[0] ? label : "run";
                benchSamples.clear();
                benchSamples.reserve(static_cast<size_t>(benchFrames));
                renderer->setBatchProfiling(true);
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "OpenDE_Bench: start label=%s warmup=%d frames=%d", benchLabel.c_str(), benchWarmup, benchFrames);
            } else if (verb == "opt") {
                char key[32] = {};
                int value = 1;
                std::sscanf(rest.c_str(), "%31s %d", key, &value);
                if (std::strcmp(key, "noop") == 0) {
                    dx::vm::skipNoopCalls = value != 0;
                } else if (std::strcmp(key, "vmpropertystep") == 0) {
                    dx::vm::fastPropertyStep = value != 0;
                } else if (std::strcmp(key, "basedactorindex") == 0) {
                    dx::World::useBasedActorIndex = value != 0;
                } else if (std::strcmp(key, "singlescrub") == 0) {
                    dx::World::singleScrub = value != 0;
                } else if (std::strcmp(key, "quadscrub") == 0) {
                    dx::World::quadScrub = value != 0;
                } else if (std::strcmp(key, "shortscrub") == 0) {
                    dx::World::shortScrub = value != 0;
                } else if (std::strcmp(key, "parallelscrub") == 0) {
                    dx::World::parallelScrub = value != 0;
                } else if (std::strcmp(key, "paralleldestroy") == 0) {
                    dx::World::parallelDestroy = value != 0;
                } else if (std::strcmp(key, "classexports") == 0) {
                    dx::objects::cacheClassExports = value != 0;
#ifdef __ANDROID__
                } else if (std::strcmp(key, "liveruntimescrub") == 0) {
                    dx::World::liveRuntimeScrub = value != 0;
                } else if (std::strcmp(key, "provedestroyrelations") == 0) {
                    dx::World::proveDestroyRelations = value != 0;
                } else if (std::strcmp(key, "blockdestroyrelations") == 0) {
                    dx::World::blockDestroyRelations = value != 0;
                } else if (std::strcmp(key, "trackdestroyrelations") == 0) {
                    dx::World::trackDestroyRelations = value != 0;
                } else if (std::strcmp(key, "skipunreferencedscrub") == 0) {
                    dx::World::skipUnreferencedScrub = value != 0;
                } else if (std::strcmp(key, "sequentialrangeindices") == 0) {
                    renderer->setSequentialRangeIndices(value != 0);
                } else if (std::strcmp(key, "indexallactors") == 0) {
                    dx::World::indexAllActors = value != 0;
                } else if (std::strcmp(key, "indexradiusactors") == 0) {
                    dx::World::indexRadiusActors = value != 0;
#endif
                } else if (std::strcmp(key, "basedactorreuse") == 0) {
                    dx::World::reuseBasedActorIndex = value != 0;
                } else if (std::strcmp(key, "cyclepawnindex") == 0) {
                    dx::World::useCyclePawnIndex = value != 0;
                } else if (std::strcmp(key, "uiminimalscale") == 0) {
                    dx::extension::setSkipModalScaleAtMinimum(value != 0);
                } else if (std::strcmp(key, "decalclip") == 0) {
                    renderer->setDecalClipCache(value != 0);
                } else if (std::strcmp(key, "mirrorworker") == 0) {
                    renderer->setParallelMirrorActors(value != 0);
                } else if (std::strcmp(key, "parallelprewarm") == 0) {
                    renderer->setParallelPrewarm(value != 0);
                } else if (std::strcmp(key, "mirrorparallelprewarm") == 0) {
                    renderer->setMirrorParallelPrewarm(value != 0);
                } else if (std::strcmp(key, "parallelmeshemit") == 0) {
                    renderer->setParallelMeshEmit(value != 0);
                } else if (std::strcmp(key, "movermirrorspans") == 0) {
                    renderer->setMoverMirrorSpans(value != 0);
                } else if (std::strcmp(key, "fastscripts") == 0) {
                    dx::vm::setOptionalScriptOverridesEnabled(value != 0);
                } else if (std::strcmp(key, "filterimmortalrefs") == 0) {
                    dx::World::filterImmortalRefs = value != 0;
                } else if (std::strcmp(key, "fastdecalandclean") == 0) {
                    dx::World::fastDecalAndClean = value != 0;
                } else if (std::strcmp(key, "parallelgather") == 0) {
                    renderer->setParallelGather(value != 0);
                } else if (std::strcmp(key, "fastcull") == 0) {
                    renderer->setFastCull(value != 0);
                } else if (std::strcmp(key, "fastprewarm") == 0) {
                    renderer->setFastPrewarm(value != 0);
                } else if (std::strcmp(key, "fasttick") == 0) {
                    dx::World::fastTick = value != 0;
                    renderer->setFastTick(value != 0);
                } else if (std::strcmp(key, "skyactorworker") == 0) {
                    renderer->setParallelSkyActors(value != 0);
                } else if (std::strcmp(key, "skylightscan") == 0) {
                    renderer->setSkyActorsWithLights(value != 0);
                } else if (std::strcmp(key, "lightscanprefetch") == 0) {
                    renderer->setLightScanPrefetch(value != 0);
                } else if (std::strcmp(key, "staticlightshader") == 0) {
                    renderer->setStaticLightShader(value != 0);
                } else if (std::strcmp(key, "litlightmapshader") == 0) {
                    renderer->setLitLightmapShader(value != 0);
                } else if (std::strcmp(key, "bakedlightmapshader") == 0) {
                    renderer->setBakedLightmapShader(value != 0);
                } else if (std::strcmp(key, "streamrangehint") == 0) {
                    renderer->setStreamRangeHint(value != 0);
                } else if (std::strcmp(key, "groupedlightupload") == 0) {
                    renderer->setGroupedLightUpload(value != 0);
                } else if (std::strcmp(key, "actormultitex") == 0) {
                    renderer->setActorMultiTexture(value != 0);
                } else if (std::strcmp(key, "clipactormultitex") == 0) {
                    renderer->setClippedActorTextures(value != 0);
                } else if (std::strcmp(key, "movermirrorindex") == 0) {
                    renderer->setMoverMirrorIndex(value != 0);
                } else if (std::strcmp(key, "bspvisibilitycache") == 0) {
                    renderer->setBspVisibilityCache(value != 0);
                } else if (std::strcmp(key, "bsprangehint") == 0) {
                    renderer->setBspRangeHint(value != 0);
                } else if (std::strcmp(key, "mirrorbspbatch") == 0) {
                    renderer->setMirrorBspBatch(value != 0);
                } else if (std::strcmp(key, "canvasmultitex") == 0) {
                    renderer->canvas().setMultiTextureBatches(value != 0);
                } else if (std::strcmp(key, "canvasfast") == 0) {
                    renderer->canvas().setFastPath(value != 0);
                } else if (std::strcmp(key, "detailfast") == 0) {
                    renderer->setDetailFast(value != 0);
                } else if (std::strcmp(key, "mirrorfast") == 0) {
                    renderer->setMirrorFast(value != 0);
                }
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "OpenDE_Bench: opt %s=%d", key, value);
            } else if (verb == "profdetail") {
                if (world) {
                    world->profDetail = rest == "1";
                }
            } else if (verb == "vmprof") {
                dx::vm::startProfile(std::clamp(std::atoi(rest.c_str()), 1, 600));
            } else if (verb == "perfhud") {
                int modeVal = std::clamp(std::atoi(rest.c_str()), 0, 2);
                dx::config::system().set(videoSection(), "PerformanceHUD", std::to_string(modeVal));
                perfOverlay.setMode(static_cast<game::PerfOverlayMode>(modeVal));
#ifdef OPENDE_PGO_GEN
            } else if (verb == "pgodump") {
#ifdef __ANDROID__
                mkdir("/storage/emulated/0/OpenDE/pgo", 0775);
#endif
                __llvm_profile_set_filename("/storage/emulated/0/OpenDE/pgo/opende.profraw");
                errno = 0;
                int rc = __llvm_profile_write_file();
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "OpenDE_PGO: __llvm_profile_write_file=%d errno=%d", rc, errno);
#endif
            } else if (verb == "gyro") {
                char sub[32] = {};
                int val = 0;
                int parsed = std::sscanf(rest.c_str(), "%31s %d", sub, &val);
                if (parsed >= 2) {
                    if (std::strcmp(sub, "mode") == 0) {
                        dx::config::system().set(videoSection(), "GyroAimMode", std::to_string(std::clamp(val, 0, 2)));
                        applyGyroOptions();
                    } else if (std::strcmp(sub, "sens") == 0) {
                        dx::config::system().set(videoSection(), "GyroSensitivity", std::to_string(std::clamp(val, 0, 5)));
                        applyGyroOptions();
                    } else if (std::strcmp(sub, "axis") == 0) {
                        dx::config::system().set(videoSection(), "GyroAxisMode", std::to_string(std::clamp(val, 0, 2)));
                        applyGyroOptions();
                    } else if (std::strcmp(sub, "inv") == 0) {
                        dx::config::system().set(videoSection(), "GyroInvertY", std::to_string(val != 0 ? 1 : 0));
                        applyGyroOptions();
                    }
                }
                game::GyroDebugInfo gi = gyroAim.debugInfo();
                const game::GyroSettings& gs = gyroAim.settings();
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "OpenDE_Gyro: status backend=%s enabled=%d mode=%d sens=%.2f axis=%d invY=%d rot=%d gyro='%s' grav='%s'(fb=%d,has=%d) samples=%llu/%llu raw=[%.4f,%.4f,%.4f] bias=[%.4f,%.4f,%.4f] up=[%.3f,%.3f,%.3f] out=[%.5f,%.5f]",
                    gi.backend.c_str(),
                    gi.enabled ? 1 : 0,
                    static_cast<int>(gs.mode),
                    static_cast<double>(gs.sensitivity),
                    static_cast<int>(gs.axis),
                    gs.invertY ? 1 : 0,
                    gi.displayRotation,
                    gi.gyroSensorName.c_str(),
                    gi.gravitySensorName.c_str(),
                    gi.usingGravityFallbackAccel ? 1 : 0,
                    gi.hasGravitySample ? 1 : 0,
                    static_cast<unsigned long long>(gi.gyroSamples),
                    static_cast<unsigned long long>(gi.gravitySamples),
                    static_cast<double>(gi.lastScreenGyro[0]),
                    static_cast<double>(gi.lastScreenGyro[1]),
                    static_cast<double>(gi.lastScreenGyro[2]),
                    static_cast<double>(gi.lastBias[0]),
                    static_cast<double>(gi.lastBias[1]),
                    static_cast<double>(gi.lastBias[2]),
                    static_cast<double>(gi.upVec[0]),
                    static_cast<double>(gi.upVec[1]),
                    static_cast<double>(gi.upVec[2]),
                    static_cast<double>(gi.lastOutputYawRad),
                    static_cast<double>(gi.lastOutputPitchRad));
            } else if (verb == "rumble") {
                char sub[32] = {};
                char arg[32] = {};
                int parsed = std::sscanf(rest.c_str(), "%31s %31s", sub, arg);
                if (parsed >= 2) {
                    if (std::strcmp(sub, "test") == 0) {
                        rumble.triggerTestPreset(arg);
                    } else if (std::strcmp(sub, "strength") == 0) {
                        dx::config::system().set(videoSection(), "RumbleStrength", std::to_string(std::clamp(std::atoi(arg), 0, 3)));
                        applyRumbleOptions();
                    } else if (std::strcmp(sub, "target") == 0) {
                        dx::config::system().set(videoSection(), "RumbleTarget", std::to_string(std::clamp(std::atoi(arg), 0, 3)));
                        applyRumbleOptions();
                    } else if (std::strcmp(sub, "touch") == 0) {
                        dx::config::system().set(videoSection(), "TouchHapticsEnabled", std::atoi(arg) != 0 ? "1" : "0");
                        applyRumbleOptions();
                    }
                }
                game::RumbleDebugInfo ri = rumble.debugInfo();
                const game::RumbleSettings& rs = rumble.settings();
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "OpenDE_Rumble: status strength=%d target=%d touch=%d pad=%d(sdl=%d,trig=%d) androidCaps=0x%x out=%s ch=%d low=%.2f high=%.2f events=%llu",
                    static_cast<int>(rs.strength),
                    static_cast<int>(rs.target),
                    rs.touchButtonHaptics ? 1 : 0,
                    ri.controllerConnected ? 1 : 0,
                    ri.controllerHasRumble ? 1 : 0,
                    ri.controllerHasTriggerRumble ? 1 : 0,
                    ri.androidCaps,
                    ri.activeOutput.c_str(),
                    ri.activeChannels,
                    static_cast<double>(ri.currentLow),
                    static_cast<double>(ri.currentHigh),
                    static_cast<unsigned long long>(ri.eventsTriggered));
            } else if (verb == "state") {
                dx::UObject* player = world ? world->player() : nullptr;
                if (player) {
                    dx::Vector location = dx::actor::Location(player);
                    std::printf("player at %.1f %.1f %.1f yaw %d state %s health %d\n", static_cast<double>(location.x), static_cast<double>(location.y), static_cast<double>(location.z), dx::actor::Rotation(player).yaw & 65535, dx::vm::stateName(player).c_str(), dx::pawn::Health(player));
                }
            }
        }

#ifdef __ANDROID__
        void pollAndroidDebugBridge(float delta)
        {
            if ((frame % 10) != 0) {
                return;
            }
            const char* extPath = SDL_GetAndroidExternalStoragePath();
            if (!extPath || !*extPath) {
                return;
            }
            std::string cmdPath = "/storage/emulated/0/OpenDE/debug_cmd.txt";
            struct stat cmdStat {};
            if (::stat(cmdPath.c_str(), &cmdStat) != 0) {
                cmdPath = std::string(extPath) + "/debug_cmd.txt";
                if (::stat(cmdPath.c_str(), &cmdStat) != 0) {
                    return;
                }
            }
            const long long cmdStamp = static_cast<long long>(cmdStat.st_mtim.tv_sec) * 1000000000LL + static_cast<long long>(cmdStat.st_mtim.tv_nsec) + static_cast<long long>(cmdStat.st_size);
            if (cmdStamp == lastDebugCmdStamp) {
                return;
            }
            std::FILE* f = std::fopen(cmdPath.c_str(), "rb");
            if (!f) {
                return;
            }
            std::string contents;
            char buf[1024];
            while (std::size_t n = std::fread(buf, 1, sizeof(buf), f)) {
                contents.append(buf, n);
            }
            std::fclose(f);
            if (std::remove(cmdPath.c_str()) != 0) {
                lastDebugCmdStamp = cmdStamp;
            }

            std::string lastExecOut;
            std::size_t start = 0;
            while (start < contents.size()) {
                std::size_t end = contents.find('\n', start);
                std::string line = (end == std::string::npos)
                    ? contents.substr(start)
                    : contents.substr(start, end - start);
                while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
                    line.pop_back();
                }
                if (!line.empty()) {
                    if (line.rfind("exec ", 0) == 0) {
                        lastExecOut = dx::console::execute(world ? world->player() : nullptr, line.substr(5));
                    } else if (line != "state") {
                        scriptedAction(line);
                    }
                }
                if (end == std::string::npos) {
                    break;
                }
                start = end + 1;
            }

            dx::UObject* player = world ? world->player() : nullptr;
            dx::Vector loc = player ? dx::actor::Location(player) : dx::Vector{0.0f, 0.0f, 0.0f};
            int yaw = player ? (dx::actor::Rotation(player).yaw & 65535) : 0;
            int pitch = player ? (dx::pawn::ViewRotation(player).pitch & 65535) : 0;
            int health = player ? dx::pawn::Health(player) : 0;
            std::string pState = player ? dx::vm::stateName(player).c_str() : "";
            std::string lang = dx::config::system().get("Engine.Engine", "Language").value_or("int");
            float fps = delta > 0.0001f ? (1.0f / delta) : 0.0f;

            char jsonBuf[2048];
            std::snprintf(
                jsonBuf,
                sizeof(jsonBuf),
                "{\"frame\":%d,\"fps\":%.1f,\"tickMs\":%.2f,\"renderMs\":%.2f,\"swapMs\":%.2f,\"res\":[%d,%d],\"wantsMouse\":%s,\"touchEditor\":%s,\"lang\":\"%s\",\"hasPlayer\":%s,\"pos\":[%.1f,%.1f,%.1f],\"yaw\":%d,\"pitch\":%d,\"health\":%d,\"playerState\":\"%s\",\"execOut\":\"%s\"}\n",
                frame,
                static_cast<double>(fps),
                static_cast<double>(profTickMs),
                static_cast<double>(profRenderMs),
                static_cast<double>(profSwapMs),
                frameWidth,
                frameHeight,
                dx::extension::wantsMouse() ? "true" : "false",
                touchOverlay.isEditorOpen() ? "true" : "false",
                lang.c_str(),
                player ? "true" : "false",
                static_cast<double>(loc.x),
                static_cast<double>(loc.y),
                static_cast<double>(loc.z),
                yaw,
                pitch,
                health,
                pState.c_str(),
                lastExecOut.c_str()
            );

            std::string outPath = std::string(extPath) + "/debug_state.json";
            if (std::FILE* out = std::fopen(outPath.c_str(), "wb")) {
                std::fwrite(jsonBuf, 1, std::strlen(jsonBuf), out);
                std::fclose(out);
            }
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "OpenDE_Debug: %s", jsonBuf);
        }
#endif

        void begin()
        {
            for (const std::string& command : options.commands) {
                dx::console::execute(world ? world->player() : nullptr, command);
            }
            last = SDL_GetPerformanceCounter();
        }

        int run()
        {
            begin();
            while (running) {
                step();
            }
            return 0;
        }

        void recordBench(double perfFreqMs, uint64_t tTick0, uint64_t tTick1, uint64_t tRender0, uint64_t tRender1, uint64_t tSwap0, uint64_t tSwap1)
        {
            uint64_t prevSwap = benchLastSwap;
            benchLastSwap = tSwap1;
            if (benchWarmup < 0 || prevSwap == 0) {
                return;
            }
            if (!world || !world->player() || !pendingMap.empty()) {
                return;
            }
            if (benchWarmup > 0) {
                benchWarmup--;
                return;
            }
            auto ms = [perfFreqMs](uint64_t a, uint64_t b) { return static_cast<float>(static_cast<double>(b - a) / perfFreqMs); };
            const auto& st = renderer->stats();
            BenchSample s {};
            s.frame = ms(prevSwap, tSwap1);
            s.tick = ms(tTick0, tTick1);
            s.render = ms(tRender0, tRender1);
            s.hud = profHudMs;
            s.swap = ms(tSwap0, tSwap1);
            s.sync = world->profSyncMs;
            s.actor = world->profActorMs;
            s.ai = world->profAiMs;
            s.cleanup = world->profCleanupMs;
            s.ext = lastExtMs;
            s.proc = lastProcWaitMs;
            s.pg = st.prewarmGatherMs;
            s.p1 = st.prewarmP1Ms;
            s.p2 = st.prewarmP2Ms;
            s.p3 = st.prewarmP3Ms;
            s.actorVm = world->profTickActorVmMs;
            s.playerVm = world->profTickPlayerVmMs;
            s.physics = world->profTickPhysMs;
            s.basedBuilds = world->profBasedIndexBuilds;
            s.basedReuses = world->profBasedIndexReuses;
            s.lgt = st.lightsMs;
            s.occ = st.occludeMs;
            s.sky = st.skyMs;
            s.bsp = st.bspMs;
            s.act = st.actorsMs;
            s.actC = st.actCandMs;
            s.actE = st.actEmitMs;
            s.actVisibility = st.actVisibilityMs;
            s.actMeshEmit = st.actMeshEmitMs;
            s.actBrushEmit = st.actBrushEmitMs;
            s.actF = st.actFlushMs;
            s.brushFlush = st.actBrushFlushMs;
            s.decalFlush = st.actDecalFlushMs;
            s.meshFlush = st.actMeshFlush;
            s.mirrors = st.mirrorsMs;
            s.moverMirrors = st.moverMirrorsMs;
            s.mirrorOcclusion = st.mirrorOcclusionMs;
            s.mirrorScene = st.mirrorSceneMs;
            s.mirrorViews = st.mirrorViews;
            s.ssao = st.ssaoMs;
            s.fxaa = st.fxaaMs;
            s.ticked = world->profTickedCount;
            s.vmCalls = world->profTickVmCount;
            s.actN = st.actActors;
            s.actB = st.actBatches;
            s.dc = st.drawCalls;
            s.tri = st.triangles;
            s.lmUp = st.lightmapUploads;
            benchSamples.push_back(s);
            if (static_cast<int>(benchSamples.size()) < benchFrames) {
                return;
            }
            benchWarmup = -1;
            renderer->setBatchProfiling(false);
            const size_t n = benchSamples.size();
            std::vector<float> frames;
            frames.reserve(n);
            BenchSample sum {};
            double ticked = 0, vmCalls = 0, actN = 0, actB = 0, dc = 0, tri = 0, lmUp = 0, mirrorViews = 0;
            for (const BenchSample& b : benchSamples) {
                frames.push_back(b.frame);
                sum.frame += b.frame; sum.tick += b.tick; sum.render += b.render; sum.swap += b.swap;
                sum.hud += b.hud;
                sum.sync += b.sync; sum.actor += b.actor; sum.ai += b.ai;
                sum.cleanup += b.cleanup; sum.ext += b.ext; sum.proc += b.proc;
                sum.pg += b.pg; sum.p1 += b.p1; sum.p2 += b.p2; sum.p3 += b.p3;
                sum.actorVm += b.actorVm; sum.playerVm += b.playerVm; sum.physics += b.physics;
                sum.basedBuilds += b.basedBuilds; sum.basedReuses += b.basedReuses;
                sum.lgt += b.lgt; sum.occ += b.occ; sum.sky += b.sky; sum.bsp += b.bsp;
                sum.act += b.act; sum.actC += b.actC; sum.actE += b.actE; sum.actF += b.actF;
                sum.actVisibility += b.actVisibility;
                sum.actMeshEmit += b.actMeshEmit;
                sum.actBrushEmit += b.actBrushEmit;
                sum.brushFlush += b.brushFlush;
                sum.decalFlush += b.decalFlush;
                sum.meshFlush.prepareMs += b.meshFlush.prepareMs;
                sum.meshFlush.uploadMs += b.meshFlush.uploadMs;
                sum.meshFlush.submitMs += b.meshFlush.submitMs;
                sum.mirrors += b.mirrors;
                sum.moverMirrors += b.moverMirrors;
                sum.mirrorOcclusion += b.mirrorOcclusion;
                sum.mirrorScene += b.mirrorScene;
                mirrorViews += b.mirrorViews;
                sum.ssao += b.ssao; sum.fxaa += b.fxaa;
                ticked += b.ticked; vmCalls += b.vmCalls; actN += b.actN; actB += b.actB;
                dc += b.dc; tri += b.tri; lmUp += b.lmUp;
            }
            std::sort(frames.begin(), frames.end());
            auto pct = [&frames, n](double p) { return static_cast<double>(frames[std::min(n - 1, static_cast<size_t>(p * static_cast<double>(n - 1) + 0.5))]); };
            const double inv = 1.0 / static_cast<double>(n);
            const double mean = static_cast<double>(sum.frame) * inv;
            char line[1536];
            const int length = std::snprintf(line, sizeof(line),
                "label=%s n=%zu fps=%.2f frame[mean=%.2f p50=%.2f p95=%.2f p99=%.2f max=%.2f] tick=%.2f[sync=%.2f actor=%.2f ai=%.2f ticked=%.0f vm=%.0f] render=%.2f[lgt=%.2f occ=%.2f sky=%.2f bsp=%.2f act=%.2f c=%.2f e=%.2f f=%.2f ssao=%.2f fxaa=%.2f actors=%.1f batches=%.1f dc=%.0f tri=%.0f lmUp=%.1f hud=%.3f] swap=%.2f flush[brush=%.2f decal=%.2f meshPrepare=%.2f meshUpload=%.2f meshSubmit=%.2f] mirrors[total=%.2f occ=%.2f scene=%.2f views=%.1f moverCollect=%.2f] emit[visibility=%.3f mesh=%.3f brush=%.3f] based[builds=%.2f reuses=%.2f]",
                benchLabel.c_str(), n, 1000.0 / mean, mean, pct(0.50), pct(0.95), pct(0.99), static_cast<double>(frames.back()),
                static_cast<double>(sum.tick) * inv, static_cast<double>(sum.sync) * inv, static_cast<double>(sum.actor) * inv, static_cast<double>(sum.ai) * inv, ticked * inv, vmCalls * inv,
                static_cast<double>(sum.render) * inv, static_cast<double>(sum.lgt) * inv, static_cast<double>(sum.occ) * inv, static_cast<double>(sum.sky) * inv, static_cast<double>(sum.bsp) * inv,
                static_cast<double>(sum.act) * inv, static_cast<double>(sum.actC) * inv, static_cast<double>(sum.actE) * inv, static_cast<double>(sum.actF) * inv,
                static_cast<double>(sum.ssao) * inv, static_cast<double>(sum.fxaa) * inv,
                actN * inv, actB * inv, dc * inv, tri * inv, lmUp * inv, sum.hud * inv,
                static_cast<double>(sum.swap) * inv,
                sum.brushFlush * inv, sum.decalFlush * inv,
                sum.meshFlush.prepareMs * inv, sum.meshFlush.uploadMs * inv, sum.meshFlush.submitMs * inv,
                sum.mirrors * inv, sum.mirrorOcclusion * inv, sum.mirrorScene * inv, mirrorViews * inv,
                sum.moverMirrors * inv, sum.actVisibility * inv, sum.actMeshEmit * inv, sum.actBrushEmit * inv,
                sum.basedBuilds * inv, sum.basedReuses * inv);
            const int detailLen = std::snprintf(line + length, (length >= 0 && static_cast<size_t>(length) < sizeof(line)) ? (sizeof(line) - static_cast<size_t>(length)) : 0,
                " tickDetail[cleanup=%.2f ext=%.2f proc=%.2f] prewarm[g=%.2f p1=%.2f p2=%.2f p3=%.2f]",
                sum.cleanup * inv, sum.ext * inv, sum.proc * inv, sum.pg * inv, sum.p1 * inv, sum.p2 * inv, sum.p3 * inv);
            const int totalLen = length + std::max(0, detailLen);
            if (world->profDetail && totalLen >= 0 && static_cast<size_t>(totalLen) < sizeof(line)) {
                std::snprintf(line + totalLen, sizeof(line) - static_cast<size_t>(totalLen),
                    " tickVm[actorVm=%.3f playerVm=%.3f physics=%.3f]",
                    sum.actorVm * inv, sum.playerVm * inv, sum.physics * inv);
            }
            const auto& canvasSt = renderer->stats();
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "OpenDE_Bench: %s canvas[b=%d v=%d samp=%d scis=%d tex=%d st=%d]",
                line, canvasSt.canvasBatches, canvasSt.canvasVerts, canvasSt.canvasSamplerSwitches,
                canvasSt.canvasScissorSwitches, canvasSt.canvasTexSwitches, canvasSt.canvasStateSwitches);
#ifdef __ANDROID__
            if (std::FILE* out = std::fopen("/storage/emulated/0/OpenDE/bench_results.txt", "ab")) {
                std::fprintf(out, "%s\n", line);
                std::fclose(out);
            } else if (const char* extPath = SDL_GetAndroidExternalStoragePath()) {
                std::string outPath = std::string(extPath) + "/bench_results.txt";
                if (std::FILE* out2 = std::fopen(outPath.c_str(), "ab")) {
                    std::fprintf(out2, "%s\n", line);
                    std::fclose(out2);
                }
            }
#endif
            benchSamples.clear();
        }

        void step()
        {
            processEvents();
            if (inBackground) {
                SDL_Delay(50);
                return;
            }
            uint64_t now = SDL_GetPerformanceCounter();
            float delta = static_cast<float>(now - last) / static_cast<float>(SDL_GetPerformanceFrequency());
            last = now;
            if (options.frames >= 0) {
                delta = 1.0f / 30.0f;
            }
            pollGamepad(delta);
            touchOverlay.emitAxes(touchCallbacks());
            bool modal = dx::extension::isModalOpen();
            if ((modal && !wasModalOpen) || touchOverlay.isEditorOpen()) {
                dx::console::releaseAllKeys();
                resetTouchControls();
            }
            wasModalOpen = modal;
            bool gui = dx::extension::wantsMouse() || modal || touchOverlay.isEditorOpen();
            if (gui != guiMode) {
                guiMode = gui;
                SDL_SetWindowRelativeMouseMode(window, !gui);
#ifndef __ANDROID__
                float cursorX = 0;
                float cursorY = 0;
                if (gui && dx::extension::cursorPosition(cursorX, cursorY)) {
                    int windowWidth = 0;
                    int windowHeight = 0;
                    SDL_GetWindowSize(window, &windowWidth, &windowHeight);
                    int drawWidth = 0;
                    int drawHeight = 0;
                    SDL_GetWindowSizeInPixels(window, &drawWidth, &drawHeight);
                    if (drawWidth > 0 && drawHeight > 0) {
                        SDL_WarpMouseInWindow(window, cursorX * static_cast<float>(windowWidth) / static_cast<float>(drawWidth), cursorY * static_cast<float>(windowHeight) / static_cast<float>(drawHeight));
                    }
                }
#endif
            }
            viewportTime += static_cast<double>(delta);
            static float cachedBrightness = 0.5f;
            if (gui || frame == 0 || (frame % 30) == 0) {
                applyPlayerSpeed();
                dx::deusex::applyVanillaFixes();
                applyRenderOptions();
                cachedBrightness = static_cast<float>(std::atof(dx::config::system().get(videoSection(), "Brightness").value_or("0.5").c_str()));
            }
            pollGyro(gui);
            const double perfFreqMs = static_cast<double>(SDL_GetPerformanceFrequency()) / 1000.0;
            uint64_t tTick0 = SDL_GetPerformanceCounter();
            {
                DX_TRACE_SCOPE("DX_Tick");
                if (world && !touchOverlay.isEditorOpen()) {
                    if (renderer) {
                        renderer->beginAsyncProcedural(viewportTime);
                    }
                    world->tick(delta);
                }
                dx::deusex::flushPendingLocalization(world.get());
                uint64_t tExt0 = SDL_GetPerformanceCounter();
                dx::extension::tick(delta);
                lastExtMs = static_cast<float>(static_cast<double>(SDL_GetPerformanceCounter() - tExt0) / perfFreqMs);
#ifdef __ANDROID__
                {
                    bool wantTextInput = !lastInputWasGamepad && dx::extension::isEditFocused();
                    if (wantTextInput != textInputRequested) {
                        textInputRequested = wantTextInput;
                        if (wantTextInput) {
                            SDL_StartTextInput(window);
                        } else {
                            SDL_StopTextInput(window);
                        }
                    }
                }
#endif
                dx::UObject* console = scriptConsole();
                if (console) {
                    static const dx::Name nameConsoleTick("Tick");
                    dx::vm::Call(console, nameConsoleTick).f(delta).run();
                    int consoleHeight = 0;
                    SDL_GetWindowSizeInPixels(window, nullptr, &consoleHeight);
                    dx::console::ConsoleLines(console) = static_cast<int32_t>(std::min(dx::console::ConsolePos(console) * static_cast<float>(consoleHeight), static_cast<float>(consoleHeight)));
                }
                if (renderer) {
                    uint64_t tProc0 = SDL_GetPerformanceCounter();
                    renderer->waitAsyncProcedural();
                    lastProcWaitMs = static_cast<float>(static_cast<double>(SDL_GetPerformanceCounter() - tProc0) / perfFreqMs);
                }
                handleTravel();
                bool rumbleGameplay = !gui && !inBackground && world && !world->paused && !touchOverlay.isEditorOpen();
                rumble.samplePlayerState(world ? world->player() : nullptr, delta, rumbleGameplay);
                rumble.update(delta, gui || inBackground || !world || world->paused || touchOverlay.isEditorOpen(), lastInputWasGamepad);
            }
            uint64_t tTick1 = SDL_GetPerformanceCounter();
            int width = 0;
            int height = 0;
            SDL_GetWindowSizeInPixels(window, &width, &height);
            uint64_t tRender0 = SDL_GetPerformanceCounter();
            {
                DX_TRACE_SCOPE("DX_Render");
                render(width, height);
                DX_TRACE_SCOPE("DX_RenderBrightness");
                renderer->applyBrightness(cachedBrightness);
            }
            uint64_t tRender1 = SDL_GetPerformanceCounter();
            if (!pendingShot.empty()) {
                std::vector<uint8_t> pixels;
                int shotWidth = 0;
                int shotHeight = 0;
                renderer->readPixels(pixels, shotWidth, shotHeight);
                saveBmp(pendingShot, pixels, shotWidth, shotHeight);
                pendingShot.clear();
            }
            frame++;
#ifdef __ANDROID__
            pollAndroidDebugBridge(delta);
            {
                std::string vmReport;
                if (dx::vm::finishProfileFrame(vmReport)) {
                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "OpenDE_VMProf:\n%s", vmReport.c_str());
                }
            }
#endif
            for (const auto& [actionFrame, action] : options.actions) {
                if (actionFrame == frame) {
                    scriptedAction(action);
                }
            }
            if (options.frames >= 0 && frame >= options.frames) {
                if (!options.screenshot.empty()) {
                    std::vector<uint8_t> pixels;
                    int shotWidth = 0;
                    int shotHeight = 0;
                    renderer->readPixels(pixels, shotWidth, shotHeight);
                    saveBmp(options.screenshot, pixels, shotWidth, shotHeight);
                }
                running = false;
            }
            const dx::Vector audioLoc = viewLocation;
            const dx::Rotator audioRot = viewRotation;
            const float audioDelta = delta;
            dx::World* syncWorld = (world && world->levelInfo && !world->paused) ? world.get() : nullptr;
            audioWorker.run([audioLoc, audioRot, audioDelta, syncWorld]() {
                dx::audio::update(audioLoc, audioRot, audioDelta);
                if (syncWorld) {
                    syncWorld->preSyncCollisionHash();
                }
            });
            uint64_t tSwap0 = SDL_GetPerformanceCounter();
            {
                DX_TRACE_SCOPE("DX_Swap");
                SDL_GL_SwapWindow(window);
            }
            uint64_t tSwap1 = SDL_GetPerformanceCounter();
            audioWorker.wait();
            auto ema = [](float prev, float sample) { return prev <= 0.001f ? sample : (prev * 0.9f + sample * 0.1f); };
            profTickMs = ema(profTickMs, static_cast<float>(static_cast<double>(tTick1 - tTick0) / perfFreqMs));
            profRenderMs = ema(profRenderMs, static_cast<float>(static_cast<double>(tRender1 - tRender0) / perfFreqMs));
            profSwapMs = ema(profSwapMs, static_cast<float>(static_cast<double>(tSwap1 - tSwap0) / perfFreqMs));
            if (perfOverlay.mode() != game::PerfOverlayMode::Off && perfLastSwap != 0) {
                const auto& st = renderer->stats();
                game::PerfOverlaySample ps {};
                ps.frameMs = static_cast<float>(static_cast<double>(tSwap1 - perfLastSwap) / perfFreqMs);
                ps.tickMs = profTickMs;
                ps.renderMs = profRenderMs;
                ps.swapMs = profSwapMs;
                ps.tickActorMs = world ? world->profActorMs : 0.0f;
                ps.tickAiMs = world ? world->profAiMs : 0.0f;
                ps.tickedActors = world ? world->profTickedCount : 0;
                ps.lightsMs = st.lightsMs;
                ps.occludeMs = st.occludeMs;
                ps.skyMs = st.skyMs;
                ps.bspMs = st.bspMs;
                ps.actorsMs = st.actorsMs;
                ps.actEmitMs = st.actEmitMs;
                ps.actFlushMs = st.actFlushMs;
                ps.ssaoMs = st.ssaoMs;
                ps.fxaaMs = st.fxaaMs;
                ps.actActors = st.actActors;
                ps.actBatches = st.actBatches;
                ps.drawCalls = st.drawCalls;
                ps.triangles = st.triangles;
                ps.meshFast = st.meshFast;
                ps.meshFull = st.meshFull;
                ps.meshRebuild = st.meshRebuild;
                ps.width = width;
                ps.height = height;
                perfOverlay.pushSample(ps);
            }
            perfLastSwap = tSwap1;
            recordBench(perfFreqMs, tTick0, tTick1, tRender0, tRender1, tSwap0, tSwap1);
#ifdef __ANDROID__
            if ((frame % 120) == 0) {
                float fps = delta > 0.0001f ? (1.0f / delta) : 0.0f;
                const auto& st = renderer->stats();
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "OpenDE_Perf: frame=%d fps=%.1f tick=%.2f[s=%.2f a=%.2f ai=%.2f n=%d] render=%.2f (lgt=%.2f occ=%.2f sky=%.2f bsp=%.2f act=%.2f[w=%.2f c=%.2f e=%.2f f=%.2f t=%.2f(s=%.2f[%d/%d] u=%.2f d=%.2f[%d]) n=%d b=%d m=%d/%d/%d(g=%d u=%d l=%d)] cor=%.2f hud=%.2f ovl=%.2f(ui=%.2f cf=%.2f) ssao=%.2f fxaa=%.2f dc=%d tri=%d lmUp=%d) swap=%.2f res=%dx%d mirrorBspMerges=%d",
                    frame, static_cast<double>(fps),
                    static_cast<double>(profTickMs),
                    static_cast<double>(world ? world->profSyncMs : 0.0f),
                    static_cast<double>(world ? world->profActorMs : 0.0f),
                    static_cast<double>(world ? world->profAiMs : 0.0f),
                    world ? world->profTickedCount : 0,
                    static_cast<double>(profRenderMs),
                    static_cast<double>(st.lightsMs), static_cast<double>(st.occludeMs),
                    static_cast<double>(st.skyMs), static_cast<double>(st.bspMs),
                    static_cast<double>(st.actorsMs),
                    static_cast<double>(st.actWaitMs),
                    static_cast<double>(st.actCandMs), static_cast<double>(st.actEmitMs), static_cast<double>(st.actFlushMs),
                    static_cast<double>(st.actTransMs),
                    static_cast<double>(st.transSurfMs), st.transSurfCalls, st.transSurfaces,
                    static_cast<double>(st.transUpMs), static_cast<double>(st.transDrawMs), st.transDraws,
                    st.actActors, st.actBatches,
                    st.meshFast, st.meshFull, st.meshRebuild, st.meshRebGeom, st.meshRebUncache, st.meshRebLight,
                    static_cast<double>(st.coronasMs),
                    static_cast<double>(profHudMs), static_cast<double>(profOvlMs),
                    static_cast<double>(profOvlUiMs), static_cast<double>(profOvlCfMs),
                    static_cast<double>(st.ssaoMs), static_cast<double>(st.fxaaMs),
                    st.drawCalls, st.triangles, st.lightmapUploads,
                    static_cast<double>(profSwapMs), width, height, st.mirrorBspMerges);
                if (world && world->profDetail) {
                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "OpenDE_Tick: pVm=%.2f aVm=%.2f cnt=%d top=%s(%.2f) phys=%.2f",
                        static_cast<double>(world->profTickPlayerVmMs),
                        static_cast<double>(world->profTickActorVmMs),
                        world->profTickVmCount,
                        world->profTickTopClass ? world->profTickTopClass : "",
                        static_cast<double>(world->profTickTopMs),
                        static_cast<double>(world->profTickPhysMs));
                    if (!world->profClassStats.empty()) {
                        std::vector<std::pair<dx::UClass*, std::pair<float, int>>> ranked(world->profClassStats.begin(), world->profClassStats.end());
                        std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.second.first > b.second.first; });
                        std::string summary;
                        for (size_t i = 0; i < std::min<size_t>(5, ranked.size()); i++) {
                            char buf[96];
                            std::snprintf(buf, sizeof(buf), "%s(%.2f/%d) ", ranked[i].first->name.c_str(), static_cast<double>(ranked[i].second.first), ranked[i].second.second);
                            summary += buf;
                        }
                        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "OpenDE_TickTop: %s", summary.c_str());
                    }
                }
            }
#endif
            limitFrameRate();
        }

        bool isRunning() const
        {
            return running;
        }

    private:
        SDL_Window* window;
        Options options;
        std::unique_ptr<dx::SceneRenderer> renderer;
        std::unique_ptr<dx::World> world;
        dx::UObject* canvasObject = nullptr;
        struct BenchSample {
            float frame, tick, render, swap, sync, actor, ai, lgt, occ, sky, bsp, act, actC, actE, actF, ssao, fxaa;
            float hud;
            float actorVm, playerVm, physics;
            float cleanup, ext, proc, pg, p1, p2, p3;
            int basedBuilds, basedReuses;
            float actVisibility, actMeshEmit, actBrushEmit;
            float brushFlush, decalFlush;
            float mirrors, moverMirrors, mirrorOcclusion, mirrorScene;
            dx::BatchFlushStats meshFlush;
            int ticked, vmCalls, actN, actB, dc, tri, lmUp, mirrorViews;
        };
        int benchWarmup = -1;
        long long lastDebugCmdStamp = 0;
        uint64_t benchLastSwap = 0;
        int benchFrames = 0;
        std::string benchLabel;
        std::vector<BenchSample> benchSamples;
        std::string pendingMap;
        int32_t pendingTravelType = dx::TRAVEL_Partial;
        std::string pendingShot;
        dx::Vector viewLocation;
        dx::Rotator viewRotation;
        float viewFov = 90;
        int frameWidth = 1;
        double viewportTime = 0;
        int frameHeight = 1;
        bool running = true;
        uint64_t last = 0;
        int frame = 0;
        bool guiMode = true;
        bool wasModalOpen = false;
        SDL_Gamepad* controller = nullptr;
        SDL_JoystickID controllerId = 0;
        uint32_t prevControllerButtons = 0;
        float prevLeftStickX = 0.0f;
        float prevLeftStickY = 0.0f;
        float prevRightStickX = 0.0f;
        float prevRightStickY = 0.0f;
        float prevLeftTrigger = 0.0f;
        float prevRightTrigger = 0.0f;
        uint8_t repeatKey = dx::IK_None;
        uint8_t prevStickRepeatKey = dx::IK_None;
        float repeatTimer = 0.0f;
        bool hasMenuFinger = false;
        SDL_FingerID menuFinger = 0;
        bool textInputRequested = false;
        bool lastInputWasGamepad = false;
        bool touchCompassOpensImages = false;
        game::TouchOverlayManager touchOverlay;
        game::PerfOverlay perfOverlay;
        game::GyroAim gyroAim;
        game::RumbleEngine rumble;
        int gyroRotationPollCounter = 0;
        uint64_t perfLastSwap = 0;
        dx::UClass* touchEditorChoiceClass = nullptr;
        float appliedPlayerSpeed = 1.0f;
        int appliedVSync = -1;
        bool inBackground = false;
        int appliedFrameRateLimit = 0;
        int displayRefreshRate = 60;
        uint64_t frameDeadline = 0;
        float profTickMs = 0.0f;
        float profRenderMs = 0.0f;
        float profHudMs = 0.0f;
        float profOvlMs = 0.0f;
        float profOvlUiMs = 0.0f;
        float profOvlCfMs = 0.0f;
        float profSwapMs = 0.0f;
        float lastExtMs = 0.0f;
        float lastProcWaitMs = 0.0f;
        std::unordered_map<dx::UClass*, std::pair<float, float>> basePlayerSpeeds;

        struct AudioWorker {
            std::thread thread;
            std::mutex mutex;
            std::condition_variable cv;
            std::function<void()> task;
            bool busy = false;
            bool stop = false;

            AudioWorker()
            {
                thread = std::thread([this]() {
                    while (true) {
                        std::function<void()> fn;
                        {
                            std::unique_lock<std::mutex> lock(mutex);
                            cv.wait(lock, [this]() { return stop || busy; });
                            if (stop && !busy) {
                                return;
                            }
                            fn = std::move(task);
                        }
                        if (fn) {
                            fn();
                        }
                        {
                            std::lock_guard<std::mutex> lock(mutex);
                            task = nullptr;
                            busy = false;
                        }
                        cv.notify_all();
                    }
                });
            }

            ~AudioWorker()
            {
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    stop = true;
                }
                cv.notify_all();
                if (thread.joinable()) {
                    thread.join();
                }
            }

            void run(std::function<void()> fn)
            {
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    task = std::move(fn);
                    busy = true;
                }
                cv.notify_one();
            }

            void wait()
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock, [this]() { return !busy; });
            }
        } audioWorker;
    };
}

int main(int argc, char** argv)
{
    Options options = parseOptions(argc, argv);
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#ifdef __ANDROID__
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK | SDL_INIT_SENSOR)) {
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK)) {
            if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
                std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
                return 1;
            }
        }
    }
    bool returnToLauncher = false;
#ifdef OPENDEX_HAS_DXLAUNCHER
    if (!options.noLauncher && options.frames < 0 && options.map.empty()) {
        game::LauncherParams launcherParams;
#ifdef __ANDROID__
        launcherParams.gameRoot = options.gameDir;
#else
        launcherParams.gameRoot = !options.gameDir.empty()
            ? options.gameDir
            : dx::config::findGameRoot(DEUSEX_GAME_DATA).string();
#endif
        launcherParams.fontsDir = options.launcherFonts;
#ifdef __ANDROID__
        if (launcherParams.fontsDir.empty()) {
            if (const char* extPath = SDL_GetAndroidExternalStoragePath()) {
                launcherParams.fontsDir = (std::filesystem::path(extPath) / "dxlauncher" / "fonts").string();
            }
        }
#endif
        launcherParams.initialMod = options.mod;
        game::LauncherOutcome outcome = game::runDXLauncher(launcherParams);
        if (outcome.action == game::LauncherAction::Quit) {
            SDL_Quit();
            return 0;
        }
        if (!outcome.gameRoot.empty()) {
            options.gameDir = outcome.gameRoot;
        }
        options.mod = outcome.modId;
        if (!outcome.startUrl.empty()) {
            options.map = outcome.startUrl;
        }
        returnToLauncher = outcome.returnAfterPlaying;
    }
#endif
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#endif
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
#ifdef __ANDROID__
    SDL_WindowFlags gameWindowFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_FULLSCREEN;
#else
    SDL_WindowFlags gameWindowFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE;
#endif
    SDL_Window* window = SDL_CreateWindow("Deus Ex", options.width, options.height, gameWindowFlags);
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GLContext context = SDL_GL_CreateContext(window);
    if (!context) {
        std::fprintf(stderr, "SDL_GL_CreateContext failed: %s\n", SDL_GetError());
        return 1;
    }
    if (!gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress))) {
        std::fprintf(stderr, "failed to load OpenGL\n");
        return 1;
    }
    SDL_GL_SetSwapInterval(options.frames >= 0 ? 0 : 1);
#ifndef __ANDROID__
    SDL_StartTextInput(window);
#endif
    SDL_HideCursor();
    dx::vm::setCriticalHandler([window](const std::string& message) {
        std::fprintf(stderr, "Critical Error: %s\n", message.c_str());
        std::fflush(stderr);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Critical Error", message.c_str(), window);
        std::_Exit(1);
    });
#ifdef __EMSCRIPTEN__
    try {
        Game* game = new Game(window, options);
        if (!game->start()) {
            std::fprintf(stderr, "failed to start game\n");
            return 1;
        }
        game->begin();
        emscripten_set_click_callback("#fullscreen", nullptr, true, [](int, const EmscriptenMouseEvent*, void*) -> EM_BOOL {
            dx::console::toggleFullscreenHook();
            return true;
        });
        emscripten_set_main_loop_arg(
            [](void* argument) {
                Game* running = static_cast<Game*>(argument);
                try {
                    running->step();
                } catch (const std::exception& error) {
                    std::fprintf(stderr, "error: %s\n", error.what());
                    emscripten_cancel_main_loop();
                    return;
                }
                if (!running->isRunning()) {
                    emscripten_cancel_main_loop();
                }
            },
            game, 0, true);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "error: %s\n", error.what());
        return 1;
    }
    return 0;
#else
    int result = 0;
    try {
        Game game(window, options);
        if (!game.start()) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "failed to start game");
            std::fprintf(stderr, "failed to start game\n");
            result = 1;
        } else {
            result = game.run();
        }
    } catch (const std::exception& error) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "error: %s", error.what());
        std::fprintf(stderr, "error: %s\n", error.what());
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Deus Ex", error.what(), window);
        result = 1;
    }
    dx::audio::shutdown();
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
#ifdef __ANDROID__
    if (returnToLauncher && result == 0) {
        callOpenDEActivityVoidMethod("restartToLauncher");
    }
#endif
#ifdef OPENDE_PGO_GEN
    __llvm_profile_write_file();
#endif
    SDL_Quit();
    return result;
#endif
}
