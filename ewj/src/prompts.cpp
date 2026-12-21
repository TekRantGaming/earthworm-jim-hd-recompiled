// Button prompts for keyboard players (issue #11). The game only knows Xbox buttons: its menus' soft key bar shows
// the A/B/X/Y, Start, LT/RT and RB icons from data/2d/fonts/botton.tga (the GK_* frames of botton.bsprite). When a
// keyboard is the last thing the player used, those icons become key caps of the same size showing the key bound to
// that button (the launcher's keyboard settings, hid.keybind_*); when a controller is used again the Xbox icons
// come back.
//
// The game keeps botton.tga as a linear ARGB texture in physical memory (320 texels a row, a page aligned start), so
// it is found by its pixels and rewritten in place, and the GPU is told the pages changed. Nothing is shipped: the
// key caps are drawn at start from the player's own game files (datagb.dat), which the code reads itself (zip,
// deflate, TGA, bsprite), with the game's own font for letters and simple symbols for Space, Enter and the like.
//
// The launcher's "Button prompts" setting (button_prompts) is auto (follow the last device), xbox or keyboard.

#include "prompts.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/uio.h>
#include <unistd.h>
#endif

#include <rex/kernel/guest_memory.h>
#include <rex/kernel/memory_view.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/logger.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/settings_registry.h>

#include "settings.h"

namespace ewj {
namespace {

namespace fs = std::filesystem;

// ------------------------------------------------------------------------------------------------ deflate ------
// RFC 1951 inflate (the archives are plain zip files with deflated entries).
class Inflater {
 public:
  Inflater(const uint8_t* data, size_t size) : in_(data), size_(size) {}

  bool Run(std::vector<uint8_t>& out) {
    for (;;) {
      const int last = Bits(1), type = Bits(2);
      if (bad_) return false;
      if (type == 0) {
        bit_count_ = 0;  // to a byte boundary
        if (pos_ + 4 > size_) return false;
        const uint16_t len = uint16_t(in_[pos_] | in_[pos_ + 1] << 8);
        pos_ += 4;
        if (pos_ + len > size_) return false;
        out.insert(out.end(), in_ + pos_, in_ + pos_ + len);
        pos_ += len;
      } else if (type == 1) {
        if (!FixedTables() || !Block(out)) return false;
      } else if (type == 2) {
        if (!DynamicTables() || !Block(out)) return false;
      } else {
        return false;
      }
      if (last) return true;
    }
  }

 private:
  struct Huffman {
    std::array<uint16_t, 16> count{};
    std::array<uint16_t, 320> symbol{};
  };

  int Bits(int need) {
    uint32_t value = bit_buf_;
    while (bit_count_ < need) {
      if (pos_ >= size_) {
        bad_ = true;
        return 0;
      }
      value |= uint32_t(in_[pos_++]) << bit_count_;
      bit_count_ += 8;
    }
    bit_buf_ = value >> need;
    bit_count_ -= need;
    return int(value & ((1u << need) - 1));
  }

  static bool Build(Huffman& h, const uint8_t* lengths, int n) {
    h.count.fill(0);
    for (int i = 0; i < n; ++i) h.count[lengths[i]]++;
    if (h.count[0] == n) return true;
    int left = 1;
    for (int len = 1; len < 16; ++len) {
      left = (left << 1) - h.count[len];
      if (left < 0) return false;
    }
    std::array<uint16_t, 16> offs{};
    for (int len = 1; len < 15; ++len) offs[len + 1] = uint16_t(offs[len] + h.count[len]);
    for (int i = 0; i < n; ++i)
      if (lengths[i]) h.symbol[offs[lengths[i]]++] = uint16_t(i);
    return true;
  }

  int Decode(const Huffman& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; ++len) {
      code |= Bits(1);
      if (bad_) return -1;
      const int count = h.count[len];
      if (code - count < first) return h.symbol[index + (code - first)];
      index += count;
      first += count;
      first <<= 1;
      code <<= 1;
    }
    return -1;
  }

  bool FixedTables() {
    uint8_t lengths[288 + 30];
    int i = 0;
    for (; i < 144; ++i) lengths[i] = 8;
    for (; i < 256; ++i) lengths[i] = 9;
    for (; i < 280; ++i) lengths[i] = 7;
    for (; i < 288; ++i) lengths[i] = 8;
    for (i = 0; i < 30; ++i) lengths[288 + i] = 5;
    return Build(lit_, lengths, 288) && Build(dist_, lengths + 288, 30);
  }

  bool DynamicTables() {
    static constexpr uint8_t kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    const int nlen = Bits(5) + 257, ndist = Bits(5) + 1, ncode = Bits(4) + 4;
    if (bad_ || nlen > 286 || ndist > 30) return false;
    uint8_t lengths[320] = {};
    for (int i = 0; i < ncode; ++i) lengths[kOrder[i]] = uint8_t(Bits(3));
    Huffman code_table;
    if (bad_ || !Build(code_table, lengths, 19)) return false;
    std::memset(lengths, 0, sizeof lengths);
    for (int i = 0; i < nlen + ndist;) {
      int symbol = Decode(code_table);
      if (symbol < 0) return false;
      if (symbol < 16) {
        lengths[i++] = uint8_t(symbol);
        continue;
      }
      int len = 0, repeat;
      if (symbol == 16) {
        if (i == 0) return false;
        len = lengths[i - 1];
        repeat = 3 + Bits(2);
      } else if (symbol == 17) {
        repeat = 3 + Bits(3);
      } else {
        repeat = 11 + Bits(7);
      }
      if (bad_ || i + repeat > nlen + ndist) return false;
      while (repeat--) lengths[i++] = uint8_t(len);
    }
    return Build(lit_, lengths, nlen) && Build(dist_, lengths + nlen, ndist);
  }

