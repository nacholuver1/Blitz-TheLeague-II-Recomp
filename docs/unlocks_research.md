# Unlock options research (TD codes, concept art, bonus modes) - 2026-11-28

Status: not built. The check that compares an item's unlock flag with the player's
profile is not found yet. Everything below is from the retail default.xex (title
4D5707E8) and one logging run.

## What is known
- Unlockables live in the shop database `blitzshopdb` (file `databases.of` ->
  `blitzshopdb.dbd/.dbs`, compressed). Tables: Accolades, Achievements, cheerleaders,
  gamemodes, trailer, concept, media, codes (has `password`), CashBonus. Every table
  has columns `id`, `name`, `unlockflag` (int), `description`, `summary`.
- The game reads them through a static array of 111 cached "field" objects at
  `0x828BE6B0`, 100 bytes each: +0x00 = 0xFFFFFFFF (cache marker), +0x1C db name,
  +0x20 SQL text, +0x24 column name. Indexes of interest: 84-87 gamemodes
  (name, description, unlockflag=86, summary), 88-91 concept (unlockflag=90),
  100-104 codes (unlockflag=102, password=103). Array filled by static init
  (`sub_827FAC28` copies the template); its address is also stored in a pointer
  table built by `sub_82381820` (table at 0x82996CD0, slot +4892).
- No direct code references to the individual objects were found (lis/addi scans
  of default.bin and of the generated C++); access is likely base + index*100
  through that pointer table or through the engine's virtual calls.
- Database engine: SQL tokenizer `sub_82478C68` (r3 query object, r4 SQL text),
  called only from two printf-style query functions `sub_8246BE48` /
  `sub_8246BF98` (called indirectly, vtable). Engine class names (debug memory
  tags): cQueryTable, cRecord, Table, Index, FieldSchema, TableSchema, Database,
  Int8Field, Int16Field, Int32Field...
- Debug "Game Codes" options (Unlock All Unlockables id 0xB6, Unlock All Movies
  0xB7) exist only as data; nothing in retail reads them.
- TD code effects are the "Powerups" debug table (BigFeetz, ChimpMode,
  UnlockFantasyStadiums, ...).
- The unlock pop-up ("New Touchdown Code:", "Concept Art:", "Extra Unlocked:") is
  inside the large UI function `sub_823EFA88`.

## Logging run 1 (2026-11-28 10:21, user opened TD codes, concepts, bonus modes + one more)
Hook on `sub_82478C68` with env `REX_BLITZ_DBLOG=1` (blitz_hooks.cpp, uncommitted):
only 3 parser calls in the whole session, all from the two printf-style query
functions; the SQL text printed empty because the logger rejected stack addresses
(fixed: guest stacks are at 0x70000000). So the shop menus do not re-parse SQL;
they use cached/compiled queries.

## Next ideas (in order)
1. Runtime dump of field objects 84-104 (hex, every 2 s when changed) while the
   user opens the menus: shows what the cache holds (query table / record pointers)
   and when it is filled; then hook whatever writes it.
2. Find the cached-field getter: a function that takes an index (84-110) or the
   object address and reads +0x1C/+0x20/+0x24; candidates from
   `tools/find_field_getter.py` are too many. Checked: the only functions loading
   the constants 86/90/102 together (`sub_823607C0`, `sub_82360E00`) build a
   name -> number table for the challenges (strings near `Challenges\ConceptGrace`),
   not field indexes - a false lead.
3. Player side: the earned flags are probably in `playerdb` (or the save); a
   before/after diff of the save after earning one item gives the storage.
Tools: `tools/find_refs.py`, `tools/gen_refs.py` (--loose), `tools/find_field_getter.py`.

## Logging run 2 (2026-11-28 12:57, field-cache dump + fixed SQL logger; user opened TD codes, concepts, bonus modes)
- The 111 field objects at 0x828BE6B0 never changed during 2 minutes of menus: they are a static
  column-descriptor table (cache marker 0xFFFFFFFF, +0x1C db, +0x20 table, +0x24 column), not a
  result cache. Dead end. (Run 2a crashed because the dump followed a heap pointer into an unmapped
  page; fixed with a VirtualQuery check.)
- SQL text now logs: every shop table is read ONCE at load, right after Start, by one caller:
  `SELECT * FROM gamemodes / concept / media / cheerleaders / codes / trailer`, through
  sub_8246BF98 (caller 8246BEA8), called from 0x823E59B0, query object 0x44A04090. Opening the
  menus later runs no queries. So the game copies the rows into its own structures at load.
