#include "iat.h"

#include <windows.h>
#include <libmem/libmem.h>

#include <cstring>
#include <utility>
#include <vector>

namespace iat {
namespace {

using Ranges = std::vector<std::pair<uintptr_t, uintptr_t>>;

struct Module {
    uintptr_t base = 0, end = 0;
    Ranges readable;
};

lm_bool_t LM_CALL CollectSegment(lm_segment_t* seg, lm_void_t* arg)
{
    auto* m = static_cast<Module*>(arg);
    const uintptr_t b = static_cast<uintptr_t>(seg->base);
    const uintptr_t e = static_cast<uintptr_t>(seg->end);
    if (e > m->base && b < m->end && (seg->prot & LM_PROT_R))
        m->readable.emplace_back(b < m->base ? m->base : b, e > m->end ? m->end : e);
    return LM_TRUE;
}

// readable segments only: the image need not be fully committed
bool GameModule(Module& m)
{
    char exe[MAX_PATH]{};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    const char* name = strrchr(exe, '\\');

    lm_module_t mod{};
    if (!LM_FindModule(name ? name + 1 : exe, &mod))
        return false;
    m.base = static_cast<uintptr_t>(mod.base);
    m.end = static_cast<uintptr_t>(mod.end);
    LM_EnumSegments(CollectSegment, &m);
    return !m.readable.empty();
}

} // namespace

bool HookImport(const char* dll, const char* name, uint16_t ordinal, uintptr_t hook,
                unsigned timeoutMs, Hook& out)
{
    Module m;
    if (!GameModule(m))
        return false;
    const auto readable = [&](uintptr_t p, size_t n) {
        for (const auto& r : m.readable)
            if (p >= r.first && p + n <= r.second)
                return true;
        return false;
    };

    // descriptors name their dll by rva; find every copy of the name first
    const size_t dllLen = strlen(dll) + 1;
    std::vector<uint32_t> nameRvas;
    for (const auto& r : m.readable)
        for (uintptr_t p = r.first; p + dllLen <= r.second; ++p)
            if (_strnicmp(reinterpret_cast<const char*>(p), dll, dllLen) == 0)
                nameRvas.push_back(static_cast<uint32_t>(p - m.base));

    const uintptr_t size = m.end - m.base;
    uintptr_t slot = 0;
    for (const auto& r : m.readable) {
        for (uintptr_t p = (r.first + 3) & ~uintptr_t(3); p + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= r.second && !slot; p += 4) {
            const auto* d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(p);
            bool named = false;
            for (uint32_t rva : nameRvas)
                named |= d->Name == rva;
            if (!named || !d->OriginalFirstThunk || !d->FirstThunk ||
                d->OriginalFirstThunk >= size || d->FirstThunk >= size)
                continue;
            // the lookup table keeps the names after the slots are overwritten
            const auto* ilt = reinterpret_cast<const uintptr_t*>(m.base + d->OriginalFirstThunk);
            for (size_t i = 0; i < 4096 && readable(reinterpret_cast<uintptr_t>(ilt + i), sizeof(uintptr_t)) && ilt[i]; ++i) {
                const uintptr_t e = ilt[i];
                bool match;
                if (e & IMAGE_ORDINAL_FLAG)
                    match = !name && IMAGE_ORDINAL(e) == ordinal;
                else
                    match = name && e + 2 < size && readable(m.base + e + 2, strlen(name) + 1) &&
                            strcmp(reinterpret_cast<const char*>(m.base + e + 2), name) == 0;
                if (match) {
                    slot = m.base + d->FirstThunk + i * sizeof(uintptr_t);
                    break;
                }
            }
        }
        if (slot)
            break;
    }
    if (!slot)
        return false;

    // resolved = points into a loaded module other than the game (an unresolved slot
    // still holds an rva or an ordinal)
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    for (;;) {
        const uintptr_t v = *reinterpret_cast<volatile uintptr_t*>(slot);
        HMODULE owner = nullptr;
        if (v && (v < m.base || v >= m.end) &&
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                   GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(v), &owner))
            break;
        if (GetTickCount64() > deadline)
            return false;
        SwitchToThread();
    }

    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(slot), sizeof(uintptr_t), PAGE_READWRITE, &old))
        return false;
    out.slot = slot;
    out.original = reinterpret_cast<uintptr_t>(InterlockedExchangePointer(
        reinterpret_cast<void* volatile*>(slot), reinterpret_cast<void*>(hook)));
    VirtualProtect(reinterpret_cast<void*>(slot), sizeof(uintptr_t), old, &old);
    return true;
}

} // namespace iat
