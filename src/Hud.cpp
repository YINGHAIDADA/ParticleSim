#include "Hud.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <string>

namespace {

constexpr int kPanelWidth = 118;
constexpr int kRowHeight = 18;
constexpr int kListTop = 8;
constexpr int kToolbarHeight = 22;
constexpr int kButtonHeight = 18;
constexpr int kButtonY = 2;
constexpr int kZoomButtonWidth = 24;
constexpr int kZoomLabelWidth = 28;
constexpr int kToolbarRightMargin = 6;

constexpr Material kPalette[] = {
    Material::Sand,
    Material::Water,
    Material::Salt,
    Material::Wood,
    Material::Plant,
    Material::Fire,
    Material::Smoke,
    Material::Ember,
    Material::Steam,
    Material::Gunpowder,
    Material::Oil,
    Material::Lava,
    Material::Stone,
    Material::Metal,
    Material::Acid,
    Material::Spark,
    Material::Glass,
    Material::Gas,
};

// 5x7 glyphs, bit 4 is the left pixel. Indexed as '0'-'9' then 'A'-'Z'.
constexpr uint8_t kGlyphs[][7] = {
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, // 0
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, // 1
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, // 2
    {0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E}, // 3
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, // 4
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, // 5
    {0x0E, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x0E}, // 6
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, // 7
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, // 8
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E}, // 9
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, // A
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, // B
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, // C
    {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}, // D
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, // E
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, // F
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, // G
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, // H
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, // I
    {0x01, 0x01, 0x01, 0x01, 0x11, 0x11, 0x0E}, // J
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, // K
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, // L
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, // M
    {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}, // N
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, // O
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, // P
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, // Q
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, // R
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, // S
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, // T
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, // U
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, // V
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}, // W
    {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}, // X
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, // Y
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}, // Z
};

constexpr uint8_t kSlash[7] = {0x01, 0x02, 0x04, 0x04, 0x08, 0x08, 0x10};
constexpr uint8_t kMinus[7] = {0, 0, 0, 0x1F, 0, 0, 0};
constexpr uint8_t kPlus[7] = {0, 0x04, 0x04, 0x1F, 0x04, 0x04, 0};

const uint8_t* glyphRows(char letter) {
    if (letter == '/') return kSlash;
    if (letter == '-') return kMinus;
    if (letter == '+') return kPlus;
    if (letter >= 'a' && letter <= 'z') letter = static_cast<char>(letter - 32);
    if (letter >= '0' && letter <= '9') return kGlyphs[letter - '0'];
    if (letter >= 'A' && letter <= 'Z') return kGlyphs[10 + letter - 'A'];
    return nullptr;
}

void fillRect(uint8_t* pixels, int width, int height, int x, int y, int w, int h,
              uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const int x1 = std::max(x, 0);
    const int y1 = std::max(y, 0);
    const int x2 = std::min(x + w, width);
    const int y2 = std::min(y + h, height);
    for (int py = y1; py < y2; ++py) {
        uint8_t* row = pixels + (static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(x1)) * 4;
        for (int px = x1; px < x2; ++px) {
            row[0] = r;
            row[1] = g;
            row[2] = b;
            row[3] = a;
            row += 4;
        }
    }
}

void drawGlyph(uint8_t* pixels, int width, int height, int x, int y, char letter, uint8_t tone = 235) {
    const uint8_t* rows = glyphRows(letter);
    if (!rows) return;
    for (int row = 0; row < 7; ++row) {
        const int py = y + row;
        if (py < 0 || py >= height) continue;
        for (int col = 0; col < 5; ++col) {
            if ((rows[row] & (0x10 >> col)) == 0) continue;
            const int px = x + col;
            if (px < 0 || px >= width) continue;
            uint8_t* pixel = pixels + (static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px)) * 4;
            pixel[0] = pixel[1] = pixel[2] = tone;
            pixel[3] = 255;
        }
    }
}

