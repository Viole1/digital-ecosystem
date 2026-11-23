#include "experiments/scenarios.hpp"

#include "experiments/strategies.hpp"
#include "genetics/random_generator.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>

std::vector<Biome> assign_biomes(std::uint16_t width, std::uint16_t height, RandomGenerator& random) {
    // Two seeds per biome: enough for each biome to usually form more than one region (so, e.g.,
    // the two Wastelands don't have to be on opposite ends of the map) while staying cheap -- 8
    // seeds means at most 8 distance checks per cell, done once at world generation, never per tick.
    constexpr int SeedsPerBiome = 2;
    constexpr std::array<Biome, 4> BiomeTypes{
        Biome::LightPlains, Biome::ChemicalFields, Biome::Wasteland, Biome::Transitional
    };
    constexpr std::size_t SeedCount = BiomeTypes.size() * SeedsPerBiome;

    // Seeds sit one per slot of a grid spanning the whole map (here 4x2, matching SeedCount),
    // nudged a little off-center, rather than purely at random: 8 independently random points can
    // easily land close together by chance, giving one biome an outsized share of the map and
    // squeezing another into a sliver too small to read as its own region. A grid guarantees each
    // seed -- and so, roughly, each biome -- gets a comparable share of the map before the jitter
    // (and the Voronoi partition's naturally wavy borders) breaks up the grid's obvious regularity.
    constexpr int SlotColumns = 4;
    constexpr int SlotRows = 2;
    static_assert(SlotColumns * SlotRows == SeedCount, "one slot per seed");

    // Which biome goes in which slot, shuffled (Fisher-Yates) so the layout still varies with
    // `random` -- only the seeds' approximate positions are fixed by the grid, not their biomes.
    std::array<Biome, SeedCount> slot_biomes{};
    std::size_t slot_index = 0;
    for (const auto biome : BiomeTypes) {
        for (int i = 0; i < SeedsPerBiome; ++i) {
            slot_biomes[slot_index++] = biome;
        }
    }
    for (std::size_t i = slot_biomes.size(); i > 1; --i) {
        const auto j = random.next_below(static_cast<std::uint32_t>(i));
        std::swap(slot_biomes[i - 1], slot_biomes[j]);
    }

    struct Seed {
        std::uint16_t x;
        std::uint16_t y;
        Biome biome;
    };
    std::vector<Seed> seeds;
    seeds.reserve(SeedCount);

    const auto slot_width = std::max<std::uint16_t>(1, static_cast<std::uint16_t>(width / SlotColumns));
    const auto slot_height = std::max<std::uint16_t>(1, static_cast<std::uint16_t>(height / SlotRows));
    slot_index = 0;
    for (int row = 0; row < SlotRows; ++row) {
        for (int col = 0; col < SlotColumns; ++col, ++slot_index) {
            // Jitter within +/-30% of the slot size around its center, so seeds don't look
            // perfectly grid-aligned, while staying safely clear of the next slot over.
            const auto center_x = static_cast<std::int32_t>(col * slot_width + slot_width / 2);
            const auto center_y = static_cast<std::int32_t>(row * slot_height + slot_height / 2);
            const auto jitter_x =
                static_cast<std::int32_t>(random.next_below(slot_width * 6 / 10 + 1)) - slot_width * 3 / 10;
            const auto jitter_y =
                static_cast<std::int32_t>(random.next_below(slot_height * 6 / 10 + 1)) - slot_height * 3 / 10;
            const auto x = std::clamp<std::int32_t>(center_x + jitter_x, 0, width - 1);
            const auto y = std::clamp<std::int32_t>(center_y + jitter_y, 0, height - 1);
            seeds.push_back(Seed{ static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y), slot_biomes[slot_index] });
        }
    }

    std::vector<Biome> biomes(static_cast<std::size_t>(width) * height);
    for (std::uint16_t y = 0; y < height; ++y) {
        for (std::uint16_t x = 0; x < width; ++x) {
            const Seed* nearest = &seeds.front();
            auto best_distance = std::numeric_limits<std::int32_t>::max();
            for (const auto& seed : seeds) {
                const std::int32_t dx = static_cast<std::int32_t>(x) - seed.x;
                const std::int32_t dy = static_cast<std::int32_t>(y) - seed.y;
                const auto distance = dx * dx + dy * dy;
                if (distance < best_distance) {
                    best_distance = distance;
                    nearest = &seed;
                }
            }
            biomes[static_cast<std::size_t>(y) * width + x] = nearest->biome;
        }
    }
    return biomes;
}

