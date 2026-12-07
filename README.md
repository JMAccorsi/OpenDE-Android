<div align="center">

<br />

<img src="assets/opende-logo.png" alt="OpenDE" width="560" />

<h3>Native Android Port of OpenDE — <em>Deus Ex</em> (2000) on SDL3 &amp; OpenGL ES 3.2</h3>

<p>
  <a href="https://github.com/JMAccorsi/OpenDE-Android/releases"><img src="https://img.shields.io/github/v/release/JMAccorsi/OpenDE-Android?include_prereleases&style=for-the-badge&logo=android&logoColor=white&color=1f6feb" alt="Latest Release" /></a>
  <img src="https://img.shields.io/badge/Android-8.0%2B%20(arm64--v8a)-3DDC84?style=for-the-badge&logo=android&logoColor=white" alt="Android 8.0+ arm64-v8a" />
  <img src="https://img.shields.io/badge/Renderer-OpenGL%20ES%203.2-5586A4?style=for-the-badge&logo=opengl&logoColor=white" alt="OpenGL ES 3.2" />
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-blue?style=for-the-badge" alt="MIT License" /></a>
</p>

<p>
  <a href="#key-features">Features</a> &nbsp;·&nbsp;
  <a href="#quick-start">Quick Start</a> &nbsp;·&nbsp;
  <a href="#controls--input">Controls</a> &nbsp;·&nbsp;
  <a href="#building">Building</a> &nbsp;·&nbsp;
  <a href="#credits--upstream">Credits</a>
</p>

</div>

---

