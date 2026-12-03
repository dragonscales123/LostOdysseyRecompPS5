#pragma once
#include <cstdint>

// Debug menu, Cheats > Battle: "Full heal after every action"
// (settings::Config::battleHealEachTurn). On the battle core's change into the
// command menu (phase 2), each action phase (4-8) and the turn end (9), every
// living party member's battle HP and MP are set to their maximums. A member
// knocked out (HP 0) is left alone: HP alone does not stand them up.
namespace debug_menu
{
    bool BattleHealEnabled();
    void SetBattleHealEnabled(bool enabled);
    // Battle core tick, guest thread, on the phase changes above.
    void ApplyBattleHeal(uint8_t* base);
}
