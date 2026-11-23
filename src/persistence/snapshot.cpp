#include "persistence/snapshot.hpp"

#include <array>
#include <charconv>
#include <istream>
#include <ostream>
#include <set>
#include <stdexcept>
#include <string>

namespace {

constexpr const char* FormatName = "digital-ecosystem-snapshot";
constexpr int FormatVersion = 5;
constexpr const char* ResourceNames[ResourceCount] = { "light", "chemical", "organic", "water" };

// ---- Small helpers ----

[[noreturn]] void fail(const std::string& message) {
    throw std::runtime_error("Invalid snapshot: " + message);
}

std::string to_hex(const std::vector<std::uint8_t>& bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string text;
    for (const auto byte : bytes) {
        text += digits[byte >> 4];
        text += digits[byte & 15];
    }
    return text;
}

std::vector<std::uint8_t> from_hex(const std::string& text) {
    if (text.size() % 2 != 0) {
        fail("odd number of hex digits");
    }

    const auto digit = [](char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        fail("bad hex digit");
    };

    std::vector<std::uint8_t> bytes;
    for (std::size_t i = 0; i < text.size(); i += 2) {
        bytes.push_back(static_cast<std::uint8_t>(digit(text[i]) * 16 + digit(text[i + 1])));
    }
    return bytes;
}

std::string instruction_to_hex(const Instruction& instruction) {
    return to_hex({ static_cast<std::uint8_t>(instruction.opcode), instruction.a, instruction.b, instruction.c });
}

Instruction instruction_from_hex(const std::string& text) {
    const auto bytes = from_hex(text);
    if (bytes.size() != Genome::InstructionSize) {
        fail("an instruction must have 4 bytes");
    }
    return { static_cast<Opcode>(bytes[0]), bytes[1], bytes[2], bytes[3] };
}

// The counters in the order of the file. The same function reads and writes them,
// so a new counter needs to be added in one place only.
template <typename Statistics, typename Visit>
void visit_statistics(Statistics& statistics, Visit visit) {
    visit(statistics.births);
    visit(statistics.mutated_births);
    visit(statistics.deaths_by_no_energy);
    visit(statistics.deaths_by_age);
    visit(statistics.vm_errors);
    visit(statistics.energy_stolen);
    visit(statistics.kills);
    for (auto& harvested : statistics.energy_harvested) {
        visit(harvested);
    }
    visit(statistics.dead_lifespan_sum);
    visit(statistics.dead_offspring_sum);
    visit(statistics.max_generation_reached);
    visit(statistics.peak_population);
    visit(statistics.deaths_by_predation);
    visit(statistics.deaths_by_reproduction);
    visit(statistics.deaths_by_thirst);
    visit(statistics.organic_deposited);
}

// Strict: no sign for unsigned types, no spaces, no overflow.
template <typename T>
T parse_number(const std::string& token) {
    T value{};
    const auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), value);
    if (error != std::errc{} || end != token.data() + token.size()) {
        fail("'" + token + "' is not a valid number here");
    }
    return value;
}

// ---- Reading ----

class Reader {
public:
    explicit Reader(std::istream& in) : in_(in) {}

    std::string word() {
        std::string token;
        if (!(in_ >> token)) {
            fail("the text ends too early");
        }
        return token;
    }

    void expect(const std::string& expected) {
        const auto token = word();
        if (token != expected) {
            fail("expected '" + expected + "' but found '" + token + "'");
        }
    }

    template <typename T>
    T number() {
        return parse_number<T>(word());
    }

    // An enum stored as its number; at most `count - 1`.
    template <typename Enum>
    Enum enumeration(int count) {
        const auto value = number<int>();
        if (value < 0 || value >= count) {
            fail("a value is out of range");
        }
        return static_cast<Enum>(value);
    }

private:
    std::istream& in_;
};

SimulationConfig read_config(Reader& in) {
    SimulationConfig config;

    in.expect("config");
    config.maximum_population = in.number<std::uint32_t>();
    config.maximum_age = in.number<std::uint32_t>();
    config.death_energy_return_percent = in.number<std::uint32_t>();
    config.instruction_budget_per_tick = in.number<std::uint32_t>();
    config.random_seed = in.number<std::uint64_t>();

    in.expect("mutation");
    config.mutation.probability_ppm = in.number<std::uint32_t>();
    config.mutation.mode = in.enumeration<MutationMode>(2);
    config.mutation.insertion_ppm = in.number<std::uint32_t>();
    config.mutation.deletion_ppm = in.number<std::uint32_t>();

    in.expect("drops");
    for (auto& drops : config.drops) {
        drops.per_tick = in.number<std::uint32_t>();
        drops.amount = in.number<std::uint32_t>();
    }

    in.expect("season");
    config.season.enabled = in.number<int>() != 0;
    config.season.season_ticks = in.number<std::uint64_t>();
    config.season.transition_ticks = in.number<std::uint64_t>();

    in.expect("water");
    config.water.enabled = in.number<int>() != 0;
    in.expect("organic");
    config.organic.enabled = in.number<int>() != 0;
    return config;
}

