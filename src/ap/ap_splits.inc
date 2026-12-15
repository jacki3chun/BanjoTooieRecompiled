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

// Isle o' Hags' silos and the warp pads (randomize_silos, randomize_warp_pads):
// tagging one is its location, and the item of the same name lets it be used.
{ 1231550, 0x60, 5, "IoH: Jinjo Village Silo Tagged", kScopeSilo },
{ 1231551, 0x60, 6, "IoH: Wooded Hollow Silo Tagged", kScopeSilo },
{ 1231552, 0x60, 7, "IoH: Plateau Silo Tagged", kScopeSilo },
{ 1231553, 0x61, 0, "IoH: Pine Grove Silo Tagged", kScopeSilo },
{ 1231554, 0x61, 1, "IoH: Cliff Top Silo Tagged", kScopeSilo },
{ 1231555, 0x61, 2, "IoH: Wasteland Silo Tagged", kScopeSilo },
{ 1231556, 0x61, 3, "IoH: Quagmire Silo Tagged", kScopeSilo },
{ 1231557, 0x70, 4, "MT: World Entry and Exit Warp Pad Tagged", kScopeWarp },
{ 1231558, 0x70, 5, "MT: Outside Mumbo's Skull Warp Pad Tagged", kScopeWarp },
{ 1231559, 0x70, 6, "MT: Prison Compound Warp Pad Tagged", kScopeWarp },
{ 1231560, 0x70, 7, "MT: Near Wumba's Wigwam Warp Pad Tagged", kScopeWarp },
{ 1231561, 0x71, 0, "MT: Kickball Stadium Lobby Warp Pad Tagged", kScopeWarp },
{ 1231562, 0x71, 1, "GGM: World Entry and Exit Warp Pad Tagged", kScopeWarp },
{ 1231563, 0x71, 2, "GGM: Outside Mumbo's Skull Warp Pad Tagged", kScopeWarp },
{ 1231564, 0x71, 3, "GGM: Inside Wumba's Wigwam Warp Pad Tagged", kScopeWarp },
{ 1231565, 0x71, 4, "GGM: Outside the Crushing Shed Warp Pad Tagged", kScopeWarp },
{ 1231566, 0x71, 5, "GGM: Near the Train Station Warp Pad Tagged", kScopeWarp },
{ 1231567, 0x71, 6, "WW: World Entry and Exit Warp Pad Tagged", kScopeWarp },
{ 1231568, 0x71, 7, "WW: Behind the Big Top Tent Warp Pad Tagged", kScopeWarp },
{ 1231569, 0x72, 0, "WW: Space Zone Warp Pad Tagged", kScopeWarp },
{ 1231570, 0x72, 1, "WW: Outside Wumba's Wigwam Warp Pad Tagged", kScopeWarp },
{ 1231571, 0x72, 2, "WW: Outside Mumbo's Skull Warp Pad Tagged", kScopeWarp },
{ 1231572, 0x72, 3, "JRL: Town Center Warp Pad Tagged", kScopeWarp },
{ 1231573, 0x72, 4, "JRL: Atlantis Warp Pad Tagged", kScopeWarp },
{ 1231574, 0x72, 5, "JRL: Sunken Ship Warp Pad Tagged", kScopeWarp },
{ 1231575, 0x72, 6, "JRL: Big Fish Cavern Warp Pad Tagged", kScopeWarp },
{ 1231576, 0x72, 7, "JRL: Lockers Cavern Warp Pad Tagged", kScopeWarp },
{ 1231577, 0x73, 0, "TDL: World Entry and Exit Warp Pad Tagged", kScopeWarp },
{ 1231578, 0x73, 1, "TDL: Stomping Plains Warp Pad Tagged", kScopeWarp },
{ 1231579, 0x73, 2, "TDL: Outside Mumbo's Skull Warp Pad Tagged", kScopeWarp },
{ 1231580, 0x73, 3, "TDL: Outside Wumba's Wigwam Warp Pad Tagged", kScopeWarp },
{ 1231581, 0x73, 4, "TDL: Top of the Mountain Warp Pad Tagged", kScopeWarp },
{ 1231582, 0x73, 5, "GI Floor 1: Entrance Door Warp Pad Tagged", kScopeWarp },
{ 1231583, 0x73, 6, "GI Floor 2: Outside Wumba's Wigwam Warp Pad Tagged", kScopeWarp },
{ 1231584, 0x73, 7, "GI Floor 3: Outside Mumbo's Skull Warp Pad Tagged", kScopeWarp },
{ 1231585, 0x74, 0, "GI Floor 4: Near the Crushers Warp Pad Tagged", kScopeWarp },
{ 1231586, 0x74, 1, "GI Outside: On the Roof Outside Warp Pad Tagged", kScopeWarp },
{ 1231587, 0x74, 2, "HFP: Fire Side - Lower Area (Mumbo) Warp Pad Tagged", kScopeWarp },
{ 1231588, 0x74, 3, "HFP: Fire Side - Upper Area Warp Pad Tagged", kScopeWarp },
{ 1231589, 0x74, 4, "HFP: Ice Side - Upper Area Warp Pad Tagged", kScopeWarp },
{ 1231590, 0x74, 5, "HFP: Ice Side - Lower Area (Wumba) Warp Pad Tagged", kScopeWarp },
{ 1231591, 0x74, 6, "HFP: Ice Side - Inside Icicle Grotto Warp Pad Tagged", kScopeWarp },
{ 1231592, 0x74, 7, "CCL: World Entry and Exit Warp Pad Tagged", kScopeWarp },
{ 1231593, 0x75, 0, "CCL: Central Cavern Warp Pad Tagged", kScopeWarp },
{ 1231594, 0x75, 4, "CK: Bottom of the Tower Warp Pad Tagged", kScopeWarp },
{ 1231595, 0x75, 5, "CK: Top of the Tower Warp Pad Tagged", kScopeWarp },

// Train switches (randomize_stations): pressing one is its location, and the
// station of the same name opens with its item. The bits are the items' (the
// two Hailfire Peaks rows of the location table are swapped).
{ 1230790, 0x27, 3, "GI Outside: Train Switch", kScopeSwitch },
{ 1230791, 0x27, 4, "TDL: Train Switch", kScopeSwitch },
{ 1230792, 0x35, 0, "HFP: Lava Side Train Switch", kScopeSwitch },
{ 1230793, 0x34, 7, "HFP: Icy Side Train Switch", kScopeSwitch },
{ 1230794, 0x7B, 3, "IoH: Train Switch", kScopeSwitch },
{ 1230795, 0x0D, 6, "WW: Train Switch", kScopeSwitch },

// The Mystery Eggs (Stop 'n' Swop). Hitting a BK cartridge (chbkcart) is the
// location of what it holds; having the egg (the flag Heggy reads) is the
// item. The cartridge reads the flag to know it was opened, so in its scope
// the flag answers whether the location is checked.
{ 1230956, 0x77, 5, "SM: Pink Mystery Egg", kScopeCart },
{ 1230957, 0x77, 3, "SM: Blue Mystery Egg", kScopeCart },

// Chuffy: beating Old King Coal (chboilerboss) frees him; the item is the flag
// outside the boss (with the train raised in GGM; see kChuffy).
{ 1230796, 0x0B, 6, "GGM: Chuffy", kScopeBoiler },
// Given by dialog scripts that aren't tracked yet: any write by the game is
// the check.
{ 1231005, 0x1E, 0, "IoH: Amaze-O-Gaze Goggles", kScopeAny },
{ 1231009, 0x1C, 5, "TDL: Baby T-Rex Roar", kScopeAny },
