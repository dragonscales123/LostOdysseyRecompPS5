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

// LO_BATTLE_HP_PROBE=2: at each command menu, snapshot each party member's
// battle record allocation (16 KiB from the page holding the record, located
// as debug/battle_heal.cpp does) and the area where an on-screen HP copy was
// seen (0x6120000..0x6130000), and log every word that changed since the
// previous command menu: a knock-out and a revive show as the words that flip.
namespace
{
constexpr uint32_t RecordHp = 0xA1C, RecordMaxHp = 0xA20, RecordMp = 0xA38, RecordMaxMp = 0xA3C;
constexpr uint32_t RecordWindow = 0x4000, UnitBegin = 0x6120000, UnitEnd = 0x6130000;
struct Snap { uint32_t start = 0; std::vector<uint32_t> words; };
std::array<Snap, 9> g_records;
Snap g_units;
uint32_t g_wideBattle = 0;

float F32(uint8_t* base, uint32_t a) { return std::bit_cast<float>(Word(base, a)); }

bool Used(uint32_t address)
{
    auto& region = g_pageAllocator.virtualRegion;
    if (address < region.begin || address >= region.end) return false;
    const size_t page = (address - region.begin) / PageAllocator::PAGE_SIZE;
    return page < region.used.size() && region.used[page];
}

void Diff(uint8_t* base, Snap& snap, uint32_t start, uint32_t length, const std::string& label, bool reset)
{
    std::vector<uint32_t> now(length / 4);
    for (uint32_t i = 0; i < now.size(); ++i)
        now[i] = Used(start + i * 4) ? Word(base, start + i * 4) : 0;
    if (reset || snap.start != start || snap.words.size() != now.size())
    {
        LOG_INFO("battle hp probe2: {} baseline at {:#x}", label, start);
        snap.start = start;
        snap.words = std::move(now);
        return;
    }
    std::string line;
    unsigned changes = 0, inLine = 0;
    for (uint32_t i = 0; i < now.size(); ++i)
    {
        if (now[i] == snap.words[i]) continue;
        if (++changes > 240) continue;
        line += fmt::format(" {:+#x}:{:#x}->{:#x}({}->{})", int(i * 4), snap.words[i], now[i],
            std::bit_cast<float>(snap.words[i]), std::bit_cast<float>(now[i]));
        if (++inLine == 16)
        {
            LOG_INFO("battle hp probe2: {} at {:#x}:{}", label, start, line);
            line.clear();
            inLine = 0;
        }
    }
    if (!line.empty()) LOG_INFO("battle hp probe2: {} at {:#x}:{}", label, start, line);
    LOG_INFO("battle hp probe2: {} {} words changed", label, changes);
    snap.words = std::move(now);
}

void WideProbe(uint8_t* base, uint32_t battle)
{
    const bool reset = battle != g_wideBattle;
    g_wideBattle = battle;
    const auto snap = debug_menu::cheats::session.Get();
    auto& region = g_pageAllocator.virtualRegion;
    for (uint32_t id : snap.party)
    {
        if (id >= 9) continue;
        const auto& c = snap.characters[id];
        uint32_t found = 0;
        for (size_t page = 0; page < region.used.size() && !found; ++page)
        {
            if (!region.used[page]) continue;
            const uint32_t start = region.begin + uint32_t(page) * PageAllocator::PAGE_SIZE;
            if (F32(base, start + RecordMaxHp) != c.maxHp || F32(base, start + RecordMaxMp) != c.maxMp) continue;
            const float hp = F32(base, start + RecordHp), mp = F32(base, start + RecordMp);
            if (hp >= 0 && hp <= c.maxHp && mp >= 0 && mp <= c.maxMp) found = start;
        }
        if (!found) { LOG_INFO("battle hp probe2: character {} record not found", id); continue; }
        LOG_INFO("battle hp probe2: character {} record page {:#x} HP {} MP {}", id, found, F32(base, found + RecordHp),
            F32(base, found + RecordMp));
        Diff(base, g_records[id], found, RecordWindow, fmt::format("character {} record", id), reset);
    }
    Diff(base, g_units, UnitBegin, UnitEnd - UnitBegin, "unit area", reset);
}
}

