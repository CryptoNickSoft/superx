// Генератор иконки superx: рисует её кодом и пишет .ico без сторонних библиотек.
// Сборка: g++ -O2 -o mkicon.exe tools\mkicon.cpp
// Запуск:  mkicon.exe assets\superx.ico

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

struct Color {
  float r = 0, g = 0, b = 0, a = 0;
};

Color FromRgb(uint32_t rgb, float alpha = 1.0f) {
  return Color{float((rgb >> 16) & 0xFF) / 255.0f, float((rgb >> 8) & 0xFF) / 255.0f,
               float(rgb & 0xFF) / 255.0f, alpha};
}

float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

struct Canvas {
  int size = 0;
  std::vector<Color> px;

  explicit Canvas(int s) : size(s), px(size_t(s) * size_t(s)) {}

  Color& At(int x, int y) { return px[size_t(y) * size + size_t(x)]; }
};

float SdRoundRect(float px, float py, float x0, float y0, float x1, float y1, float radius) {
  const float cx = 0.5f * (x0 + x1);
  const float cy = 0.5f * (y0 + y1);
  const float hx = 0.5f * (x1 - x0) - radius;
  const float hy = 0.5f * (y1 - y0) - radius;
  const float qx = std::fabs(px - cx) - hx;
  const float qy = std::fabs(py - cy) - hy;
  const float ax = qx > 0.0f ? qx : 0.0f;
  const float ay = qy > 0.0f ? qy : 0.0f;
  return std::sqrt(ax * ax + ay * ay) + std::min(std::max(qx, qy), 0.0f) - radius;
}

void Blend(Canvas& canvas, int x, int y, const Color& src, float coverage) {
  const float sa = src.a * coverage;
  if (sa <= 0.0f) return;
  Color& dst = canvas.At(x, y);
  const float out_a = sa + dst.a * (1.0f - sa);
  if (out_a <= 0.0f) {
    dst = Color{};
    return;
  }
  dst.r = (src.r * sa + dst.r * dst.a * (1.0f - sa)) / out_a;
  dst.g = (src.g * sa + dst.g * dst.a * (1.0f - sa)) / out_a;
  dst.b = (src.b * sa + dst.b * dst.a * (1.0f - sa)) / out_a;
  dst.a = out_a;
}

void FillRoundRect(Canvas& canvas, float x0, float y0, float x1, float y1, float radius,
                   const Color& top, const Color& bottom) {
  const int ix0 = std::max(0, int(std::floor(x0)) - 1);
  const int iy0 = std::max(0, int(std::floor(y0)) - 1);
  const int ix1 = std::min(canvas.size - 1, int(std::ceil(x1)) + 1);
  const int iy1 = std::min(canvas.size - 1, int(std::ceil(y1)) + 1);
  const float span = std::max(1.0f, y1 - y0);
  for (int y = iy0; y <= iy1; ++y) {
    for (int x = ix0; x <= ix1; ++x) {
      const float d = SdRoundRect(float(x) + 0.5f, float(y) + 0.5f, x0, y0, x1, y1, radius);
      const float coverage = Clamp01(0.5f - d);
      if (coverage <= 0.0f) continue;
      const float t = Clamp01((float(y) + 0.5f - y0) / span);
      Color c;
      c.r = top.r + (bottom.r - top.r) * t;
      c.g = top.g + (bottom.g - top.g) * t;
      c.b = top.b + (bottom.b - top.b) * t;
      c.a = top.a + (bottom.a - top.a) * t;
      Blend(canvas, x, y, c, coverage);
    }
  }
}

void StrokeRoundRect(Canvas& canvas, float x0, float y0, float x1, float y1, float radius,
                     float width, const Color& color) {
  const int ix0 = std::max(0, int(std::floor(x0)) - 1);
  const int iy0 = std::max(0, int(std::floor(y0)) - 1);
  const int ix1 = std::min(canvas.size - 1, int(std::ceil(x1)) + 1);
  const int iy1 = std::min(canvas.size - 1, int(std::ceil(y1)) + 1);
  for (int y = iy0; y <= iy1; ++y) {
    for (int x = ix0; x <= ix1; ++x) {
      const float d = SdRoundRect(float(x) + 0.5f, float(y) + 0.5f, x0, y0, x1, y1, radius);
      const float coverage = Clamp01(0.5f - (std::fabs(d) - width * 0.5f));
      if (coverage > 0.0f) Blend(canvas, x, y, color, coverage);
    }
  }
}

struct BarSpec {
  float left;
  float right;
  float top;
  float height;
  uint32_t color;
};

