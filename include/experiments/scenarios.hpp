#pragma once

#include "genetics/random_generator.hpp"
#include "persistence/snapshot.hpp"

#include <cstdint>
#include <vector>

// A broad kind of terrain a map cell can belong to, each favoring a different resource (or
// neither, for Wasteland) -- "real geography" instead of every cell having an independent, equal
// chance of being a spring. Purely a world-generation concept: once the world is built, a cell is
// just an Environment like any other, and nothing downstream (Simulation, World, the VM) knows
// biomes exist.
enum class Biome : std::uint8_t {
    LightPlains,     // mostly light springs, little chemical energy
    ChemicalFields,   // mostly chemical springs, little light energy
    Wasteland,       // barren: cells hold no energy at all, so these regions stay empty
    Transitional      // a middle ground between the other three
};

// Assigns every cell of a width x height map to the nearest of a handful of scattered biome
// seeds (a simple Voronoi partition: each cell joins whichever seed is closest), so same-biome
// cells naturally cluster into one or a few contiguous regions instead of being speckled
// uniformly at random. Seeds are placed one per slot of an even grid spanning the whole map (each
// slot's biome picked by shuffling, position jittered a little within the slot) rather than
// fully at random, so regions come out comparably sized and spread across the whole map instead
// of sometimes clustering together by chance -- important here because, unlike most of this
// project, the result is meant to be told apart by eye (see docs/tuning-presets.md). Deterministic
// for a given `random` and covers every cell exactly once. Exposed (rather than kept file-private)
// so it can be unit-tested directly.
std::vector<Biome> assign_biomes(std::uint16_t width, std::uint16_t height, RandomGenerator& random);

// Seed for make_demo_snapshot()'s world generation (biome layout and spring placement). Fixed
// rather than time-based so every boot/reseed regenerates the exact same map -- including the
// firmware's web view, which recomputes the biome layout independently from just the world size
// (see simulation_task.cpp) rather than threading it through the snapshot format.
inline constexpr std::uint64_t DemoWorldSeed = 42;

// The scenario of the viewer and of the command line tool: a map of biome regions, each with its own
// mix of light/chemical springs (both also drop into random cells over time), and up to 24 organisms
// of six strategies (forager, wanderer, chemical farmer, hunter, parasite). Mutations include
// insertions and deletions of instructions. The result is the state at tick 0, with the lineage
// records of the founders. Seasons are enabled (see SeasonCycle): resource regeneration ramps up
// and down over a four-season cycle instead of staying constant forever.
//
// width/height size the world and max_population caps the simulation's population (and, if lower
// than 24, also the number of founders, so startup never exceeds the cap). The defaults (36x22)
// give a population of a few hundred organisms room to spread across two independent resources
// without most cells being empty or crowded, and enough room for the four biomes (see
// assign_biomes) to each form a clearly readable region rather than a scattering of small
// patches -- comfortable enough for a simulation meant to run unattended for a long time (see
// docs/esp32-autonomy.md).
Snapshot make_demo_snapshot(
    std::uint16_t width = 36,
    std::uint16_t height = 22,
    std::uint32_t max_population = 100
);

