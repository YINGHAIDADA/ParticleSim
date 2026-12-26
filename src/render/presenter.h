#pragma once

#include <SDL3/SDL_video.h>

#include <cstdint>
#include <memory>
#include <span>

class Presenter {
public:
    virtual ~Presenter() = default;
    virtual void resize(int width, int height) = 0;
    virtual void draw(std::span<const uint8_t> rgba, int hudPixels, int toolbarPixels) = 0;
};

std::unique_ptr<Presenter> makePresenter(SDL_Window* window, int width, int height, int texWidth, int texHeight);
