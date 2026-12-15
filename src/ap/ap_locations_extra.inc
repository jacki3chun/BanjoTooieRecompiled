// Locations the generated table (ap_locations.inc) leaves out because the
// original client handled them itself. Hand-written; same row format.
//
// Heggy hatching a Mystery Egg sets the egg's "hatched" flag (chheggy; the
// BK cartridges read the same flags to know the egg is used up).
{ 1230953, 0x77, 7, "STOPNSWAP", "IoH: Yellow Mystery Egg Hatched" },
{ 1230954, 0x77, 6, "STOPNSWAP", "IoH: Pink Mystery Egg Hatched" },
{ 1230955, 0x77, 4, "STOPNSWAP", "IoH: Blue Mystery Egg Hatched" },
//
// Scrat healed (the original client also wants him not yet on the train,
// 0x2C bit 1; healing comes first).
{ 1231007, 0x26, 6, "SCRAT", "TDL: Scrat (Sick)" },
// All six Skivvies done (flag 0x433). Each one alone is sent from its own
// hook (tooie_ap_skivvy_done): its bit, flag 0x42D + index, is shared with a
// counter the Skivvies' code also writes there.
{ 1231602, 0x81, 3, "SKIVVIES", "GI Worker's Quarters: Skivvy" },
{ 1231603, 0x81, 3, "SKIVVIES", "GI Floor 1: Skivvy" },
{ 1231604, 0x81, 3, "SKIVVIES", "GI Floor 2: Skivvy" },
{ 1231605, 0x81, 3, "SKIVVIES", "GI Floor 3: Skivvy" },
{ 1231606, 0x81, 3, "SKIVVIES", "GI Floor 5: Skivvy" },
{ 1231607, 0x81, 3, "SKIVVIES", "GI Outside: Skivvy" },
