#include "patch.h"

#include <windows.h>
#include <libmem/libmem.h>

namespace patch {

bool Hook(uintptr_t target, const void* hook, void** original)
{
    if (!target)
        return false;
    lm_address_t tramp = 0;
    if (!LM_HookCode(static_cast<lm_address_t>(target), reinterpret_cast<lm_address_t>(hook), &tramp))
        return false;
    if (original)
        *original = reinterpret_cast<void*>(tramp);
    return true;
}

bool Write(uintptr_t at, const void* data, size_t size)
{
    if (!at)
        return false;
    lm_prot_t old{};
    if (!LM_ProtMemory(static_cast<lm_address_t>(at), size, LM_PROT_XRW, &old))
        return false;
    const bool ok = LM_WriteMemory(static_cast<lm_address_t>(at), reinterpret_cast<lm_bytearray_t>(data), size) == size;
    LM_ProtMemory(static_cast<lm_address_t>(at), size, old, nullptr);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(at), size);
    return ok;
}

uintptr_t CallTarget(uintptr_t call)
{
    return call + 5 + *reinterpret_cast<const int32_t*>(call + 1);
}

uintptr_t RedirectCall(uintptr_t call, const void* to)
{
    const uintptr_t old = CallTarget(call);
    const int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(to) - (call + 5));
    return Write(reinterpret_cast<int32_t*>(call + 1), rel) ? old : 0;
}

bool Unprotect(uintptr_t at, size_t size)
{
    return at && LM_ProtMemory(static_cast<lm_address_t>(at), size, LM_PROT_RW, nullptr);
}

} // namespace patch
