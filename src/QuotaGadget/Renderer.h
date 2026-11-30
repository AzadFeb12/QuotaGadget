#pragma once
#include "Layout.h"
#include <d2d1.h>
#include <memory>

class Renderer {
public:
    Renderer();
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    HRESULT draw(ID2D1RenderTarget*, const Layout&);
    void detach();
private:
    struct State;
    std::unique_ptr<State> state;
};
int renderPreviews(const fs::path& directory);
