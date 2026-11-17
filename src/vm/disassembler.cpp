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
    constexpr std::array<const char*, 4> names = { "OwnEnergy", "Age", "LightEnergy", "ChemicalEnergy" };
    return selector < names.size() ? names[selector] : "?" + number(selector);
}

std::string resource(std::uint8_t selector) {
    constexpr std::array<const char*, ResourceCount> names = { "Light", "Chemical" };
    return selector < names.size() ? names[selector] : "?" + number(selector);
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
    case Opcode::Sense:     return "SENSE " + reg(a) + ", " + sense_target(b);
    case Opcode::Harvest:   return "HARVEST " + reg(a) + ", " + resource(b);
    case Opcode::Replicate: return "REPLICATE";
    case Opcode::Sleep:     return "SLEEP " + number(a);
    case Opcode::Halt:      return "HALT";
    }

    return "UNKNOWN " + number(static_cast<std::uint8_t>(opcode));
}
