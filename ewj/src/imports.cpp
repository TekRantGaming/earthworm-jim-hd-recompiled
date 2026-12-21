// Imports the port answers itself (imports.h).
//
// The generated kPPCFuncMappings pair each guest address with its host function, import thunks included (an import
// thunk such as XamUserGetSigninState at 0x827E591C maps to the SDK's __imp__XamUserGetSigninState). The SDK writes
// those pairs into the function table the game's indirect calls go through, and Earthworm Jim reaches every import
// indirectly (through its long branch veneers). A copy of the mappings with the port's function in place of the SDK's
// therefore changes what the game calls, and the SDK's function stays callable for everything the port passes on.

#include "imports.h"

#include <cstddef>
#include <utility>
#include <vector>


namespace ewj {
namespace {

struct Override {
  PPCFunc* original;
  PPCFunc* replacement;
  PPCFunc** inner;  // a wrapper's: what it calls
};

std::vector<Override>& Overrides() {
  static std::vector<Override> list;  // filled by static initialisers
  return list;
}
std::vector<Override>& Wrappers() {
  static std::vector<Override> list;
  return list;
}

}  // namespace

void OverrideImport(PPCFunc* original, PPCFunc* replacement) { Overrides().push_back({original, replacement, nullptr}); }

void WrapImport(PPCFunc* original, PPCFunc* wrapper, PPCFunc** inner) {
  *inner = original;
  Wrappers().push_back({original, wrapper, inner});
}

const rex::ppc::PPCImage& ImageWithOverrides(const rex::ppc::PPCImage& image) {
  static std::vector<PPCFuncMapping> mappings;
  static rex::ppc::PPCImage patched;
  size_t count = 0;
  while (image.func_mappings[count].address != 0) ++count;
  mappings.assign(image.func_mappings, image.func_mappings + count + 1);  // with the closing entry
  // Runs before the logger exists (TitleApp's constructor), so nothing is logged here.
  for (const Override& o : Overrides())
    for (PPCFuncMapping& m : mappings)
      if (m.host == o.original) m.host = o.replacement;
  // Wrappers go round whatever answers the import now, the port's override or the SDK's own.
  for (const Override& w : Wrappers()) {
    PPCFunc* current = w.original;
    for (const Override& o : Overrides())
      if (o.original == w.original) current = o.replacement;
    *w.inner = current;
    for (PPCFuncMapping& m : mappings)
      if (m.host == current) m.host = w.replacement;
  }
  patched = image;
  patched.func_mappings = mappings.data();
  return patched;
}

}  // namespace ewj