  bool Block(std::vector<uint8_t>& out) {
    static constexpr uint16_t kLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                              31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static constexpr uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                              2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static constexpr uint16_t kDistBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
                                               33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
                                               1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static constexpr uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                               6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
      int symbol = Decode(lit_);
      if (symbol < 0) return false;
      if (symbol < 256) {
        out.push_back(uint8_t(symbol));
      } else if (symbol == 256) {
        return true;
      } else {
        symbol -= 257;
        if (symbol >= 29) return false;
        const int len = kLenBase[symbol] + Bits(kLenExtra[symbol]);
        const int d = Decode(dist_);
        if (d < 0 || d >= 30) return false;
        const size_t dist = kDistBase[d] + size_t(Bits(kDistExtra[d]));
        if (bad_ || dist > out.size()) return false;
        for (int i = 0; i < len; ++i) out.push_back(out[out.size() - dist]);
      }
    }
  }

  const uint8_t* in_;
  size_t size_, pos_ = 0;
  uint32_t bit_buf_ = 0;
  int bit_count_ = 0;
  bool bad_ = false;
  Huffman lit_, dist_;
};

uint32_t Le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint16_t Le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

// One file from a zip archive (stored or deflated), or nothing.
std::optional<std::vector<uint8_t>> ReadZipEntry(const fs::path& archive, std::string_view name) {
  std::ifstream file(archive, std::ios::binary);
  if (!file) return std::nullopt;
  std::vector<uint8_t> zip((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  if (zip.size() < 22) return std::nullopt;
  size_t end = zip.size() - 22;
  for (;; --end) {
    if (Le32(&zip[end]) == 0x06054b50) break;
    if (end == 0 || zip.size() - end > 22 + 65535) return std::nullopt;
  }
  const uint16_t entries = Le16(&zip[end + 10]);
  size_t at = Le32(&zip[end + 16]);
  for (uint16_t i = 0; i < entries; ++i) {
    if (at + 46 > zip.size() || Le32(&zip[at]) != 0x02014b50) return std::nullopt;
    const uint16_t method = Le16(&zip[at + 10]);
    const uint32_t packed = Le32(&zip[at + 20]), size = Le32(&zip[at + 24]);
    const uint16_t name_len = Le16(&zip[at + 28]), extra = Le16(&zip[at + 30]), comment = Le16(&zip[at + 32]);
    const uint32_t local = Le32(&zip[at + 42]);
    if (at + 46 + name_len > zip.size()) return std::nullopt;
    const std::string_view entry(reinterpret_cast<const char*>(&zip[at + 46]), name_len);
    const bool match = entry.size() == name.size() &&
                       std::equal(entry.begin(), entry.end(), name.begin(), [](char a, char b) {
                         return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
                       });
    if (match) {
      if (local + 30 > zip.size() || Le32(&zip[local]) != 0x04034b50) return std::nullopt;
      const size_t data = local + 30 + Le16(&zip[local + 26]) + Le16(&zip[local + 28]);
      if (data + packed > zip.size()) return std::nullopt;
      std::vector<uint8_t> out;
      if (method == 0) {
        out.assign(zip.begin() + data, zip.begin() + data + packed);
      } else if (method == 8) {
        out.reserve(size);
        if (!Inflater(&zip[data], packed).Run(out)) return std::nullopt;
      } else {
        return std::nullopt;
      }
      if (out.size() != size) return std::nullopt;
      return out;
    }
    at += 46 + name_len + extra + comment;
  }
  return std::nullopt;
}

// ------------------------------------------------------------------------------------------------- images ------
struct Image {
  int w = 0, h = 0;
  std::vector<uint32_t> px;  // top row first; A << 24 | R << 16 | G << 8 | B
  uint32_t At(int x, int y) const { return px[size_t(y) * w + x]; }
};

// Uncompressed 32 bit TGA (the game's are all this kind).
std::optional<Image> DecodeTga(const std::vector<uint8_t>& tga) {
  if (tga.size() < 18 || tga[2] != 2 || tga[16] != 32) return std::nullopt;
  Image im;
  im.w = Le16(&tga[12]);
  im.h = Le16(&tga[14]);
  const bool top_first = tga[17] & 0x20;
  const size_t start = 18 + tga[0];
  if (tga.size() < start + size_t(im.w) * im.h * 4) return std::nullopt;
  im.px.resize(size_t(im.w) * im.h);
  for (int y = 0; y < im.h; ++y) {
    const uint8_t* row = &tga[start + size_t(top_first ? y : im.h - 1 - y) * im.w * 4];
    for (int x = 0; x < im.w; ++x) {
      const uint8_t* p = row + x * 4;  // B, G, R, A
      im.px[size_t(y) * im.w + x] = uint32_t(p[3]) << 24 | uint32_t(p[2]) << 16 | uint32_t(p[1]) << 8 | p[0];
    }
  }
  return im;
}

// A bsprite font: each frame is a character (its name), made of parts of the font sheet.
struct Font {
  struct Part {
    int u, v, w, h, ox, oy;
  };
  struct Glyph {
    int advance = 0, height = 0;
    std::vector<Part> parts;
  };
  std::map<char16_t, Glyph> glyphs;
  Image sheet;
};

std::optional<Font> DecodeFont(const std::vector<uint8_t>& sprite, Image sheet) {
  if (sprite.size() < 64) return std::nullopt;
  auto u32 = [&](size_t at) { return at + 4 <= sprite.size() ? Le32(&sprite[at]) : 0u; };
  const uint32_t modules = u32(8), frames = u32(16), module_at = u32(36), frame_at = u32(40), part_at = u32(48);
  Font font;
  for (uint32_t i = 0; i < frames; ++i) {
    const size_t f = frame_at + 28 * size_t(i);
    if (f + 28 > sprite.size()) return std::nullopt;
    const uint32_t parts = u32(f), advance = u32(f + 8), height = u32(f + 16), first = u32(f + 20), name = u32(f + 24);
    if (name + 2 > sprite.size()) continue;
    Font::Glyph g{int(advance), int(height), {}};
    for (uint32_t k = 0; k < parts; ++k) {
      const size_t p = part_at + 8 * size_t(first + k);
      if (p + 8 > sprite.size()) return std::nullopt;
      const uint16_t m = Le16(&sprite[p]);
      const int16_t ox = int16_t(Le16(&sprite[p + 2])), oy = int16_t(Le16(&sprite[p + 4]));
      const size_t mo = module_at + 32 * size_t(m);
      if (m >= modules || mo + 32 > sprite.size()) return std::nullopt;
      float u0, v0;
      std::memcpy(&u0, &sprite[mo + 8], 4);
      std::memcpy(&v0, &sprite[mo + 12], 4);
      g.parts.push_back({int(std::lround(u0 * sheet.w)), int(std::lround(v0 * sheet.h)), Le16(&sprite[mo + 24]),
                         Le16(&sprite[mo + 26]), ox, oy});
    }
    font.glyphs[char16_t(Le16(&sprite[name]))] = std::move(g);
  }
  font.sheet = std::move(sheet);
  return font;
}

// --------------------------------------------------------------------------------------------- key caps ------
// Drawn 4x over size and filtered down, as the prototype (work/scripts/keycap_proto.py) draws them.
constexpr int kSuper = 4;

struct Canvas {
  int w, h;  // in super samples
  std::vector<std::array<float, 4>> px;  // premultiplied r, g, b, a
  Canvas(int width, int height) : w(width * kSuper), h(height * kSuper), px(size_t(w) * h, {0, 0, 0, 0}) {}

  void Over(int x, int y, float r, float g, float b, float a) {
    if (x < 0 || y < 0 || x >= w || y >= h || a <= 0) return;
    auto& d = px[size_t(y) * w + x];
    d = {r * a + d[0] * (1 - a), g * a + d[1] * (1 - a), b * a + d[2] * (1 - a), a + d[3] * (1 - a)};
  }

  static bool InRound(float x, float y, float x0, float y0, float x1, float y1, float r) {
    if (x < x0 || x >= x1 || y < y0 || y >= y1) return false;
    const float cx = std::clamp(x, x0 + r, x1 - r), cy = std::clamp(y, y0 + r, y1 - r);
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
  }

  // A line with round ends, in output pixels.
  void Capsule(float ax, float ay, float bx, float by, float radius, const std::array<float, 4>& c) {
    ax *= kSuper, ay *= kSuper, bx *= kSuper, by *= kSuper, radius *= kSuper;
    const float dx = bx - ax, dy = by - ay, len2 = std::max(1e-6f, dx * dx + dy * dy);
    for (int y = std::max(0, int(std::min(ay, by) - radius)); y < std::min(h, int(std::max(ay, by) + radius + 1)); ++y)
      for (int x = std::max(0, int(std::min(ax, bx) - radius)); x < std::min(w, int(std::max(ax, bx) + radius + 1)); ++x) {
        const float px_ = x + 0.5f, py = y + 0.5f;
        const float t = std::clamp(((px_ - ax) * dx + (py - ay) * dy) / len2, 0.0f, 1.0f);
        const float ex = px_ - (ax + t * dx), ey = py - (ay + t * dy);
        if (ex * ex + ey * ey <= radius * radius) Over(x, y, c[0], c[1], c[2], c[3]);
      }
  }

  // A filled triangle, in output pixels.
  void Triangle(float x0, float y0, float x1, float y1, float x2, float y2, const std::array<float, 4>& c) {
    x0 *= kSuper, y0 *= kSuper, x1 *= kSuper, y1 *= kSuper, x2 *= kSuper, y2 *= kSuper;
    auto edge = [](float ax, float ay, float bx, float by, float px, float py) {
      return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
    };
    const float area = edge(x0, y0, x1, y1, x2, y2);
    if (std::abs(area) < 1e-6f) return;
    for (int y = std::max(0, int(std::min({y0, y1, y2}))); y < std::min(h, int(std::max({y0, y1, y2})) + 1); ++y)
      for (int x = std::max(0, int(std::min({x0, x1, x2}))); x < std::min(w, int(std::max({x0, x1, x2})) + 1); ++x) {
        const float px_ = x + 0.5f, py = y + 0.5f;
        const float a = edge(x1, y1, x2, y2, px_, py) / area, b = edge(x2, y2, x0, y0, px_, py) / area,
                    g = edge(x0, y0, x1, y1, px_, py) / area;
        if (a >= 0 && b >= 0 && g >= 0) Over(x, y, c[0], c[1], c[2], c[3]);
      }
  }

  // A rounded rectangle in output pixels; colour from top (t = 0) to bottom (t = 1).
  template <class Colour>
  void RoundRect(float x0, float y0, float x1, float y1, float r, Colour colour) {
    x0 *= kSuper, y0 *= kSuper, x1 *= kSuper, y1 *= kSuper, r *= kSuper;
    for (int y = std::max(0, int(y0)); y < std::min(h, int(std::ceil(y1))); ++y)
      for (int x = std::max(0, int(x0)); x < std::min(w, int(std::ceil(x1))); ++x)
        if (InRound(x + 0.5f, y + 0.5f, x0, y0, x1, y1, r)) {
          const std::array<float, 4> c = colour((y + 0.5f - y0) / std::max(1.0f, y1 - y0));
          Over(x, y, c[0], c[1], c[2], c[3]);
        }
  }

  Image Down() const {
    Image out;
    out.w = w / kSuper;
    out.h = h / kSuper;
    out.px.resize(size_t(out.w) * out.h);
    for (int y = 0; y < out.h; ++y)
      for (int x = 0; x < out.w; ++x) {
        float s[4] = {};
        for (int j = 0; j < kSuper; ++j)
          for (int i = 0; i < kSuper; ++i)
            for (int k = 0; k < 4; ++k) s[k] += px[size_t(y * kSuper + j) * w + x * kSuper + i][k];
        for (float& v : s) v /= kSuper * kSuper;
        const float a = s[3];
        auto channel = [&](float v) { return uint32_t(std::clamp(a > 0 ? v / a : 0.0f, 0.0f, 1.0f) * 255 + 0.5f); };
        out.px[size_t(y) * out.w + x] = uint32_t(std::clamp(a, 0.0f, 1.0f) * 255 + 0.5f) << 24 |
                                        channel(s[0]) << 16 | channel(s[1]) << 8 | channel(s[2]);
      }
    return out;
  }
};

std::array<float, 4> Grey(int r, int g, int b, int a = 255) { return {r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f}; }

// The label in the game's font: its coverage, cropped to the ink.
struct Label {
  int w = 0, h = 0;
  std::vector<float> alpha;
};

Label RenderLabel(const Font& font, std::string_view text) {
  int width = 0, height = 0;
  for (char c : text)
    if (auto it = font.glyphs.find(char16_t(static_cast<unsigned char>(c))); it != font.glyphs.end()) {
      width += it->second.advance;
      height = std::max(height, it->second.height);
    }
  Label raw{width + 16, height + 8, {}};
  raw.alpha.assign(size_t(raw.w) * raw.h, 0);
  int pen = 4;
  for (char c : text) {
    auto it = font.glyphs.find(char16_t(static_cast<unsigned char>(c)));
    if (it == font.glyphs.end()) continue;
    for (const Font::Part& p : it->second.parts)
      for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) {
          const int sx = p.u + x, sy = p.v + y, dx = pen + p.ox + x, dy = 4 + p.oy + y;
          if (sx < 0 || sy < 0 || sx >= font.sheet.w || sy >= font.sheet.h) continue;
          if (dx < 0 || dy < 0 || dx >= raw.w || dy >= raw.h) continue;
          float& a = raw.alpha[size_t(dy) * raw.w + dx];
          a = std::max(a, (font.sheet.At(sx, sy) >> 24) / 255.0f);
        }
    pen += it->second.advance;
  }
  int x0 = raw.w, y0 = raw.h, x1 = -1, y1 = -1;
  for (int y = 0; y < raw.h; ++y)
    for (int x = 0; x < raw.w; ++x)
      if (raw.alpha[size_t(y) * raw.w + x] > 0.02f) {
        x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
      }
  if (x1 < 0) return {};
  Label out{x1 - x0 + 1, y1 - y0 + 1, {}};
  out.alpha.resize(size_t(out.w) * out.h);
  for (int y = 0; y < out.h; ++y)
    for (int x = 0; x < out.w; ++x) out.alpha[size_t(y) * out.w + x] = raw.alpha[size_t(y + y0) * raw.w + x + x0];
  return out;
}

float Sample(const Label& l, float x, float y) {  // bilinear
  x -= 0.5f, y -= 0.5f;
  const int ix = int(std::floor(x)), iy = int(std::floor(y));
  const float fx = x - ix, fy = y - iy;
  auto at = [&](int px, int py) {
    return px < 0 || py < 0 || px >= l.w || py >= l.h ? 0.0f : l.alpha[size_t(py) * l.w + px];
  };
  return (at(ix, iy) * (1 - fx) + at(ix + 1, iy) * fx) * (1 - fy) + (at(ix, iy + 1) * (1 - fx) + at(ix + 1, iy + 1) * fx) * fy;
}

Image KeyCap(const Font& font, std::string_view text, int W, int H) {
  Canvas c(W, H);
  const float r = std::min(8.0f, std::min(W, H) / 5.0f);
  c.RoundRect(2, 4, W - 2, H - 1, r, [](float) { return Grey(0, 0, 0, 110); });           // shadow
  c.RoundRect(2, 2, W - 3, H - 4, r, [](float) { return Grey(52, 58, 66); });             // outline
  c.RoundRect(3, 3, W - 4, H - 5, r - 1, [](float t) {                                    // sides
    const int v = int(214 - 70 * t);
    return Grey(v, v + 3, v + 8);
  });
  const float tx0 = 6, ty0 = 5, tx1 = W - 7.0f, ty1 = H - 10.0f;
  c.RoundRect(tx0, ty0, tx1, ty1, std::max(1.0f, r - 3), [](float t) {                    // top
    const int v = int(255 - 26 * t);
    return Grey(v, v, std::min(255, v + 4));
  });
  // Keys with a long name get the symbol printed on most keyboards: the caps are too small for the words.
  const std::array<float, 4> ink = Grey(34, 38, 46);
  const float iw = tx1 - tx0, ih = ty1 - ty0, mx = (tx0 + tx1) / 2, my = (ty0 + ty1) / 2;
  const float u = std::min(iw, ih * 1.3f);       // symbol size
  const float t = std::max(1.0f, u / 13.0f);     // stroke half width
  auto arrow = [&](float x, float y, float dx, float dy, float size) {  // a triangle pointing along (dx, dy)
    c.Triangle(x + dx * size, y + dy * size, x - dx * size * 0.6f - dy * size, y - dy * size * 0.6f + dx * size,
               x - dx * size * 0.6f + dy * size, y - dy * size * 0.6f - dx * size, ink);
  };
  if (text == "Space") {  // a bracket open at the top
    const float x0 = mx - u * 0.36f, x1 = mx + u * 0.36f, y0 = my - ih * 0.05f, y1 = my + ih * 0.22f;
    c.Capsule(x0, y1, x1, y1, t, ink);
    c.Capsule(x0, y0, x0, y1, t, ink);
    c.Capsule(x1, y0, x1, y1, t, ink);
    return c.Down();
  }
  if (text == "Enter") {  // down, then left to an arrow head
    const float x0 = mx - u * 0.30f, x1 = mx + u * 0.30f, y0 = my - ih * 0.30f, y1 = my + ih * 0.16f;
    c.Capsule(x1, y0, x1, y1, t, ink);
    c.Capsule(x0 + u * 0.12f, y1, x1, y1, t, ink);
    arrow(x0 + u * 0.06f, y1, -1, 0, u * 0.15f);
    return c.Down();
  }
  if (text == "Bksp") {  // a long arrow to the left
    const float x0 = mx - u * 0.36f, x1 = mx + u * 0.34f;
    c.Capsule(x0 + u * 0.14f, my, x1, my, t, ink);
    arrow(x0 + u * 0.08f, my, -1, 0, u * 0.16f);
    return c.Down();
  }
  if (text == "Tab") {  // an arrow to the right, against a bar
    const float x0 = mx - u * 0.34f, x1 = mx + u * 0.30f;
    c.Capsule(x0, my, x1 - u * 0.16f, my, t, ink);
    arrow(x1 - u * 0.12f, my, 1, 0, u * 0.15f);
    c.Capsule(x1 + u * 0.04f, my - u * 0.2f, x1 + u * 0.04f, my + u * 0.2f, t, ink);
    return c.Down();
  }
  if (text == "Up" || text == "Down" || text == "Left" || text == "Right") {
    const float dx = text == "Left" ? -1.0f : text == "Right" ? 1.0f : 0.0f;
    const float dy = text == "Up" ? -1.0f : text == "Down" ? 1.0f : 0.0f;
    arrow(mx + dx * u * 0.08f, my + dy * u * 0.08f, dx, dy, u * 0.26f);
    return c.Down();
  }
  if (text == "Arrows") {  // the four arrow keys, for a stick
    for (auto [dx, dy] : {std::pair{0.0f, -1.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}, {1.0f, 0.0f}})
      arrow(mx + dx * u * 0.27f, my + dy * u * 0.27f, dx, dy, u * 0.14f);
    return c.Down();
  }
  const Label label = RenderLabel(font, text);
  if (label.w > 0) {
    const float box_w = (W - 15.0f) * kSuper, box_h = (H - 17.0f) * kSuper;
    const float scale = std::min({box_w / label.w, box_h / label.h, 0.62f * kSuper});
    const float lw = label.w * scale, lh = label.h * scale;
    const float cx = (tx0 + tx1) / 2 * kSuper, cy = (ty0 + ty1) / 2 * kSuper;
    const int x0 = int(cx - lw / 2), y0 = int(cy - lh / 2);
    for (int y = 0; y < int(std::ceil(lh)); ++y)
      for (int x = 0; x < int(std::ceil(lw)); ++x) {
        const float a = Sample(label, (x + 0.5f) / scale, (y + 0.5f) / scale);
        c.Over(x0 + x, y0 + y, ink[0], ink[1], ink[2], std::clamp(a, 0.0f, 1.0f));
      }
  }
  return c.Down();
}

// ------------------------------------------------------------------------------------------- key names ------
// The key a prompt shows for a binding such as "Semicolon,Space": the best known of its keys.
std::string KeyLabel(const std::string& binding) {
  std::string best;
  int best_rank = 99;
  size_t start = 0;
  while (start <= binding.size()) {
    size_t end = binding.find(',', start);
    if (end == std::string::npos) end = binding.size();
    std::string key = binding.substr(start, end - start);
    start = end + 1;
    if (const size_t plus = key.rfind('+'); plus != std::string::npos && plus + 1 < key.size()) key = key.substr(plus + 1);
    key.erase(std::remove(key.begin(), key.end(), ' '), key.end());
    if (key.empty()) continue;
    static const std::map<std::string, std::pair<std::string, int>> kNames = {
        {"Space", {"Space", 0}},    {"Return", {"Enter", 0}},   {"NumpadEnter", {"Enter", 0}}, {"Backspace", {"Bksp", 0}},
        {"Tab", {"Tab", 0}},        {"Escape", {"Esc", 0}},     {"Up", {"Up", 2}},             {"Down", {"Down", 2}},
        {"Left", {"Left", 2}},      {"Right", {"Right", 2}},    {"Delete", {"Del", 2}},        {"Insert", {"Ins", 2}},
        {"Home", {"Home", 2}},      {"End", {"End", 2}},        {"PageUp", {"PgUp", 2}},       {"PageDown", {"PgDn", 2}},
        {"CapsLock", {"Caps", 2}},  {"Semicolon", {";", 3}},    {"Quote", {"'", 3}},           {"Comma", {",", 3}},
        {"Period", {".", 3}},       {"Slash", {"/", 3}},        {"Backslash", {"\\", 3}},      {"Minus", {"-", 3}},
        {"Plus", {"=", 3}},         {"LBracket", {"[", 3}},     {"RBracket", {"]", 3}},        {"Backtick", {"~", 3}},
        {"NumpadPlus", {"+", 3}},   {"NumpadMinus", {"-", 3}},  {"NumpadStar", {"*", 3}},      {"NumpadSlash", {"/", 3}},
        {"LMB", {"LMB", 4}},        {"RMB", {"RMB", 4}},        {"MMB", {"MMB", 4}},
    };
    std::string text;
    int rank;
    if (auto it = kNames.find(key); it != kNames.end()) {
      text = it->second.first;
      rank = it->second.second;
    } else if (key.size() == 1 && std::isalnum(static_cast<unsigned char>(key[0]))) {
      text = std::string(1, char(std::toupper(static_cast<unsigned char>(key[0]))));
      rank = 1;
    } else if (key.rfind("Numpad", 0) == 0 && key.size() == 7) {
      text = "N" + key.substr(6);
      rank = 2;
    } else {
      text = key.substr(0, 4);
      rank = 2;
    }
    if (rank < best_rank) best = text, best_rank = rank;
  }
  return best;
}

// ------------------------------------------------------------------------------------------ the sheet ------
// botton.tga's icons (botton.bsprite's modules): the button, its rectangle, and the keyboard settings it shows.
// GK_BACK draws the Start icon mirrored, so it shows the Start key's cap too.
struct Icon {
  const char* button;
  int x, y, w, h;
  const char* setting;
  const char* setting2 = nullptr;  // for a stick: the four directions, shown as arrows when they are the arrow keys
};
constexpr Icon kIcons[] = {
    {"A", 4, 45, 35, 33, "hid.keybind_a"},
    {"B", 5, 9, 34, 33, "hid.keybind_b"},
    {"X", 44, 45, 34, 32, "hid.keybind_x"},
    {"Y", 43, 9, 34, 33, "hid.keybind_y"},
    {"Start", 93, 13, 37, 26, "hid.keybind_start"},
    {"LT", 96, 44, 35, 37, "hid.keybind_left_trigger"},
    {"RT", 155, 7, 35, 37, "hid.keybind_right_trigger"},
    {"RB", 151, 49, 51, 27, "hid.keybind_right_shoulder"},
    {"R", 211, 17, 56, 55, "hid.keybind_rstick_up", "hid.keybind_rstick_down"},
};
constexpr int kSheetW = 276, kSheetH = 84;
constexpr uint32_t kPitch = 320 * 4;  // bytes a row in guest memory

enum class Look { kXbox, kKeyboard };

struct Prompts {
  rex::kernel::GuestMemory* memory = nullptr;
  Image looks[2];                   // the whole sheet as the game has it, and with the key caps
  Font font;                        // the game's menu font
  int probe_x = 0, probe_y = 0;     // 8 varied texels of the A icon that find the game's sheet
  uint8_t probe[32] = {};
  uint32_t found = 0;               // guest address of the sheet, or 0
  Look shown = Look::kXbox;         // what the sheet at `found` shows
  std::atomic<int> device{0};       // last used: 1 keyboard, 2 controller
  std::atomic<bool> stop{false};    // the title is unloading: leave its memory alone
  std::thread worker;
  std::string mode = "auto";
};

Prompts& P() {
  static Prompts p;
  return p;
}

void ToBytes(uint32_t argb, uint8_t* out) {  // as the texture holds it: A, R, G, B
  out[0] = uint8_t(argb >> 24), out[1] = uint8_t(argb >> 16), out[2] = uint8_t(argb >> 8), out[3] = uint8_t(argb);
}

// The game frees and reuses memory while this thread looks at it: a page it has just freed faults when read, so every
// look at the game's memory is a copy the system checks (it fails instead of crashing the game).
bool SafeCopy(void* to, const void* from, size_t length, bool writing) {
#ifdef _WIN32
  SIZE_T done = 0;
  const BOOL ok = writing ? WriteProcessMemory(GetCurrentProcess(), to, from, length, &done)
                          : ReadProcessMemory(GetCurrentProcess(), from, to, length, &done);
  return ok && done == length;
#else
  iovec local{writing ? const_cast<void*>(from) : to, length};
  iovec remote{writing ? to : const_cast<void*>(from), length};
  const ssize_t done = writing ? process_vm_writev(getpid(), &local, 1, &remote, 1, 0)
                               : process_vm_readv(getpid(), &local, 1, &remote, 1, 0);
  return done == ssize_t(length);
#endif
}

// Copies guest memory the title can read into `out`; false when it can't be read.
bool Read(uint32_t address, void* out, uint32_t length) {
  auto span = P().memory->GetReadOnlySpan(address, length);
  return span && SafeCopy(out, span->data(), length, false);
}

// Does the sheet at `base` show `look`? Every third row is compared, whole.
bool Shows(uint32_t base, Look look) {
  const Image& want = P().looks[int(look)];
  static std::vector<uint8_t> sheet(size_t(kSheetH) * kPitch);
  if (!Read(base, sheet.data(), uint32_t(sheet.size()))) return false;
  uint8_t bytes[kSheetW * 4];
  for (int y = 1; y < kSheetH; y += 3) {
    for (int x = 0; x < kSheetW; ++x) ToBytes(want.At(x, y), &bytes[x * 4]);
    if (std::memcmp(&sheet[size_t(y) * kPitch], bytes, sizeof(bytes)) != 0) return false;
  }
  return true;
}

uint32_t FindSheet() {
  const Prompts& p = P();
  const uint32_t probe_offset = p.probe_y * kPitch + p.probe_x * 4;
  for (uint64_t view : {0xA0000000ull, 0xC0000000ull, 0xE0000000ull}) {
    const uint64_t end = view == 0xE0000000ull ? 0x100000000ull : view + 0x20000000ull;
    for (uint64_t base = view; base + probe_offset + 32 <= end && !p.stop; base += 0x1000) {
      uint8_t probe[32];
      if (Read(uint32_t(base + probe_offset), probe, 32) && std::memcmp(probe, p.probe, 32) == 0 &&
          Shows(uint32_t(base), Look::kXbox))
        return uint32_t(base);
    }
  }
  return 0;
}

// The texture is read only to the title once loaded, so the title's views can't be written. The pixels go in through
// the physical mapping (the SDK maps all of physical memory 4 GiB above the virtual base, kernel/memory.cpp), then
// making the pages writable fires the SDK's invalidation for them (PhysicalHeap::Protect), so the GPU reads the
// texture again; read only pages are made read only again.
void Paint(Look look) {
  Prompts& p = P();
  const rex::kernel::MemoryView view = p.memory->GetView();
  uint8_t* physical = nullptr;
  {
    // The physical copy of the sheet: checked against the title's view before anything is written.
    static std::vector<uint8_t> seen(kPitch * 4), there(kPitch * 4);
    uint8_t* base = view.GetVirtualMembase() + 0x100000000ull + (p.found & 0x1FFFFFFF);
    if (Read(p.found, seen.data(), uint32_t(seen.size())))
      for (int64_t shift : {int64_t(rex::memory::detail::PhysicalHostOffset(p.found)), int64_t(0), int64_t(0x1000),
                            int64_t(-0x1000)}) {
        if (SafeCopy(there.data(), base + shift, there.size(), false) && there == seen) {
          physical = base + shift;
          break;
        }
      }
  }
  if (!physical) {
    REXLOG_WARN("EWJ prompts: the button sheet's memory could not be reached");
    p.found = 0;
    return;
  }
  const Image& image = p.looks[int(look)];
  std::vector<uint8_t> row;
  for (const Icon& icon : kIcons)
    for (int y = 0; y < icon.h; ++y) {
      row.resize(size_t(icon.w) * 4);
      for (int x = 0; x < icon.w; ++x) ToBytes(image.At(icon.x + x, icon.y + y), &row[size_t(x) * 4]);
      if (!SafeCopy(physical + (icon.y + y) * kPitch + icon.x * 4, row.data(), row.size(), true)) {
        p.found = 0;  // freed under us
        return;
      }
    }
  const uint32_t first = p.found & ~0xFFFu;
  const uint32_t last = (p.found + kSheetH * kPitch + 0xFFF) & ~0xFFFu;
  const bool writable = view.TryTranslateVirtual<const uint8_t*>(first, rex::kernel::kMemoryProtectWrite) != nullptr;
  if (auto r = p.memory->Protect(first, last - first, rex::kernel::GuestProtect::kReadWrite); !r)
    REXLOG_WARN("EWJ prompts: the GPU could not be told about the new prompts ({})", r.error().GetDescription());
  if (!writable) (void)p.memory->Protect(first, last - first, rex::kernel::GuestProtect::kReadOnly);
  p.shown = look;
}

// ------------------------------------------------------------------------------------------- devices ------
bool SDLCALL WatchDevices(void*, SDL_Event* e) {
  Prompts& p = P();
  switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
      p.device = 1;
      break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
      p.device = 2;
      break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
      if (std::abs(int(e->gaxis.value)) > 16000) p.device = 2;
      break;
    default:
      break;
  }
  return true;
}

