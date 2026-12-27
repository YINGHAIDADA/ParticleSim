#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/html5.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Export.h"
#include "Hud.h"
#include "ParticleSim.h"
#include "logger.h"
#include "render/presenter.h"

namespace {

#ifdef __EMSCRIPTEN__
EM_JS(void, webStatus, (const char* message), {
    Module['particleSimStatus'](UTF8ToString(message));
});
EM_JS(bool, webCanvasFocused, (), {
    return !document.hidden && document.activeElement === Module['canvas'];
});
EM_JS(void, webSyncPersistentFilesystem, (), {
    if (typeof FS === 'undefined' || typeof FS.syncfs !== 'function') return;
    FS.syncfs(false, function (err) {
        if (err) console.error('ParticleSim: IndexedDB sync failed', err);
    });
});
EM_JS(int, webDownloadFile, (const char* name, const uint8_t* data, int size), {
    if (typeof Module['particleSimDownload'] !== 'function') return 0;
    try {
        Module['particleSimDownload'](UTF8ToString(name), HEAPU8.slice(data, data + size));
        return 1;
    } catch (err) {
        console.error('ParticleSim: download failed', err);
        return 0;
    }
});
EM_JS(bool, webStartWebmRecording, (), {
    return typeof Module['particleSimStartWebm'] === 'function' && Module['particleSimStartWebm']();
});
EM_JS(void, webStopWebmRecording, (), {
    if (typeof Module['particleSimStopWebm'] === 'function') Module['particleSimStopWebm']();
});
EM_JS(int, webWebmResult, (), {
    return Module['_webmResult'] | 0;  // 0 = pending, 1 = download triggered, 2 = nothing recorded
});
#endif

struct WindowDelete {
    void operator()(SDL_Window* window) const {
        if (window) SDL_DestroyWindow(window);
    }
};

struct CursorDelete {
    void operator()(SDL_Cursor* cursor) const {
        if (cursor) SDL_DestroyCursor(cursor);
    }
};

std::optional<Material> materialFromKey(SDL_Keycode key) {
    switch (key) {
    case SDLK_1: return Material::Sand;
    case SDLK_2: return Material::Water;
    case SDLK_3: return Material::Salt;
    case SDLK_4: return Material::Wood;
    case SDLK_5: return Material::Fire;
    case SDLK_6: return Material::Gunpowder;
    case SDLK_7: return Material::Oil;
    case SDLK_8: return Material::Lava;
    case SDLK_9: return Material::Acid;
    case SDLK_0: return Material::Stone;
    case SDLK_P: return Material::Plant;
    case SDLK_M: return Material::Metal;
    case SDLK_E: return Material::Spark;
    default: return std::nullopt;
    }
}

class Application {
public:
    Application() {
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            throw std::runtime_error(SDL_GetError());
        }

#ifdef __EMSCRIPTEN__
        SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT, "#canvas");
        constexpr auto windowFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
#else
        constexpr auto windowFlags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE;
#endif
        m_Window.reset(SDL_CreateWindow(
            "ParticleSim",
            kWindowWidth,
            kWindowHeight,
            windowFlags
        ));
        if (!m_Window) {
            throw std::runtime_error(SDL_GetError());
        }

        int pixelWidth = 0;
        int pixelHeight = 0;
        SDL_GetWindowSizeInPixels(m_Window.get(), &pixelWidth, &pixelHeight);
        if (pixelWidth <= 0 || pixelHeight <= 0) {
            pixelWidth = kWindowWidth;
            pixelHeight = kWindowHeight;
        }
#ifdef __EMSCRIPTEN__
        // Keep simulation cost and HUD scale independent of CSS size and device pixel ratio.
        constexpr int simWidth = kWindowWidth / 2;
        constexpr int simHeight = kWindowHeight / 2;
#else
        const int simWidth = std::max(pixelWidth / 2, 64);
        const int simHeight = std::max(pixelHeight / 2, 64);
#endif
        m_Simulation = std::make_unique<ParticleSimulator>(simWidth, simHeight);
        m_Render = makePresenter(m_Window.get(), pixelWidth, pixelHeight, simWidth, simHeight);
        m_PixelWidth = pixelWidth;
        m_PixelHeight = pixelHeight;

        m_HomeX = m_CamX = m_Simulation->viewX();
        m_HomeY = m_CamY = m_Simulation->viewY();
        m_HomeZoom = m_Zoom = m_Simulation->viewZoom();
        m_BrushCursor.reset(SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_CROSSHAIR));
        m_HandCursor.reset(SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER));
        applyCursor();

#ifdef __EMSCRIPTEN__
        // /data is an IDBFS mount prepared by web/shell.html, so quick saves survive a reload.
        m_ExportDir = "/data/";
        m_SavePath = "/data/quick.psim";
#else
        char* prefPath = SDL_GetPrefPath("ParticleSim", "ParticleSim");
        if (prefPath != nullptr) {
            m_ExportDir = prefPath;
            m_SavePath = m_ExportDir + "quick.psim";
            SDL_free(prefPath);
        } else {
            m_SavePath = "particlesim_quick.psim";
        }
