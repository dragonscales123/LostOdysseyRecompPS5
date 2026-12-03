// LO_BATTLE_HP_PROBE=1: find where a battle keeps the party's HP and MP.
// The play data's HP/MP (debug/cheats.h) are the out-of-battle values; a
// battle works on copies. At the first command menu of a battle (phase 2) this
// scans the guest's live pages for each party member's max HP, as a big-endian
// float and as an integer, and logs every hit with its neighbourhood. At each
// later command menu it logs the hits whose neighbourhood changed, so the
// current HP (and MP, and a knocked-out flag) show up as the values that move
// when the party takes damage. Diagnostics only; reads guest memory racily and
// writes nothing.
#include <stdafx.h>
#include <os/logger.h>
#include <kernel/memory.h>
#include "cheats.h"
#include "battle_heal_probe.h"
#include <array>
#include <bit>
#include <vector>

namespace
{
struct Candidate
{
    uint32_t address;  // guest address of the max HP match
    uint8_t member;    // party slot
    bool isFloat;
    std::array<uint32_t, 64> window{}; // words at address - 0x80 .. + 0x7C
};
std::vector<Candidate> g_candidates;
uint32_t g_battle = 0;

uint32_t Word(uint8_t* base, uint32_t address)
{
    return std::byteswap(*reinterpret_cast<uint32_t*>(base + address));
}

void ReadWindow(uint8_t* base, Candidate& c)
{
    for (uint32_t i = 0; i < 64; ++i) c.window[i] = Word(base, c.address - 0x80 + i * 4);
}

std::string FormatWindow(const Candidate& c, const std::array<uint32_t, 64>* before)
{
    std::string text;
    for (uint32_t i = 0; i < 64; ++i)
    {
        const int offset = int(i * 4) - 0x80;
        if (before && (*before)[i] == c.window[i]) continue;
        const uint32_t v = c.window[i];
        const float f = std::bit_cast<float>(v);
        if (before)
            text += fmt::format(" {:+#x}:{:#x}->{:#x}({}->{})", offset, (*before)[i], v,
                std::bit_cast<float>((*before)[i]), f);
        else if (v != 0)
            text += fmt::format(" {:+#x}:{:#x}({})", offset, v, f);
    }
    return text;
}

void Scan(uint8_t* base, const debug_menu::cheats::Snapshot& snap)
{
    g_candidates.clear();
    std::array<uint32_t, 5> wantFloat{}, wantInt{};
    for (unsigned slot = 0; slot < 5; ++slot)
    {
        const uint32_t id = snap.party[slot];
        if (id >= 9) continue;
        const float maxHp = snap.characters[id].maxHp;
        if (maxHp < 1) continue;
        wantFloat[slot] = std::bit_cast<uint32_t>(maxHp);
        wantInt[slot] = uint32_t(maxHp);
        LOG_INFO("battle hp probe: slot {} character {} max HP {} max MP {} (field HP {} MP {})", slot, id, maxHp,
            snap.characters[id].maxMp, snap.characters[id].hp, snap.characters[id].mp);
    }
    size_t pages = 0;
    for (auto* region : {&g_pageAllocator.virtualRegion, &g_pageAllocator.physicalRegion})
    {
        for (size_t page = 0; page < region->used.size(); ++page)
        {
            if (!region->used[page]) continue;
            ++pages;
            const uint32_t start = region->begin + uint32_t(page) * PageAllocator::PAGE_SIZE;
            if (start < 0x1000 + 0x80) continue;
            for (uint32_t a = start; a < start + PageAllocator::PAGE_SIZE; a += 4)
            {
                const uint32_t v = Word(base, a);
                for (uint8_t slot = 0; slot < 5; ++slot)
                {
                    const bool f = wantFloat[slot] && v == wantFloat[slot];
                    const bool i = wantInt[slot] > 1 && v == wantInt[slot];
                    if (!f && !i) continue;
                    if (g_candidates.size() >= 4000) break;
                    Candidate c{a, slot, f};
                    ReadWindow(base, c);
                    g_candidates.push_back(c);
                }
            }
        }
    }
    LOG_INFO("battle hp probe: battle {} scanned {} pages, {} max HP matches", g_battle, pages, g_candidates.size());
    for (size_t n = 0; n < g_candidates.size() && n < 80; ++n)
    {
        const auto& c = g_candidates[n];
        LOG_INFO("battle hp probe: match {:#x} slot {} {}:{}", c.address, c.member, c.isFloat ? "float" : "int",
            FormatWindow(c, nullptr));
    }
}
}

void debug_menu::BattleHealProbe(uint8_t* base, uint32_t phase, uint32_t battle)
{
    static const bool enabled = [] { const char* env = getenv("LO_BATTLE_HP_PROBE"); return env && env[0] == '1'; }();
    if (!enabled || phase != 2) return;
    const auto snap = cheats::session.Get();
    if (battle != g_battle)
    {
        g_battle = battle;
        Scan(base, snap);
        return;
    }
    size_t changed = 0;
    for (auto& c : g_candidates)
    {
        const auto before = c.window;
        ReadWindow(base, c);
        if (before == c.window) continue;
        if (++changed > 60) continue;
        LOG_INFO("battle hp probe: turn change {:#x} slot {} {}:{}", c.address, c.member, c.isFloat ? "float" : "int",
            FormatWindow(c, &before));
    }
    LOG_INFO("battle hp probe: battle {} command menu, {} of {} matches changed", battle, changed, g_candidates.size());
}
