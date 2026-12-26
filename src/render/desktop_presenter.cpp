#include "presenter.h"
#include "render.h"

namespace {

class DesktopPresenter final : public Presenter {
public:
    DesktopPresenter(SDL_Window* window, int width, int height, int texWidth, int texHeight)
        : m_render(window), m_texWidth(texWidth) {
        vk::Extent2D extent{uint32_t(width), uint32_t(height)};
        m_render.init(extent, uint32_t(texWidth), uint32_t(texHeight));
    }

    void resize(int width, int height) override {
        vk::Extent2D extent{uint32_t(width), uint32_t(height)};
        m_render.resize(extent);
    }

    void draw(std::span<const uint8_t> rgba, int hudPixels, int toolbarPixels) override {
        const float panel = float(hudPixels) / float(m_texWidth);
        m_render.draw(rgba, hudPixels, toolbarPixels, 1.f, (panel + 1.f) * 0.5f, 0.5f);
    }

private:
    Render m_render;
    int m_texWidth;
};

} // namespace

std::unique_ptr<Presenter> makePresenter(SDL_Window* window, int width, int height, int texWidth, int texHeight) {
    return std::make_unique<DesktopPresenter>(window, width, height, texWidth, texHeight);
}
