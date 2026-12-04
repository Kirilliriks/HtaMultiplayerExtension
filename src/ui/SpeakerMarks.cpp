// SpeakerMarks.cpp

#include "ui/SpeakerMarks.h"

#include "logging/Log.h"
#include "objects/EngineGame.h"

#include <d3d9.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace
{
    // The icon in texture coordinates (0..1, v down), grown by margin (the outline): a speaker's
    // box and cone on the left, two sound waves to its right.
    bool IsInSpeaker(float u, float v, float margin)
    {
        const float fromMiddle = std::abs(v - 0.5f);
        if (u >= 0.10f - margin && u <= 0.32f + margin && fromMiddle <= 0.12f + margin)
        {
            return true;  // the box
        }
        if (u >= 0.30f - margin && u <= 0.50f + margin &&
            fromMiddle <= 0.12f + (std::clamp(u, 0.30f, 0.50f) - 0.30f) * 1.2f + margin)
        {
            return true;  // the cone, opening to the right
        }
        const float right = u - 0.50f;
        if (right <= 0.0f || fromMiddle > right * 1.3f + margin)
        {
            return false;
        }
        const float distance = std::sqrt(right * right + (v - 0.5f) * (v - 0.5f));
        for (const float radius : {0.18f, 0.32f})
        {
            if (std::abs(distance - radius) <= 0.035f + margin)
            {
                return true;  // a wave
            }
        }
        return false;
    }

    struct Vertex
    {
        float x, y, z, rhw;
        D3DCOLOR color;
        float u, v;
    };
    constexpr DWORD VertexFormat = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;
}

SpeakerMarks::~SpeakerMarks()
{
    ReleaseDeviceObjects();
}

bool SpeakerMarks::Start()
{
    if (!RegisterListener<&SpeakerMarks::OnRenderPresent>())
    {
        Log::Write("speaker icons not shown (no RenderPresentEvent)");
        return false;
    }
    stateBlockKept = RegisterListener<&SpeakerMarks::OnRenderReset>();
    return true;
}

void SpeakerMarks::OnRenderReset(const RenderResetEvent& event)
{
    if (event.phase == EngineProtocolRenderReset_Before)
    {
        ReleaseStateBlock();
    }
}

void SpeakerMarks::ReleaseStateBlock()
{
    if (stateBlock != nullptr)
    {
        stateBlock->Release();
        stateBlock = nullptr;
    }
}

void SpeakerMarks::ReleaseDeviceObjects()
{
    ReleaseStateBlock();
    if (texture != nullptr)
    {
        texture->Release();
        texture = nullptr;
    }
    textureDevice = nullptr;
}

void SpeakerMarks::SetPoints(std::vector<Vector3> newPoints)
{
    std::lock_guard guard(lock);
    points = std::move(newPoints);
}

bool SpeakerMarks::MakeTexture(IDirect3DDevice9* device)
{
    if (texture != nullptr && textureDevice == device)
    {
        return true;
    }
    if (textureFailed)
    {
        return false;
    }
    ReleaseDeviceObjects();  // another device's
    D3DLOCKED_RECT locked{};
    if (FAILED(device->CreateTexture(TextureSize, TextureSize, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, nullptr)) ||
        FAILED(texture->LockRect(0, &locked, nullptr, 0)))
    {
        Log::Write("speaker icons not shown (no texture)");
        textureFailed = true;
        ReleaseDeviceObjects();
        return false;
    }
    constexpr int Samples = 4;  // per side of a pixel: the edges smoothed
    constexpr float OutlineMargin = 0.04f;
    constexpr float OutlineAlpha = 0.75f;
    for (int y = 0; y < TextureSize; ++y)
    {
        auto* row = reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(locked.pBits) + y * locked.Pitch);
        for (int x = 0; x < TextureSize; ++x)
        {
            int inside = 0;
            int outline = 0;
            for (int sample = 0; sample < Samples * Samples; ++sample)
            {
                const float u = (static_cast<float>(x) + (static_cast<float>(sample % Samples) + 0.5f) / Samples) / TextureSize;
                const float v = (static_cast<float>(y) + (static_cast<float>(sample / Samples) + 0.5f) / Samples) / TextureSize;
                inside += IsInSpeaker(u, v, 0.0f) ? 1 : 0;
                outline += IsInSpeaker(u, v, OutlineMargin) ? 1 : 0;
            }
            const float white = static_cast<float>(inside) / (Samples * Samples);
            const float alpha = white + static_cast<float>(outline - inside) / (Samples * Samples) * OutlineAlpha;
            const auto brightness = static_cast<std::uint32_t>(alpha > 0.0f ? 255.0f * white / alpha : 0.0f);
            row[x] = D3DCOLOR_ARGB(static_cast<std::uint32_t>(255.0f * alpha), brightness, brightness, brightness);
        }
    }
    texture->UnlockRect(0);
    textureDevice = device;
    return true;
}