namespace {

// How likely a cell of this biome is to be a spring (out of 100) and the regeneration rate it
// gets if it is, for light and chemical independently. Transitional sits between the two rich
// biomes and the empty one, so it reads as "ordinary ground". Wasteland is barren: nothing grows
// or can be stored there, so roughly a quarter of the map (and a quarter of all random energy
// drops) is genuinely empty -- organisms that wander in simply starve unless they cross it.
struct BiomeProfile {
    std::uint32_t light_spring_percent;
    std::uint32_t light_regeneration;
    std::uint32_t chemical_spring_percent;
    std::uint32_t chemical_regeneration;
    // A barren biome has cells that cannot hold any energy at all (capacity 0), so it stays truly
    // empty -- no springs, and energy drops that land there are simply lost -- instead of merely
    // having a low spring density. Wasteland is the only one: a visible "nothing here" region.
    bool barren;
    // Water of every cell of the biome: its capacity and regeneration rate. Wasteland is a desert
    // (almost no water, only rain), plains are dry-ish, the transitional ground is a forest and
    // chemical fields are wetlands.
    std::uint32_t water_capacity;
    std::uint32_t water_regeneration;
};

const BiomeProfile& profile_for(Biome biome) {
    static constexpr std::array<BiomeProfile, 4> Profiles{ {
        /* LightPlains    */ { 22, 14, 1, 6, false, 120, 2 },
        /* ChemicalFields */ { 1, 6, 18, 12, false, 200, 4 },
        /* Wasteland      */ { 0, 0, 0, 0, true, 12, 0 },
        /* Transitional   */ { 7, 10, 5, 8, false, 200, 3 },
    } };
    return Profiles[static_cast<std::size_t>(biome)];
}

// Biome-shaped springs of light and of chemical energy (both also drop into random cells over
// time, see SimulationConfig::drops): light plains, chemical fields, wastelands and transitional
// ground each with their own density and regeneration rate, scattered into contiguous regions by
// assign_biomes() instead of speckled uniformly at random. Everywhere else starts empty until
// energy drops in.
World make_random_world(std::uint16_t width, std::uint16_t height) {
    RandomGenerator random(DemoWorldSeed);
    const auto biomes = assign_biomes(width, height, random);

    World world(
        width, height,
        Environment{ 0, 200, 0, 10 },
        Environment{ 0, 150, 0, 10 }
    );

    for (std::uint16_t y = 0; y < height; ++y) {
        for (std::uint16_t x = 0; x < width; ++x) {
            const auto& profile = profile_for(biomes[static_cast<std::size_t>(y) * width + x]);
            // Water is part of the terrain: every cell holds some, but a desert barely any. Dead
            // organisms leave organic matter in any cell, even a barren one.
            world.cell(ResourceType::Water, { x, y }) = Environment{
                profile.water_capacity / 2, profile.water_capacity, profile.water_regeneration, 20 };
            world.cell(ResourceType::Organic, { x, y }) = Environment{ 0, 200, 0, 20 };
            if (profile.barren) {
                world.cell(ResourceType::Light, { x, y }) = Environment{ 0, 0, 0, 0 };
                world.cell(ResourceType::Chemical, { x, y }) = Environment{ 0, 0, 0, 0 };
                continue;
            }
            if (random.next_below(100) < profile.light_spring_percent) {
                world.cell(ResourceType::Light, { x, y }) = Environment{ 100, 200, profile.light_regeneration, 10 };
            }
            if (random.next_below(100) < profile.chemical_spring_percent) {
                world.cell(ResourceType::Chemical, { x, y }) =
                    Environment{ 80, 150, profile.chemical_regeneration, 10 };
            }
        }
    }
    return world;
}

} // namespace

Snapshot make_demo_snapshot(std::uint16_t width, std::uint16_t height, std::uint32_t max_population) {
    SimulationConfig config;
    config.maximum_population = max_population;
    config.mutation.probability_ppm = 5000;
    config.mutation.mode = MutationMode::ValidOperands;
    config.mutation.insertion_ppm = 20000;
    config.mutation.deletion_ppm = 20000;
    config.drops[static_cast<std::size_t>(ResourceType::Light)] = { 3, 80 };
    config.drops[static_cast<std::size_t>(ResourceType::Chemical)] = { 2, 90 };
    config.drops[static_cast<std::size_t>(ResourceType::Water)] = { 10, 40 };   // rain
    config.season.enabled = true;
    config.water.enabled = true;
    config.organic.enabled = true;

    Simulation simulation(config, make_random_world(width, height));
    LineageTracker lineage;
    simulation.add_observer(lineage);

    // Different strategies, spread over the map in a fixed pattern. Never more founders than the
    // population cap allows, so a small max_population cannot make add_organism() throw at startup.
    const Genome founders[] = {
        make_forager(), make_wanderer(), make_chemical_farmer(),
        make_hunter(), make_wanderer(), make_parasite()
    };
    const auto founder_count = static_cast<std::uint16_t>(std::min<std::uint32_t>(24, max_population));
    for (std::uint16_t i = 0; i < founder_count; ++i) {
        simulation.add_organism(founders[i % std::size(founders)],
            { static_cast<std::uint16_t>(i * 7 % width), static_cast<std::uint16_t>(i * 5 % height) });
    }

    return make_snapshot(simulation, lineage);
}