void drawText(uint8_t* pixels, int width, int height, int x, int y, const char* text, uint8_t tone = 235) {
    for (int i = 0; text[i] != '\0'; ++i) {
        drawGlyph(pixels, width, height, x, y, text[i], tone);
        x += 6;
    }
}

}  // namespace

const uint8_t* hudGlyphRows(char letter) { return glyphRows(letter); }

int hudWidth() { return kPanelWidth; }

int toolbarHeight() { return kToolbarHeight; }

float snapZoom(float zoom);

namespace {

constexpr float kZoomSteps[] = {
    1.f / 5.f,
    1.f / 4.f,
    1.f / 3.f,
    1.f / 2.f,
    1.f,
    2.f,
    3.f,
    4.f,
    6.f,
    8.f,
    12.f,
    16.f,
};

int divFloor(int n, int d) {
    int q = n / d;
    const int r = n % d;
    if (r != 0 && n < 0) --q;
    return q;
}

void decodeZoom(float zoom, int& pixelsPerCell, int& cellsPerPixel) {
    const float snapped = snapZoom(zoom);
    if (snapped >= 1.f) {
        pixelsPerCell = std::max(1, int(std::lround(snapped)));
        cellsPerPixel = 1;
        return;
    }
    pixelsPerCell = 1;
    cellsPerPixel = std::max(1, int(std::lround(1.f / snapped)));
}

}  // namespace

float snapZoom(float zoom) {
    float best = kZoomSteps[0];
    float bestDist = std::fabs(zoom - best);
    for (float step : kZoomSteps) {
        const float dist = std::fabs(zoom - step);
        if (dist < bestDist) {
            best = step;
            bestDist = dist;
        }
    }
    return best;
}

float stepZoom(float zoom, int direction) {
    int index = 0;
    for (int i = 0; i < int(std::size(kZoomSteps)); ++i) {
        if (kZoomSteps[i] <= zoom + 0.001f) index = i;
    }
    index = std::clamp(index + direction, 0, int(std::size(kZoomSteps)) - 1);
    return kZoomSteps[index];
}

float fitZoom(float zoom) {
    float best = kZoomSteps[0];
    for (float step : kZoomSteps) {
        if (step <= zoom + 0.001f) best = step;
    }
    return best;
}

CanvasGrid canvasGrid(float centerX, float centerY, float zoom, int canvasW, int canvasH) {
    CanvasGrid grid;
    decodeZoom(zoom, grid.pixelsPerCell, grid.cellsPerPixel);
    grid.camCellX = int(std::floor(centerX));
    grid.camCellY = int(std::floor(centerY));
    grid.canvasW = std::max(canvasW, 1);
    grid.canvasH = std::max(canvasH, 1);
    return grid;
}

bool canvasToWorld(const CanvasGrid& grid, int cx, int cy, int& worldX, int& worldY) {
    if (cx < 0 || cy < 0 || cx >= grid.canvasW || cy >= grid.canvasH) return false;
    worldX = grid.camCellX + divFloor(cx - grid.canvasW / 2, grid.pixelsPerCell) * grid.cellsPerPixel;
    worldY = grid.camCellY + divFloor(cy - grid.canvasH / 2, grid.pixelsPerCell) * grid.cellsPerPixel;
    return true;
}

void cameraForCell(const CanvasGrid& grid, int cx, int cy, int worldX, int worldY, float& centerX, float& centerY) {
    const int centerCx = grid.canvasW / 2;
    const int centerCy = grid.canvasH / 2;
    centerX = float(worldX - divFloor(cx - centerCx, grid.pixelsPerCell) * grid.cellsPerPixel);
    centerY = float(worldY - divFloor(cy - centerCy, grid.pixelsPerCell) * grid.cellsPerPixel);
}