Canvas Render(int size) {
  Canvas canvas(size);
  const float s = float(size);
  auto px = [s](float v) { return v * s; };

  FillRoundRect(canvas, px(0.02f), px(0.02f), px(0.98f), px(0.98f), px(0.21f),
                FromRgb(0x2A3745), FromRgb(0x0F151C));
  StrokeRoundRect(canvas, px(0.02f), px(0.02f), px(0.98f), px(0.98f), px(0.21f),
                  std::max(1.0f, px(0.016f)), Color{1.0f, 1.0f, 1.0f, 0.07f});

  const BarSpec bars[] = {
      {0.250f, 0.752f, 0.268f, 0.128f, 0x3DDC84},
      {0.250f, 0.590f, 0.436f, 0.128f, 0x56A8E8},
      {0.250f, 0.676f, 0.604f, 0.128f, 0x8794A6},
  };

  const float radius = px(0.038f);
  for (const auto& bar : bars) {
    const Color base = FromRgb(bar.color);
    const Color light = Color{Clamp01(base.r * 1.12f), Clamp01(base.g * 1.12f),
                              Clamp01(base.b * 1.12f), base.a};
    FillRoundRect(canvas, px(bar.left), px(bar.top + 0.014f), px(bar.right),
                  px(bar.top + bar.height + 0.014f), radius, Color{0, 0, 0, 0.30f},
                  Color{0, 0, 0, 0.18f});
    FillRoundRect(canvas, px(bar.left), px(bar.top), px(bar.right), px(bar.top + bar.height),
                  radius, light, base);
  }
  return canvas;
}

void Put16(std::vector<uint8_t>& buf, size_t offset, uint16_t value) {
  buf[offset] = uint8_t(value & 0xFF);
  buf[offset + 1] = uint8_t((value >> 8) & 0xFF);
}

void Put32(std::vector<uint8_t>& buf, size_t offset, uint32_t value) {
  for (int i = 0; i < 4; ++i) buf[offset + i] = uint8_t((value >> (8 * i)) & 0xFF);
}

std::vector<uint8_t> EncodeDib(const Canvas& canvas) {
  const int s = canvas.size;
  const size_t xor_size = size_t(s) * size_t(s) * 4;
  const size_t and_row = size_t((s + 31) / 32) * 4;
  const size_t and_size = and_row * size_t(s);

  std::vector<uint8_t> out(40 + xor_size + and_size, 0);
  Put32(out, 0, 40);
  Put32(out, 4, uint32_t(s));
  Put32(out, 8, uint32_t(s * 2));
  Put16(out, 12, 1);
  Put16(out, 14, 32);
  Put32(out, 16, 0);
  Put32(out, 20, uint32_t(xor_size + and_size));

  for (int y = 0; y < s; ++y) {
    const int src_y = s - 1 - y;
    for (int x = 0; x < s; ++x) {
      const Color& c = canvas.px[size_t(src_y) * size_t(s) + size_t(x)];
      uint8_t* q = &out[40 + (size_t(y) * size_t(s) + size_t(x)) * 4];
      q[0] = uint8_t(Clamp01(c.b) * 255.0f + 0.5f);
      q[1] = uint8_t(Clamp01(c.g) * 255.0f + 0.5f);
      q[2] = uint8_t(Clamp01(c.r) * 255.0f + 0.5f);
      q[3] = uint8_t(Clamp01(c.a) * 255.0f + 0.5f);
    }
  }
  return out;
}

bool WriteIco(const std::string& path, const std::vector<int>& sizes) {
  std::vector<std::vector<uint8_t>> images;
  for (int size : sizes) images.push_back(EncodeDib(Render(size)));

  const uint16_t count = uint16_t(images.size());
  std::vector<uint8_t> header(6 + size_t(count) * 16, 0);
  Put16(header, 0, 0);
  Put16(header, 2, 1);
  Put16(header, 4, count);

  uint32_t offset = uint32_t(6 + size_t(count) * 16);
  for (size_t i = 0; i < images.size(); ++i) {
    const size_t entry = 6 + i * 16;
    const int s = sizes[i];
    header[entry + 0] = uint8_t(s >= 256 ? 0 : s);
    header[entry + 1] = uint8_t(s >= 256 ? 0 : s);
    header[entry + 2] = 0;
    header[entry + 3] = 0;
    Put16(header, entry + 4, 1);
    Put16(header, entry + 6, 32);
    Put32(header, entry + 8, uint32_t(images[i].size()));
    Put32(header, entry + 12, offset);
    offset += uint32_t(images[i].size());
  }

  FILE* f = std::fopen(path.c_str(), "wb");
  if (f == nullptr) return false;
  std::fwrite(header.data(), 1, header.size(), f);
  for (const auto& image : images) std::fwrite(image.data(), 1, image.size(), f);
  std::fclose(f);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string path = argc > 1 ? argv[1] : "superx.ico";
  const std::vector<int> sizes = {16, 24, 32, 48};
  if (!WriteIco(path, sizes)) {
    std::fprintf(stderr, "не удалось записать %s\n", path.c_str());
    return 1;
  }
  std::printf("готово: %s (размеры 16/24/32/48)\n", path.c_str());
  return 0;
}
