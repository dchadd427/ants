#pragma once

// Shared coordinate and zone contract for assets/tutorial/TUTORIAL.LVL.
// Used by tools/gen_tutorial_map.cpp (map generator), TutorialDirector (runtime),
// and tests/test_sim/test_tutorial_hooks.cpp so map coordinates never drift.

#include <array>
#include <cstdint>

namespace ants::tutorial_map {

struct TilePos {
    int32_t x{0};
    int32_t y{0};

    constexpr bool operator==(const TilePos& o) const noexcept { return x == o.x && y == o.y; }
    constexpr bool operator!=(const TilePos& o) const noexcept { return !(*this == o); }
};

struct TileRect {
    int32_t x0{0};
    int32_t y0{0};
    int32_t x1{0}; // inclusive
    int32_t y1{0}; // inclusive

    constexpr bool contains(TilePos p) const noexcept {
        return p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1;
    }
};

// Map metadata and match setup
inline constexpr const char* kMapRelativePath = "assets/tutorial/TUTORIAL.LVL";
inline constexpr const char* kMapDescription  = "Ants 3D Training Grounds";
inline constexpr uint32_t    kWidth           = 56;
inline constexpr uint32_t    kHeight          = 44;
inline constexpr uint8_t     kPlayerTeam      = 0;    // Green
inline constexpr uint8_t     kEnemyTeam       = 1;    // Red
inline constexpr uint8_t     kBlueTeam        = 2;    // Blue (Adv 3 Guiding Race rival)
inline constexpr uint8_t     kRosterMask      = 0x07; // Green + Red + Blue active (Black stripped)
inline constexpr uint16_t    kDefaultMinutes  = 60;
inline constexpr uint16_t    kStartingEggs    = 6;

// Layer-1 terrain tile IDs (ants.chd Table 4)
inline constexpr uint16_t kTileGrass = 485; // g01a
inline constexpr uint16_t kTileMud   = 439; // M01a (slow walk for generous mid-step click windows)
inline constexpr uint16_t kTileWater = 476; // w01a (deep drownable water)

// Layer-2 prop / object tile IDs (ants.chd Table 4)
inline constexpr uint16_t kTileRockSmall   = 302; // smlrock1 (1x1 solid wall rock)
inline constexpr uint16_t kTileFireWall    = 134; // wallup04
inline constexpr uint16_t kTileRedBomb     = 129; // redbomb (original pre-placed Red bomb)
inline constexpr uint16_t kTilePuCombat    = 62;  // Power-up: Combat (ant_type = 4)
inline constexpr uint16_t kTilePuThief     = 63;  // Power-up: Thief  (ant_type = 3)
inline constexpr uint16_t kTilePuBomber    = 64;  // Power-up: Bomber (ant_type = 1)
inline constexpr uint16_t kTilePuSwimmer   = 65;  // Power-up: Swimmer(ant_type = 5)
inline constexpr uint16_t kTilePuFire      = 66;  // Power-up: Fire   (ant_type = 2)

// Power-up type codes matching ants::sim::AntType / Grid::place_powerup
inline constexpr uint8_t kPuTypeBomber  = 1;
inline constexpr uint8_t kPuTypeFire    = 2;
inline constexpr uint8_t kPuTypeThief   = 3;
inline constexpr uint8_t kPuTypeCombat  = 4;
inline constexpr uint8_t kPuTypeSwimmer = 5;

// Block 2 food pile (Pretzel: 2x2 footprint {(-1,-1),(0,-1),(-1,0),(0,0)} relative to anchor)
inline constexpr uint16_t kTileFoodPretzel1 = 264;
inline constexpr uint16_t kTileFoodPretzel2 = 265;
inline constexpr uint16_t kTileFoodPretzel3 = 266;
inline constexpr uint16_t kFoodUnits        = 30;
inline constexpr uint16_t kFoodPointsPerUnit = 50; // 4 hauls = 200 pts -> hatch 1 egg

// Anthill origins (top-left of 4x4 mound; entrance = origin + (1,1), bottlecap = origin + (3,2))
inline constexpr TilePos kGreenHillOrigin    { 4,  4};
inline constexpr TilePos kGreenHillEntrance  { 5,  5};
inline constexpr TilePos kGreenHillExit      { 8,  8};

inline constexpr TilePos kRedHillOrigin      {38, 16};
inline constexpr TilePos kRedHillEntrance    {39, 17};
inline constexpr TilePos kRedHillBottlecap   {41, 18}; // Thief raid tile

// Active Blue Anthill (9 rows South of Green Hill for Adv 3 Side-by-Side Guiding Race)
inline constexpr TilePos kBlueHillOrigin     { 4, 13};
inline constexpr TilePos kBlueHillEntrance   { 5, 14};

// Inactive Black corner hill kept in TUTORIAL.LVL for 4-team map checker cleanliness,
// automatically stripped by LevelData::for_roster(kRosterMask).
inline constexpr TilePos kBlackHillOrigin    {51, 39};
inline constexpr TilePos kBlackStartSpawn    {50, 42};

// Walled Red & Blue anchor workers in NE corner so teams 1 & 2 stay alive forever (prevents premature GameOver)
inline constexpr TilePos  kRedAnchorSpawn    {46,  2};
inline constexpr TileRect kRedAnchorWallRect {45,  1, 47,  3};
inline constexpr TilePos  kBlueAnchorSpawn   {49,  2};
inline constexpr TileRect kBlueAnchorWallRect{48,  1, 50,  3};
inline constexpr TilePos  kBlueStartSpawn    = kBlueAnchorSpawn;

// -----------------------------------------------------------------------------
// Zone 1: NW Meadow Yard — Lesson 1 (Select, Move, Multi-Select) & Lesson 2 (Harvest & Hatch)
// -----------------------------------------------------------------------------
inline constexpr TilePos kLesson1WorkerStart   { 8,  9}; // Green Block-1 start spawn
inline constexpr TilePos kLesson1MoveWaypoint  {12,  9};
inline constexpr int32_t kLesson1WaypointRadius = 1;
inline constexpr std::array<TilePos, 3> kLesson1SquadSpawns {{
    TilePos{7, 11}, TilePos{8, 11}, TilePos{9, 11}
}};
inline constexpr TilePos kLesson1SquadRally    {13, 12};
inline constexpr int32_t kLesson1RallyRadius   = 2;
inline constexpr TilePos kLesson1CameraCenter  { 9,  8};

inline constexpr TilePos kLesson2FoodAnchor    {15,  6}; // Occupies (14..15, 5..6) — spacious ~9-tile run from Green Hill (5,5)
inline constexpr int32_t kLesson2TargetScore   = 200;
inline constexpr TilePos kLesson2CameraCenter  {10,  7};
inline constexpr TilePos kBasicHealAntSpawn    {10,  8}; // Lesson 2c: open dry grass near Green Anthill (5,5) for 1-HP auto-return & heal

// -----------------------------------------------------------------------------
// Zone 2: North Power-Up Causeway & Unreachable Island — Lesson 3 (Pickup, Walk-Over, Stand-On)
// -----------------------------------------------------------------------------
inline constexpr TileRect kZone2PondRect           {21,  2, 29, 12};

// 3a: Pick Up a Power-Up
inline constexpr TilePos kLesson3aWorkerSpawn      {17, 10};
inline constexpr TilePos kLesson3aPowerupTile      {19, 10}; // Combat PU (62)

// 3b: Walk Over Power-Ups without morphing (Mud causeway surrounded by water -> landing peninsula)
inline constexpr TilePos kLesson3bApproachSpawn    {20,  8}; // Mud tile for 450+ ms click window
inline constexpr std::array<TilePos, 3> kLesson3bCausewayTiles {{
    TilePos{21, 8}, TilePos{22, 8}, TilePos{23, 8}           // Mud + Bomber(64), Swimmer(65), Fire(66)
}};
inline constexpr std::array<uint16_t, 3> kLesson3bCausewayTileIds {{
    kTilePuBomber, kTilePuSwimmer, kTilePuFire
}};
inline constexpr std::array<uint8_t, 3> kLesson3bCausewayPuTypes {{
    kPuTypeBomber, kPuTypeSwimmer, kPuTypeFire
}};
inline constexpr TileRect kLesson3bLandingPeninsula {24,  7, 26,  9};
inline constexpr TilePos  kLesson3bFarSideBeacon    {25,  8};
inline constexpr int32_t  kLesson3bBeaconRadius     = 1;

// 3c: Stand On a Power-Up ("Can't go there." cancel onto unreachable island)
inline constexpr TilePos  kLesson3cApproachSpawn    {18,  5}; // Mud tile for 450+ ms click window
inline constexpr TilePos  kLesson3cPowerupTile      {19,  5}; // Mud + Thief PU (63)
inline constexpr TileRect kLesson3cUnreachableIsland{25,  4, 26,  4}; // Surrounded by >=2 tiles of water
inline constexpr TilePos  kLesson3cIslandTarget     {25,  4};
inline constexpr TilePos  kLesson3CameraCenter      {22,  7};

// -----------------------------------------------------------------------------
// Zone 3: NE Waterfront Combat Pier — Lesson 4a (1-Punch 4-Tile Launch -> Drown KO)
// -----------------------------------------------------------------------------
inline constexpr TileRect kZone3LakeRect         {34,  4, 46, 12};
inline constexpr TileRect kZone3PierRect         {32,  7, 39,  7}; // 1-tile-wide pier jutting East (tip at {39,7})
inline constexpr TilePos  kLesson4CombatSpawn    {32,  7}; // Distance 4 West -> no premature auto-engage
inline constexpr TilePos  kLesson4EnemySpawn     {36,  7}; // 3 dry pier tiles to water -> 1 punch: (36,7) +4 -> (40,7) splash KO
inline constexpr TilePos  kLesson4WaterSplashTile{40,  7};
inline constexpr TilePos  kLesson4CameraCenter   {37,  7};

// -----------------------------------------------------------------------------
// Basic 4b: Central Dry Meadow — Kill 2-HP Food Carrier & Retrieve Dropped Lunchbox
// -----------------------------------------------------------------------------
inline constexpr TileRect kLesson4bArenaRect         {17, 14, 27, 22}; // >=4 dry grass tiles in all 8 dirs around Red
inline constexpr TilePos  kLesson4bCombatSpawn       {18, 18};         // Distance 4 West -> no premature auto-engage
inline constexpr TilePos  kLesson4bEnemyCarrierSpawn {22, 18};         // 2-HP Red Worker holding 50-pt lunchbox
inline constexpr int32_t  kLesson4bEnemyHp           = 2;
inline constexpr int32_t  kLesson4bLunchboxPoints    = 50;
inline constexpr TilePos  kLesson4bCameraCenter      {21, 18};

// -----------------------------------------------------------------------------
// Zone 4: SW Demolition Yard — Lesson 5 (Plant, Defuse, Multi-Tile Paint)
// -----------------------------------------------------------------------------
inline constexpr TileRect kZone4ArenaRect       { 3, 21, 15, 29};
inline constexpr TilePos  kLesson5BomberSpawn   { 6, 25};
inline constexpr TilePos  kLesson5PlantTarget   { 9, 25};
inline constexpr TilePos  kLesson5DefuseTarget  {12, 25}; // Pre-placed Red enemy bomb (129)
inline constexpr TilePos  kLesson5SelfBombSpawn { 7, 25}; // Open grass West for 4-tile backward blast jump
inline constexpr TilePos  kLesson5SelfBombTarget{ 9, 25};
inline constexpr std::array<TilePos, 4> kLesson5PaintTargets {{
    TilePos{8, 23}, TilePos{9, 23}, TilePos{8, 24}, TilePos{9, 24} // 2x2 open grass pad for Right-Drag / Shift-Box paint
}};
inline constexpr int32_t  kLesson5PaintMinBombs = 3;
inline constexpr TilePos  kLesson5CameraCenter  { 9, 25};

// -----------------------------------------------------------------------------
// Zone 5: South Ember Ridge — Lesson 6 (Fire Ant Ignite, Extinguish & Multi-Tile Paint)
// -----------------------------------------------------------------------------
inline constexpr TileRect kZone5ArenaRect          {16, 21, 29, 29};
inline constexpr TilePos  kLesson6FireSpawn        {19, 25};
inline constexpr TilePos  kLesson6IgniteTarget     {22, 25};
inline constexpr TilePos  kLesson6ExtinguishTarget {25, 25}; // Pre-lit Fire wall (134)
inline constexpr std::array<TilePos, 3> kLesson6PaintTargets {{
    TilePos{21, 23}, TilePos{22, 23}, TilePos{23, 23}        // 3-tile horizontal firewall line for Right-Drag / modifier paint
}};
inline constexpr int32_t  kLesson6PaintMinFires    = 3;
inline constexpr TilePos  kLesson6CameraCenter     {22, 25};

// -----------------------------------------------------------------------------
// Zone 6: SE Pond Island Rescue — Lesson 7 (Swimmer Swim, Bridge, Rescue, Demolish & Multi-Tile Paint)
// -----------------------------------------------------------------------------
inline constexpr TileRect kZone6PondRect        {34, 23, 41, 30}; // 8x8 water pond
inline constexpr TileRect kZone6IslandRect      {35, 25, 37, 27}; // 3x3 grass island (1-tile West gap at x=34)
inline constexpr TilePos  kLesson7SwimmerSpawn  {42, 26}; // East mainland bank
inline constexpr TilePos  kLesson7SwimTarget    {36, 26}; // Center of island
inline constexpr int32_t  kLesson7SwimRadius    = 1;
inline constexpr std::array<TilePos, 2> kLesson7StrandedSpawns {{
    TilePos{36, 25}, TilePos{36, 27}                      // 2 stranded Green Workers on island
}};
inline constexpr TilePos  kLesson7BridgeTarget  {34, 26}; // 1-tile West water channel -> West mainland (33, 26)
inline constexpr std::array<TilePos, 2> kLesson7PaintTargets {{
    TilePos{36, 24}, TilePos{36, 23}                      // 2-tile North water channel -> North mainland (36, 22)
}};
inline constexpr int32_t  kLesson7PaintMinBridges = 2;
inline constexpr TilePos  kLesson7RescueBeacon  {31, 26}; // West mainland rally beacon (x <= 33)
inline constexpr int32_t  kLesson7RescueRadius  = 2;
inline constexpr TilePos  kLesson7CameraCenter  {37, 26};

// -----------------------------------------------------------------------------
// Zone 7: East Red Stronghold — Lesson 8 (Thief Raid & Return Heist)
// -----------------------------------------------------------------------------
inline constexpr TilePos  kLesson8ThiefSpawn    {33, 18};
inline constexpr TilePos  kLesson8RaidTarget    = kRedHillBottlecap;
inline constexpr TilePos  kLesson8ReturnTarget  = kGreenHillEntrance;
inline constexpr int32_t  kLesson8EnemyScore    = 200; // Ensures Red has >= 50 pts to steal
inline constexpr int32_t  kLesson8StealAmount   = 50;
inline constexpr TilePos  kLesson8CameraCenter  {36, 17};

// -----------------------------------------------------------------------------
// Basic 9: Teammate Pings (Danger, Assistance, Attack) — Central Meadow w/ Blue Ally
// -----------------------------------------------------------------------------
inline constexpr TilePos  kLesson9CameraCenter      {21, 17};
inline constexpr float    kLesson9PingRadiusTiles   = 5.5f;   // Generous acceptance radius in tiles
// Step 1 (Danger): Allied Blue Worker near Blue Pretzel; Red Combat Ant approaches from East
inline constexpr TilePos  kLesson9AllyWorkerSpawn   {18, 16};
inline constexpr TilePos  kLesson9AllyRetreatTile   {10, 15};
inline constexpr TilePos  kLesson9DangerEnemySpawn  {26, 16};
inline constexpr TilePos  kLesson9DangerThreatTile  {22, 16}; // 4 tiles East of Blue Worker (outside 3-tile auto-engage)
inline constexpr TilePos  kLesson9ObserverSpawn     {19, 19};
// Step 2 (Assistance): Red Worker pressures player's Green Worker; Allied Blue Combat Ant stands nearby
inline constexpr TilePos  kLesson9HelpPlayerSpawn   {20, 17};
inline constexpr TilePos  kLesson9HelpEnemySpawn    {24, 17};
inline constexpr TilePos  kLesson9HelpApproachTile  {21, 17};
inline constexpr TilePos  kLesson9AllyCombatSpawn   {17, 20}; // Outside auto-engage range until pinged
// Step 3 (Attack): Player & Allied Blue Combat Ants coordinate on Red Combat Ant target
inline constexpr TilePos  kLesson9AttackPlayerSpawn {18, 17};
inline constexpr TilePos  kLesson9AttackAllySpawn   {18, 19};
inline constexpr TilePos  kLesson9AttackEnemySpawn  {25, 18};

// -----------------------------------------------------------------------------
// Free Play Sandbox — Central Meadow Spawn Points
// -----------------------------------------------------------------------------
inline constexpr TilePos  kSandboxPlayerSpawn   {10, 19}; // All 6 classes spawn on open grass (8..12, 18..20), clear of Blue Pretzel (y<=15)
inline constexpr TilePos  kSandboxEnemySpawn    {15, 19};
inline constexpr TilePos  kSandboxCameraCenter  {12, 18};

// -----------------------------------------------------------------------------
// Advanced 3: Guiding Ants to Eat Faster — 3v3 Side-by-Side Race vs Guided Blue
// -----------------------------------------------------------------------------
inline constexpr TilePos  kAdv3EnteringWorkerSpawn { 5,  3}; // Legacy helper spawn
inline constexpr std::array<TilePos, 3> kAdv3DoorstepTiles {{
    TilePos{4, 3}, TilePos{6, 3}, TilePos{5, 2}              // Green doorstep horseshoe leaving (5,3) open as exit lane from ramp (5,4)
}};
inline constexpr std::array<TilePos, 3> kAdv3BlueDoorstepTiles {{
    TilePos{4, 12}, TilePos{6, 12}, TilePos{5, 11}           // Mirrored Blue doorstep horseshoe leaving (5,12) open for ramp (5,13)
}};
inline constexpr TilePos  kAdv3WaitingRingTile     { 3,  7}; // Original ANTHILLQ waiting ring (origin + (-1, 3))
inline constexpr std::array<TilePos, 3> kAdv3CarrierSpawns {{
    TilePos{9, 3}, TilePos{10, 3}, TilePos{10, 4}            // Legacy 3-carrier spawns
}};
inline constexpr TilePos  kAdv3BlueFoodAnchor      {15, 15}; // Mirrored 2x2 Pretzel (14..15, 14..15), exact (+11,+2) offset from Blue Hill (4,13)
inline constexpr std::array<TilePos, 3> kAdv3GreenSpawns {{
    TilePos{9, 5}, TilePos{10, 5}, TilePos{10, 6}
}};
inline constexpr std::array<TilePos, 3> kAdv3BlueSpawns {{
    TilePos{9, 14}, TilePos{10, 14}, TilePos{10, 15}
}};
inline constexpr int32_t  kAdv3CarrierPoints       = 50;
inline constexpr int32_t  kAdv3TargetDeposits      = 6;
inline constexpr int32_t  kAdv3RaceTargetScore     = 300;    // 6 deposits x 50 pts (2 clean round-trips per ant in 3v3)
inline constexpr int32_t  kAdv3BlueHeadStartTicks  = 10;     // Used by headless sim race comparison test
inline constexpr float    kAdv3BlueGuideCadenceSec = 0.85f;  // Calm human-beatable reaction cadence for Blue doorstep guiding
inline constexpr TilePos  kAdv3CameraCenter        {10, 10}; // Frames BOTH Green (4,4)->(15,6) and Blue (4,13)->(15,15) simultaneously

// -----------------------------------------------------------------------------
// Advanced 4: Lunchbox Duplication (Unaligned Line-Up -> Simultaneous Harvest)
// -----------------------------------------------------------------------------
inline constexpr TilePos  kAdv4LunchboxTile        {13, 10};
inline constexpr int32_t  kAdv4LunchboxPoints      = 50;
inline constexpr std::array<TilePos, 4> kAdv4StagingTiles {{
    TilePos{12, 10}, TilePos{13, 9}, TilePos{13, 11}, TilePos{14, 10}
}};
inline constexpr std::array<TilePos, 4> kAdv4WorkerSpawns {{
    TilePos{9, 10}, TilePos{7, 9}, TilePos{6, 11}, TilePos{4, 10}
}};
inline constexpr int32_t  kAdv4MinDuplicates       = 2;
inline constexpr TilePos  kAdv4CameraCenter        {10, 10};

// -----------------------------------------------------------------------------
// Advanced 5: Islands Bomb-Jump Food Round-Trip & 20% Duds (SW Water Channel)
// -----------------------------------------------------------------------------
inline constexpr TileRect kAdv5WaterRect           {11, 32, 22, 40}; // Water surrounding Food Island (>=2 tiles on all sides)
inline constexpr TileRect kAdv5MainlandRect        { 7, 34, 10, 38}; // West mainland launch shore (open path north to Green Hill)
inline constexpr TileRect kAdv5IslandRect          {13, 34, 19, 38}; // 7x5 water-locked East Food Island (exact 2-tile West gap x=11..12)
inline constexpr TilePos  kAdv5BomberSpawn         { 8, 36};
inline constexpr TilePos  kAdv5OutBombTile         { 9, 36}; // Outbound bomb pad B_out
inline constexpr TilePos  kAdv5OutLaunchShore      {10, 36}; // Launch shore S_out -> walk West onto (9,36) -> +4 East to (13,36)
inline constexpr TilePos  kAdv5IslandLandingTile   {13, 36}; // Island landing L_out & return launch shore S_ret
inline constexpr TilePos  kAdv5ReturnBombTile      {14, 36}; // Return bomb pad B_ret -> walk East onto (14,36) -> -4 West to (10,36)
inline constexpr TilePos  kAdv5IslandFoodAnchor    {17, 36}; // 2x2 Pretzel occupying (16..17, 35..36)
inline constexpr uint16_t kAdv5IslandFoodUnits     = 20;
inline constexpr TilePos  kAdv5CameraCenter        {13, 36};

// -----------------------------------------------------------------------------
// Advanced 6a: 2v1 Regular Worker Ping-Pong Volley Arena (Full 10 HP, 1-Tile Knockback)
// -----------------------------------------------------------------------------
inline constexpr TileRect kAdv6aArenaRect          {25, 32, 39, 36};
inline constexpr TilePos  kAdv6aCombatASpawn       {30, 34}; // Worker A post (adjacent West of Red)
inline constexpr TilePos  kAdv6aWorkerASpawn       = kAdv6aCombatASpawn;
inline constexpr TilePos  kAdv6aCombatAPost        {30, 34};
inline constexpr TilePos  kAdv6aRedSpawn           {31, 34}; // Full 10-HP Red Worker; A knocks +1 East -> (32,34) adj B
inline constexpr TilePos  kAdv6aRedBounceEastTile  {32, 34}; // B knocks -1 West -> (31,34) adj A
inline constexpr TilePos  kAdv6aCombatBSpawn       {33, 34}; // Worker B post (3 tiles East of A, adjacent East of bounce tile)
inline constexpr TilePos  kAdv6aWorkerBSpawn       = kAdv6aCombatBSpawn;
inline constexpr TilePos  kAdv6aCameraCenter       {31, 34};

// -----------------------------------------------------------------------------
// Advanced 6b: East-Bound Mud-Humping Chase Canal (South Channel, 2 Tiles Wide)
// -----------------------------------------------------------------------------
inline constexpr TileRect kAdv6bMudLaneRect        {25, 39, 47, 40}; // 23x2 Mud canal (439) x=25..47, y=39..40 (2 wide so A* passes Red)
inline constexpr TileRect kAdv6bNorthBorderRect    {24, 38, 47, 38}; // Water (476) north barrier
inline constexpr TileRect kAdv6bSouthBorderRect    {24, 41, 47, 41}; // Water (476) south barrier
inline constexpr TileRect kAdv6bWestCapRect        {24, 39, 24, 40}; // Water (476) west cap sealing canal (prevents A* grass detour)
inline constexpr TilePos  kAdv6bWestCapTile        {24, 39};
inline constexpr TilePos  kAdv6bCombatSpawn        {25, 39};         // Green chaser start (Thief: 100 ms idle frame-0 -> +37% mud-hump, zero auto-engage)
inline constexpr TilePos  kAdv6bChaserSpawn        = kAdv6bCombatSpawn;
inline constexpr TilePos  kAdv6bRedFleeSpawn       {27, 39};         // Fleeing Red Worker (2 tiles ahead -> 21 mud tiles runway to (48,39))
inline constexpr TilePos  kAdv6bFinishTile         {48, 39};         // Dry grass escape pad (21 mud tiles ahead of Red)
inline constexpr TilePos  kAdv6bAltClickTile       {49, 39};         // Second dry grass tile ahead for alternating clicks
inline constexpr TilePos  kAdv6bCameraCenter       {36, 39};

// -----------------------------------------------------------------------------
// Advanced 7: Firing In an Enemy's Base (8-Tile Gate Ring around Red Anthill (38,16))
// -----------------------------------------------------------------------------
inline constexpr TilePos  kAdv7FireAntSpawn        {35, 13};         // Safe dry grass NW of Red Anthill
inline constexpr std::array<TilePos, 5> kAdv7PreLitFireTiles {{
    TilePos{37, 14}, TilePos{38, 14}, TilePos{40, 14}, TilePos{41, 14}, TilePos{37, 15}
}};
inline constexpr std::array<TilePos, 3> kAdv7TargetFireTiles {{
    TilePos{39, 14}, TilePos{41, 15}, TilePos{37, 16}                // Front center, East flank, and mandatory SW diagonal corner
}};
inline constexpr std::array<TilePos, 8> kAdv7AllRingFireTiles {{
    TilePos{37, 14}, TilePos{38, 14}, TilePos{39, 14}, TilePos{40, 14},
    TilePos{41, 14}, TilePos{37, 15}, TilePos{41, 15}, TilePos{37, 16}
}};
inline constexpr TilePos  kAdv7TrappedEnemySpawn   {38, 15};         // Red Worker on Q1 inside the gate ring
inline constexpr TilePos  kAdv7CameraCenter        {39, 15};

} // namespace ants::tutorial_map