#ifdef _WIN32
// Controllers the SDK reads through XInput send no SDL events: their state is polled instead.
struct XInputPad {
  DWORD packet;
  WORD buttons;
  BYTE lt, rt;
  SHORT lx, ly, rx, ry;
};
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XInputPad*);
XInputGetStateFn LoadXInput() {
  HMODULE module = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  return module ? reinterpret_cast<XInputGetStateFn>(GetProcAddress(module, "XInputGetState")) : nullptr;
}
bool XInputActive(XInputGetStateFn get, bool* connected) {
  bool active = false;
  for (DWORD i = 0; get && i < 4; ++i) {
    XInputPad pad{};
    if (get(i, &pad) != ERROR_SUCCESS) continue;
    *connected = true;
    if (pad.buttons || pad.lt > 64 || pad.rt > 64 || std::abs(int(pad.lx)) > 16000 || std::abs(int(pad.ly)) > 16000 ||
        std::abs(int(pad.rx)) > 16000 || std::abs(int(pad.ry)) > 16000)
      active = true;
  }
  return active;
}
#endif

void Run() {
  Prompts& p = P();
#ifdef _WIN32
  const XInputGetStateFn xinput = LoadXInput();
#endif
  // Test aid (test builds): EWJ_DEV_PROMPTS="40:keyboard;70:controller" says which device was used when.
  std::vector<std::pair<double, int>> script;
#if EWJ_DEV_AIDS
  if (const char* s = std::getenv("EWJ_DEV_PROMPTS")) {
    for (std::string_view rest = s; !rest.empty();) {
      const size_t semi = rest.find(';');
      const std::string_view item = rest.substr(0, semi);
      rest = semi == std::string_view::npos ? std::string_view() : rest.substr(semi + 1);
      const size_t colon = item.find(':');
      if (colon == std::string_view::npos) continue;
      script.push_back({std::atof(std::string(item.substr(0, colon)).c_str()), item.substr(colon + 1) == "keyboard" ? 1 : 2});
    }
  }
#endif
  const auto start = std::chrono::steady_clock::now();
  auto last_search = start - std::chrono::hours(1);
  Look want = p.mode == "keyboard" ? Look::kKeyboard : Look::kXbox;
  bool first = true;
  while (!p.stop) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (p.stop) break;
    const auto now = std::chrono::steady_clock::now();
    if (p.mode == "auto") {
      bool pad_connected = SDL_HasGamepad();
#ifdef _WIN32
      if (XInputActive(xinput, &pad_connected)) p.device = 2;
#endif
      const double t = std::chrono::duration<double>(now - start).count();
      while (!script.empty() && t >= script.front().first) {
        p.device = script.front().second;
        script.erase(script.begin());
      }
      if (first) {  // before anything is pressed: a keyboard when no controller is plugged in
        first = false;
        if (!p.device && !pad_connected) p.device = 1;
      }
      if (p.device) want = p.device == 1 ? Look::kKeyboard : Look::kXbox;
    }
    // The sheet the game shows: where it was, or (only when key caps are wanted) wherever the game loaded it again.
    if (p.found && !Shows(p.found, p.shown)) {
      const Look other = p.shown == Look::kXbox ? Look::kKeyboard : Look::kXbox;
      if (Shows(p.found, other))
        p.shown = other;
      else
        p.found = 0;
    }
    if (!p.found) {
      if (want == Look::kXbox || now - last_search < std::chrono::seconds(2)) continue;
      last_search = now;
      p.found = FindSheet();
      if (!p.found) continue;
      p.shown = Look::kXbox;
      REXLOG_DEBUG("EWJ prompts: the button sheet is at {:08X}", p.found);
    }
    if (p.shown != want) {
      Paint(want);
      REXLOG_INFO("EWJ prompts: {} prompts", want == Look::kKeyboard ? "keyboard" : "controller");
    }
  }
}

