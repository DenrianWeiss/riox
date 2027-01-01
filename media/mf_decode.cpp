#define NOMINMAX
#include "hw.hpp"
#include "color.hpp"
#include <windows.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <wrl/client.h>
namespace riox {
using Microsoft::WRL::ComPtr;
namespace {
constexpr GUID decoderID = {0x62ce7e72,
                            0x4c71,
                            0x4d20,
                            {0xb1, 0x5d, 0x45, 0x28, 0x31, 0xa8, 0x7d, 0x9d}};
struct MF final : HardwareDecoder {
  bool com = false, started = false;
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  ComPtr<ID3D11Texture2D> staging;
  ComPtr<IMFDXGIDeviceManager> manager;
  ComPtr<IMFTransform> decoder;
  LONGLONG pts = 0;
  const char *name() const override { return "Media Foundation/D3D11"; }
  ~MF() {
    decoder.Reset();
    manager.Reset();
    staging.Reset();
    context.Reset();
    device.Reset();
    if (started)
      MFShutdown();
    if (com)
      CoUninitialize();
  }
  bool outputType() {
    for (unsigned i = 0; i < 64; i++) {
      ComPtr<IMFMediaType> type;
      if (FAILED(decoder->GetOutputAvailableType(0, i, &type)))
        break;
      GUID subtype{};
      if (SUCCEEDED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) &&
          subtype == MFVideoFormat_NV12)
        return SUCCEEDED(decoder->SetOutputType(0, type.Get(), 0));
    }
    return false;
  }
  bool open(unsigned w, unsigned h) {
    com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    if (!com || FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE)))
      return false;
    started = true;
    UINT token = 0;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                 D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0,
                                 D3D11_SDK_VERSION, &device, nullptr,
                                 &context)) ||
        FAILED(MFCreateDXGIDeviceManager(&token, &manager)) ||
        FAILED(manager->ResetDevice(device.Get(), token)) ||
        FAILED(CoCreateInstance(decoderID, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&decoder))) ||
        FAILED(decoder->ProcessMessage(
            MFT_MESSAGE_SET_D3D_MANAGER,
            reinterpret_cast<ULONG_PTR>(manager.Get()))))
      return false;
    ComPtr<IMFAttributes> attrs;
    if (SUCCEEDED(decoder->GetAttributes(&attrs)))
      attrs->SetUINT32(MF_LOW_LATENCY, TRUE);
    ComPtr<IMFMediaType> type;
    if (FAILED(MFCreateMediaType(&type)))
      return false;
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, w, h);
    MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, 30, 1);
    type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    return SUCCEEDED(decoder->SetInputType(0, type.Get(), 0)) && outputType() &&
           SUCCEEDED(decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING,
                                             0)) &&
           SUCCEEDED(
               decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
  }
  Image decode(const Bytes &packet, uint32_t w, uint32_t h) override {
    if (!decoder && !open(w, h))
      return {};
    ComPtr<IMFSample> sample;
    ComPtr<IMFMediaBuffer> input;
    BYTE *buf = nullptr;
    if (FAILED(MFCreateSample(&sample)) ||
        FAILED(MFCreateMemoryBuffer(DWORD(packet.size()), &input)) ||
        FAILED(input->Lock(&buf, nullptr, nullptr)))
      return {};
    memcpy(buf, packet.data(), packet.size());
    input->Unlock();
    input->SetCurrentLength(DWORD(packet.size()));
    sample->AddBuffer(input.Get());
    sample->SetSampleTime(pts);
    sample->SetSampleDuration(333333);
    pts += 333333;
    if (FAILED(decoder->ProcessInput(0, sample.Get(), 0)))
      return {};
    ComPtr<IMFSample> frame;
    for (int i = 0; i < 2; i++) {
      MFT_OUTPUT_DATA_BUFFER output{};
      DWORD flags = 0;
      auto hr = decoder->ProcessOutput(0, 1, &output, &flags);
      if (output.pEvents)
        output.pEvents->Release();
      frame.Attach(output.pSample);
      if (hr == MF_E_TRANSFORM_STREAM_CHANGE && outputType()) {
        frame.Reset();
        continue;
      }
      if (FAILED(hr))
        return {};
      break;
    }
    ComPtr<IMFMediaBuffer> buffer;
    ComPtr<IMFDXGIBuffer> dxgi;
    ComPtr<ID3D11Texture2D> texture;
    UINT index = 0;
    if (!frame || FAILED(frame->GetBufferByIndex(0, &buffer)) ||
        FAILED(buffer.As(&dxgi)) ||
        FAILED(dxgi->GetResource(IID_PPV_ARGS(&texture))) ||
        FAILED(dxgi->GetSubresourceIndex(&index)))
      return {};
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_NV12 || desc.Width < w || desc.Height < h ||
        desc.Width > 8192 || desc.Height > 8192)
      return {};
    if (!staging) {
      desc.ArraySize = 1;
      desc.MipLevels = 1;
      desc.Usage = D3D11_USAGE_STAGING;
      desc.BindFlags = 0;
      desc.MiscFlags = 0;
      desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      if (FAILED(device->CreateTexture2D(&desc, nullptr, &staging)))
        return {};
    }
    D3D11_TEXTURE2D_DESC size{};
    staging->GetDesc(&size);
    if (size.Width != desc.Width || size.Height != desc.Height)
      return {};
    context->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, texture.Get(),
                                   index, nullptr);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
      return {};
    Planes yuv(w, h, 2);
    auto src = static_cast<uint8_t *>(mapped.pData);
    for (unsigned y = 0; y < h; y++)
      memcpy(yuv.p[0] + y * w, src + y * mapped.RowPitch, w);
    for (unsigned y = 0; y < h / 2; y++)
      for (unsigned x = 0; x < w; x++)
        yuv.p[1 + (x & 1)][y * w / 2 + x / 2] =
            src[(desc.Height + y) * mapped.RowPitch + x];
    context->Unmap(staging.Get(), 0);
    return Planes::rgb(w, h, 2, yuv.p, w, w / 2);
  }
};
} // namespace
std::unique_ptr<HardwareDecoder> platformDecoder() {
  return std::make_unique<MF>();
}
} // namespace riox
