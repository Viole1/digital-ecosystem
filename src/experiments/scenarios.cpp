#include "experiments/scenarios.hpp"

#include "experiments/strategies.hpp"
#include "genetics/random_generator.hpp"

#include <algorithm>
#include <iterator>

namespace {

// Springs of light and of chemical energy scattered over the map, on independent random patterns so
// neither resource mirrors the other's geography; everywhere else starts empty until energy drops in.
World make_random_world(std::uint16_t width, std::uint16_t height) {
    RandomGenerator random(42);
    World world(
        width, height,
        Environment{ 0, 200, 0, 10 },
        Environment{ 0, 150, 0, 10 }
    );

    for (std::uint16_t y = 0; y < height; ++y) {
        for (std::uint16_t x = 0; x < width; ++x) {
            if (random.next_below(100) < 7) {
                world.cell(ResourceType::Light, { x, y }) = Environment{ 100, 200, 10, 10 };
            }
            if (random.next_below(100) < 5) {
                world.cell(ResourceType::Chemical, { x, y }) = Environment{ 80, 150, 8, 10 };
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