void formatZoom(float zoom, char* text, int size) {
    const CanvasGrid grid = canvasGrid(0.f, 0.f, zoom, 1, 1);
    if (grid.cellsPerPixel > 1) std::snprintf(text, size_t(std::max(size, 0)), "1/%d", grid.cellsPerPixel);
    else std::snprintf(text, size_t(std::max(size, 0)), "%dX", grid.pixelsPerCell);
}

void formatSpeed(float speed, char* text, int size) {
    if (speed < 1.f) {
        std::snprintf(text, size_t(std::max(size, 0)), "1/%dX", int(std::lround(1.f / speed)));
    } else {
        std::snprintf(text, size_t(std::max(size, 0)), "%dX", int(std::lround(speed)));
    }
}

namespace {

struct BarButton {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    ToolbarHit hit = ToolbarHit::Brush;
    const char* label = "";
};

int placeButton(BarButton* buttons, int count, int x, ToolbarHit hit, const char* label) {
    const int width = int(std::strlen(label)) * 6 + 12;
    buttons[count] = BarButton{x, kButtonY, width, kButtonHeight, hit, label};
    return x + width + 4;
}

int placeTools(BarButton* buttons, int& count, bool compact) {
    count = 0;
    int x = kPanelWidth + 6;
    x = placeButton(buttons, count++, x, ToolbarHit::Brush, "DRAW");
    x = placeButton(buttons, count++, x, ToolbarHit::Hand, "HAND");
    x = placeButton(buttons, count++, x, ToolbarHit::Shape, "SHAPE");
    if (!compact) x += 8;
    x = placeButton(buttons, count++, x, ToolbarHit::Rect, compact ? "R" : "RECT");
    x = placeButton(buttons, count++, x, ToolbarHit::Circle, compact ? "O" : "CIRCLE");
    if (!compact) x += 8;
    x = placeButton(buttons, count++, x, ToolbarHit::Solid, compact ? "F" : "FILL");
    return placeButton(buttons, count++, x, ToolbarHit::Stroke, compact ? "S" : "STROKE");
}

int toolbarButtons(BarButton* buttons, int width) {
    int count = 0;
    int x = placeTools(buttons, count, false);
    const int zoomX = width - kToolbarRightMargin - 2 * kZoomButtonWidth - kZoomLabelWidth;
    if (zoomX < x) x = placeTools(buttons, count, true);
    if (zoomX >= x) {
        buttons[count++] = {zoomX, kButtonY, kZoomButtonWidth, kButtonHeight, ToolbarHit::ZoomOut, "-"};
        buttons[count++] = {zoomX + kZoomButtonWidth + kZoomLabelWidth, kButtonY,
            kZoomButtonWidth, kButtonHeight, ToolbarHit::ZoomIn, "+"};
    }
    return count;
}

enum class ButtonTone : uint8_t { Idle, Armed, Active, Disabled };

ButtonTone buttonTone(const BarButton& button, CanvasTool tool, ShapeForm form, ShapeStyle style, float zoom) {
    switch (button.hit) {
    case ToolbarHit::Brush:
        return tool == CanvasTool::Brush ? ButtonTone::Active : ButtonTone::Idle;
    case ToolbarHit::Hand:
        return tool == CanvasTool::Hand ? ButtonTone::Active : ButtonTone::Idle;
    case ToolbarHit::Shape:
        return tool == CanvasTool::Shape ? ButtonTone::Active : ButtonTone::Idle;
    case ToolbarHit::ZoomOut:
    case ToolbarHit::ZoomIn: {
        const int direction = button.hit == ToolbarHit::ZoomIn ? 1 : -1;
        return stepZoom(zoom, direction) != zoom ? ButtonTone::Armed : ButtonTone::Disabled;
    }
    case ToolbarHit::Rect:
    case ToolbarHit::Circle: {
        const bool armed = (button.hit == ToolbarHit::Rect && form == ShapeForm::Rect) ||
            (button.hit == ToolbarHit::Circle && form == ShapeForm::Circle);
        if (!armed) return ButtonTone::Idle;
        return tool == CanvasTool::Shape ? ButtonTone::Active : ButtonTone::Armed;
    }
    case ToolbarHit::Solid:
    case ToolbarHit::Stroke: {
        const bool armed = (button.hit == ToolbarHit::Solid && style == ShapeStyle::Solid) ||
            (button.hit == ToolbarHit::Stroke && style == ShapeStyle::Stroke);
        if (!armed) return ButtonTone::Idle;
        return tool == CanvasTool::Shape ? ButtonTone::Active : ButtonTone::Armed;
    }
    }
    const ToolbarHit unhandled = button.hit;
    throw std::logic_error("unhandled toolbar hit " + std::to_string(int(unhandled)));
}

void toneColor(ButtonTone tone, uint8_t& r, uint8_t& g, uint8_t& b) {
    switch (tone) {
    case ButtonTone::Idle:
        r = 28;
        g = 28;
        b = 32;
        return;
    case ButtonTone::Armed:
        r = 36;
        g = 42;
        b = 52;
        return;
    case ButtonTone::Active:
        r = 42;
        g = 64;
        b = 96;
        return;
    case ButtonTone::Disabled:
        r = 24;
        g = 24;
        b = 28;
        return;
    }
    const ButtonTone unhandled = tone;
    throw std::logic_error("unhandled button tone " + std::to_string(int(unhandled)));
}

}  // namespace

