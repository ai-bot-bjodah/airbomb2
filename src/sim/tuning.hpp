// SPDX-License-Identifier: MIT
// Every gameplay number lives here. Units: arena units, seconds, radians.
#pragma once

namespace sim::tune {

constexpr float kDt = 1.0f / 60.0f;

constexpr float kShipScale = 0.85f; // of the hull shapes in ship.cpp, which are 40 units long
constexpr float kShipLength = 40 * kShipScale;

// Flight
constexpr float kThrustAccel = 260;     // intact ship
constexpr float kReverseAccel = 115;     // straight back, whichever way the ship is moving
constexpr float kReverseCap = 120;       // they fade out towards this speed backwards
constexpr float kReverseWorn = 0.4f;     // share left without the fore thrusters
constexpr float kLinearDamping = 0.12f; // per second
constexpr float kSpeedCap = 200;        // drag rises smoothly above this
constexpr float kOverspeedDrag = 5;     // per second, on the excess only
constexpr float kBoostAccel = 430;
constexpr float kBoostCap = 350;
constexpr float kBoostTime = 0.7f;
constexpr float kBoostCooldown = 3.0f;
constexpr float kTurnRate = 3.1f;       // full steering
constexpr float kTurnResponse = 9;     // per second
constexpr float kTurnAccel = 24;
constexpr float kSteerBase = 0.34f;     // left when both steering thrusters are gone
// A ship leans on the wing opposite to the turn's inside: without its left wing it cannot turn right.
constexpr float kSteerNoTip = 0.55f;    // share left towards that side when only the outer wing is gone
constexpr float kSteerNoWings = 0.4f;   // and towards both when neither wing is left: jets alone
constexpr float kPullResidual = 0.46f;  // share of lopsided thrust the trim cannot cancel
constexpr float kPullOneEngine = 1.05f; // the same with one engine gone: takes about a quarter of the steering to hold a line

// Cannon
constexpr float kBulletSpeed = 520, kBulletLife = 0.58f, kBulletDamage = 1.0f;
constexpr int kBurstShots = 6;         // one trigger pull; holding it repeats after the pause
constexpr float kBurstPause = 0.6f;
constexpr float kCannonInterval = 0.04f, kCannonSpread = 0.022f, kBrokenNoseSpread = 0.16f;
constexpr float kHeatPerShot = 0.075f, kHeatCooling = 0.38f, kHeatRestart = 0.35f;
constexpr int kMaxGuns = 4;            // each ammo pack adds one, side by side; they are lost with the ship
constexpr float kGunFan = 0.025f;      // angle between neighbours: all hit up close, one or two far away
constexpr float kHeatPerGun = 0.2f;    // extra heat for every gun after the first, relative to one gun

// Missiles: the long-range weapon, only a little faster than a ship at full thrust.
// Holding the button with an enemy in the cone builds a lock and launches a homing missile when it
// completes. Letting go within kMissileTap fires straight ahead; letting go later cancels.
constexpr float kMissileTap = 0.25f;
constexpr int kMissilesPerPylon = 2;
constexpr float kMissileReload = 12;     // per surviving pylon
constexpr float kMissileInterval = 0.45f;
constexpr float kMissileKick = 60, kMissileAccel = 420, kMissileSpeed = 280;
constexpr float kMissileTurn = 2.4f, kMissileNav = 4, kMissileLife = 6.0f, kMissileArm = 0.12f;
constexpr float kMissileDamage = 6, kMissileBlast = 34, kMissileBlastDamage = 5;
constexpr float kLockCone = 0.436f;     // 25 degrees to either side
constexpr float kLockRange = 1090, kLockTime = 0.9f, kLockDecay = 0.8f, kBrokenNoseLock = 2.2f;

// Mines and flares
constexpr int kMaxMines = 2, kMaxFlares = 3;
constexpr float kMineReload = 16, kFlareReload = 12, kMineInterval = 0.5f, kFlareInterval = 0.5f;
// A mine is a time bomb: nothing but the fuse sets it off. Dropped at full speed right beside a
// ship at rest, it leaves the bomber just enough time to get clear, while the victim gets out only
// by boosting. tests/sim_tests.cpp holds fuse, blast and flight numbers to that.
constexpr float kMineFuse = 1.2f, kMineBlast = 230, kMineDamage = 30, kMineCarry = 0.12f; // carry: share of ship speed kept
constexpr float kFlareLife = 2.4f, kFlareRange = 260, kFlareChance = 0.7f;

// Damage
constexpr float kSmokeBelow = 0.5f, kBurnBelow = 0.25f;
constexpr float kIgniteChance = 0.35f, kBurnDamage = 0.32f, kBurnSpread = 0.05f, kBurnOut = 0.14f;
constexpr float kCookOff = 0.12f;       // per second, burning pylon with missiles left
constexpr float kRamFree = 45, kRamDamage = 0.028f, kContactCooldown = 0.2f;
constexpr float kDebrisLife = 10;
// With less than this share of its health left, a ship is a wreck: its core melts down within about
// 20 seconds and takes the rest with it, unless a repair pack brings it back above the line.
constexpr float kCriticalHull = 0.24f, kMeltdown = 0.55f; // core health lost per second
constexpr float kMeltdownBlast = 85, kMeltdownDamage = 8;

// Comets
constexpr float kCometRadius = 38;      // whole; pieces keep whatever size the seams give them
constexpr float kCometHpPerArea = 0.0085f;
constexpr float kCometFadeIn = 2.0f, kCometGap = 1.2f;
constexpr float kRockDust = 12;         // rocks smaller than this crumble instead of breaking
constexpr float kRockSpread = 1.5f;     // how fast pieces drift apart, per second, relative to their distance
constexpr float kFamilyPeace = 1.2f;    // pieces of one rock do not collide for this long

constexpr float kBulletMass = 0.4f, kMissileMass = 3; // hits push rocks, and turn them when off-centre
constexpr float kRockMaxSpin = 5;

// Rocks that run into each other hard enough crack or break. The heavier one suffers less.
constexpr float kRockBump = 60, kRockCrack = 0.085f; // closing speed that does no harm; damage per unit above it

// Meteors: rock instead of ice. Tougher, heavier, no tail; they cross the arena rather than circle it.
constexpr float kMeteorRadius = 27, kMeteorToughness = 1.6f, kMeteorDensity = 1.8f; // factors relative to comets
constexpr float kMeteorSpeedMin = 70, kMeteorSpeedMax = 150;
constexpr float kMeteorFastShare = 0.12f, kMeteorFastMin = 190, kMeteorFastMax = 300; // the odd one is much faster

// New rocks only appear where nobody who coasts on or stays put would be hit for this long after
// they turn solid (or after the round starts), with this much room to spare.
constexpr float kRockWarning = 2.0f, kRockBerth = 30;

// Packs dropped by destroyed comets and meteors: chance by size (small, medium, large)
constexpr float kDropChance[3] = {0.22f, 0.20f, 0.16f};
constexpr float kPackLife = 14, kPackReach = 12, kPackRepair = 0.5f; // share of full health
constexpr float kShield = 0.5f, kShieldFrom = 0.95f; // a repair pack taken by a ship at least this healthy adds a shield worth so much of its health

// Special weapons: rare, one at a time, used up by one shot.
constexpr float kSpecialChance = 0.05f, kSpecialLife = 18; // per rock shot to pieces; seconds it floats about
constexpr int kEmpShare = 2; // an EMP is this many times as common as each of the others
// Singularity: a seed flies ahead, then opens into a black hole for a while. Close in, only a boost gets away.
constexpr float kSeedSpeed = 330, kSeedFuse = 0.9f;
constexpr float kWellTime = 4, kWellRise = 0.4f, kWellMu = 2.4e6f, kWellRadius = 17, kWellReach = 330;
constexpr int kMaxWells = 8;
// Lance: charges in plain sight while the ship turns slowly, then cuts through everything in line.
constexpr float kLanceCharge = 1.0f, kLanceTurn = 0.35f, kLanceReach = 900, kLanceWidth = 4;
constexpr float kLanceDamage = 9, kLanceRock = 40, kLanceKick = 60; // per part it touches: only a sound core survives it
// Comet tamer: grips the nearest big rock and hurls it at whatever is ahead.
constexpr float kGripReach = 600, kGripTime = 0.5f, kGripRock = 20, kGripCone = 0.3f;
constexpr float kThrowSpeed = 420, kThrowTime = 2.5f; // for so long it spares its thrower, who gets the credit
constexpr float kThrowBlast = 60, kThrowDamage = 14; // where it strikes a ship
// EMP: no damage, but engines, boosters and seekers are dead for a while.
constexpr float kEmpReach = 340, kEmpTime = 2;

// Arena centre. Gravity is mu / r^2, faded to zero at kGravityReach so it stays continuous
// across the wrapped edges.
constexpr float kGravityReach = 400;
constexpr float kCometMu = 1.5e6f;      // what comets orbit when the centre is empty
constexpr float kStarMu = 0.9e6f, kStarRadius = 44;
constexpr float kTwinMu = 0.52e6f, kTwinRadius = 27, kTwinOrbit = 95, kTwinRate = 0.42f;
constexpr float kHoleMu = 1.9e6f, kHoleRadius = 31;
// A black hole pulls harder on the near side of a rock than on the far side. Once that difference in
// acceleration passes kTide, cracks open fast; big rocks give way further out than small ones.
constexpr float kTide = 95, kTideDamage = 3.5f; // share of toughness lost per second at the threshold
constexpr float kHeatZone = 2.0f, kHeatDamage = 1.3f; // multiple of radius; per second and module

// Edges, when they are walls: share of the speed kept by whatever bounces off
constexpr float kWallBounce = 0.8f;

// Match
constexpr float kIntroTime = 1.5f, kRoundOverTime = 3.0f, kRoundLimit = 150, kRespawnTime = 3;

} // namespace sim::tune