#endif

        SPDLOG_INFO(
            "左键绘制，右键擦除，H 手型，B 画笔，S 形状，R 重置视角，1-0/P/M/E 切换材料，空格暂停，N 单步，,/. 调速，F3 性能面板，F5/F9 快速存读档，Ctrl+Z/Ctrl+Y 撤销重做，C 清空，F6 导出 PNG，F7 录制/保存 GIF，F8 录制/保存 WebM"
        );
        refreshTitle(0.f, true);
        m_LastFrame = std::chrono::steady_clock::now();
    }

    ~Application() {
        m_BrushCursor.reset();
        m_HandCursor.reset();
        m_Render.reset();
        m_Window.reset();
        SDL_Quit();
    }

    bool tick() {
        const auto now = std::chrono::steady_clock::now();
        float deltaTime = std::chrono::duration<float>(now - m_LastFrame).count();
        m_LastFrame = now;

#ifdef __EMSCRIPTEN__
        syncCanvasSize();
        deltaTime = std::min(deltaTime, 0.05f);
#endif
        handleEvents();
        if (!m_Running) return false;
#ifdef __EMSCRIPTEN__
        if (!webCanvasFocused()) cancelGesture();
#endif
        if (m_GifRecording || m_WebmRecording) {
            m_RecordSeconds += deltaTime;
            // Capture at 30 Hz of wall-clock time so playback matches what was on screen.
            // handleExportFrames() resets the accumulator each time it grabs a frame.
            m_RecordAccum += deltaTime;
        } else {
            m_RecordSeconds = 0.f;
            m_RecordAccum = 0.f;
            m_DelayDebtCs = 0.f;
        }
        if (m_ToastRemaining > 0.f) m_ToastRemaining = std::max(0.f, m_ToastRemaining - deltaTime);
#ifdef __EMSCRIPTEN__
        pollWebmDownload();
#endif
        const bool stepped = m_Simulation->update(deltaTime);
        int simX = 0;
        int simY = 0;
        if (m_Tool == CanvasTool::Brush && m_Painting && simPixel(m_PointerX, m_PointerY, simX, simY)) {
            m_Simulation->paint(simX, simY, m_Simulation->brushRadius(), brushMaterial());
            m_SceneDirty = true;
        }
        const float previousViewX = m_Simulation->viewX();
        const float previousViewY = m_Simulation->viewY();
        const float previousViewZoom = m_Simulation->viewZoom();
        m_Simulation->setView(m_CamX, m_CamY, m_Zoom);
        const bool viewChanged = previousViewX != m_Simulation->viewX() ||
            previousViewY != m_Simulation->viewY() ||
            previousViewZoom != m_Simulation->viewZoom();
        const bool published = stepped || viewChanged || m_SceneDirty || m_Shaping || m_WasShaping;
        if (published) {
            m_Simulation->publish();
            m_SceneDirty = false;
        }
        // Capture export frames here: the pixel buffer holds the clean world now; the shape
        // preview and HUD overlays are drawn over it right below.
        handleExportFrames(published);
        m_WasShaping = m_Shaping;
        if (m_Shaping) {
            uint8_t previewR = 180;
            uint8_t previewG = 80;
            uint8_t previewB = 80;
            if (!m_ShapeErase) m_Simulation->materialRgb(m_Simulation->material(), previewR, previewG, previewB);
            drawShapePreview(
                m_Simulation->pixelData(),
                m_Simulation->width(),
                m_Simulation->height(),
                m_CamX,
                m_CamY,
                m_Zoom,
                m_ShapeX0,
                m_ShapeY0,
                m_ShapeX1,
                m_ShapeY1,
                m_Form,
                m_Style,
                m_Simulation->brushRadius(),
                previewR,
                previewG,
                previewB
            );
        }
        drawHud(
            m_Simulation->pixelData(),
            m_Simulation->width(),
            m_Simulation->height(),
            *m_Simulation,
            m_Fps,
            m_Zoom,
            m_Tool,
            m_Form,
            m_Style,
            m_ShowPerf
        );
        // Recording badge and transient toasts sit on top of the HUD (presentation only).
        if (m_GifRecording || m_WebmRecording) {
            drawRecordingIndicator(m_Simulation->pixelData(), m_Simulation->width(), m_Simulation->height(), m_RecordSeconds);
        }
        if (m_ToastRemaining > 0.f) {
            drawToast(m_Simulation->pixelData(), m_Simulation->width(), m_Simulation->height(), m_Toast.c_str(), m_ToastError);
        }
        m_Render->draw({m_Simulation->pixels(), m_Simulation->pixelBytes()}, hudWidth(), toolbarHeight());
        refreshTitle(deltaTime, false);
        return true;
    }