- Next: read the loader around 0x823E59B0 (static) to find where each row's unlockflag is stored,
  then find the code that compares it with the player's earned flags (likely profile/save).

## Static read 2026-11-28 13:00 (loader and column reader)
- CORRECTION: the query descriptor table starts at 0x828BE088 (126 entries x 100 bytes: +4 db name,
  +8 SQL, +12 column-name list, 0-terminated; +76.. parameter ids, -1 terminated). The earlier base
  0x828BE6B0 was misaligned, so the old indexes (86/90/102) were wrong. Unlockflag columns:
  102 gamemodes, 106 concept, 110 media, 114 cheerleaders, 118 codes (119 = password), 123 trailer.
- sub_823E5558 (shop/db init) runs every descriptor's query once (db->vf28(name), ->vf44(SQL),
  ->vf64) and keeps nothing: it only primes the engine's compiled-query cache.
- sub_823E9B98(this, index, out) = column reader: resolves the descriptor's parameters through
  this->vf24, runs the query (db->vf44, printf-style), then sub_823E7948(result, columns, out).
  Its only direct caller is the UI data function sub_823EFA88 (0x823F0xxx area, r21 = index).
- sub_823E7948 returns (columns << 16) | rows and stores at *out an array of UTF-16BE strings,
  rows x columns (result->vf16 = row count, ->vf100(row) record, record->vf28(col) field,
  field->vf80 = text).
- Runtime logger added (REX_BLITZ_DBLOG=1): "dblog: column read index" per index/caller and
  "dblog: column name|unlockflag|password" with the row values.

## Runs 3-4 (2026-11-28 13:03 / 13:09) and the pop-up code
- Column reader sub_823E9B98 / sub_823E7948: never called while the user opened TD codes,
  concepts, bonus modes and a 4th extras screen. Query entry points sub_8246BE48/BF98: only the
  startup queries (shop tables from 0x823E59B0, playbook/plays from 0x823C93A8/823CF03C). So the
  extras menus read no database at all after startup: the lock state comes from game memory.
- Unlock pop-up (sub_823EFA88, ~0x823F0378 and ~0x823F06D0): walks a list via sub_8241D4F8; each
  entry r30: +0 == 3, +4 == 0, +20 -> obj, obj+12 -> reward record with +244 reward type
  (1/2/3 -> strings at base+10172/10180 "Concept Art:"/10196 "Extra Unlocked:"; 15 -> "New
  Touchdown Code:" via sub_823F5D10) and +255 a byte compared with 0. databases.of has a
  reward-type table (TrewardTypes_CheatCode). So earned unlocks are probably "reward" records.
- Next: find where reward records live and what marks one earned (runtime dump of the list
  sub_8241D4F8 walks), or a save diff after earning one unlock.

## Run 5 (2026-11-28 13:20, reward-slot dump) - FOUND the unlock state
- Profile object of player 0 = [0x829BA184] (0x44D5FB00 this run), 12740 bytes. 353 slots of 28
  bytes from +8 (sub_8241D510(profile, index) returns the slot pointer, index < 353). Slot: +0 state,
  +4 flag, +8 vtable 0x820622F8, +20 -> obj, obj+12 -> reward record (+64 name, +244 type), +24 ->
  profile. 57 slots have no record.
- States in the user's save: FFFFFFFF/FFFFFFFF 334 (locked), 3/0 10 (unlocked: confirmed by the
  user for Beer Chug and Butterfingaz), 1/1 8 (Bone Crushers + 7 type-10 items), 2/1 1 (Bedroom
  Concept). 1/1 and 2/1 meaning still open.
- Types: 0 bonus modes (6), 1 media/trailers (45), 2 concept art (48), 6 (18), 10 (50: Alpha Dog,
  Hollywood, Floater...), 11 (9), 12 (66), 13 (10), 14 challenges (19, "Proving Your Worth"),
  15 TD codes (25).
- sub_8241D510 has 22 call sites in 21 functions (6 in the UI data function sub_823EFA88).
- Hook plan: answer state 3/0 to the menu READ callers only (shadow slot copy in guest memory,
  SystemHeapAlloc), per type group behind settings; never write the real slots, so saves keep the
  real values. Next: classify the 22 callers (read vs write/earn/save), then build and test.
