#include "experiments/scenarios.hpp"

#include "experiments/strategies.hpp"
#include "genetics/random_generator.hpp"

#include <iterator>

namespace {

constexpr std::uint16_t Width = 24;
constexpr std::uint16_t Height = 16;

// Every tenth cell is a spring of light; the rest is empty until light drops into it.
World make_random_world() {
    RandomGenerator random(42);
    World world(Width, Height, Environment{ 0, 200, 0, 10 }, Environment{ 0, 1, 0, 0 });

    for (std::uint16_t y = 0; y < Height; ++y) {
        for (std::uint16_t x = 0; x < Width; ++x) {
            if (random.next_below(100) < 10) {
                world.cell(ResourceType::Light, { x, y }) = Environment{ 100, 200, 15, 10 };
            }
        }
    }
    return world;
}

} // namespace

Snapshot make_demo_snapshot() {
    SimulationConfig config;
    config.mutation.probability_ppm = 5000;
    config.mutation.mode = MutationMode::ValidOperands;
    config.mutation.insertion_ppm = 20000;
    config.mutation.deletion_ppm = 20000;
    config.drops[static_cast<std::size_t>(ResourceType::Light)] = { 4, 100 };

    Simulation simulation(config, make_random_world());
    LineageTracker lineage;
    simulation.add_observer(lineage);

    // Different strategies, spread over the map in a fixed pattern.
    const Genome founders[] = {
        make_forager(), make_wanderer(), make_forager(), make_hunter(), make_wanderer(), make_parasite()
    };
    for (std::uint16_t i = 0; i < 24; ++i) {
        simulation.add_organism(founders[i % std::size(founders)],
            { static_cast<std::uint16_t>(i * 7 % Width), static_cast<std::uint16_t>(i * 5 % Height) });
    }

    return make_snapshot(simulation, lineage);
}