bool Prepare(const fs::path& game) {
  Prompts& p = P();
  auto sheet_tga = ReadZipEntry(game / "datagb.dat", "data/2d/fonts/botton.tga");
  auto font_tga = ReadZipEntry(game / "datagb.dat", "data/2d/fonts/font_Cartoonist_Kooky.tga");
  auto font_sprite = ReadZipEntry(game / "datagb.dat", "data/2d/fonts/font_cartoonist_kooky.bsprite");
  if (!sheet_tga || !font_tga || !font_sprite) {
    REXLOG_WARN("EWJ prompts: the button sheet or the font was not found in the game files: controller prompts only");
    return false;
  }
  auto sheet = DecodeTga(*sheet_tga);
  auto font_sheet = DecodeTga(*font_tga);
  if (!sheet || !font_sheet || sheet->w != kSheetW || sheet->h != kSheetH) {
    REXLOG_WARN("EWJ prompts: the button sheet is not the one this port knows: controller prompts only");
    return false;
  }
  auto font = DecodeFont(*font_sprite, std::move(*font_sheet));
  if (!font || font->glyphs.empty()) {
    REXLOG_WARN("EWJ prompts: the font could not be read: controller prompts only");
    return false;
  }
  p.looks[0] = std::move(*sheet);
  p.font = std::move(*font);
  // The probe: 8 varied, opaque texels of the A icon as the game loads it.
  const Icon& a = kIcons[0];
  for (int y = a.y + 6; y < a.y + a.h - 6 && !p.probe_x; ++y)
    for (int x = a.x + 2; x + 8 < a.x + a.w - 2; ++x) {
      uint32_t seen[8];
      int distinct = 0;
      bool opaque = true;
      for (int i = 0; i < 8; ++i) {
        const uint32_t v = p.looks[0].At(x + i, y);
        opaque = opaque && (v >> 24) > 200;
        if (std::find(seen, seen + distinct, v) == seen + distinct) seen[distinct++] = v;
      }
      if (opaque && distinct >= 6) {
        p.probe_x = x, p.probe_y = y;
        for (int i = 0; i < 8; ++i) ToBytes(p.looks[0].At(x + i, y), &p.probe[i * 4]);
        break;
      }
    }
  return p.probe_x != 0;
}

