#pragma once
#include <cstdint>

// Debug menu, Cheats > Battle: "Full heal each turn" (settings::Config::
// battleHealEachTurn). Each time a battle's command menu opens (battle core
// phase 2), every party member's battle HP and MP are set to their maximums,
// which also stands up a member knocked out (HP 0).
namespace debug_menu
{
    bool BattleHealEnabled();
    void SetBattleHealEnabled(bool enabled);
    // Battle core tick, guest thread, on the change into phase 2.
    void ApplyBattleHeal(uint8_t* base);
}
