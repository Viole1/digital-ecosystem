#include "experiments/strategies.hpp"
#include "core/resource.hpp"
#include "vm/instruction.hpp"

#include <cstdint>

namespace {

// Harvest, replicate when energy >= threshold, then sleep for sleep_ticks ticks.
Genome make_harvester(std::uint8_t threshold, std::uint8_t sleep_ticks, ResourceType resource) {
    return encode_program({
        {Opcode::Load,      1, threshold, 0},                                // r1 = replication threshold
        {Opcode::Load,      2, 10, 0},                                       // r2 = harvest request
        {Opcode::Harvest,   2, static_cast<std::uint8_t>(resource), 0},      // loop: harvest energy
        {Opcode::Sense,     0, static_cast<std::uint8_t>(SenseTarget::OwnEnergy), 0},
        {Opcode::Jlt,       0, 1, 6},                                        // not enough energy -> skip replication
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Sleep,     sleep_ticks, 0, 0},                              // end this tick's execution
        {Opcode::Jmp,       2, 0, 0},
    });
}

} // namespace

Genome make_farmer() { return make_harvester(130, 0, ResourceType::Light); }
Genome make_conservative() { return make_harvester(190, 0, ResourceType::Light); }
Genome make_aggressive() { return make_harvester(60, 0, ResourceType::Light); }
Genome make_sleeper() { return make_harvester(130, 1, ResourceType::Light); }
Genome make_chemical_farmer() { return make_harvester(130, 0, ResourceType::Chemical); }

std::size_t strategy_index(const Genome& genome) {
    const Genome known[StrategyCount] = {
        make_farmer(), make_conservative(), make_aggressive(), make_sleeper(), make_chemical_farmer()
    };
    for (std::size_t i = 0; i < StrategyCount; ++i) {
        if (known[i].instructions == genome.instructions) {
            return i;
        }
    }
    return StrategyCount;
}

const char* strategy_name(std::size_t index) {
    constexpr const char* names[StrategyCount + 1] = {
        "farmer", "conservative", "aggressive", "sleeper", "chem_farmer", "mutant"
    };
    return names[index];
}