#if EWJ_DEV_AIDS
// Test aid: EWJ_DEV_DUMP_PHYSICAL=<file> writes every readable guest page (physical ones once) after
// EWJ_DEV_DUMP_PHYSICAL_AT seconds, once per physical page, as [u32 address][4096 bytes] (work/scripts/dumpfind.py).
void DumpPhysical(rex::kernel::GuestMemory* memory) {
  const char* path = std::getenv("EWJ_DEV_DUMP_PHYSICAL");
  if (!path || !*path) return;
  const char* at = std::getenv("EWJ_DEV_DUMP_PHYSICAL_AT");
  const int seconds = at ? std::atoi(at) : 20;
  (void)memory;
  std::thread([file = std::string(path), seconds] {
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    std::ofstream out(file, std::ios::binary);
    uint64_t total = 0;
    std::vector<bool> seen(0x20000000 / 0x1000);
    for (uint64_t a = 0x10000ull; a < 0x100000000ull; a += 0x1000) {
      const bool physical = a >= 0xA0000000ull;
      if (physical && seen[(a & 0x1FFFFFFF) >> 12]) continue;
      static uint8_t page[0x1000];
      if (!Read(uint32_t(a), page, 0x1000)) continue;
      if (physical) seen[(a & 0x1FFFFFFF) >> 12] = true;
      const uint32_t addr = uint32_t(a);
      out.write(reinterpret_cast<const char*>(&addr), 4);
      out.write(reinterpret_cast<const char*>(page), 0x1000);
      total += 0x1000;
    }
    REXLOG_INFO("EWJ: dumped {} MB of physical memory to {}", total >> 20, file);
  }).detach();
}
#endif

}  // namespace

