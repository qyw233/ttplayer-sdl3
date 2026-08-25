#include "render/TextureStore.h"
#include "core/Log.h"

namespace tts {

TextureStore::TextureStore(SDL_Renderer* renderer) : renderer_(renderer) {}
TextureStore::~TextureStore() { clear(); }

void TextureStore::setRenderer(SDL_Renderer* renderer) {
    if (renderer == renderer_) return;
    clear();
    renderer_ = renderer;
}

void TextureStore::clear() {
    for (auto& [k, v] : map_) SDL_DestroyTexture(v);
    map_.clear();
}

SDL_Texture* TextureStore::get(const ImagePtr& image) {
    if (!image || !image->valid() || !renderer_) return nullptr;
    auto it = map_.find(image.get());
    if (it != map_.end()) return it->second;

    SDL_Surface* surf = SDL_CreateSurface(image->width, image->height, SDL_PIXELFORMAT_RGBA8888);
    if (!surf) {
        TTS_WARN("TextureStore: SDL_CreateSurface failed: %s", SDL_GetError());
        return nullptr;
    }
    SDL_LockSurface(surf);
    Uint32* dst = (Uint32*)surf->pixels;
    int dstPitch = surf->pitch / 4;
    for (int y = 0; y < image->height; ++y) {
        for (int x = 0; x < image->width; ++x) {
            const uint8_t* p = &image->pixels[((size_t)y * image->width + x) * 4];
            dst[y * dstPitch + x] = SDL_MapSurfaceRGBA(surf, p[0], p[1], p[2], p[3]);
        }
    }
    SDL_UnlockSurface(surf);
    SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer_, surf);
    SDL_DestroySurface(surf);
    if (!tex) {
        TTS_WARN("TextureStore: SDL_CreateTextureFromSurface failed: %s", SDL_GetError());
        return nullptr;
    }
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    map_[image.get()] = tex;
    return tex;
}

}  // namespace tts
