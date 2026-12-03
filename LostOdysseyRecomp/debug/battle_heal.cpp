#include <stdafx.h>
#include "battle_heal.h"
#include "cheats.h"
#include <kernel/memory.h>
#include <os/logger.h>
#include <settings/config.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>

// Where a battle keeps the party: each member has a battle copy of their
// character record (the play data's layout, debug/cheats.h) at a fixed place
// in its own allocation, HP at +0xA1C, max HP +0xA20, MP +0xA38 and max MP
// +0xA3C from the allocation's first page (build 56's LO_BATTLE_HP_PROBE: HP
// fell with each hit there, 0 when knocked out, 25% after an Angel Plume).
// The allocation moves from battle to battle, so each turn the live pages are
// checked at that offset for a record whose max HP and max MP match a party
// member's (from the cheats module's field snapshot).
static_assert(0xA3C + 4 <= PageAllocator::PAGE_SIZE, "the record's fields sit in the allocation's first page");

namespace
{
constexpr uint32_t RecordHp = 0xA1C, RecordMaxHp = 0xA20, RecordMp = 0xA38, RecordMaxMp = 0xA3C;

std::atomic<bool>& Enabled()
{
    static std::atomic<bool> enabled{settings::GetConfig().battleHealEachTurn};
    return enabled;
}

float LoadF32(uint8_t* base, uint32_t address)
{
    return std::bit_cast<float>(std::byteswap(*reinterpret_cast<uint32_t*>(base + address)));
}

void StoreF32(uint8_t* base, uint32_t address, float value)
{
    *reinterpret_cast<uint32_t*>(base + address) = std::byteswap(std::bit_cast<uint32_t>(value));
}
}

bool debug_menu::BattleHealEnabled()
{
    return Enabled().load(std::memory_order_relaxed);
}

void debug_menu::SetBattleHealEnabled(bool enabled)
{
    Enabled().store(enabled, std::memory_order_relaxed);
    if (!settings::SaveBattleHeal(enabled))
        LOG_WARNING("debug menu: failed to persist the battle heal setting");
    LOG_INFO("debug menu: battle heal each turn {}", enabled);
}

void debug_menu::ApplyBattleHeal(uint8_t* base)
{
    if (!BattleHealEnabled() || !base) return;
    const auto snap = cheats::session.Get();
    // Every character with a record, not just the play data's party list:
    // that list held only Ming and Jansen while Cooke and Mack fought beside
    // them (build 60). Characters not in the battle have no battle record, so
    // they are simply not found.
    struct Member { uint32_t id; float maxHp, maxMp; bool found, listed; };
    std::array<Member, 9> members{};
    unsigned count = 0;
    for (uint32_t id = 0; id < 9; ++id)
    {
        const auto& c = snap.characters[id];
        if (c.maxHp < 1 || !std::isfinite(c.maxHp) || !std::isfinite(c.maxMp)) continue;
        const bool listed = std::find(snap.party.begin(), snap.party.end(), id) != snap.party.end();
        members[count++] = {id, c.maxHp, c.maxMp, false, listed};
    }
    if (!count)
    {
        LOG_WARNING("battle heal: no party snapshot yet (visit the field once); nothing written");
        return;
    }
    auto& region = g_pageAllocator.virtualRegion;
    std::string healed;
    for (size_t page = 0; page < region.used.size(); ++page)
    {
        if (!region.used[page]) continue;
        const uint32_t start = region.begin + uint32_t(page) * PageAllocator::PAGE_SIZE;
        const float maxHp = LoadF32(base, start + RecordMaxHp);
        if (!(maxHp >= 1)) continue;
        for (unsigned i = 0; i < count; ++i)
        {
            auto& m = members[i];
            if (m.found || maxHp != m.maxHp || LoadF32(base, start + RecordMaxMp) != m.maxMp) continue;
            const float hp = LoadF32(base, start + RecordHp), mp = LoadF32(base, start + RecordMp);
            if (!(hp >= 0 && hp <= m.maxHp) || !(mp >= 0 && mp <= m.maxMp)) continue;
            m.found = true;
            // Knocked out: HP alone does not stand a member up (build 57 left
            // them down with full HP until an Angel Plume), so leave them be
            // until the knocked-out state is known.
            if (hp <= 0)
            {
                healed += fmt::format(" character {} knocked out, left for an item or spell", m.id);
                break;
            }
            if (hp != m.maxHp) StoreF32(base, start + RecordHp, m.maxHp);
            if (mp != m.maxMp) StoreF32(base, start + RecordMp, m.maxMp);
            if (hp != m.maxHp || mp != m.maxMp)
                healed += fmt::format(" character {} at {:#x}: HP {}->{} MP {}->{}", m.id, start + RecordHp, hp, m.maxHp,
                    mp, m.maxMp);
            break;
        }
    }
    if (!healed.empty()) LOG_INFO("battle heal:{}", healed);
    // Which characters had a battle record, logged when that changes.
    static uint32_t lastFound = UINT32_MAX;
    uint32_t found = 0;
    for (unsigned i = 0; i < count; ++i)
        if (members[i].found) found |= 1u << members[i].id;
    if (found != lastFound)
    {
        lastFound = found;
        std::string list, party;
        for (unsigned i = 0; i < count; ++i)
            if (members[i].found) list += fmt::format(" {}", members[i].id);
        for (uint32_t id : snap.party)
            if (id < 9) party += fmt::format(" {}", id);
        LOG_INFO("battle heal: battle records for characters{} (party list{})", list.empty() ? " none" : list,
            party.empty() ? " empty" : party);
    }
    for (unsigned i = 0; i < count; ++i)
    {
        if (members[i].found || !members[i].listed) continue;
        // Say what the near misses hold, to see which check failed.
        std::string near;
        for (size_t page = 0; page < region.used.size() && near.size() < 600; ++page)
        {
            if (!region.used[page]) continue;
            const uint32_t start = region.begin + uint32_t(page) * PageAllocator::PAGE_SIZE;
            if (LoadF32(base, start + RecordMaxHp) != members[i].maxHp) continue;
            near += fmt::format(" {:#x}: HP {} MP {} max MP {}", start + RecordHp, LoadF32(base, start + RecordHp),
                LoadF32(base, start + RecordMp), LoadF32(base, start + RecordMaxMp));
        }
        LOG_WARNING("battle heal: no battle record found for character {} (max HP {} max MP {}); records with that max HP:{}",
            members[i].id, members[i].maxHp, members[i].maxMp, near.empty() ? std::string(" none") : near);
    }
}
