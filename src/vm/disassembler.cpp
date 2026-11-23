#include "vm/disassembler.hpp"

#include "core/resource.hpp"

#include <array>

namespace {

std::string reg(std::uint8_t index) {
    return "R" + std::to_string(index);
}

std::string number(std::uint8_t value) {
    return std::to_string(value);
}

std::string sense_target(std::uint8_t selector) {
    constexpr std::array<const char*, 8> names = {
        "OwnEnergy", "Age", "LightEnergy", "ChemicalEnergy", "Crowd", "Hydration", "OrganicEnergy", "WaterLevel"
    };
    return selector < names.size() ? names[selector] : "?" + number(selector);
}

std::string resource(std::uint8_t selector) {
    constexpr std::array<const char*, ResourceCount> names = { "Light", "Chemical", "Organic", "Water" };
    return selector < names.size() ? names[selector] : "?" + number(selector);
}

std::string move_mode(std::uint8_t value) {
    constexpr std::array<const char*, MoveModeCount> names = {
        "North", "East", "South", "West", "Random", "TowardLight", "TowardChemical", "TowardCrowd",
        "TowardOrganic", "TowardWater"
    };
    return value < names.size() ? names[value] : "?" + number(value);
}

std::string direction(std::uint8_t value) {
    constexpr std::array<const char*, DirectionCount> names = { "North", "East", "South", "West" };
    return value < names.size() ? names[value] : "?" + number(value);
}

} // namespace

std::string format_instruction(const Instruction& instruction) {
    const auto& [opcode, a, b, c] = instruction;

    switch (opcode) {
    case Opcode::Nop:       return "NOP";
    case Opcode::Load:      return "LOAD " + reg(a) + ", " + std::to_string(load_constant(instruction));
    case Opcode::Add:       return "ADD " + reg(a) + ", " + reg(b) + ", " + reg(c);
    case Opcode::Sub:       return "SUB " + reg(a) + ", " + reg(b) + ", " + reg(c);
    case Opcode::Jmp:       return "JMP " + number(a);
    case Opcode::Jz:        return "JZ " + reg(a) + ", " + number(b);
    case Opcode::Jlt:       return "JLT " + reg(a) + ", " + reg(b) + ", " + number(c);
    case Opcode::Sense:
        // c = 0 is the own cell and is not written; 1..4 is the neighbor in Direction (c - 1).
        return "SENSE " + reg(a) + ", " + sense_target(b) + (c == 0 ? "" : ", " + direction(c - 1));
    case Opcode::Harvest:   return "HARVEST " + reg(a) + ", " + resource(b);
    case Opcode::Replicate: return "REPLICATE";
    case Opcode::Sleep:     return "SLEEP " + number(a);
    case Opcode::Halt:      return "HALT";
    case Opcode::Move:      return "MOVE " + move_mode(a);
    case Opcode::Attack:    return "ATTACK";
    case Opcode::Leech:     return "LEECH";
    }

    return "UNKNOWN " + number(static_cast<std::uint8_t>(opcode));
}