private:
    static constexpr int kWindowWidth = 1258;
    static constexpr int kWindowHeight = 848;

    std::unique_ptr<SDL_Window, WindowDelete> m_Window;
    std::unique_ptr<ParticleSimulator> m_Simulation;
    std::unique_ptr<Presenter> m_Render;
    int m_PixelWidth = 0;
    int m_PixelHeight = 0;
    std::chrono::steady_clock::time_point m_LastFrame;
    bool m_Running = true;
    bool m_Painting = false;
    bool m_Erasing = false;
    bool m_Panning = false;
    CanvasTool m_Tool = CanvasTool::Brush;
    ShapeForm m_Form = ShapeForm::Rect;
    ShapeStyle m_Style = ShapeStyle::Solid;
    bool m_Shaping = false;
    bool m_ShapeErase = false;
    int m_ShapeX0 = 0;
    int m_ShapeY0 = 0;
    int m_ShapeX1 = 0;
    int m_ShapeY1 = 0;
    float m_Zoom = 1.f;
    float m_CamX = 0.f;
    float m_CamY = 0.f;
    float m_HomeX = 0.f;
    float m_HomeY = 0.f;
    float m_HomeZoom = 1.f;
    float m_GrabU = 0.f;
    float m_GrabV = 0.f;
    float m_PointerX = 0.f;
    float m_PointerY = 0.f;
    bool m_LeftDown = false;
    bool m_RightDown = false;
    std::unique_ptr<SDL_Cursor, CursorDelete> m_BrushCursor;
    std::unique_ptr<SDL_Cursor, CursorDelete> m_HandCursor;
    float m_TitleTime = 0.f;
    int m_TitleFrames = 0;
    float m_Fps = 0.f;
    bool m_SceneDirty = true;
    bool m_WasShaping = false;
    bool m_ShowPerf = false;
    std::string m_Notice;
    std::string m_SavePath;
    std::string m_ExportDir;
    bool m_ExportPngRequested = false;
    bool m_GifRecording = false;
    std::unique_ptr<psim::GifEncoder> m_Gif;
    bool m_WebmRecording = false;
    bool m_WebmNative = false;
    bool m_WebmFinishing = false;
    float m_RecordSeconds = 0.f;
    std::string m_Toast;
    float m_ToastRemaining = 0.f;
    bool m_ToastError = false;
    static constexpr float kToastSeconds = 2.8f;
    std::ofstream m_WebmRaw;
    std::string m_WebmRawPath;
    int m_WebmFrames = 0;
    float m_RecordAccum = 0.f;
    float m_DelayDebtCs = 0.f;  // fractional GIF centiseconds carried between frames
    static constexpr int kExportFps = 30;
    static constexpr float kCaptureInterval = 1.f / float(kExportFps);
    // Grab a frame slightly before the nominal interval so display ticks of 16.7 ms still
    // land on every second tick (2 x 16.7 ms = 33.4 ms >= 0.8 x 33.33 ms) instead of
    // slipping to every third tick.
    static constexpr float kCaptureTolerance = 0.8f;
    std::vector<std::vector<uint8_t>> m_Undo;
    std::vector<std::vector<uint8_t>> m_Redo;
    static constexpr size_t kHistoryLimit = 32;

    Material brushMaterial() const {
        return m_Erasing ? Material::Empty : m_Simulation->material();
    }

    void setNotice(const char* text) {
        m_Notice = text != nullptr ? text : "";
        refreshTitle(0.f, true);
    }

    // On-canvas message for a few seconds: export results and recording state changes.
    void showToast(std::string text, bool isError = false) {
        m_Toast = std::move(text);
        m_ToastRemaining = kToastSeconds;
        m_ToastError = isError;
    }

#ifdef __EMSCRIPTEN__
    // MediaRecorder stops asynchronously; pick up its result on the following ticks.
    void pollWebmDownload() {
        if (!m_WebmFinishing) return;
        const int result = webWebmResult();
        if (result == 0) return;
        m_WebmFinishing = false;
        if (result == 1) {
            setNotice("exported particlesim.webm");
            showToast("WEBM SAVED");
        } else {
            setNotice("webm empty");
            showToast("WEBM EMPTY - NOTHING SAVED", true);
        }
    }
#endif

    void pruneUndo() {
        while (m_Undo.size() > kHistoryLimit) m_Undo.erase(m_Undo.begin());
    }

    void pushUndoSnapshot(std::vector<uint8_t>&& snapshot) {
        m_Undo.push_back(std::move(snapshot));
        pruneUndo();
        m_Redo.clear();
    }

    void beginAction() {
        pushUndoSnapshot(m_Simulation->saveState());
    }

    void syncAfterRestore() {
        cancelGesture();
        m_CamX = m_Simulation->viewX();
        m_CamY = m_Simulation->viewY();
        m_Zoom = m_Simulation->viewZoom();
        m_SceneDirty = true;
    }

    void undo() {
        if (m_Undo.empty()) {
            setNotice("undo empty");
            return;
        }
        cancelGesture();
        std::vector<uint8_t> current = m_Simulation->saveState();
        std::vector<uint8_t> previous = std::move(m_Undo.back());
        m_Undo.pop_back();
        if (!m_Simulation->loadState(previous)) {
            SPDLOG_ERROR("undo snapshot rejected");
            m_Undo.push_back(std::move(previous));
            setNotice("undo failed");
            return;
        }
        m_Redo.push_back(std::move(current));
        syncAfterRestore();
        setNotice("undo");
    }

    void redo() {
        if (m_Redo.empty()) {
            setNotice("redo empty");
            return;
        }
        cancelGesture();
        std::vector<uint8_t> current = m_Simulation->saveState();
        std::vector<uint8_t> next = std::move(m_Redo.back());
        m_Redo.pop_back();
        if (!m_Simulation->loadState(next)) {
            SPDLOG_ERROR("redo snapshot rejected");
            m_Redo.push_back(std::move(next));
            setNotice("redo failed");
            return;
        }
        m_Undo.push_back(std::move(current));
        pruneUndo();
        syncAfterRestore();
        setNotice("redo");
    }

    void quickSave() {
        if (m_Simulation->saveToFile(m_SavePath)) {
#ifdef __EMSCRIPTEN__
            webSyncPersistentFilesystem();
#endif
            SPDLOG_INFO("quick save -> {}", m_SavePath);
            setNotice("saved");
        } else {
            SPDLOG_ERROR("quick save failed: {}", m_SavePath);
            setNotice("save failed");
        }
    }

    void quickLoad() {
        std::vector<uint8_t> current = m_Simulation->saveState();
        if (!m_Simulation->loadFromFile(m_SavePath)) {
            SPDLOG_WARN("quick load failed: {}", m_SavePath);
            setNotice("load failed");
            return;
        }
        cancelGesture();
        pushUndoSnapshot(std::move(current));
        syncAfterRestore();
        SPDLOG_INFO("quick load <- {}", m_SavePath);
        setNotice("loaded");
    }

    // ------------------------------------------------------------- exporting

    struct ExportFrame {
        std::vector<uint8_t> rgba;
        int width = 0;
        int height = 0;
    };

    // Canvas region of the published buffer (everything except the HUD strip and toolbar).
    ExportFrame captureCanvas() const {
        const int texW = m_Simulation->width();
        const int texH = m_Simulation->height();
        const int hud = hudWidth();
        const int bar = toolbarHeight();
        ExportFrame frame;
        frame.width = std::max(texW - hud, 0);
        frame.height = std::max(texH - bar, 0);
        frame.rgba.resize(size_t(frame.width) * size_t(frame.height) * 4);
        const uint8_t* src = m_Simulation->pixels();
        for (int y = 0; y < frame.height; ++y) {
            std::memcpy(
                frame.rgba.data() + size_t(y) * frame.width * 4,
                src + (size_t(y + bar) * texW + hud) * 4,
                size_t(frame.width) * 4
            );
        }
        return frame;
    }

    bool writeExportFile(const char* name, const std::vector<uint8_t>& bytes) const {
        if (bytes.empty()) return false;
#ifdef __EMSCRIPTEN__
        return webDownloadFile(name, bytes.data(), int(bytes.size())) != 0;
#else
        const std::string path = m_ExportDir + name;
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file) return false;
        file.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        file.flush();
        if (file.good()) SPDLOG_INFO("exported {}", path);
        return file.good();
