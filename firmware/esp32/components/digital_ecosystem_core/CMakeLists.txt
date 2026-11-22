# Wraps the repository's simulation core (include/ + src/) as an ESP-IDF component, without
# copying any file: it references the same sources the desktop CMakeLists.txt compiles into
# DigitalEcosystemCore, so the firmware can never silently drift from the desktop build.
#
# Deliberately excluded: src/persistence/replay.cpp (replay/CSV recording, not used on the device),
# src/main.cpp, src/cli/main.cpp, src/experiments/experiments.cpp (each defines its own main()),
# and src/viewer/viewer.cpp (SFML, desktop-only).
set(ECOSYSTEM_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../..")

idf_component_register(
    SRCS
        "${ECOSYSTEM_ROOT}/src/analytics/evolution_analytics.cpp"
        "${ECOSYSTEM_ROOT}/src/analytics/lineage_color.cpp"
        "${ECOSYSTEM_ROOT}/src/analytics/lineage_tracker.cpp"
        "${ECOSYSTEM_ROOT}/src/analytics/organism_inspector.cpp"
        "${ECOSYSTEM_ROOT}/src/core/environment.cpp"
        "${ECOSYSTEM_ROOT}/src/core/environment_scheduler.cpp"
        "${ECOSYSTEM_ROOT}/src/core/organism.cpp"
        "${ECOSYSTEM_ROOT}/src/core/season_cycle.cpp"
        "${ECOSYSTEM_ROOT}/src/core/world.cpp"
        "${ECOSYSTEM_ROOT}/src/experiments/scenarios.cpp"
        "${ECOSYSTEM_ROOT}/src/experiments/strategies.cpp"
        "${ECOSYSTEM_ROOT}/src/genetics/genome_diff.cpp"
        "${ECOSYSTEM_ROOT}/src/genetics/genome_edit.cpp"
        "${ECOSYSTEM_ROOT}/src/genetics/genome_mutator.cpp"
        "${ECOSYSTEM_ROOT}/src/persistence/snapshot.cpp"
        "${ECOSYSTEM_ROOT}/src/simulation/simulation.cpp"
        "${ECOSYSTEM_ROOT}/src/vm/disassembler.cpp"
        "${ECOSYSTEM_ROOT}/src/vm/instruction.cpp"
        "${ECOSYSTEM_ROOT}/src/vm/virtual_machine.cpp"
    INCLUDE_DIRS
        "${ECOSYSTEM_ROOT}/include"
)

# The core is plain, portable C++20 (std::span, designated initializers, concepts-free templates);
# it does not need or use any ESP-IDF/FreeRTOS headers.
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)

# The core deliberately leaves aggregate members at their in-class default via partial designated
# initializers (e.g. SimulationState{.config = ..., .world = ...}), which GCC's -Wextra (enabled
# project-wide by ESP-IDF, and promoted to an error) flags as -Wmissing-field-initializers even
# though every member still gets a well-defined value. Desktop builds (MSVC) don't warn on this.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