World read_world(Reader& in) {
    in.expect("world");
    const auto width = in.number<std::uint16_t>();
    const auto height = in.number<std::uint16_t>();
    World world(width, height, Environment{ 0, 1, 0, 0 }, Environment{ 0, 1, 0, 0 });

    for (std::size_t i = 0; i < ResourceCount; ++i) {
        in.expect("cells");
        in.expect(ResourceNames[i]);

        for (auto& cell : world.cells(static_cast<ResourceType>(i))) {
            const auto available = in.number<std::uint64_t>();
            const auto maximum = in.number<std::uint64_t>();
            const auto regeneration = in.number<std::uint32_t>();
            const auto harvest = in.number<std::uint32_t>();
            const auto base_regeneration = in.number<std::uint32_t>();
            cell = Environment{ available, maximum, regeneration, harvest, base_regeneration };
        }
    }
    return world;
}

EnvironmentScheduler read_schedule(Reader& in, const char* name) {
    in.expect("schedule");
    in.expect(name);

    std::vector<EnvironmentPhase> phases;
    for (auto count = in.number<std::size_t>(); count > 0; --count) {
        EnvironmentPhase phase;
        phase.start_tick = in.number<std::uint64_t>();
        phase.regeneration_rate = in.number<std::uint32_t>();
        phase.harvest_rate = in.number<std::uint32_t>();
        phases.push_back(phase);
    }
    return EnvironmentScheduler(std::move(phases));
}

Organism read_organism(Reader& in) {
    Organism organism;
    organism.id = in.number<std::uint64_t>();
    organism.parent_id = in.number<std::uint64_t>();
    organism.genome.instructions = from_hex(in.word());

    organism.state.instruction_pointer = in.number<std::uint32_t>();
    for (auto& value : organism.state.registers) {
        value = in.number<std::int32_t>();
    }
    organism.state.sleep_ticks_remaining = in.number<std::uint32_t>();
    organism.state.status = in.enumeration<VMStatus>(3);
    organism.state.error = in.enumeration<VMError>(8);

    organism.energy = in.number<std::uint32_t>();
    organism.age = in.number<std::uint32_t>();
    organism.generation = in.number<std::uint32_t>();
    organism.offspring = in.number<std::uint32_t>();
    organism.position.x = in.number<std::uint16_t>();
    organism.position.y = in.number<std::uint16_t>();
    organism.hydration = in.number<std::uint32_t>();
    return organism;
}

LineageRecord read_lineage_record(Reader& in) {
    LineageRecord record;
    record.organism_id = in.number<std::uint64_t>();
    record.parent_id = in.number<std::uint64_t>();
    record.generation = in.number<std::uint32_t>();
    record.birth_tick = in.number<std::uint64_t>();

    const auto death = in.word();
    if (death != "-") {
        record.death_tick = parse_number<std::uint64_t>(death);
    }

    for (auto count = in.number<std::size_t>(); count > 0; --count) {
        GenomeChange change;
        change.kind = in.enumeration<GenomeChange::Kind>(3);
        change.index = in.number<std::size_t>();
        change.before = instruction_from_hex(in.word());
        change.after = instruction_from_hex(in.word());
        record.changes.push_back(change);
    }
    return record;
}

Snapshot read_checked(std::istream& stream) {
    Reader in(stream);
    in.expect(FormatName);
    if (in.number<int>() != FormatVersion) {
        fail("unsupported version");
    }

    in.expect("tick");
    const auto tick = in.number<std::uint64_t>();
    in.expect("next_organism_id");
    const auto next_id = in.number<std::uint64_t>();

    auto config = read_config(in);

    in.expect("random");
    std::array<std::uint64_t, 3> random_states{};
    for (auto& state : random_states) {
        state = in.number<std::uint64_t>();
    }

    in.expect("statistics");
    SimulationStatistics statistics;
    visit_statistics(statistics, [&](std::uint64_t& value) { value = in.number<std::uint64_t>(); });

    auto world = read_world(in);

    std::array<EnvironmentScheduler, ResourceCount> schedulers;
    for (std::size_t i = 0; i < ResourceCount; ++i) {
        schedulers[i] = read_schedule(in, ResourceNames[i]);
    }

    in.expect("requests");
    std::set<std::uint64_t> requests;
    for (auto count = in.number<std::size_t>(); count > 0; --count) {
        requests.insert(in.number<std::uint64_t>());
    }

    in.expect("organisms");
    std::vector<Organism> organisms;
    for (auto count = in.number<std::size_t>(); count > 0; --count) {
        organisms.push_back(read_organism(in));
    }

    in.expect("lineage");
    std::vector<LineageRecord> lineage;
    for (auto count = in.number<std::size_t>(); count > 0; --count) {
        lineage.push_back(read_lineage_record(in));
    }
    in.expect("end");

    Snapshot snapshot{
        SimulationState{
            .config = config,
            .world = std::move(world),
            .schedulers = std::move(schedulers),
            .random_states = random_states,
            .statistics = statistics,
            .organisms = std::move(organisms),
            .replication_requests = std::move(requests),
            .next_organism_id = next_id,
            .current_tick = tick
        },
        std::move(lineage)
    };

    // Building the simulation checks that the state is consistent.
    Simulation check(snapshot.simulation);
    return snapshot;
}