// LO_BATTLE_HP_PROBE=3: the objects that point at a member's record. At the
// first command menu of a battle, every live page is searched for pointers
// into each member's record allocation; at each command menu the 0x400 bytes
// around every such pointer are diffed against the previous one, and logged
// in full when the member is knocked out (HP 0), so the battle unit's
// knocked-out state shows up beside the pointer to its record.
namespace
{
struct Referrer { uint32_t id, address, target; Snap snap; };
std::vector<Referrer> g_referrers;
uint32_t g_referrerBattle = 0;
std::array<uint32_t, 9> g_recordPages{};

uint32_t FindRecordPage(uint8_t* base, uint32_t id, const debug_menu::cheats::Snapshot& snap)
{
    const auto& c = snap.characters[id];
    auto& region = g_pageAllocator.virtualRegion;
    for (size_t page = 0; page < region.used.size(); ++page)
    {
        if (!region.used[page]) continue;
        const uint32_t start = region.begin + uint32_t(page) * PageAllocator::PAGE_SIZE;
        if (F32(base, start + RecordMaxHp) != c.maxHp || F32(base, start + RecordMaxMp) != c.maxMp) continue;
        const float hp = F32(base, start + RecordHp), mp = F32(base, start + RecordMp);
        if (hp >= 0 && hp <= c.maxHp && mp >= 0 && mp <= c.maxMp) return start;
    }
    return 0;
}

void ReferrerProbe(uint8_t* base, uint32_t battle)
{
    const auto snap = debug_menu::cheats::session.Get();
    const bool fresh = battle != g_referrerBattle;
    if (fresh)
    {
        g_referrerBattle = battle;
        g_referrers.clear();
        g_recordPages.fill(0);
        for (uint32_t id : snap.party)
            if (id < 9) g_recordPages[id] = FindRecordPage(base, id, snap);
        auto& region = g_pageAllocator.virtualRegion;
        for (size_t page = 0; page < region.used.size(); ++page)
        {
            if (!region.used[page]) continue;
            const uint32_t start = region.begin + uint32_t(page) * PageAllocator::PAGE_SIZE;
            for (uint32_t a = start; a < start + PageAllocator::PAGE_SIZE; a += 4)
            {
                const uint32_t v = Word(base, a);
                for (uint32_t id = 0; id < 9; ++id)
                {
                    const uint32_t record = g_recordPages[id];
                    if (!record || v < record || v >= record + RecordWindow) continue;
                    if (a >= record && a < record + RecordWindow) continue; // inside the record itself
                    if (g_referrers.size() < 120) g_referrers.push_back({id, a, v, {}});
                }
            }
        }
        std::string list;
        for (const auto& r : g_referrers) list += fmt::format(" c{}:{:#x}->{:#x}", r.id, r.address, r.target);
        LOG_INFO("battle hp probe3: battle {} records:{}{} referrers ({}):{}", battle,
            g_recordPages[snap.party[0] < 9 ? snap.party[0] : 0] ? "" : " (first member not found)", "",
            g_referrers.size(), list);
    }
    for (auto& r : g_referrers)
    {
        const uint32_t record = g_recordPages[r.id];
        const float hp = record ? F32(base, record + RecordHp) : -1;
        const std::string label = fmt::format("c{} hp {} referrer {:#x}", r.id, hp, r.address);
        const uint32_t start = (r.address & ~3u) - 0x200;
        if (hp == 0 && !fresh)
        {
            std::string dump;
            for (uint32_t i = 0; i < 0x400; i += 4)
                if (Used(start + i) && Word(base, start + i))
                    dump += fmt::format(" {:+#x}:{:#x}", int(i) - 0x200, Word(base, start + i));
            LOG_INFO("battle hp probe3: knocked out {} full:{}", label, dump);
        }
        Diff(base, r.snap, start, 0x400, label, fresh);
    }
}
}

void debug_menu::BattleHealProbe(uint8_t* base, uint32_t phase, uint32_t battle)
{
    static const int mode = [] { const char* env = getenv("LO_BATTLE_HP_PROBE"); return env ? atoi(env) : 0; }();
    if (mode == 2 && phase == 2) { WideProbe(base, battle); return; }
    if (mode == 3 && phase == 2) { ReferrerProbe(base, battle); return; }
    if (mode != 1 || phase != 2) return;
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
