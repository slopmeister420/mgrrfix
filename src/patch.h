#pragma once
#include <cstdint>
#include <cstddef>

// libmem wrappers for code hooks and data writes in the game module
namespace patch {

// detours `target` to `hook`. `original` (optional) receives a trampoline; only ask for it
// when the target's first 5+ bytes hold no relative instruction, libmem copies them verbatim.
bool Hook(uintptr_t target, const void* hook, void** original = nullptr);

// writes over read-only data or code
bool Write(uintptr_t at, const void* data, size_t size);

template <typename T> bool Write(T* at, const T& value)
{
    return Write(reinterpret_cast<uintptr_t>(at), &value, sizeof(T));
}

// target of a call instruction (e8 rel32)
uintptr_t CallTarget(uintptr_t call);

// points a call instruction at `to`, returning its old target, 0 on failure
uintptr_t RedirectCall(uintptr_t call, const void* to);

// leaves a page writable for later plain stores (constants updated every frame)
bool Unprotect(uintptr_t at, size_t size);

} // namespace patch