**OpenDE Android** is a native `arm64-v8a` port of **[OpenDE](https://github.com/jarmitage99/OpenDE)** — an open-source C++23 reimplementation of the *Deus Ex* (2000) engine that executes the original game's UnrealScript bytecode directly from the shipped `.u` packages on **SDL3** and **OpenGL ES 3.2**.

> [!IMPORTANT]
> **Original Game Data Required:** You must own *Deus Ex: Game of the Year Edition* (`1112fm`, Steam or GOG). No copyrighted game files are included in this repository or its releases. You can download or extract your copy **directly on your Android device** using the built-in launcher — no PC required.

---

## Key Features

| Area | Highlights |
| :--- | :--- |
| **Unified SDL3 Launcher** | Built-in `DXLauncher` (adapted from [JuggyMcNutty/deusex-launcher](https://github.com/JuggyMcNutty/deusex-launcher)) with touch & gamepad navigation, live save thumbnails, Saves browser, Screenshots gallery, Mods & Profiles manager, Settings, and interactive 3D controller remapper. |
| **No-PC Game Setup** | Install *Deus Ex GOTY* directly on-device via **Steam Login / QR Code** ([JavaSteam](https://github.com/Longi94/JavaSteam)), native **GOG Inno Setup `.exe` extractor**, or by pointing to an existing folder on internal storage or SD card. |
| **Full Gamepad Support** | Powered by [DXController](https://github.com/dsgls/DXController): weapon & augmentation radial wheels, on-screen keyboard, full navigation across menus/terminals/ATMs/keypads, custom stick curves & deadzones, and rotating autosaves. |
| **Gyro & Touch Controls** | High-rate NDK IMU & external controller gyroscope aiming (`Auto Gravity`, `Yaw`, `Roll`) plus customizable touch controls with live Layout Editor (drag, scale, opacity) that auto-hide when a gamepad or keyboard is used. |
| **Modern Rendering** | OpenGL ES 3.2 backend with Hor+ widescreen & ultrawide (`> 16:9`) HUD support, anisotropic & trilinear filtering, MSAA/FXAA, bicubic smooth lightmaps, granular UI scaling (`0.25x` steps + `Auto`), Performance HUD, and thermal frame pacing. |
| **Localization & OTA** | Full **English** and **Portuguese (PT-BR)** live localization, plus built-in **GitHub OTA Updates** with SHA-256 verification and in-place installation. |

---

## Quick Start

> **Requirements:** Android 8.0+ (API 26+) on an `arm64-v8a` device.

1. **Install the APK** — Download the latest `openDE-v*-arm64-v8a.apk` from the **[Releases](https://github.com/JMAccorsi/OpenDE-Android/releases)** page.
2. **Add your game data** — Launch **OpenDE** and open **Install & Updates...** (or follow the first-run wizard) to choose one of three methods:
   - **Steam:** Sign in via Steam Guard QR code or credentials to download *Deus Ex GOTY* (App `6910` / Depot `6911`).
   - **GOG Installer:** Pick your `setup_deus_ex_goty*.exe` file to extract it natively on-device.
   - **Existing Folder:** Select a folder containing `System/`, `Maps/`, `Textures/`, `Sounds/`, and `Music/`.
3. **Play** — Tap **Play** or **Continue** to jump right in.

---

## Controls & Input

- **Handhelds & Gamepads** *(Retroid, Odin, Xbox, DualSense, Switch Pro, etc.)*: Full plug-and-play support via `DXController` with radial weapon/augmentation wheels and an interactive 3D controller button remapper inside the launcher.
- **Gyroscope Aiming:** Supports both built-in phone/handheld IMU sensors and external SDL3 controller gyros, with configurable activation modes (`Off`, `Always On`, `Aim`, `Scope`).
- **Touchscreen:** Virtual stick, action buttons, quick-save, Security Pad exit button, and a live on-screen Layout Editor. Automatically hides whenever physical input is detected.
- **Keyboard & Mouse:** Supported out of the box.

---

## Building

<details>
<summary><strong>Android (Gradle + NDK)</strong></summary>

Requires **Android SDK (API 34)**, **NDK `26.3.11579264`**, **CMake `3.30.5`**, and **JDK 17**:

```bash
cd android
./gradlew assembleRelease
```

</details>

<details>
<summary><strong>Desktop (Linux / Windows / macOS) &amp; Web</strong></summary>

All upstream CMake targets (`deusex`, `deused`, `ucc`, `unit-tests`, and Emscripten WebGL 2) remain supported. All C/C++ dependencies are vendored under `vendor/`:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

- Copy *Deus Ex GOTY (`1112fm`)* data into `game-data/` or set `DEUSEX_GAME_DATA=/path/to/deusex`.
- Useful flags: `-DSKIP_QA=ON` (skip `clang-format`), `-DSKIP_UT=ON` (skip unit tests).

</details>

---

## Credits & Upstream

This project stands on the shoulders of the *Deus Ex* and open-source communities:

- **[OpenDE](https://github.com/jarmitage99/OpenDE)** — Upstream open-source *Deus Ex* engine & editor by **[jarmitage99](https://github.com/jarmitage99)** (MIT License), with special thanks to Unreal Engine 1 / *Deus Ex* legends credited upstream: **gildor**, **dpJudas**, **jmarshall**, **AnthraX**, and **Marco888**.
- **[DXLauncher (`deusex-launcher`)](https://github.com/JuggyMcNutty/deusex-launcher)** — Native SDL3 launcher UI toolkit, asset parser, 3D controller preview, and theme system by **[JuggyMcNutty](https://github.com/JuggyMcNutty)**.
- **[DXController](https://github.com/dsgls/DXController)** — Full gamepad navigation, radial weapon/aug wheels, on-screen keyboard, and rotating autosaves by **[dsgls](https://github.com/dsgls)** (with thanks to **mkentie** for [Deus Exe](https://kentie.net/article/dxguide/)).
- **[JavaSteam](https://github.com/Longi94/JavaSteam)** — Native Java Steam client & DepotDownloader by **[Longi94 / Dragonbra](https://github.com/Longi94)**.

<details>
<summary><strong>Third-Party Libraries</strong></summary>

- **[SDL3](https://github.com/libsdl-org/SDL)** & **[SDL3_ttf](https://github.com/libsdl-org/SDL_ttf)** — Windowing, input, gamepad/gyroscope sensors, audio, and text rendering
- **[FreeType](https://gitlab.freedesktop.org/freetype/freetype)** — Font rasterization
- **[libxmp](https://github.com/libxmp/libxmp)** — Tracker music (`.umx`) playback
- **[miniaudio](https://github.com/mackron/miniaudio)** — Low-level audio backend
- **[glad](https://github.com/Dav1dde/glad)** — OpenGL / OpenGL ES loader
- **[stb](https://github.com/nothings/stb)** — Image decoding (`stb_image`)
- **[ZXing](https://github.com/zxing/zxing)** — Steam Guard QR code rendering
- **[BouncyCastle](https://github.com/bcgit/bc-java)** — Cryptography for Steam authentication
- **[Apache Commons Compress](https://github.com/apache/commons-compress)** & **[XZ for Java](https://github.com/tukaani-project/xz-java)** — Archive & LZMA decompression

</details>

---

### Legal & Transparency

- **Deus Ex (2000)** is owned by **Ion Storm / Eidos Interactive / Square Enix / Embracer Group**. No proprietary game assets are distributed in this repository or its releases.
- **AI-Assisted Development Notice:** Parts of this Android port, its launcher integration, native installers, and bug fixes were developed and debugged with AI assistance.
