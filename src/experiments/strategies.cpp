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

Genome make_climber() {
    constexpr auto light = static_cast<std::uint8_t>(SenseTarget::LightEnergy);
    constexpr auto east = static_cast<std::uint8_t>(1 + static_cast<int>(Direction::East));
    constexpr auto west = static_cast<std::uint8_t>(1 + static_cast<int>(Direction::West));

    // Looks around only when the own cell is nearly empty: every instruction costs energy, and a farmer
    // that thinks a lot cannot pay for it.
    return encode_program({
        {Opcode::Load,      1, 130, 0},                                      // r1 = replication threshold
        {Opcode::Load,      2, 10, 0},                                       // r2 = harvest request
        {Opcode::Sense,     3, light, 0},                                    // 02 loop: r3 = light in this cell
        {Opcode::Jlt,       3, 2, 10},                                       // less than 10 left -> look around
        {Opcode::Harvest,   2, static_cast<std::uint8_t>(ResourceType::Light), 0},   // 04
        {Opcode::Sense,     0, static_cast<std::uint8_t>(SenseTarget::OwnEnergy), 0},
        {Opcode::Jlt,       0, 1, 8},                                        // not enough energy -> skip replication
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Sleep,     0, 0, 0},                                        // 08 end this tick's execution
        {Opcode::Jmp,       2, 0, 0},
        {Opcode::Sense,     0, light, east},                                 // 10 r0 = light in the east cell
        {Opcode::Jlt,       3, 0, 15},                                       // east is richer -> step east
        {Opcode::Sense,     0, light, west},
        {Opcode::Jlt,       3, 0, 17},                                       // west is richer -> step west
        {Opcode::Jmp,       4, 0, 0},                                        // nothing richer: harvest here
        {Opcode::Move,      static_cast<std::uint8_t>(Direction::East), 0, 0},   // 15
        {Opcode::Jmp,       8, 0, 0},
        {Opcode::Move,      static_cast<std::uint8_t>(Direction::West), 0, 0},   // 17
        {Opcode::Jmp,       8, 0, 0},
    });
}

namespace {

// Eats light like the farmer, but asks for 20 per tick. When its own cell has less than 20 light left, it runs
// `move_slot` first and then eats in the cell it ends up in.
Genome make_mover(const Instruction& move_slot) {
    return encode_program({
        {Opcode::Load,      1, 130, 0},                                      // r1 = replication threshold
        {Opcode::Load,      2, 20, 0},                                       // r2 = harvest request
        {Opcode::Sense,     3, static_cast<std::uint8_t>(SenseTarget::LightEnergy), 0},   // 02 loop: r3 = light here
        {Opcode::Jlt,       3, 2, 10},                                       // less than 20 left -> move
        {Opcode::Harvest,   2, static_cast<std::uint8_t>(ResourceType::Light), 0},        // 04
        {Opcode::Sense,     0, static_cast<std::uint8_t>(SenseTarget::OwnEnergy), 0},
        {Opcode::Jlt,       0, 1, 8},                                        // not enough energy -> skip replication
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Sleep,     0, 0, 0},                                        // 08 end this tick's execution
        {Opcode::Jmp,       2, 0, 0},
        move_slot,                                                           // 10
        {Opcode::Jmp,       4, 0, 0},                                        // eat in the new cell
    });
}

Instruction move(MoveMode mode) {
    return { Opcode::Move, static_cast<std::uint8_t>(mode), 0, 0 };
}

} // namespace

Genome make_wanderer() { return make_mover(move(MoveMode::Random)); }
Genome make_forager() { return make_mover(move(MoveMode::TowardLight)); }
Genome make_sessile() { return make_mover({ Opcode::Nop, 0, 0, 0 }); }

Genome make_hunter() {
    return encode_program({
        {Opcode::Load,      1, 130, 0},                                      // r1 = replication threshold
        {Opcode::Load,      2, 20, 0},                                       // r2 = harvest request
        {Opcode::Attack,    0, 0, 0},                                        // 02 loop: hit another organism in the cell
        {Opcode::Sense,     3, static_cast<std::uint8_t>(SenseTarget::LightEnergy), 0},   // r3 = light here
        {Opcode::Jlt,       3, 2, 11},                                       // less than 20 left -> go hunting
        {Opcode::Harvest,   2, static_cast<std::uint8_t>(ResourceType::Light), 0},        // 05
        {Opcode::Sense,     0, static_cast<std::uint8_t>(SenseTarget::OwnEnergy), 0},
        {Opcode::Jlt,       0, 1, 9},                                        // not enough energy -> skip replication
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Sleep,     0, 0, 0},                                        // 09 end this tick's execution
        {Opcode::Jmp,       2, 0, 0},
        {Opcode::Move,      static_cast<std::uint8_t>(MoveMode::TowardCrowd), 0, 0},   // 11
        {Opcode::Jmp,       5, 0, 0},                                        // eat in the new cell
    });
}

Genome make_parasite() {
    return encode_program({
        {Opcode::Load,      1, 130, 0},                                      // r1 = replication threshold
        {Opcode::Load,      2, 20, 0},                                       // r2 = harvest request
        {Opcode::Leech,     0, 0, 0},                                        // 02 loop: drain another organism in the cell
        {Opcode::Sense,     3, static_cast<std::uint8_t>(SenseTarget::LightEnergy), 0},   // r3 = light here
        {Opcode::Jlt,       3, 2, 11},                                       // less than 20 left -> move
        {Opcode::Harvest,   2, static_cast<std::uint8_t>(ResourceType::Light), 0},        // 05
        {Opcode::Sense,     0, static_cast<std::uint8_t>(SenseTarget::OwnEnergy), 0},
        {Opcode::Jlt,       0, 1, 9},                                        // not enough energy -> skip replication
        {Opcode::Replicate, 0, 0, 0},
        {Opcode::Sleep,     0, 0, 0},                                        // 09 end this tick's execution
        {Opcode::Jmp,       2, 0, 0},
        {Opcode::Move,      static_cast<std::uint8_t>(MoveMode::TowardLight), 0, 0},   // 11
        {Opcode::Jmp,       5, 0, 0},                                        // eat in the new cell
    });
}

std::size_t strategy_index(const Genome& genome) {
    const Genome known[StrategyCount] = {
        make_farmer(), make_conservative(), make_aggressive(), make_sleeper(), make_chemical_farmer(),
        make_climber(), make_wanderer(), make_forager(), make_hunter(), make_parasite(), make_sessile()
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
        "farmer", "conservative", "aggressive", "sleeper", "chem_farmer", "climber",
        "wanderer", "forager", "hunter", "parasite", "sessile", "mutant"
    };
    return names[index];
}