#endif
    }

    void exportPng() {
        m_Simulation->publish();  // clean world buffer: no HUD, no shape preview
        const ExportFrame frame = captureCanvas();
        const std::vector<uint8_t> bytes = psim::encodePng(frame.rgba, frame.width, frame.height);
        if (bytes.empty()) {
            setNotice("png failed");
            showToast("PNG ENCODE FAILED", true);
        } else if (writeExportFile("particlesim.png", bytes)) {
            setNotice("exported particlesim.png");
            showToast("PNG SAVED");
        } else {
            setNotice("png save failed");
            showToast("PNG SAVE FAILED", true);
        }
    }

    void toggleGifRecording() {
        if (m_GifRecording) {
            stopGifRecording(true);
            return;
        }
        if (m_WebmRecording) {
            setNotice("recording in progress");
            showToast("RECORDING IN PROGRESS", true);
            return;
        }
        const int width = m_Simulation->width() - hudWidth();
        const int height = m_Simulation->height() - toolbarHeight();
        m_Gif = std::make_unique<psim::GifEncoder>(width, height, 3);  // 3 cs default; frames pass their real delay
        if (!m_Gif->valid()) {
            m_Gif.reset();
            setNotice("gif failed");
            showToast("GIF ENCODE FAILED", true);
            return;
        }
        m_GifRecording = true;
        m_RecordAccum = kCaptureInterval;  // grab the first frame on the next tick
        setNotice("gif recording: F7 stops");
        showToast("GIF RECORDING - F7 STOPS");
    }

    void stopGifRecording(bool save) {
        if (!m_GifRecording) return;
        m_GifRecording = false;
        if (!m_Gif) return;
        const int frames = m_Gif->frameCount();
        std::vector<uint8_t> bytes = m_Gif->finish();
        m_Gif.reset();
        if (!save) return;
        if (frames == 0) {
            setNotice("gif empty");
            showToast("GIF EMPTY - NOTHING SAVED", true);
        } else if (writeExportFile("particlesim.gif", bytes)) {
            setNotice("exported particlesim.gif");
            showToast("GIF SAVED");
        } else {
            setNotice("gif save failed");
            showToast("GIF SAVE FAILED", true);
        }
    }

    void toggleWebmRecording() {
        if (m_WebmRecording) {
            stopWebmRecording();
            return;
        }
        if (m_GifRecording) {
            setNotice("recording in progress");
            showToast("RECORDING IN PROGRESS", true);
            return;
        }
#ifdef __EMSCRIPTEN__
        if (!webStartWebmRecording()) {
            setNotice("webm unsupported");
            showToast("WEBM UNSUPPORTED BY THIS BROWSER", true);
            return;
        }
        m_WebmRecording = true;
        m_WebmNative = true;
        setNotice("webm recording: F8 stops");
        showToast("WEBM RECORDING - F8 STOPS");
#else
        const int probe = std::system(
#if defined(_WIN32)
            "ffmpeg -version >NUL 2>&1"
#else
            "ffmpeg -version >/dev/null 2>&1"
#endif
        );
        if (probe != 0) {
            setNotice("webm needs ffmpeg");
            showToast("WEBM NEEDS FFMPEG", true);
            return;
        }
        m_WebmRawPath = m_ExportDir + "particlesim_webm.raw.tmp";
        m_WebmRaw.open(m_WebmRawPath, std::ios::binary | std::ios::trunc);
        if (!m_WebmRaw) {
            m_WebmRawPath.clear();
            setNotice("webm open failed");
            showToast("WEBM OPEN FAILED", true);
            return;
        }
        m_WebmRecording = true;
        m_WebmNative = false;
        m_WebmFrames = 0;
        m_RecordAccum = kCaptureInterval;
        setNotice("webm recording: F8 stops");
        showToast("WEBM RECORDING - F8 STOPS");
#endif
    }

    void stopWebmRecording() {
        if (!m_WebmRecording) return;
        m_WebmRecording = false;
#ifdef __EMSCRIPTEN__
        if (m_WebmNative) {
            webStopWebmRecording();
            m_WebmFinishing = true;
        }
        m_WebmNative = false;
        setNotice("webm exporting...");
        showToast("WEBM EXPORTING...");
#else
        m_WebmRaw.close();
        const int frameW = m_Simulation->width() - hudWidth();
        const int frameH = m_Simulation->height() - toolbarHeight();
        const int frames = m_WebmFrames;
        const std::string outPath = m_ExportDir + "particlesim.webm";
        const std::string rawPath = m_WebmRawPath;
        m_WebmRawPath.clear();
        m_WebmFrames = 0;
        if (frames <= 0) {
            if (!rawPath.empty()) std::remove(rawPath.c_str());
            setNotice("webm empty");
            showToast("WEBM EMPTY - NOTHING SAVED", true);
            return;
        }
        // VP9 first (smaller), fall back to VP8 for ffmpeg builds without libvpx-vp9.
        static constexpr const char* kCodecArgs[] = {
            "-c:v libvpx-vp9 -b:v 0 -crf 34",
            "-c:v libvpx -b:v 2M -crf 30",
        };
        bool encoded = false;
        for (const char* codecArgs : kCodecArgs) {
            char command[1400];
            std::snprintf(
                command,
                sizeof(command),
                "ffmpeg -y -loglevel error -f rawvideo -pix_fmt rgba -s %dx%d -r %d -i \"%s\" "
                "-vf \"pad=ceil(iw/2)*2:ceil(ih/2)*2\" %s -pix_fmt yuv420p -an \"%s\"",
                frameW, frameH, kExportFps, rawPath.c_str(), codecArgs, outPath.c_str()
            );
            if (std::system(command) == 0) {
                encoded = true;
                break;
            }
        }
        std::remove(rawPath.c_str());
        if (encoded) {
            SPDLOG_INFO("exported {}", outPath);
            setNotice("exported particlesim.webm");
            showToast("WEBM SAVED");
        } else {
            setNotice("webm encode failed");
            showToast("WEBM ENCODE FAILED", true);
        }
#endif
    }

    // Called every tick right after publish() and before overlays are drawn.
    void handleExportFrames(bool published) {
        if (m_ExportPngRequested) {
            m_ExportPngRequested = false;
            exportPng();  // forces its own clean publish()
            published = true;
        }
        const bool capturing = m_GifRecording || (m_WebmRecording && !m_WebmNative);
        if (!capturing) return;
        if (m_RecordAccum < kCaptureInterval * kCaptureTolerance) return;
        const float elapsed = m_RecordAccum;
        m_RecordAccum = 0.f;  // drop the backlog: the next interval is measured from this capture
        // GIF delay = real time since the previous capture in centiseconds. The fractional
        // part is carried in m_DelayDebtCs, so frames at ~33 ms alternate 3/4 cs and the
        // long-term playback speed stays exact (~30 fps) instead of running fast.
        m_DelayDebtCs = std::min(m_DelayDebtCs + elapsed * 100.f, 100.f);
        const int delayCs = std::clamp(int(std::lround(m_DelayDebtCs)), 2, 100);
        m_DelayDebtCs = std::clamp(m_DelayDebtCs - float(delayCs), -100.f, 100.f);
        if (!published) m_Simulation->publish();  // no fresh publish this tick: refresh the clean buffer
        const ExportFrame image = captureCanvas();
        if (m_GifRecording && m_Gif) {
            if (!m_Gif->addFrame(image.rgba, delayCs)) stopGifRecording(true);  // frame budget reached: save what we have
        } else if (m_WebmRecording && !m_WebmNative) {
#ifndef __EMSCRIPTEN__
            std::vector<uint8_t> opaque(image.rgba.size());
            psim::compositeOverBackground(image.rgba, opaque);
            m_WebmRaw.write(reinterpret_cast<const char*>(opaque.data()), std::streamsize(opaque.size()));
            ++m_WebmFrames;
            if (!m_WebmRaw.good()) {
                m_WebmRaw.close();
                m_WebmRecording = false;
                std::remove(m_WebmRawPath.c_str());
                m_WebmRawPath.clear();
                m_WebmFrames = 0;
                setNotice("webm write failed");
                showToast("WEBM WRITE FAILED", true);
            }
#endif
        }
    }

    void cancelGesture() {
        m_Painting = m_Erasing = m_LeftDown = m_RightDown = m_Panning = m_Shaping = false;
    }

    struct WindowSpan {
        int width = 1;
        int height = 1;
    };

    struct ScreenPoint {
        float screenU = 0.f;
        float screenV = 0.f;
        float localX = 0.f;
        float worldX = 0.f;
        float worldY = 0.f;
        bool onCanvas = false;
    };

    WindowSpan windowSpan() const {
        int width = 1;
        int height = 1;
        SDL_GetWindowSize(m_Window.get(), &width, &height);
        return {std::max(width, 1), std::max(height, 1)};
    }