std::optional<Material> hudMaterialAt(int x, int y) {
    if (x < 0 || x >= kPanelWidth || y < kListTop) return std::nullopt;
    const int row = (y - kListTop) / kRowHeight;
    if (row < 0 || row >= static_cast<int>(std::size(kPalette))) return std::nullopt;
    if ((y - kListTop) % kRowHeight > kRowHeight - 2) return std::nullopt;
    return kPalette[row];
}

std::optional<ToolbarHit> toolbarAt(int x, int y, int width) {
    if (x < kPanelWidth || x >= width || y < 0 || y >= kToolbarHeight) return std::nullopt;
    BarButton buttons[9];
    const int count = toolbarButtons(buttons, width);
    for (int i = 0; i < count; ++i) {
        const BarButton& button = buttons[i];
        if (x >= button.x && x < button.x + button.w && y >= button.y && y < button.y + button.h) {
            return button.hit;
        }
    }
    return std::nullopt;
}

bool shapeContains(int x, int y, int x0, int y0, int x1, int y1, ShapeForm form, ShapeStyle style, int stroke) {
    const int width = std::max(stroke, 1);
    switch (form) {
    case ShapeForm::Rect: {
        const int minX = std::min(x0, x1);
        const int maxX = std::max(x0, x1);
        const int minY = std::min(y0, y1);
        const int maxY = std::max(y0, y1);
        if (x < minX || x > maxX || y < minY || y > maxY) return false;
        switch (style) {
        case ShapeStyle::Solid:
            return true;
        case ShapeStyle::Stroke:
            return x < minX + width || x > maxX - width || y < minY + width || y > maxY - width;
        }
        const ShapeStyle unhandled = style;
        throw std::logic_error("unhandled shape style " + std::to_string(int(unhandled)));
    }
    case ShapeForm::Circle: {
        const int dx = x - x0;
        const int dy = y - y0;
        const int rdx = x1 - x0;
        const int rdy = y1 - y0;
        const int radiusSq = rdx * rdx + rdy * rdy;
        const int distSq = dx * dx + dy * dy;
        if (distSq > radiusSq) return false;
        const int inner = int(std::lround(std::sqrt(double(radiusSq)))) - width;
        switch (style) {
        case ShapeStyle::Solid:
            return true;
        case ShapeStyle::Stroke:
            if (inner <= 0) return true;
            return distSq >= inner * inner;
        }
        const ShapeStyle unhandled = style;
        throw std::logic_error("unhandled shape style " + std::to_string(int(unhandled)));
    }
    }
    const ShapeForm unhandled = form;
    throw std::logic_error("unhandled shape form " + std::to_string(int(unhandled)));
}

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
) {
    const int hud = hudWidth();
    const int bar = toolbarHeight();
    const int canvasWi = std::max(width - hud, 1);
    const int canvasHi = std::max(height - bar, 1);
    const CanvasGrid grid = canvasGrid(centerX, centerY, zoom, canvasWi, canvasHi);
    constexpr int kMix = 150;
    for (int py = bar; py < height; ++py) {
        for (int px = hud; px < width; ++px) {
            int wx = 0;
            int wy = 0;
            if (!canvasToWorld(grid, px - hud, py - bar, wx, wy)) continue;
            bool hit = false;
            for (int oy = 0; oy < grid.cellsPerPixel && !hit; ++oy) {
                for (int ox = 0; ox < grid.cellsPerPixel && !hit; ++ox) {
                    hit = shapeContains(wx + ox, wy + oy, x0, y0, x1, y1, form, style, stroke);
                }
            }
            if (!hit) continue;
            uint8_t* pixel = pixels + (static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px)) * 4;
            pixel[0] = uint8_t((int(pixel[0]) * (255 - kMix) + int(red) * kMix) / 255);
            pixel[1] = uint8_t((int(pixel[1]) * (255 - kMix) + int(green) * kMix) / 255);
            pixel[2] = uint8_t((int(pixel[2]) * (255 - kMix) + int(blue) * kMix) / 255);
            pixel[3] = 255;
        }
    }
}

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
    bool showPerf
) {
    if (width < kPanelWidth || height < 32) return;

    fillRect(pixels, width, height, 0, 0, kPanelWidth, height, 16, 16, 18, 255);
    fillRect(pixels, width, height, kPanelWidth, 0, width - kPanelWidth, kToolbarHeight, 16, 16, 18, 255);

    BarButton buttons[9];
    const int count = toolbarButtons(buttons, width);
    for (int i = 0; i < count; ++i) {
        const BarButton& button = buttons[i];
        uint8_t r = 0;
        uint8_t g = 0;
        uint8_t b = 0;
        const ButtonTone tone = buttonTone(button, tool, form, style, zoom);
        toneColor(tone, r, g, b);
        fillRect(pixels, width, height, button.x, button.y, button.w, button.h, r, g, b, 255);
        const int chars = int(std::strlen(button.label));
        const int textW = chars * 6 - 1;
        drawText(pixels, width, height, button.x + std::max((button.w - textW) / 2, 2), button.y + 5,
                 button.label, tone == ButtonTone::Disabled ? 92 : 235);
    }

    char zoomText[8];
    formatZoom(zoom, zoomText, int(sizeof(zoomText)));
    const int zoomW = int(std::strlen(zoomText)) * 6 - 1;
    if (buttons[count - 1].hit == ToolbarHit::ZoomIn) {
        const int labelX = buttons[count - 1].x - kZoomLabelWidth;
        drawText(pixels, width, height, labelX + (kZoomLabelWidth - zoomW) / 2, kButtonY + 5, zoomText);
    } else if (const int labelX = width - kToolbarRightMargin - zoomW;
               labelX >= buttons[count - 1].x + buttons[count - 1].w + 4) {
        drawText(pixels, width, height, labelX, kButtonY + 5, zoomText);
    }

    for (int i = 0; i < static_cast<int>(std::size(kPalette)); ++i) {
        const int y = kListTop + i * kRowHeight;
        const Material material = kPalette[i];
        if (material == simulation.material()) {
            fillRect(pixels, width, height, 2, y - 2, kPanelWidth - 6, kRowHeight - 2, 48, 48, 54, 230);
        }
        uint8_t r = 0;
        uint8_t g = 0;
        uint8_t b = 0;
        simulation.materialRgb(material, r, g, b);
        fillRect(pixels, width, height, 6, y, 10, 10, r, g, b, 255);
        drawText(pixels, width, height, 22, y + 1, materialName(material));
    }

    const int statusY = kListTop + static_cast<int>(std::size(kPalette)) * kRowHeight + 8;
    char line[32];
    std::snprintf(line, sizeof(line), "%.0f FPS", fps);
    drawText(pixels, width, height, 8, statusY, line);
    std::snprintf(line, sizeof(line), "R %d", simulation.brushRadius());
    drawText(pixels, width, height, 8, statusY + 12, line);
    char speedText[12];
    formatSpeed(simulation.speed(), speedText, int(sizeof(speedText)));
    std::snprintf(line, sizeof(line), "SPD %s", speedText);
    drawText(pixels, width, height, 8, statusY + 24, line);
    if (!simulation.running()) drawText(pixels, width, height, 8, statusY + 36, "PAUSED");

    if (showPerf) {
        const int ox = kPanelWidth + 6;
        const int oy = kToolbarHeight + 6;
        fillRect(pixels, width, height, ox - 3, oy - 3, 118, 51, 12, 12, 14, 210);
        std::snprintf(line, sizeof(line), "STEP %.2f MS", simulation.lastStepMs());
        drawText(pixels, width, height, ox, oy, line, 210);
        std::snprintf(line, sizeof(line), "PUB  %.2f MS", simulation.lastPublishMs());
        drawText(pixels, width, height, ox, oy + 10, line, 210);
        std::snprintf(line, sizeof(line), "CH %u/%u", unsigned(simulation.awakeChunkCount()),
                      unsigned(simulation.chunkCount()));
        drawText(pixels, width, height, ox, oy + 20, line, 210);
        std::snprintf(line, sizeof(line), "CELLS %u", unsigned(simulation.cellCount()));
        drawText(pixels, width, height, ox, oy + 30, line, 210);
    }
}

