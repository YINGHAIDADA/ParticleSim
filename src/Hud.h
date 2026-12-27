#pragma once

#include "ParticleSim.h"

#include <cstdint>
#include <optional>

enum class CanvasTool : uint8_t { Brush, Hand, Shape };

enum class ToolbarHit : uint8_t { Brush, Hand, Shape, Rect, Circle, Solid, Stroke, ZoomOut, ZoomIn };

int hudWidth();
int toolbarHeight();
// Blinking red "REC" badge in the top-right corner of the world canvas while a GIF/WebM
// recording is running. Drawn on top of the HUD only (never captured into GIF frames).
void drawRecordingIndicator(uint8_t* pixels, int width, int height, float recordingSeconds);
// Transient on-canvas message (export results, recording state changes). `isError` tints it red.
void drawToast(uint8_t* pixels, int width, int height, const char* text, bool isError = false);

struct CanvasGrid {
    int pixelsPerCell = 1;
    int cellsPerPixel = 1;
    int camCellX = 0;
    int camCellY = 0;
    int canvasW = 1;
    int canvasH = 1;
};

CanvasGrid canvasGrid(float centerX, float centerY, float zoom, int canvasW, int canvasH);
float snapZoom(float zoom);
float stepZoom(float zoom, int direction);
float fitZoom(float zoom);
bool canvasToWorld(const CanvasGrid& grid, int cx, int cy, int& worldX, int& worldY);
void cameraForCell(const CanvasGrid& grid, int cx, int cy, int worldX, int worldY, float& centerX, float& centerY);
void formatZoom(float zoom, char* text, int size);
void formatSpeed(float speed, char* text, int size);
std::optional<Material> hudMaterialAt(int x, int y);
std::optional<ToolbarHit> toolbarAt(int x, int y, int width);
bool shapeContains(int x, int y, int x0, int y0, int x1, int y1, ShapeForm form, ShapeStyle style, int stroke);
const uint8_t* hudGlyphRows(char letter);

void drawShapePreview(
    uint8_t* pixels,
    int width,
    int height,
    float centerX,
    float centerY,
    float zoom,
    int x0,
    int y0,
    int x1,
    int y1,
    ShapeForm form,
    ShapeStyle style,
    int stroke,
    uint8_t red,
    uint8_t green,
    uint8_t blue
);
void drawHud(
    uint8_t* pixels,
    int width,
    int height,
    const ParticleSimulator& simulation,
    float fps,
    float zoom,
    CanvasTool tool,
    ShapeForm form,
    ShapeStyle style,
    bool showPerf = false
);
