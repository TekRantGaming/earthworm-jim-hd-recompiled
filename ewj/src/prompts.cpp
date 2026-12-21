// Button prompts for keyboard players (issue #11). Work in progress: for now a test aid that dumps the guest's
// physical memory (EWJ_DEV_DUMP_PHYSICAL=<file>, after EWJ_DEV_DUMP_PHYSICAL_AT seconds) to find the prompt sheets.

#include "prompts.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include <rex/kernel/guest_memory.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/logger.h>

namespace ewj {

void StartButtonPrompts(rex::kernel::TitleRuntime& title) {
#if EWJ_DEV_AIDS
  const char* path = std::getenv("EWJ_DEV_DUMP_PHYSICAL");
  if (!path || !*path) return;
  const char* at = std::getenv("EWJ_DEV_DUMP_PHYSICAL_AT");
  const int seconds = at ? std::atoi(at) : 20;
  rex::kernel::GuestMemory* memory = &title.GetGuestMemory();
  std::thread([memory, file = std::string(path), seconds] {
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    std::ofstream out(file, std::ios::binary);
    uint64_t total = 0;
    std::vector<bool> seen(0x20000000 / 0x1000);
    for (uint64_t a = 0xA0000000ull; a < 0x100000000ull; a += 0x1000) {
      if (seen[(a & 0x1FFFFFFF) >> 12]) continue;
      auto span = memory->GetReadOnlySpan(uint32_t(a), 0x1000);
      if (!span) continue;
      seen[(a & 0x1FFFFFFF) >> 12] = true;
      const uint32_t addr = uint32_t(a);
      out.write(reinterpret_cast<const char*>(&addr), 4);
      out.write(reinterpret_cast<const char*>(span->data()), 0x1000);
      total += 0x1000;
    }
    REXLOG_INFO("EWJ: dumped {} MB of physical memory to {}", total >> 20, file);
  }).detach();
#else
  (void)title;
#endif
}

}  // namespace ewj
