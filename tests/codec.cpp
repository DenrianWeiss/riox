#include "codecs.hpp"
#include <iostream>
using namespace riox;
#define EXPECT(x)                                                              \
  do {                                                                         \
    if (!(x))                                                                  \
      throw std::runtime_error(#x);                                            \
  } while (0)
int main() {
  EXPECT(utf16(0x1f642) == u"🙂");
  EXPECT(utf16(0xd800).empty() && utf16(0x110000).empty() && utf16(13).empty());
  auto caps = supported();
  std::cout << "caps " << caps << std::endl;
  Image im{512, 320, Bytes(512 * 320 * 4, 255)};
  for (unsigned i = 0; i < im.bgra.size(); i += 4) {
    im.bgra[i] = i / 32;
    im.bgra[i + 1] = i / 2048;
    im.bgra[i + 2] = i / 512;
  }
  for (Codec c : {Lossless, H264, Wave}) {
    if (!(c & caps))
      continue;
    Encoder e;
    Decoder d;
    for (int n = 0; n < 4; n++) {
      im.bgra[4] += 5;
      auto data = e.encode(im, c, caps);
      EXPECT(e.current == c);
      auto out = d.decode(data, c, im.w, im.h);
      if (c == H264 && n == 0)
        std::cout << "decoder " << d.video->backend() << std::endl;
      long long diff = 0;
      for (size_t i = 0; i < im.bgra.size(); i++)
        diff += abs(int(im.bgra[i]) - out->bgra[i]);
      std::cout << "codec " << c << " bytes " << data.size() << " MAE "
                << diff / double(im.bgra.size()) << std::endl;
      EXPECT(c == Lossless ? diff == 0 : diff < im.bgra.size() * 15);
      EXPECT(e.encode(im, c, caps).empty());
    }
    if (c != Lossless) {
      Bytes refresh;
      for (int i = 0; i < 4; i++)
        refresh = e.encode(im, c, caps);
      EXPECT(e.current == Lossless &&
             d.decode(refresh, Lossless, im.w, im.h)->bgra == im.bgra);
    }
  }
  {
    Encoder autoCodec;
    Decoder receiver;
    for (int i = 0; i < 4; i++) {
      for (size_t j = 0; j < im.bgra.size(); j += 4)
        im.bgra[j] ^= 63;
      auto packet = autoCodec.encode(im, Auto, caps);
      EXPECT(autoCodec.current == (i < 2 ? Lossless : H264));
      EXPECT(receiver.decode(packet, autoCodec.current, im.w, im.h)->valid());
    }
    Bytes refresh;
    for (int i = 0; i < 5; i++)
      refresh = autoCodec.encode(im, Auto, caps);
    EXPECT(autoCodec.current == Lossless);
    EXPECT(receiver.decode(refresh, Lossless, im.w, im.h)->bgra == im.bgra);
    im.bgra[1]++;
    EXPECT(!autoCodec.encode(im, Wave, Lossless).empty() &&
           autoCodec.current == Lossless);
  }
  Encoder e;
  im.w = 511;
  im.bgra.resize(im.w * im.h * 4);
  auto data = e.encode(im, H264, caps);
  EXPECT(e.current == Lossless);
  data.resize(4);
  try {
    Decoder().decode(data, Lossless, im.w, im.h);
    return 3;
  } catch (const std::runtime_error &) {
  }
  return 0;
}
