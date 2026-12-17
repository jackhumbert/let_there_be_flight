#pragma once

#include <Windows.h>

#include <cstdint>

namespace Utils {

// A RED4ext address hash resolved through RED4ext's own export, 0 when the running game's address database lacks it.
// RED4ext::UniversalRelocBase::Resolve terminates the game on a missing hash; callers here fail softly instead.
inline uintptr_t TryResolve(uint32_t aHash) {
  using Resolve_t = uintptr_t (*)(uint32_t);
  static const auto s_resolve = []() -> Resolve_t {
    const auto module = GetModuleHandleW(L"RED4ext.dll");
    return module ? reinterpret_cast<Resolve_t>(GetProcAddress(module, "RED4ext_ResolveAddress")) : nullptr;
  }();
  return s_resolve ? s_resolve(aHash) : 0;
}

} // namespace Utils