void SpeakerMarks::OnRenderPresent(const RenderPresentEvent& event)
{
    std::vector<Vector3> shown;
    {
        std::lock_guard guard(lock);
        shown = points;
    }
    auto* const device = static_cast<IDirect3DDevice9*>(event.device);
    std::array<float, 16> camera{};
    D3DVIEWPORT9 viewport{};
    // a camera whose w is the same everywhere is no perspective one: the frame shows no world
    if (shown.empty() || device == nullptr || !EngineGame::GetViewProjection(camera) ||
        (camera[3] == 0.0f && camera[7] == 0.0f && camera[11] == 0.0f) || FAILED(device->GetViewport(&viewport)) ||
        !MakeTexture(device))
    {
        return;
    }
    const float size = static_cast<float>(viewport.Height) * IconScreenShare;
    std::vector<Vertex> vertices;
    for (const Vector3& point : shown)
    {
        const float w = point.x * camera[3] + point.y * camera[7] + point.z * camera[11] + camera[15];
        if (w < 0.1f)
        {
            continue;  // behind the camera
        }
        const float x = (point.x * camera[0] + point.y * camera[4] + point.z * camera[8] + camera[12]) / w;
        const float y = (point.x * camera[1] + point.y * camera[5] + point.z * camera[9] + camera[13]) / w;
        if (std::abs(x) > 1.0f || std::abs(y) > 1.0f)
        {
            continue;
        }
        // pixel centres: Direct3D 9 samples a texel's centre half a pixel off
        const float left = static_cast<float>(viewport.X) + (x + 1.0f) * 0.5f * static_cast<float>(viewport.Width) - size * 0.5f - 0.5f;
        const float top = static_cast<float>(viewport.Y) + (1.0f - y) * 0.5f * static_cast<float>(viewport.Height) - size * 0.5f - 0.5f;
        const D3DCOLOR colour = D3DCOLOR_ARGB(255, 255, 255, 255);
        const Vertex topLeft{left, top, 0.0f, 1.0f, colour, 0.0f, 0.0f};
        const Vertex topRight{left + size, top, 0.0f, 1.0f, colour, 1.0f, 0.0f};
        const Vertex bottomLeft{left, top + size, 0.0f, 1.0f, colour, 0.0f, 1.0f};
        const Vertex bottomRight{left + size, top + size, 0.0f, 1.0f, colour, 1.0f, 1.0f};
        vertices.insert(vertices.end(), {topLeft, topRight, bottomLeft, topRight, bottomRight, bottomLeft});
    }
    if (vertices.empty())
    {
        return;
    }
    if (stateBlock == nullptr && FAILED(device->CreateStateBlock(D3DSBT_ALL, &stateBlock)))
    {
        stateBlock = nullptr;
        return;
    }
    if (FAILED(stateBlock->Capture()))
    {
        return;
    }
    if (SUCCEEDED(device->BeginScene()))
    {
        device->SetPixelShader(nullptr);
        device->SetVertexShader(nullptr);
        device->SetFVF(VertexFormat);
        device->SetTexture(0, texture);
        device->SetRenderState(D3DRS_ZENABLE, FALSE);
        device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
        device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        device->SetRenderState(D3DRS_LIGHTING, FALSE);
        device->SetRenderState(D3DRS_FOGENABLE, FALSE);
        device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
        device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        device->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
        device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(vertices.size() / 3), vertices.data(), sizeof(Vertex));
        device->EndScene();
    }
    stateBlock->Apply();
    if (!stateBlockKept)
    {
        ReleaseStateBlock();  // no Reset is heard of: none may find it alive
    }
}
