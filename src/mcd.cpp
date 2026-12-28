// .mcd message databases: appending messages built from glyphs the database already has.
#include "mcd.h"
#include "log.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>

namespace mcd {

uint32_t NameHash(const char* s)
{
    uint32_t crc = 0xFFFFFFFF;
    for (; *s; ++s) {
        uint8_t c = static_cast<uint8_t>(*s);
        if (c >= 'A' && c <= 'Z')
            c += 32;
        crc ^= c;
        for (int k = 0; k < 8; ++k)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
    return ~crc & 0x7FFFFFFF;
}

std::string LabelName(int i)
{
    char b[32];
    snprintf(b, sizeof(b), "MGRRFIX_RES_%02d", i);
    return b;
}

namespace {

// .mcd: header of (offset, count) pairs for messages(16) symbols(8) glyphs(40) fonts(20) events(8).
// message -> paragraphs(20) -> lines(24) -> u16 (glyph, kerning) pairs; (0x8001, font) is a space
// and a single 0x8000 ends the line. events are (name hash, message index) sorted by hash.
uint32_t U32(const uint8_t* b, size_t o) { uint32_t v; memcpy(&v, b + o, 4); return v; }
void Put32(std::vector<uint8_t>& b, size_t o, uint32_t v) { memcpy(b.data() + o, &v, 4); }
void Append(std::vector<uint8_t>& b, const void* p, size_t n)
{
    const auto* s = static_cast<const uint8_t*>(p);
    b.insert(b.end(), s, s + n);
}
void Align(std::vector<uint8_t>& b) { while (b.size() % 4) b.push_back(0); }

bool Readable(const void* p, size_t n)
{
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(p, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
        return false;
    return reinterpret_cast<uintptr_t>(p) + n <= reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
}

} // namespace

std::vector<uint8_t> AddLabels(const uint8_t* b, const std::vector<std::string>& labels)
{
    if (!Readable(b, 40))
        return {};
    uint32_t h[10];
    memcpy(h, b, 40);
    const uint32_t msgOff = h[0], msgN = h[1], symOff = h[2], symN = h[3], evOff = h[8], evN = h[9];
    if (msgN == 0 || msgN > 100000 || symN > 100000 || evN > 100000)
        return {};
    size_t size = 40;
    for (int i = 0; i < 5; ++i) {
        static const uint32_t stride[5] = {16, 8, 40, 20, 8};
        size = std::max<size_t>(size, h[2 * i] + size_t(h[2 * i + 1]) * stride[i]);
    }
    if (size > (16u << 20) || !Readable(b, size))
        return {};

    // template: the 1920x1080 label
    const uint32_t tHash = NameHash("OPTION_SEL_35");
    int tmpl = -1;
    for (uint32_t i = 0; i < evN; ++i)
        if (U32(b, evOff + 8 * i) == tHash)
            tmpl = static_cast<int>(U32(b, evOff + 8 * i + 4));
    if (tmpl < 0 || static_cast<uint32_t>(tmpl) >= msgN)
        return {};
    const uint32_t parOff = U32(b, msgOff + 16 * tmpl);
    if (parOff + 20 > size)
        return {};
    uint8_t par[20], line[24];
    memcpy(par, b + parOff, 20);
    const uint16_t font = *reinterpret_cast<const uint16_t*>(par + 16);
    const uint32_t lineOff = U32(par, 0);
    if (lineOff + 24 > size)
        return {};
    memcpy(line, b + lineOff, 24);

    std::map<char, uint16_t> glyph;
    for (uint32_t i = 0; i < symN; ++i) {
        const uint8_t* s = b + symOff + 8 * i;
        const uint16_t f = *reinterpret_cast<const uint16_t*>(s), ch = *reinterpret_cast<const uint16_t*>(s + 2);
        if (f == font && ch < 128 && !glyph.count(static_cast<char>(ch)))
            glyph[static_cast<char>(ch)] = static_cast<uint16_t>(U32(s, 4));
    }
    for (char c : std::string("0123456789x(:)"))
        if (!glyph.count(c)) {
            LOGF("[resmenu] font %u lacks '%c' - keeping the stock list", font, c);
            return {};
        }

    std::vector<uint8_t> out(b, b + size);
    std::vector<uint8_t> msgs(b + msgOff, b + msgOff + 16 * msgN);
    std::vector<std::pair<uint32_t, uint32_t>> events;
    uint32_t seq = 0;
    for (uint32_t i = 0; i < msgN; ++i)
        seq = std::max(seq, U32(b, msgOff + 16 * i + 8) + 1);
    for (uint32_t i = 0; i < evN; ++i)
        events.emplace_back(U32(b, evOff + 8 * i), U32(b, evOff + 8 * i + 4));

    for (size_t k = 0; k < labels.size(); ++k) {
        const std::string& text = labels[k];
        Align(out);
        const uint32_t letters = static_cast<uint32_t>(out.size());
        for (char c : text) {
            const uint16_t pair[2] = {c == ' ' ? uint16_t(0x8001) : glyph[c], c == ' ' ? font : uint16_t(0)};
            Append(out, pair, 4);
        }
        const uint16_t end = 0x8000;
        Append(out, &end, 2);
        Align(out);
        const uint32_t lo = static_cast<uint32_t>(out.size());
        const uint32_t n = static_cast<uint32_t>(text.size());
        memcpy(line, &letters, 4);
        memset(line + 4, 0, 4);
        memcpy(line + 8, &n, 4);
        const uint32_t n1 = n + 1;
        memcpy(line + 12, &n1, 4);
        Append(out, line, 24);
        const uint32_t po = static_cast<uint32_t>(out.size());
        const uint32_t one = 1;
        memcpy(par, &lo, 4);
        memcpy(par + 4, &one, 4);
        memcpy(par + 12, &n, 4);
        Append(out, par, 20);
        const uint32_t hash = NameHash(LabelName(static_cast<int>(k)).c_str());
        const uint32_t msg[4] = {po, 1, seq + static_cast<uint32_t>(k), hash};
        Append(msgs, msg, 16);
        events.emplace_back(hash, msgN + static_cast<uint32_t>(k));
    }
    std::sort(events.begin(), events.end());
    for (size_t i = 1; i < events.size(); ++i)
        if (events[i].first == events[i - 1].first)
            return {};

    Align(out);
    const uint32_t newMsg = static_cast<uint32_t>(out.size());
    Append(out, msgs.data(), msgs.size());
    const uint32_t newEv = static_cast<uint32_t>(out.size());
    for (const auto& e : events)
        Append(out, &e, 8);
    Put32(out, 0, newMsg);
    Put32(out, 4, static_cast<uint32_t>(msgs.size() / 16));
    Put32(out, 32, newEv);
    Put32(out, 36, static_cast<uint32_t>(events.size()));
    return out;
}

} // namespace mcd
