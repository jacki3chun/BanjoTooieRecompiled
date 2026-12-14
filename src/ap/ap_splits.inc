// Locations whose check is the same flag bit as an item:
// { location id, flag byte, bit, "name", scope }. Included by ap_items.cpp.
//
// Jamjars' silos teach a move by setting the move's own bit in the
// progress-flag block (*0x8012C770), and Cheato gives a cheat by setting the
// cheat's bit, so in the vanilla game "given here" and "have it" are one flag.
// The bits are the ones the original client's flag data gives these
// locations (its "fake" flags mirror the item bits). The scope is the actor
// that gives them: while it runs, reading the bit answers whether the
// location is checked.
{ 1230753, 0x1B, 3, "MT: Egg Aim Silo", kScopeSilo },
{ 1230754, 0x1B, 2, "MT: Breegull Blaster Silo", kScopeSilo },
{ 1230755, 0x1B, 1, "MT: Grip Grab Silo", kScopeSilo },
{ 1230756, 0x1E, 1, "IoH: Fire Eggs Silo", kScopeSilo },
{ 1230757, 0x1B, 6, "GGM: Bill Drill Silo", kScopeSilo },
{ 1230758, 0x1B, 7, "GGM: Beak Bayonet Silo", kScopeSilo },
{ 1230759, 0x1E, 2, "IoH: Grenade Eggs Silo", kScopeSilo },
{ 1230760, 0x1C, 0, "WW: Airborne Egg Aiming Silo", kScopeSilo },
{ 1230761, 0x1C, 1, "WW: Split Up Silo", kScopeSilo },
{ 1230762, 0x1D, 6, "WW: Pack Whack Silo", kScopeSilo },
{ 1230763, 0x1E, 4, "IoH: Ice Eggs Silo", kScopeSilo },
{ 1230764, 0x1C, 2, "JRL: Wing Whack Silo", kScopeSilo },
{ 1230765, 0x1C, 3, "JRL: Talon Torpedo Silo", kScopeSilo },
{ 1230766, 0x1C, 4, "JRL: Sub-Aqua Egg Aiming Silo", kScopeSilo },
{ 1230767, 0x1E, 3, "IoH: Clockwork Kazooie Eggs Silo", kScopeSilo },
{ 1230768, 0x1D, 3, "TDL: Springy Step Shoes Silo", kScopeSilo },
{ 1230769, 0x1D, 4, "TDL: Taxi Pack Silo", kScopeSilo },
{ 1230770, 0x1D, 5, "TDL: Hatch Silo", kScopeSilo },
{ 1230771, 0x1D, 0, "GI Floor 1: Snooze Pack Silo", kScopeSilo },
{ 1230772, 0x1D, 1, "GI Floor 2: Leg Spring Silo", kScopeSilo },
{ 1230773, 0x1D, 2, "GI Floor 1: Claw Clamber Boots Silo", kScopeSilo },
{ 1230774, 0x1C, 6, "HFP: Shack Pack Silo", kScopeSilo },
{ 1230775, 0x1C, 7, "HFP: Glide Silo", kScopeSilo },
{ 1230776, 0x1D, 7, "CCL: Sack Pack Silo", kScopeSilo },
{ 1230992, 0x08, 4, "SM: Cheato Reward 1", kScopeCheato },
{ 1230993, 0x08, 5, "SM: Cheato Reward 2", kScopeCheato },
{ 1230994, 0x08, 6, "SM: Cheato Reward 3", kScopeCheato },
{ 1230995, 0x08, 7, "SM: Cheato Reward 4", kScopeCheato },
{ 1230996, 0x09, 0, "SM: Cheato Reward 5", kScopeCheato },
