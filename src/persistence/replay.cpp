#include "persistence/replay.hpp"

#include <istream>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

constexpr const char* FormatName = "digital-ecosystem-replay";
constexpr int FormatVersion = 1;

std::uint64_t fnv1a(const std::string& text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : text) {
        hash = (hash ^ byte) * 1099511628211ULL;
    }
    return hash;
}

std::uint64_t snapshot_hash(const Snapshot& snapshot) {
    std::ostringstream text;
    write_snapshot(text, snapshot);
    return fnv1a(text.str());
}

Snapshot run(const Snapshot& initial, std::uint64_t ticks) {
    Simulation simulation(initial.simulation);
    LineageTracker lineage(initial.lineage);
    simulation.add_observer(lineage);

    for (std::uint64_t tick = 0; tick < ticks; ++tick) {
        simulation.tick();
    }
    return make_snapshot(simulation, lineage);
}

} // namespace

Replay record_replay(const Snapshot& initial, std::uint64_t ticks) {
    return { initial, ticks, snapshot_hash(run(initial, ticks)) };
}

ReplayResult play_replay(const Replay& replay) {
    auto final = run(replay.initial, replay.ticks);
    const auto hash = snapshot_hash(final);
    return { std::move(final), hash, hash == replay.final_hash };
}

void write_replay(std::ostream& out, const Replay& replay) {
    out << FormatName << ' ' << FormatVersion << '\n';
    out << "ticks " << replay.ticks << '\n';
    out << "final_hash " << replay.final_hash << '\n';
    write_snapshot(out, replay.initial);
}

Replay read_replay(std::istream& in) {
    std::string word;
    int version = 0;
    if (!(in >> word >> version) || word != FormatName || version != FormatVersion) {
        throw std::runtime_error("Invalid replay: unknown format or version");
    }

    std::uint64_t ticks = 0;
    std::uint64_t final_hash = 0;
    if (!(in >> word >> ticks) || word != "ticks" || !(in >> word >> final_hash) || word != "final_hash") {
        throw std::runtime_error("Invalid replay: the header is damaged");
    }

    return { read_snapshot(in), ticks, final_hash };
}
