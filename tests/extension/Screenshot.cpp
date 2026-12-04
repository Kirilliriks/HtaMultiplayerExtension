// Screenshot.cpp

#include "Screenshot.h"

#include <d3d9.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <format>
#include <system_error>
#include <cstring>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace
{
    // COM on this thread for the call, when the game has not set it up already
    class ComScope
    {
    public:
        ComScope() : initialized(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {}
        ~ComScope()
        {
            if (initialized)
            {
                CoUninitialize();
            }
        }
        ComScope(const ComScope&) = delete;
        ComScope& operator=(const ComScope&) = delete;

    private:
        bool initialized;  // false: RPC_E_CHANGED_MODE, COM set up otherwise already (usable)
    };

    bool Failed(HRESULT result, const char* what, std::string& errorMessage)
    {
        if (SUCCEEDED(result))
        {
            return false;
        }
        errorMessage = std::format("{} failed (0x{:08X})", what, static_cast<std::uint32_t>(result));
        return true;
    }

    bool WritePng(const std::filesystem::path& file, const D3DLOCKED_RECT& pixels, int width, int height,
                  std::string& errorMessage)
    {
        const ComScope com;
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> encoder;
        ComPtr<IWICBitmapFrameEncode> frame;
        // X8R8G8B8 in memory: B, G, R, unused. The PNG encoder may take BGR with alpha only, so the unused
        // byte is made opaque.
        WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
        const UINT size = static_cast<UINT>(pixels.Pitch) * static_cast<UINT>(height);
        std::vector<BYTE> opaque(size);
        std::memcpy(opaque.data(), pixels.pBits, size);
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                opaque[static_cast<std::size_t>(y) * pixels.Pitch + static_cast<std::size_t>(x) * 4 + 3] = 255;
            }
        }
        return !Failed(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)),
                       "the imaging factory", errorMessage) &&
               !Failed(factory->CreateStream(&stream), "CreateStream", errorMessage) &&
               !Failed(stream->InitializeFromFilename(file.wstring().c_str(), GENERIC_WRITE), "opening the file",
                       errorMessage) &&
               !Failed(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder), "the PNG encoder",
                       errorMessage) &&
               !Failed(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), "the encoder", errorMessage) &&
               !Failed(encoder->CreateNewFrame(&frame, nullptr), "CreateNewFrame", errorMessage) &&
               !Failed(frame->Initialize(nullptr), "the frame", errorMessage) &&
               !Failed(frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height)), "SetSize", errorMessage) &&
               !Failed(frame->SetPixelFormat(&format), "SetPixelFormat", errorMessage) &&
               !Failed(IsEqualGUID(format, GUID_WICPixelFormat32bppBGRA) || IsEqualGUID(format, GUID_WICPixelFormat32bppBGR)
                           ? S_OK
                           : E_FAIL,
                       "32-bit pixels", errorMessage) &&
               !Failed(frame->WritePixels(static_cast<UINT>(height), static_cast<UINT>(pixels.Pitch), size, opaque.data()),
                       "WritePixels", errorMessage) &&
               !Failed(frame->Commit(), "the frame's commit", errorMessage) &&
               !Failed(encoder->Commit(), "the file's commit", errorMessage);
    }
}

bool Screenshot::Save(IDirect3DDevice9& device, const std::filesystem::path& file, int& width, int& height,
                      std::string& errorMessage)
{
    ComPtr<IDirect3DSurface9> backBuffer;
    D3DSURFACE_DESC description{};
    if (Failed(device.GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer), "GetBackBuffer", errorMessage) ||
        Failed(backBuffer->GetDesc(&description), "GetDesc", errorMessage))
    {
        return false;
    }
    if (description.Format != D3DFMT_X8R8G8B8 && description.Format != D3DFMT_A8R8G8B8)
    {
        errorMessage = std::format("the back buffer's format {} is not 32-bit RGB", static_cast<int>(description.Format));
        return false;
    }
    width = static_cast<int>(description.Width);
    height = static_cast<int>(description.Height);
    // a plain render target first (a multisampled back buffer cannot be read), then system memory
    ComPtr<IDirect3DSurface9> resolved;
    ComPtr<IDirect3DSurface9> copy;
    D3DLOCKED_RECT pixels{};
    if (Failed(device.CreateRenderTarget(description.Width, description.Height, description.Format, D3DMULTISAMPLE_NONE,
                                         0, FALSE, &resolved, nullptr),
               "CreateRenderTarget", errorMessage) ||
        Failed(device.StretchRect(backBuffer.Get(), nullptr, resolved.Get(), nullptr, D3DTEXF_NONE), "StretchRect",
               errorMessage) ||
        Failed(device.CreateOffscreenPlainSurface(description.Width, description.Height, description.Format,
                                                  D3DPOOL_SYSTEMMEM, &copy, nullptr),
               "CreateOffscreenPlainSurface", errorMessage) ||
        Failed(device.GetRenderTargetData(resolved.Get(), copy.Get()), "GetRenderTargetData", errorMessage) ||
        Failed(copy->LockRect(&pixels, nullptr, D3DLOCK_READONLY), "LockRect", errorMessage))
    {
        return false;
    }
    std::error_code error;
    if (file.has_parent_path())
    {
        std::filesystem::create_directories(file.parent_path(), error);
    }
    const bool written = WritePng(file, pixels, width, height, errorMessage);
    copy->UnlockRect();
    return written;
}