// ---- Writing ----

void write_config(std::ostream& out, const SimulationConfig& config) {
    out << "config " << config.maximum_population << ' ' << config.maximum_age << ' '
        << config.death_energy_return_percent << ' ' << config.instruction_budget_per_tick << ' '
        << config.random_seed << '\n';
    out << "mutation " << config.mutation.probability_ppm << ' ' << static_cast<int>(config.mutation.mode) << ' '
        << config.mutation.insertion_ppm << ' ' << config.mutation.deletion_ppm << '\n';

    out << "drops";
    for (const auto& drops : config.drops) {
        out << ' ' << drops.per_tick << ' ' << drops.amount;
    }
    out << '\n';

    out << "season " << (config.season.enabled ? 1 : 0) << ' ' << config.season.season_ticks << ' '
        << config.season.transition_ticks << '\n';
    out << "water " << (config.water.enabled ? 1 : 0) << '\n';
    out << "organic " << (config.organic.enabled ? 1 : 0) << '\n';
}

void write_world(std::ostream& out, const World& world) {
    out << "world " << world.width() << ' ' << world.height() << '\n';

    for (std::size_t i = 0; i < ResourceCount; ++i) {
        out << "cells " << ResourceNames[i] << '\n';

        for (const auto& cell : world.cells(static_cast<ResourceType>(i))) {
            out << cell.available_energy() << ' ' << cell.maximum_energy() << ' '
                << cell.regeneration_rate() << ' ' << cell.harvest_rate() << ' '
                << cell.base_regeneration_rate() << '\n';
        }
    }
}

void write_organism(std::ostream& out, const Organism& organism) {
    out << organism.id << ' ' << organism.parent_id << ' ' << to_hex(organism.genome.instructions) << ' '
        << organism.state.instruction_pointer;
    for (const auto value : organism.state.registers) {
        out << ' ' << value;
    }
    out << ' ' << organism.state.sleep_ticks_remaining << ' ' << static_cast<int>(organism.state.status)
        << ' ' << static_cast<int>(organism.state.error) << ' ' << organism.energy << ' ' << organism.age
        << ' ' << organism.generation << ' ' << organism.offspring << ' ' << organism.position.x
        << ' ' << organism.position.y << ' ' << organism.hydration << '\n';
}

void write_lineage_record(std::ostream& out, const LineageRecord& record) {
    out << record.organism_id << ' ' << record.parent_id << ' ' << record.generation << ' ' << record.birth_tick << ' ';
    if (record.death_tick) {
        out << *record.death_tick;
    } else {
        out << '-';
    }

    out << ' ' << record.changes.size();
    for (const auto& change : record.changes) {
        out << ' ' << static_cast<int>(change.kind) << ' ' << change.index << ' '
            << instruction_to_hex(change.before) << ' ' << instruction_to_hex(change.after);
    }
    out << '\n';
}

} // namespace

Snapshot make_snapshot(const Simulation& simulation, const LineageTracker& lineage) {
    return { simulation.state(), lineage.records() };
}

void write_snapshot(std::ostream& out, const Snapshot& snapshot) {
    const auto& state = snapshot.simulation;

    out << FormatName << ' ' << FormatVersion << '\n';
    out << "tick " << state.current_tick << '\n';
    out << "next_organism_id " << state.next_organism_id << '\n';
    write_config(out, state.config);

    out << "random";
    for (const auto random : state.random_states) {
        out << ' ' << random;
    }
    out << '\n';

    out << "statistics";
    visit_statistics(state.statistics, [&](const std::uint64_t& value) { out << ' ' << value; });
    out << '\n';

    write_world(out, state.world);

    for (std::size_t i = 0; i < ResourceCount; ++i) {
        const auto& phases = state.schedulers[i].phases();
        out << "schedule " << ResourceNames[i] << ' ' << phases.size() << '\n';
        for (const auto& phase : phases) {
            out << phase.start_tick << ' ' << phase.regeneration_rate << ' ' << phase.harvest_rate << '\n';
        }
    }

    out << "requests " << state.replication_requests.size();
    for (const auto id : state.replication_requests) {
        out << ' ' << id;
    }
    out << '\n';

    out << "organisms " << state.organisms.size() << '\n';
    for (const auto& organism : state.organisms) {
        write_organism(out, organism);
    }

    out << "lineage " << snapshot.lineage.size() << '\n';
    for (const auto& record : snapshot.lineage) {
        write_lineage_record(out, record);
    }
    out << "end\n";
}

Snapshot read_snapshot(std::istream& in) {
    try {
        return read_checked(in);
    } catch (const std::invalid_argument& error) {
        // Environment, EnvironmentScheduler and Simulation reject impossible values.
        throw std::runtime_error(std::string("Invalid snapshot: ") + error.what());
    }
}