void drawRecordingIndicator(uint8_t* pixels, int width, int height, float recordingSeconds) {
    if (width < kPanelWidth + 64 || height < kToolbarHeight + 40) return;
    constexpr int kBadgeW = 46;
    constexpr int kBadgeH = 18;
    const int x = width - kBadgeW - 8;
    const int y = kToolbarHeight + 8;
    // Blink at ~1 Hz: on for 0.65 s, off for 0.35 s.
    const bool lit = std::fmod(std::max(recordingSeconds, 0.f), 1.f) < 0.65f;
    fillRect(pixels, width, height, x, y, kBadgeW, kBadgeH, 28, 10, 12, 225);
    if (lit) {
        // 8x8 pixel red dot (a 6x6 block plus its rounded corners).
        fillRect(pixels, width, height, x + 5, y + 7, 8, 4, 255, 64, 56, 255);
        fillRect(pixels, width, height, x + 7, y + 5, 4, 8, 255, 64, 56, 255);
    }
    drawText(pixels, width, height, x + 18, y + 6, "REC", lit ? 255 : 165);
}

void drawToast(uint8_t* pixels, int width, int height, const char* text, bool isError) {
    if (text == nullptr || text[0] == '\0' || width <= kPanelWidth + 16) return;
    const int chars = int(std::strlen(text));
    const int textW = chars * 6 - 1;
    const int boxW = textW + 18;
    const int boxH = 19;
    if (kPanelWidth + boxW + 8 > width) return;
    const int x = kPanelWidth + ((width - kPanelWidth) - boxW) / 2;
    const int y = kToolbarHeight + 32;  // sits just below the REC badge row
    if (y + boxH > height) return;
    fillRect(pixels, width, height, x, y, boxW, boxH, isError ? 74 : 30, isError ? 20 : 80, isError ? 20 : 48, 235);
    fillRect(pixels, width, height, x, y, 3, boxH, isError ? 255 : 86, isError ? 96 : 230, isError ? 86 : 140, 255);
    drawText(pixels, width, height, x + 11, y + 6, text, isError ? 255 : 245);
}
