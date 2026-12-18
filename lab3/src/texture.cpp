#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include "texture.hpp"
#include <limits>
#include <stdexcept>
#include <string>

namespace cg {
namespace {
// COM-объекты WIC освобождаются автоматически даже при исключении
template <class T> struct ComPtr {
    T* ptr = nullptr;

    ~ComPtr() {
        if (ptr) {
            ptr->Release();
        }
    }

    T* operator->() const {
        return ptr;
    }

    T** out() {
        return &ptr;
    }
};

void check(HRESULT hr, const char* operation) {
    if (FAILED(hr)) {
        throw std::runtime_error(std::string(operation) + " (HRESULT " + std::to_string(hr) + ")");
    }
}

// Инициализируем COM на время чтения изображения
struct ComSession {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    ComSession() {
        if (hr != RPC_E_CHANGED_MODE) {
            check(hr, "CoInitializeEx");
        }
    }

    ~ComSession() {
        if (SUCCEEDED(hr)) {
            CoUninitialize();
        }
    }
};
}

ImageRgba read_image(const std::filesystem::path& path) {
    ComSession session;
    ComPtr<IWICImagingFactory> factory;
    check(
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.out())),
        "Create WIC imaging factory");
    ComPtr<IWICBitmapDecoder> decoder;
    check(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                             WICDecodeMetadataCacheOnLoad, decoder.out()),
          "Open texture file");
    ComPtr<IWICBitmapFrameDecode> frame;
    check(decoder->GetFrame(0, frame.out()), "Read texture frame");
    ImageRgba result;
    UINT w = 0, h = 0;
    check(frame->GetSize(&w, &h), "Read texture dimensions");
    // Ограничиваем размер, чтобы защитить вычисление stride и объёма памяти
    if (!w || !h || w > 8192 || h > 8192) {
        throw std::runtime_error("Unsupported texture size");
    }
    result.width = w;
    result.height = h;
    // Преобразуем формат исходного PNG в 32-битный RGBA для Vulkan
    ComPtr<IWICFormatConverter> converter;
    check(factory->CreateFormatConverter(converter.out()), "Create WIC format converter");
    check(converter->Initialize(frame.ptr, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                WICBitmapPaletteTypeCustom),
          "Convert texture to RGBA");
    const UINT stride = w * 4;
    const UINT bytes = stride * h;
    result.pixels.resize(bytes);
    check(converter->CopyPixels(nullptr, stride, bytes, result.pixels.data()), "Decode texture pixels");
    return result;
}
}
