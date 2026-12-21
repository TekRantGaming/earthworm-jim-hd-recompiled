#pragma once

#include <rex/ppc/image.h>
#include <rex/ppc/recompiled_code.h>

namespace ewj {

// Imports the port answers itself (imports.cpp). The game reaches every kernel and XAM import through the function
// table the SDK fills from the generated mappings, so swapping an import's host function in a copy of those mappings
// sends the game's calls to the port's function, which can still call the SDK's own (`original`).
void OverrideImport(PPCFunc* original, PPCFunc* replacement);

// A wrapper round an import (test aids that log calls): applied after every override, it calls `*inner`, which is
// then the override or, with none, the SDK's own function.
void WrapImport(PPCFunc* original, PPCFunc* wrapper, PPCFunc** inner);

// The generated image with every override applied. Call once, after all OverrideImport calls (static initialisers),
// and pass the result to TitleApp.
const rex::ppc::PPCImage& ImageWithOverrides(const rex::ppc::PPCImage& image);

// Registers an override from a static initialiser: EWJ_OVERRIDE_IMPORT(XamUserGetName, MyGetName);
struct ImportOverrideRegistration {
  ImportOverrideRegistration(PPCFunc* original, PPCFunc* replacement) { OverrideImport(original, replacement); }
};

}  // namespace ewj

#define EWJ_OVERRIDE_IMPORT(import, replacement)                                     \
  REX_EXTERN(__imp__##import);                                                       \
  static ::ewj::ImportOverrideRegistration ewj_override_##import##_{__imp__##import, \
                                                                    replacement}
