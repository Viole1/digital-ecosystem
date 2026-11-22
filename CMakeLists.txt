cmake_minimum_required(VERSION 3.10)

project(DigitalEcosystem)

add_library(DigitalEcosystemCore
    src/analytics/evolution_analytics.cpp
    src/analytics/lineage_color.cpp
    src/analytics/lineage_tracker.cpp
    src/analytics/organism_inspector.cpp
    src/core/environment.cpp
    src/core/environment_scheduler.cpp
    src/core/organism.cpp
    src/core/season_cycle.cpp
    src/core/world.cpp
    src/experiments/scenarios.cpp
    src/experiments/strategies.cpp
    src/genetics/genome_diff.cpp
    src/genetics/genome_edit.cpp
    src/genetics/genome_mutator.cpp
    src/persistence/replay.cpp
    src/persistence/snapshot.cpp
    src/simulation/simulation.cpp
    src/vm/disassembler.cpp
    src/vm/instruction.cpp
    src/vm/virtual_machine.cpp
)

target_include_directories(DigitalEcosystemCore PUBLIC
    ${PROJECT_SOURCE_DIR}/include
)

target_compile_features(DigitalEcosystemCore PUBLIC cxx_std_20)

add_executable(DigitalEcosystem
    src/main.cpp
)

target_link_libraries(DigitalEcosystem PRIVATE
    DigitalEcosystemCore
)

add_executable(DigitalEcosystemExperiments
    src/experiments/experiments.cpp
)

target_link_libraries(DigitalEcosystemExperiments PRIVATE
    DigitalEcosystemCore
)

# The command line tool is called "ecosystem": ecosystem save|load|record|replay
add_executable(DigitalEcosystemCli
    src/cli/main.cpp
)

set_target_properties(DigitalEcosystemCli PROPERTIES OUTPUT_NAME ecosystem)

target_link_libraries(DigitalEcosystemCli PRIVATE
    DigitalEcosystemCore
)

include(FetchContent)

set(SFML_BUILD_AUDIO OFF)
set(SFML_BUILD_NETWORK OFF)
set(BUILD_SHARED_LIBS OFF)

FetchContent_Declare(SFML
    GIT_REPOSITORY https://github.com/SFML/SFML.git
    GIT_TAG 3.0.2
    GIT_SHALLOW ON
)
FetchContent_MakeAvailable(SFML)

add_executable(DigitalEcosystemViewer
    src/viewer/viewer.cpp
)

target_link_libraries(DigitalEcosystemViewer PRIVATE
    DigitalEcosystemCore
    SFML::Graphics
)

enable_testing()

add_executable(DigitalEcosystemTests
    tests/tests.cpp
)

target_link_libraries(DigitalEcosystemTests PRIVATE
    DigitalEcosystemCore
)

add_test(NAME DigitalEcosystemTests COMMAND DigitalEcosystemTests)