#ifdef __EMSCRIPTEN__
    void syncCanvasSize() {
        double width = 0;
        double height = 0;
        if (emscripten_get_element_css_size("#canvas", &width, &height) != EMSCRIPTEN_RESULT_SUCCESS ||
            width < 1 || height < 1) return;
        const auto window = windowSpan();
        const int nextWidth = int(std::lround(width));
        const int nextHeight = int(std::lround(height));
        if (nextWidth != window.width || nextHeight != window.height) {
            SDL_SetWindowSize(m_Window.get(), nextWidth, nextHeight);
        }
    }
#endif

    ScreenPoint mapPointer(float x, float y) const {
        const WindowSpan window = windowSpan();
        const int texW = std::max(m_Simulation->width(), 1);
        const int texH = std::max(m_Simulation->height(), 1);
        const int hud = hudWidth();
        const int bar = toolbarHeight();
        const int canvasW = std::max(texW - hud, 1);
        const int canvasH = std::max(texH - bar, 1);
        const CanvasGrid grid = canvasGrid(m_CamX, m_CamY, m_Zoom, canvasW, canvasH);
        ScreenPoint point;
        point.screenU = x / float(window.width);
        point.screenV = y / float(window.height);
        const int texX = std::clamp(int(std::floor(point.screenU * float(texW))), 0, texW - 1);
        const int texY = std::clamp(int(std::floor(point.screenV * float(texH))), 0, texH - 1);
        point.onCanvas = texX >= hud && texY >= bar;
        int worldX = 0;
        int worldY = 0;
        if (point.onCanvas) canvasToWorld(grid, texX - hud, texY - bar, worldX, worldY);
        point.localX = float(texX - hud) / float(canvasW);
        point.worldX = float(worldX);
        point.worldY = float(worldY);
        return point;
    }

    void lookAt(float x, float y, float worldX, float worldY) {
        const WindowSpan window = windowSpan();
        const int texW = std::max(m_Simulation->width(), 1);
        const int texH = std::max(m_Simulation->height(), 1);
        const int hud = hudWidth();
        const int bar = toolbarHeight();
        const int canvasW = std::max(texW - hud, 1);
        const int canvasH = std::max(texH - bar, 1);
        const CanvasGrid grid = canvasGrid(m_CamX, m_CamY, m_Zoom, canvasW, canvasH);
        const int texX = std::clamp(int(std::floor(x / float(window.width) * float(texW))), 0, texW - 1);
        const int texY = std::clamp(int(std::floor(y / float(window.height) * float(texH))), 0, texH - 1);
        const int cx = std::clamp(texX - hud, 0, canvasW - 1);
        const int cy = std::clamp(texY - bar, 0, canvasH - 1);
        cameraForCell(grid, cx, cy, int(std::floor(worldX)), int(std::floor(worldY)), m_CamX, m_CamY);
    }

    void hudPixel(float x, float y, int& tx, int& ty) const {
        const WindowSpan window = windowSpan();
        tx = std::clamp(int(x / float(window.width) * m_Simulation->width()), 0, m_Simulation->width() - 1);
        ty = std::clamp(int(y / float(window.height) * m_Simulation->height()), 0, m_Simulation->height() - 1);
    }

    bool simPixel(float x, float y, int& simX, int& simY) const {
        const ScreenPoint point = mapPointer(x, y);
        if (!point.onCanvas) return false;
        simX = int(std::floor(point.worldX));
        simY = int(std::floor(point.worldY));
        return true;
    }

    void applyCursor() {
        SDL_Cursor* cursor = nullptr;
        switch (m_Tool) {
        case CanvasTool::Brush:
        case CanvasTool::Shape:
            cursor = m_BrushCursor.get();
            break;
        case CanvasTool::Hand:
            cursor = m_HandCursor.get();
            break;
        default: {
            const CanvasTool unhandled = m_Tool;
            throw std::logic_error("unhandled canvas tool " + std::to_string(int(unhandled)));
        }
        }
        if (cursor) SDL_SetCursor(cursor);
    }

    void setTool(CanvasTool tool) {
        m_Shaping = false;
        m_Panning = false;
        m_Painting = false;
        if (m_Tool == tool) return;
        m_Tool = tool;
        applyCursor();
        refreshTitle(0.f, true);
    }

    void selectToolbar(ToolbarHit hit) {
        switch (hit) {
        case ToolbarHit::Brush:
            setTool(CanvasTool::Brush);
            break;
        case ToolbarHit::Hand:
            setTool(CanvasTool::Hand);
            break;
        case ToolbarHit::Shape:
            setTool(CanvasTool::Shape);
            break;
        case ToolbarHit::Rect:
            m_Form = ShapeForm::Rect;
            setTool(CanvasTool::Shape);
            refreshTitle(0.f, true);
            break;
        case ToolbarHit::Circle:
            m_Form = ShapeForm::Circle;
            setTool(CanvasTool::Shape);
            refreshTitle(0.f, true);
            break;
        case ToolbarHit::Solid:
            m_Style = ShapeStyle::Solid;
            setTool(CanvasTool::Shape);
            refreshTitle(0.f, true);
            break;
        case ToolbarHit::Stroke:
            m_Style = ShapeStyle::Stroke;
            setTool(CanvasTool::Shape);
            refreshTitle(0.f, true);
            break;
        case ToolbarHit::ZoomOut:
        case ToolbarHit::ZoomIn:
            // Leaving the camera coordinates unchanged anchors zoom at the canvas center.
            cancelGesture();
            m_Zoom = stepZoom(m_Zoom, hit == ToolbarHit::ZoomIn ? 1 : -1);
            refreshTitle(0.f, true);
            break;
        default: {
            const ToolbarHit unhandled = hit;
            throw std::logic_error("unhandled toolbar hit " + std::to_string(int(unhandled)));
        }
        }
    }

    void refreshTitle(float deltaSeconds, bool force) {
        if (deltaSeconds > 0.f) {
            m_TitleTime += deltaSeconds;
            ++m_TitleFrames;
            if (m_TitleTime >= 1.f) {
                m_Fps = m_TitleFrames / m_TitleTime;
                m_TitleTime = 0.f;
                m_TitleFrames = 0;
                force = true;
            }
        }
        if (!force) return;

        char base[80];
        char zoomText[8];
        char speedText[12];
        formatZoom(m_Zoom, zoomText, int(sizeof(zoomText)));
        formatSpeed(m_Simulation->speed(), speedText, int(sizeof(speedText)));
        switch (m_Tool) {
        case CanvasTool::Hand:
            std::snprintf(
                base, sizeof(base), "hand");
            break;
        case CanvasTool::Brush:
            std::snprintf(
                base,
                sizeof(base),
                "%s | brush %d",
                materialName(m_Simulation->material()),
                m_Simulation->brushRadius()
            );
            break;
        case CanvasTool::Shape:
            std::snprintf(
                base,
                sizeof(base),
                "shape %s %s | width %d",
                m_Form == ShapeForm::Circle ? "circle" : "rect",
                m_Style == ShapeStyle::Stroke ? "stroke" : "fill",
                m_Simulation->brushRadius()
            );
            break;
        default: {
            const CanvasTool unhandled = m_Tool;
            throw std::logic_error("unhandled canvas tool " + std::to_string(int(unhandled)));
        }
        }
        char notice[48] = "";
        if (!m_Notice.empty()) std::snprintf(notice, sizeof(notice), " | %s", m_Notice.c_str());
        char title[200];
        std::snprintf(
            title,
            sizeof(title),
            "ParticleSim | %s | %s | %s | %.0f FPS%s%s",
            base,
            zoomText,
            speedText,
            m_Fps,
            m_Simulation->running() ? "" : " | PAUSED",
            notice
        );
        SDL_SetWindowTitle(m_Window.get(), title);
    }

    void handleEvents() {
        for (SDL_Event event; SDL_PollEvent(&event);) {
            switch (event.type) {
            case SDL_EVENT_QUIT:
                m_Running = false;
                break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
                const int width = std::max(event.window.data1, 0);
                const int height = std::max(event.window.data2, 0);
                if (width == m_PixelWidth && height == m_PixelHeight) break;
                m_Render->resize(width, height);
                m_PixelWidth = width;
                m_PixelHeight = height;
                break;
            }
            case SDL_EVENT_WINDOW_HIDDEN:
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                cancelGesture();
                break;
            case SDL_EVENT_KEY_DOWN: {
                if (event.key.repeat) break;
                const bool ctrl = (event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
                if (ctrl && event.key.key == SDLK_Z) {
                    if ((event.key.mod & SDL_KMOD_SHIFT) != 0) redo();
                    else undo();
                    break;
                }
                if (ctrl && event.key.key == SDLK_Y) {
                    redo();
                    break;
                }
                if (ctrl) break;
                if (const std::optional<Material> selected = materialFromKey(event.key.key)) {
                    m_Simulation->setMaterial(*selected);
                    refreshTitle(0.f, true);
                    break;
                }
                switch (event.key.key) {
                case SDLK_ESCAPE:
                    m_Running = false;
                    break;
                case SDLK_SPACE:
                    m_Simulation->setRunning(!m_Simulation->running());
                    refreshTitle(0.f, true);
                    break;
                case SDLK_N:
                    if (!m_Simulation->running()) {
                        m_Simulation->stepOnce();
                        m_SceneDirty = true;
                    }
                    break;
                case SDLK_COMMA:
                case SDLK_MINUS:
                    m_Simulation->changeSpeed(-1);
                    refreshTitle(0.f, true);
                    break;
                case SDLK_PERIOD:
                case SDLK_EQUALS:
                    m_Simulation->changeSpeed(1);
                    refreshTitle(0.f, true);
                    break;
                case SDLK_F3:
                    m_ShowPerf = !m_ShowPerf;
                    m_SceneDirty = true;
                    break;
                case SDLK_F5:
                    quickSave();
                    break;
                case SDLK_F9:
                    quickLoad();
                    break;
                case SDLK_F6:
                    m_ExportPngRequested = true;
                    break;
                case SDLK_F7:
                    toggleGifRecording();
                    break;
                case SDLK_F8:
                    toggleWebmRecording();
                    break;
                case SDLK_C:
                    beginAction();
                    m_Simulation->clear();
                    m_SceneDirty = true;
                    break;
                case SDLK_B:
                    setTool(CanvasTool::Brush);
                    break;
                case SDLK_H:
                    setTool(CanvasTool::Hand);
                    break;
                case SDLK_S:
                    setTool(CanvasTool::Shape);
                    break;
                case SDLK_R:
                    m_CamX = m_HomeX;
                    m_CamY = m_HomeY;
                    m_Zoom = m_HomeZoom;
                    m_Panning = false;
                    refreshTitle(0.f, true);
                    break;
                case SDLK_LEFTBRACKET:
                    m_Simulation->setBrushRadius(m_Simulation->brushRadius() - 1);
                    refreshTitle(0.f, true);
                    break;
                case SDLK_RIGHTBRACKET:
                    m_Simulation->setBrushRadius(m_Simulation->brushRadius() + 1);
                    refreshTitle(0.f, true);
                    break;
                default:
                    break;
                }
                break;
            }
            case SDL_EVENT_MOUSE_WHEEL: {
                if (event.wheel.y == 0.f) break;
                if (m_Tool == CanvasTool::Hand) {
                    const ScreenPoint before = mapPointer(m_PointerX, m_PointerY);
                    if (!before.onCanvas) break;
                    m_Zoom = stepZoom(m_Zoom, event.wheel.y > 0.f ? 1 : -1);
                    lookAt(m_PointerX, m_PointerY, before.worldX, before.worldY);
                    refreshTitle(0.f, true);
                    break;
                }
                const int step = event.wheel.y > 0.f ? 1 : -1;
                m_Simulation->setBrushRadius(m_Simulation->brushRadius() + step);
                refreshTitle(0.f, true);
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                m_Simulation->cancelIntro();
                m_PointerX = event.button.x;
                m_PointerY = event.button.y;
                {
                    int hudX = 0;
                    int hudY = 0;
                    hudPixel(m_PointerX, m_PointerY, hudX, hudY);
                    if (const auto hit = toolbarAt(hudX, hudY, m_Simulation->width())) {
                        if (event.button.button == SDL_BUTTON_LEFT ||
                            (*hit != ToolbarHit::ZoomOut && *hit != ToolbarHit::ZoomIn)) {
                            selectToolbar(*hit);
                        }
                        break;
                    }
                    if (const std::optional<Material> picked = hudMaterialAt(hudX, hudY)) {
                        m_Simulation->setMaterial(*picked);
                        if (m_Tool == CanvasTool::Hand) setTool(CanvasTool::Brush);
                        else refreshTitle(0.f, true);
                        break;
                    }
                }
                if (m_Tool == CanvasTool::Shape) {
                    const ScreenPoint point = mapPointer(m_PointerX, m_PointerY);
                    if (!point.onCanvas) break;
                    if (event.button.button != SDL_BUTTON_LEFT && event.button.button != SDL_BUTTON_RIGHT) break;
                    beginAction();
                    m_Shaping = true;
                    m_ShapeErase = event.button.button == SDL_BUTTON_RIGHT;
                    m_ShapeX0 = m_ShapeX1 = int(std::floor(point.worldX));
                    m_ShapeY0 = m_ShapeY1 = int(std::floor(point.worldY));
                    break;
                }
                if (m_Tool == CanvasTool::Hand) {
                    if (event.button.button == SDL_BUTTON_LEFT) {
                        const ScreenPoint point = mapPointer(m_PointerX, m_PointerY);
                        if (point.onCanvas) {
                            m_Panning = true;
                            m_GrabU = point.worldX;
                            m_GrabV = point.worldY;
                        }
                    }
                    break;
                }
                {
                    const bool wasPainting = m_Painting;
                    if (event.button.button == SDL_BUTTON_LEFT) m_LeftDown = true;
                    if (event.button.button == SDL_BUTTON_RIGHT) m_RightDown = true;
                    m_Erasing = m_RightDown;
                    m_Painting = m_LeftDown || m_RightDown;
                    if (!wasPainting && m_Painting) {
                        int paintX = 0;
                        int paintY = 0;
                        if (simPixel(m_PointerX, m_PointerY, paintX, paintY)) beginAction();
                    }
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (m_Shaping &&
                    ((m_ShapeErase && event.button.button == SDL_BUTTON_RIGHT) ||
                     (!m_ShapeErase && event.button.button == SDL_BUTTON_LEFT))) {
                    m_Simulation->paintShape(
                        m_ShapeX0,
                        m_ShapeY0,
                        m_ShapeX1,
                        m_ShapeY1,
                        m_Form,
                        m_Style,
                        m_Simulation->brushRadius(),
                        m_ShapeErase ? Material::Empty : m_Simulation->material()
                    );
                    m_Shaping = false;
                    m_SceneDirty = true;
                }
                if (event.button.button == SDL_BUTTON_LEFT) {
                    m_LeftDown = false;
                    m_Panning = false;
                }
                if (event.button.button == SDL_BUTTON_RIGHT) m_RightDown = false;
                m_Erasing = m_RightDown;
                m_Painting = m_LeftDown || m_RightDown;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                m_PointerX = event.motion.x;
                m_PointerY = event.motion.y;
                if (m_Shaping) {
                    const ScreenPoint point = mapPointer(m_PointerX, m_PointerY);
                    if (point.onCanvas) {
                        m_ShapeX1 = int(std::floor(point.worldX));
                        m_ShapeY1 = int(std::floor(point.worldY));
                    }
                }
                if (m_Panning) lookAt(m_PointerX, m_PointerY, m_GrabU, m_GrabV);
                break;
            default:
                break;
            }
        }
    }
};

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
#if defined(__APPLE__)
    setenv("MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS", "0", 1);
#endif
    try {
        setup_logger();
#ifdef __EMSCRIPTEN__
        auto app = std::make_unique<Application>();
        emscripten_set_main_loop_arg([](void* data) {
            auto* application = static_cast<Application*>(data);
            static bool firstFrame = true;
            try {
                if (application->tick()) {
                    if (firstFrame) webStatus("");
                    firstFrame = false;
                    return;
                }
                webStatus("模拟已退出。刷新页面可重新开始。");
            } catch (const std::exception& error) {
                SPDLOG_ERROR("{}", error.what());
                webStatus(error.what());
            }
            emscripten_cancel_main_loop();
            delete application;
        }, app.get(), 0, false);
        app.release();
#else
        Application app;
        while (app.tick()) {}
#endif
    } catch (const std::exception& error) {
        SPDLOG_ERROR("{}", error.what());
#ifdef __EMSCRIPTEN__
        webStatus(error.what());
#endif
        return 1;
    }
    return 0;
}
