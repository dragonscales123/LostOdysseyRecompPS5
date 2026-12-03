#pragma once
#include <cstdint>

namespace debug_menu
{
// LO_BATTLE_HP_PROBE=1 (debug/battle_heal_probe.cpp): called from the battle
// core tick on each phase change; scans for the party's battle HP at the first
// command menu (phase 2) of each battle and logs what changed at later ones.
void BattleHealProbe(uint8_t* base, uint32_t phase, uint32_t battle);
}