void StartButtonPrompts(rex::kernel::TitleRuntime& title, rex::SettingsRegistry& settings, const fs::path& game) {
  Prompts& p = P();
  if (p.worker.joinable()) return;  // the title launched again: still running
  p.memory = &title.GetGuestMemory();
#if EWJ_DEV_AIDS
  DumpPhysical(p.memory);
#endif
  p.mode = Settings().button_prompts.Get();
  if (p.mode != "keyboard" && p.mode != "xbox") p.mode = "auto";
  if (p.mode == "xbox") return;
  if (!Prepare(game)) return;
  auto binding = [&](const char* name) {
    auto s = settings.Find(name);
    return s && *s ? (*s)->GetText() : std::string();
  };
  std::string shown;
  p.looks[1] = p.looks[0];
  for (const Icon& icon : kIcons) {
    std::string label;
    if (icon.setting2) {  // a stick: the arrow keys, or else its press
      label = KeyLabel(binding(icon.setting)) == "Up" && KeyLabel(binding(icon.setting2)) == "Down"
                  ? "Arrows"
                  : KeyLabel(binding("hid.keybind_rstick_press"));
    } else {
      label = KeyLabel(binding(icon.setting));
    }
    if (label.empty()) label = icon.button;  // no key bound: the button's own name
    const Image cap = KeyCap(p.font, label, icon.w, icon.h);
    for (int y = 0; y < icon.h; ++y)
      for (int x = 0; x < icon.w; ++x) p.looks[1].px[size_t(icon.y + y) * p.looks[1].w + icon.x + x] = cap.At(x, y);
    shown += std::string(icon.button) + "=" + label + " ";
  }

#if EWJ_DEV_AIDS
  if (const char* file = std::getenv("EWJ_DEV_PROMPTS_SHEET")) {  // test aid: the key cap sheet as a TGA
    std::ofstream out(file, std::ios::binary);
    uint8_t header[18] = {0, 0, 2};
    header[12] = uint8_t(kSheetW), header[13] = uint8_t(kSheetW >> 8), header[14] = uint8_t(kSheetH);
    header[16] = 32, header[17] = 0x28;  // 8 alpha bits, top row first
    out.write(reinterpret_cast<const char*>(header), sizeof(header));
    for (uint32_t v : p.looks[1].px) {
      const uint8_t bgra[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
      out.write(reinterpret_cast<const char*>(bgra), 4);
    }
  }
#endif
  REXLOG_INFO("EWJ prompts: {} ({}); keyboard keys: {}", p.mode == "auto" ? "following the last device" : "keyboard",
              p.mode, shown);
  SDL_AddEventWatch(WatchDevices, nullptr);
  p.worker = std::thread(Run);
}

void StopButtonPrompts() {
  Prompts& p = P();
  if (!p.worker.joinable()) return;
  p.stop = true;
  p.worker.join();
  SDL_RemoveEventWatch(WatchDevices, nullptr);
}

}  // namespace ewj
