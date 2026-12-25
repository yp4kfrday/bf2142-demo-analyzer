#pragma once

#include <d3d9.h>
#include <cstdint>
#include <string>

namespace ui {

struct MapWorldBounds {
    float minX = -512.0f;
    float maxX = 512.0f;
    float minZ = -512.0f;
    float maxZ = 512.0f;
    bool fromHeightdata = false;
};

class MinimapTextureManager {
public:
    MinimapTextureManager() = default;
    ~MinimapTextureManager();

    MinimapTextureManager(const MinimapTextureManager&) = delete;
    MinimapTextureManager& operator=(const MinimapTextureManager&) = delete;

    // Reads active level name from BF2142 Game->vt[0xF4]() and ensures the minimap
    // IDirect3DTexture9 (D3DPOOL_MANAGED) is loaded and cached for that level.
    void Update(IDirect3DDevice9* device, uintptr_t bf2142Base);

    // Releases the D3D9 texture cleanly (call on DLL unload / render-thread cleanup).
    void Release();

    IDirect3DTexture9* Texture() const { return m_texture; }
    const MapWorldBounds& Bounds() const { return m_bounds; }
    const std::string& LevelName() const { return m_loadedLevel; }
    bool HasTexture() const { return m_texture != nullptr; }

private:
    static std::string ReadActiveLevelName(uintptr_t bf2142Base);
    static std::string GetGameRootDir();
    bool LoadForLevel(IDirect3DDevice9* device, const std::string& levelName);

    IDirect3DTexture9* m_texture = nullptr;
    IDirect3DDevice9* m_device = nullptr;
    std::string m_loadedLevel;
    std::string m_loadedLevelLower;
    MapWorldBounds m_bounds{};
};

} // namespace ui
