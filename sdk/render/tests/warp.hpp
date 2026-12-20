#pragma once
#include <bafx/windows/fx_gpu_renderer.hpp>
#include <bafx/windows/error.hpp>

class D3DReference final
{
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
    std::unique_ptr<bafx::windows::FxGpuRenderer> renderer;
    bafx::fx::Viewport size{};

public:
    explicit D3DReference(bool hardware)
    {
        const auto driver = hardware ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP;
        bafx::windows::throwIfFailed(D3D11CreateDevice(nullptr, driver,
            nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
            &device, nullptr, &context), "D3D11CreateDevice");
    }

    void draw(const bafx::fx::FrameSnapshot& frame, bafx::fx::Viewport view, float* out)
    {
        using namespace bafx::windows;
        if (view.width != size.width || view.height != size.height)
        {
            size = view;
            renderer = std::make_unique<FxGpuRenderer>(
                device.Get(), context.Get(), WindowSize{view.width, view.height});
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = view.width;
            desc.Height = view.height;
            desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
            throwIfFailed(device->CreateTexture2D(&desc, nullptr, &texture), "CreateTexture2D");
            throwIfFailed(device->CreateRenderTargetView(texture.Get(), nullptr,
                target.ReleaseAndGetAddressOf()), "CreateRenderTargetView");
        }
        const auto capture = renderer->renderAndCapture(frame, target.Get());
        for (const auto& p : capture.finalOverlay.pixels)
        {
            *out++ = halfToFloat(p.red);
            *out++ = halfToFloat(p.green);
            *out++ = halfToFloat(p.blue);
            *out++ = halfToFloat(p.alpha);
        }
    }
};
