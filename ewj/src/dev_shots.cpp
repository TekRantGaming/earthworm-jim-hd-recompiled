// Test aid (test builds only): screenshots without a window. EWJ_DEV_SHOTS="33,60.5" (seconds from the start) and
// EWJ_DEV_SHOTS_DIR=<folder> save the game's front buffer as shot-<seconds>.bmp, read from guest memory as the game
// hands it to VdSwap. Needs --gpu.xenos.readback_resolve=full so the GPU's resolves reach guest memory. Test windows
// sit off every monitor (dev_window.cpp), where nothing is drawn for a window capture to read.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#include <rex/logging/logger.h>
#include <rex/ppc/context.h>
#include <rex/ppc/recompiled_code.h>

#include "imports.h"

#if EWJ_DEV_AIDS
REX_EXTERN(__imp__VdSwap);

namespace {

using Clock = std::chrono::steady_clock;
const Clock::time_point g_start = Clock::now();
PPCFunc* g_inner = nullptr;

uint32_t Be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

// Xenos 2D tiling (Xenia's texture_util::GetTiledOffset2D), in bytes for 4 byte texels.
uint32_t TiledOffset(uint32_t x, uint32_t y, uint32_t pitch) {
  const uint32_t log2 = 2;
  pitch = (pitch + 31) & ~31u;
  const uint32_t macro = ((x >> 5) + (y >> 5) * (pitch >> 5)) << (log2 + 7);
  const uint32_t micro = ((x & 7) + ((y & 0xE) << 2)) << log2;
  const uint32_t offset = macro + ((micro & ~0xFu) << 1) + (micro & 0xF) + ((y & 1) << 4);
  return ((offset & ~0x1FFu) << 3) + ((y & 16) << 7) + ((offset & 0x1C0) << 2) +
         (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (offset & 0x3F);
}

struct Plan {
  std::vector<double> times;
  std::string dir;
  size_t next = 0;
};

Plan& Shots() {
  static Plan plan = [] {
    Plan p;
    const char* list = std::getenv("EWJ_DEV_SHOTS");
    const char* dir = std::getenv("EWJ_DEV_SHOTS_DIR");
    if (!list || !dir) return p;
    p.dir = dir;
    for (const char* s = list; *s;) {
      char* end = nullptr;
      const double t = std::strtod(s, &end);
      if (end == s) break;
      p.times.push_back(t);
      s = *end == ',' ? end + 1 : end;
    }
    std::sort(p.times.begin(), p.times.end());
    return p;
  }();
  return plan;
}

void Save(const uint8_t* base, uint32_t fetch_addr, double t, const std::string& dir) {
  const uint8_t* f = base + fetch_addr;
  const uint32_t d0 = Be32(f), d1 = Be32(f + 4), d2 = Be32(f + 8);
  const bool tiled = (d0 >> 31) & 1;
  const uint32_t pitch = ((d0 >> 22) & 0x1FF) << 5;
  const uint32_t address = d1 & 0xFFFFF000;
  const uint32_t format = d1 & 0x3F;
  const uint32_t width = (d2 & 0x1FFF) + 1, height = ((d2 >> 13) & 0x1FFF) + 1;
  if (!address || width > 4096 || height > 4096) return;
  const uint8_t* src = base + address;
  const int row = int(width) * 3, pad = (4 - row % 4) % 4;
  std::vector<uint8_t> out(size_t(row + pad) * height);
  for (uint32_t y = 0; y < height; ++y) {
    uint8_t* line = out.data() + size_t(height - 1 - y) * (row + pad);  // BMP rows go bottom up
    for (uint32_t x = 0; x < width; ++x) {
      const uint8_t* p = src + (tiled ? TiledOffset(x, y, std::max(pitch, width)) : (y * std::max(pitch, width) + x) * 4);
      const uint32_t v = Be32(p);
      if (format == 6) {  // k_8_8_8_8 as stored: B, G, R, then the unused byte
        line[x * 3 + 0] = uint8_t(v >> 24);
        line[x * 3 + 1] = uint8_t(v >> 16);
        line[x * 3 + 2] = uint8_t(v >> 8);
      } else {  // k_2_10_10_10 (and its 16 bit alias): R in the low 10 bits
        line[x * 3 + 0] = uint8_t((v >> 22) & 0xFF);
        line[x * 3 + 1] = uint8_t((v >> 12) & 0xFF);
        line[x * 3 + 2] = uint8_t((v >> 2) & 0xFF);
      }
    }
  }
  char name[64];
  std::snprintf(name, sizeof name, "/shot-%05.1f.bmp", t);
  std::ofstream file(dir + name, std::ios::binary);
  uint8_t hdr[54] = {'B', 'M'};
  auto put = [&](int o, uint32_t v) {
    for (int k = 0; k < 4; ++k) hdr[o + k] = uint8_t(v >> (8 * k));
  };
  put(2, uint32_t(54 + out.size()));
  put(10, 54);
  put(14, 40);
  put(18, width);
  put(22, height);
  hdr[26] = 1;
  hdr[28] = 24;
  put(34, uint32_t(out.size()));
  file.write(reinterpret_cast<const char*>(hdr), 54);
  file.write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size()));
  REXLOG_INFO("EWJ: shot at {:.1f} s ({}x{}, format {}, {}tiled) -> {}{}", t, width, height, format, tiled ? "" : "not ",
              dir, name);
}

void Swap(PPCContext& ctx, uint8_t* base) {
  Plan& plan = Shots();
  if (plan.next < plan.times.size()) {
    const double t = std::chrono::duration<double>(Clock::now() - g_start).count();
    if (t >= plan.times[plan.next]) {
      Save(base, ctx.r4.u32, plan.times[plan.next], plan.dir);
      while (plan.next < plan.times.size() && t >= plan.times[plan.next]) ++plan.next;
    }
  }
  g_inner(ctx, base);
}

struct Registration {
  Registration() { ewj::WrapImport(__imp__VdSwap, Swap, &g_inner); }
} g_registration;

}  // namespace
#endif
