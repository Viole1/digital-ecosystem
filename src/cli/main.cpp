// Command line tool: save and load worlds, record and replay experiments.

#include "analytics/evolution_analytics.hpp"
#include "experiments/scenarios.hpp"
#include "persistence/replay.hpp"

#include <charconv>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

constexpr const char* Usage =
    "Usage:\n"
    "  ecosystem save   <world.eco> [ticks]              run the demo scenario for [ticks] ticks (default 0) and save the world\n"
    "  ecosystem load   <world.eco> [ticks] [out.eco]    continue a saved world for [ticks] ticks (default 0), optionally save it\n"
    "  ecosystem record <experiment.rep> <ticks>         record a replay of the demo scenario\n"
    "  ecosystem replay <experiment.rep>                 run a replay and check that it ends in the recorded state\n";

std::uint64_t parse_ticks(std::string_view text) {
    std::uint64_t ticks = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), ticks);
    if (error != std::errc{} || end != text.data() + text.size()) {
        throw std::runtime_error("'" + std::string(text) + "' is not a number of ticks");
    }
    return ticks;
}

std::ifstream open_for_reading(const std::string& path) {
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("Cannot open " + path);
    }
    return file;
}

void save_to_file(const std::string& path, const Snapshot& snapshot) {
    std::ofstream file(path);
    write_snapshot(file, snapshot);
    if (!file) {
        throw std::runtime_error("Cannot write " + path);
    }
}

void print_summary(const Snapshot& snapshot) {
    const Simulation simulation(snapshot.simulation);
    const auto summary = take_snapshot(simulation);

    std::cout << "tick " << summary.tick << ", population " << summary.population
              << ", distinct genomes " << summary.distinct_genomes
              << ", max generation " << summary.max_generation
              << ", births " << summary.totals.births
              << ", lineage records " << snapshot.lineage.size() << '\n';
}

// Continues the snapshot for `ticks` ticks.
Snapshot advance(Snapshot snapshot, std::uint64_t ticks) {
    Simulation simulation(std::move(snapshot.simulation));
    LineageTracker lineage(std::move(snapshot.lineage));
    simulation.add_observer(lineage);

    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        simulation.tick();
    }
    return make_snapshot(simulation, lineage);
}

int run(int argc, char** argv) {
    const std::string command = argc > 1 ? argv[1] : "";
    const auto argument = [&](int index) { return index < argc ? std::string(argv[index]) : std::string(); };

    if (command == "save" && argc >= 3 && argc <= 4) {
        const auto snapshot = advance(make_demo_snapshot(), argc == 4 ? parse_ticks(argv[3]) : 0);
        save_to_file(argument(2), snapshot);
        print_summary(snapshot);
        return 0;
    }

    if (command == "load" && argc >= 3 && argc <= 5) {
        auto input = open_for_reading(argument(2));
        const auto snapshot = advance(read_snapshot(input), argc >= 4 ? parse_ticks(argv[3]) : 0);
        print_summary(snapshot);
        if (argc == 5) {
            save_to_file(argument(4), snapshot);
        }
        return 0;
    }

    if (command == "record" && argc == 4) {
        const auto replay = record_replay(make_demo_snapshot(), parse_ticks(argv[3]));
        std::ofstream file(argument(2));
        write_replay(file, replay);
        if (!file) {
            throw std::runtime_error("Cannot write " + argument(2));
        }
        std::cout << "recorded " << replay.ticks << " ticks, final state hash " << replay.final_hash << '\n';
        return 0;
    }

    if (command == "replay" && argc == 3) {
        auto input = open_for_reading(argument(2));
        const auto result = play_replay(read_replay(input));

        print_summary(result.final);
        std::cout << (result.matches ? "replay OK: the final state is the recorded one\n"
                                     : "replay MISMATCH: the final state differs from the recorded one\n")
                  << "final state hash " << result.final_hash << '\n';
        return result.matches ? 0 : 1;
    }

    std::cerr << Usage;
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
