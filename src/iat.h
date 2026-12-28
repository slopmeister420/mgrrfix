#pragma once
#include <cstdint>

// import slot hooks for the game module
namespace iat {

struct Hook {
    uintptr_t slot = 0;
    uintptr_t original = 0; // whatever the slot held: the real function or another mod's hook
};

// finds the game's import slot for dll!name (or dll!#ordinal when name is null) through its
// import descriptor, waits up to timeoutMs for it to be resolved, then swaps in hook. chains
// with any other mod that hooked the slot first, so load order does not matter.
bool HookImport(const char* dll, const char* name, uint16_t ordinal, uintptr_t hook,
                unsigned timeoutMs, Hook& out);

} // namespace iat
