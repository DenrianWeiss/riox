#include "color.hpp"
#include "hw.hpp"
#include <cstdlib>
#include <wels/codec_api.h>
namespace riox {
#ifdef __APPLE__
std::unique_ptr<Video> makeHardware();
#endif
class AVC : public Video {
#ifdef __APPLE__
  std::unique_ptr<Video> hardware = makeHardware();
#endif
  std::unique_ptr<HardwareDecoder> hw;
  bool tried = false;
  std::vector<Bytes> history;
  size_t historySize = 0;
  bool replayable = true;
  ISVCEncoder *enc = nullptr;
  ISVCDecoder *dec = nullptr;
  int64_t pts = 0;

public:
  ~AVC() {
    if (enc) {
      enc->Uninitialize();
      WelsDestroySVCEncoder(enc);
    }
    if (dec) {
      dec->Uninitialize();
      WelsDestroyDecoder(dec);
    }
  }
  Bytes encode(const Image &image) override {
    auto w = image.w, h = image.h;
    if ((w | h) & 1 || w > 4096 || h > 4096)
      return {};
#ifdef __APPLE__
    if (hardware) {
      auto packet = hardware->encode(image);
      if (!packet.empty())
        return packet;
      hardware.reset();
    }
#endif
    if (!enc) {
      if (WelsCreateSVCEncoder(&enc))
        return {};
      SEncParamExt param{};
      if (enc->GetDefaultParams(&param))
        return {};
      param.iUsageType = SCREEN_CONTENT_REAL_TIME;
      param.iPicWidth = w;
      param.iPicHeight = h;
      param.fMaxFrameRate = 30;
      param.iTargetBitrate = std::clamp(int(w * h * 5), 300000, 32000000);
      param.iRCMode = RC_OFF_MODE;
      param.iSpatialLayerNum = 1;
      param.iTemporalLayerNum = 1;
      param.bEnableAdaptiveQuant = false;
      param.bEnableBackgroundDetection = false;
      param.bEnableFrameSkip = false;
      param.uiIntraPeriod = 60;
      param.iMultipleThreadIdc = 1;
      auto &layer = param.sSpatialLayers[0];
      layer.iVideoWidth = w;
      layer.iVideoHeight = h;
      layer.fFrameRate = 30;
      layer.iSpatialBitrate = param.iTargetBitrate;
      layer.iDLayerQp = 23;
      if (enc->InitializeExt(&param))
        return {};
    }
    Planes yuv(w, h, 2);
    yuv.convert(image);
    SSourcePicture pic{};
    pic.iColorFormat = videoFormatI420;
    pic.iPicWidth = w;
    pic.iPicHeight = h;
    pic.uiTimeStamp = pts++ * 33;
    for (int i = 0; i < 3; i++) {
      pic.pData[i] = yuv.p[i];
      pic.iStride[i] = i ? w / 2 : w;
    }
    SFrameBSInfo info{};
    if (enc->EncodeFrame(&pic, &info) != cmResultSuccess)
      return {};
    Bytes bytes;
    for (int i = 0; i < info.iLayerNum; i++) {
      auto &l = info.sLayerInfo[i];
      size_t n = 0;
      for (int j = 0; j < l.iNalCount; j++)
        n += l.pNalLengthInByte[j];
      bytes.insert(bytes.end(), l.pBsBuf, l.pBsBuf + n);
    }
    return bytes;
  }
  const char *backend() const override { return hw ? hw->name() : "OpenH264"; }
  Image decode(const Bytes &data, uint32_t w, uint32_t h) override {
    if (!Image::bounds(w, h) || ((w | h) & 1) || data.empty())
      return {};
    if (!tried) {
      tried = true;
      if (!std::getenv("RIOX_SOFTWARE_DECODE"))
        hw = platformDecoder();
    }
    if (hw) {
      auto out = hw->decode(data, w, h);
      if (out.valid()) {
        // Bounded replay from the latest IDR allows seamless software fallback.
        for (size_t i = 3; i < data.size(); i++) {
          if (data[i - 3] == 0 && data[i - 2] == 0 && data[i - 1] == 1 &&
              (data[i] & 31) == 5) {
            history.clear();
            historySize = 0;
            replayable = true;
            break;
          }
        }
        historySize += data.size();
        if (replayable && historySize <= 4 * 1024 * 1024 && history.size() < 90)
          history.push_back(data);
        else {
          history.clear();
          replayable = false;
        }
        return out;
      }
      hw.reset();
      if (!replayable)
        return {};
      for (auto &prior : history)
        if (!software(prior, w, h).valid())
          return {};
      history.clear();
    }
    return software(data, w, h);
  }
  Image software(const Bytes &data, uint32_t w, uint32_t h) {
    if (!dec) {
      if (WelsCreateDecoder(&dec))
        return {};
      SDecodingParam p{};
      p.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;
      p.eEcActiveIdc = ERROR_CON_DISABLE;
      if (dec->Initialize(&p))
        return {};
    }
    unsigned char *planes[3] = {};
    SBufferInfo info{};
    auto status =
        dec->DecodeFrameNoDelay(data.data(), int(data.size()), planes, &info);
    auto &buf = info.UsrData.sSystemBuffer;
    if (status != dsErrorFree || info.iBufferStatus != 1 ||
        buf.iWidth != int(w) || buf.iHeight != int(h) || ((w | h) & 1))
      return {};
    return Planes::rgb(w, h, 2, planes, buf.iStride[0], buf.iStride[1]);
  }
};
std::unique_ptr<Video> makeH264() { return std::make_unique<AVC>(); }
} // namespace riox
