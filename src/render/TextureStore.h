#pragma once
#include "skin/SkinTypes.h"
#include <SDL3/SDL_render.h>
#include <unordered_map>

namespace tts {

// Caches SDL textures for decoded RGBA images on one renderer.
class TextureStore {
public:
    explicit TextureStore(SDL_Renderer* renderer);
    ~TextureStore();
    TextureStore(const TextureStore&) = delete;
    TextureStore& operator=(const TextureStore&) = delete;

    SDL_Texture* get(const ImagePtr& image);
    void clear();
    void setRenderer(SDL_Renderer* renderer);

private:
    SDL_Renderer* renderer_ = nullptr;
    std::unordered_map<const RgbaImage*, SDL_Texture*> map_;
};

}  // namespace tts
