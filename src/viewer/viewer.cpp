// SFML visualization. Click an organism to inspect it. H: help, Space: pause, Up/Down: speed, S/L: save/load.

#include "analytics/evolution_analytics.hpp"
#include "analytics/lineage_color.hpp"
#include "analytics/lineage_tracker.hpp"
#include "analytics/organism_inspector.hpp"
#include "core/energy_costs.hpp"
#include "core/season_cycle.hpp"
#include "experiments/scenarios.hpp"
#include "experiments/strategies.hpp"
#include "persistence/snapshot.hpp"
#include "simulation/simulation.hpp"

#include <SFML/Graphics.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr unsigned WindowWidth = 1390;
constexpr unsigned WindowHeight = 700;

constexpr std::uint16_t GridWidth = 36;
constexpr std::uint16_t GridHeight = 22;
constexpr float CellSize = 16.0f;    // smaller again so the larger 36x22 world still fits next to the panels
constexpr sf::Vector2f GridOrigin{ 20.0f, 158.0f };
constexpr float PanelX = 640.0f;
constexpr float PanelWidth = 260.0f;
constexpr float InspectorX = 930.0f;
constexpr float InspectorWidth = 440.0f;
constexpr std::size_t GraphSamples = 260;
constexpr std::size_t LegendGenomes = 5;
constexpr int DefaultTicksPerSecond = 16;    // slow enough to follow, and to click on, a moving organism
constexpr int MaxTicksPerSecond = 960;

const sf::Color Background(12, 16, 28);
const sf::Color PanelColor(18, 24, 40);
const sf::Color LineColor(30, 40, 66);
const sf::Color TextColor(190, 200, 225);
const sf::Color DimTextColor(120, 135, 170);
const sf::Color LightColor(255, 200, 70);
const sf::Color ChemicalColor(90, 220, 140);
const sf::Color PopulationColor(235, 240, 255);

// ---- Drawing helpers ----

// The text is optional: without the font only the shapes are drawn.
class TextRenderer {
public:
    TextRenderer() {
        if (sf::Font loaded; loaded.openFromFile("C:/Windows/Fonts/consola.ttf")) {
            font_ = std::move(loaded);
        }
    }

    void draw(sf::RenderTarget& target, const std::string& string, sf::Vector2f position,
              unsigned size, sf::Color color) const {
        if (font_) {
            sf::Text text(*font_, string, size);
            text.setPosition(position);
            text.setFillColor(color);
            target.draw(text);
        }
    }

private:
    std::optional<sf::Font> font_;
};

void draw_circle(sf::RenderTarget& target, sf::Vector2f center, float radius, sf::Color fill,
                 sf::Color outline = sf::Color::Transparent, float outline_width = 0.0f) {
    sf::CircleShape circle(radius, 40);
    circle.setOrigin({ radius, radius });
    circle.setPosition(center);
    circle.setFillColor(fill);
    circle.setOutlineColor(outline);
    circle.setOutlineThickness(outline_width);
    target.draw(circle);
}

void draw_rectangle(sf::RenderTarget& target, sf::Vector2f position, sf::Vector2f size, sf::Color fill) {
    sf::RectangleShape rectangle(size);
    rectangle.setPosition(position);
    rectangle.setFillColor(fill);
    target.draw(rectangle);
}

// ---- Organisms ----

// Spreads an id over all 64 bits (SplitMix64 finalizer).
std::uint64_t mix(std::uint64_t value) {
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

// Fraction in [0, 1) taken from the given bits of a hash.
float unit(std::uint64_t hash, int shift) {
    return static_cast<float>((hash >> shift) & 0xFFFF) / 65536.0f;
}

sf::Color to_sf_color(OrganismColor color, std::uint8_t alpha = 255) {
    return sf::Color(color.r, color.g, color.b, alpha);
}

// The color of an organism comes from its ancestry (see LineageColorTracker), not from its raw
// genome bytes: related organisms share close colors, so a spreading color marks a successful,
// largely unmutated strategy and a drifting, vanishing color marks a failed mutation.
sf::Color organism_color(const LineageColorTracker& colors, std::uint64_t organism_id, std::uint8_t alpha = 255) {
    return to_sf_color(colors.color_of(organism_id), alpha);
}

// The organism is drawn in its cell. Its place inside the cell and the small wobble are only for looks,
// so organisms that share a cell do not sit on top of each other.
sf::Vector2f organism_position(const Organism& organism, float seconds) {
    const auto hash = mix(organism.id);
    const float phase = unit(hash, 32) * 6.2831853f;

    return {
        GridOrigin.x + (organism.position.x + 0.2f + 0.6f * unit(hash, 0)) * CellSize + 1.5f * std::sin(seconds * 0.9f + phase),
        GridOrigin.y + (organism.position.y + 0.2f + 0.6f * unit(hash, 16)) * CellSize + 1.5f * std::cos(seconds * 1.1f + phase)
    };
}

// Size shows the energy; newborns grow from a small dot.
float organism_radius(const Organism& organism) {
    const float growth = std::min(1.0f, (organism.age + 1) / 12.0f);
    const float energy = static_cast<float>(organism.energy) / EnergyCosts::MaximumEnergy;
    return (3.0f + 6.0f * energy) * growth;
}

void draw_organism(sf::RenderTarget& target, const Organism& organism, const LineageColorTracker& colors,
                   float seconds, bool selected) {
    const auto position = organism_position(organism, seconds);
    const float radius = organism_radius(organism);

    draw_circle(target, position, radius * 1.6f, organism_color(colors, organism.id, 40));
    draw_circle(target, position, radius, organism_color(colors, organism.id, 230), organism_color(colors, organism.id), 1.0f);
    draw_circle(target, { position.x - radius * 0.25f, position.y - radius * 0.25f }, radius * 0.35f,
                sf::Color(255, 255, 255, 120));

    if (selected) {
        draw_circle(target, position, radius + 5.0f, sf::Color::Transparent, sf::Color::White, 2.0f);
    }
}

// Returns the id of the organism under the point, or 0 if there is none.
std::uint64_t pick_organism(const std::vector<Organism>& organisms, sf::Vector2f point, float seconds) {
    std::uint64_t best_id = 0;
    float best_distance = 0.0f;

    for (const auto& organism : organisms) {
        const auto position = organism_position(organism, seconds);
        const float distance = std::hypot(position.x - point.x, position.y - point.y);

        // Organisms jump from cell to cell, so the nearest one within a cell's distance counts as hit.
        if (distance <= CellSize && (best_id == 0 || distance < best_distance)) {
            best_id = organism.id;
            best_distance = distance;
        }
    }
    return best_id;
}

// Every cell is tinted yellow by the light and green by the chemical energy that is left in it.
void draw_world(sf::RenderTarget& target, const World& world) {
    draw_rectangle(target, { GridOrigin.x - 4.0f, GridOrigin.y - 4.0f },
                   { world.width() * CellSize + 8.0f, world.height() * CellSize + 8.0f }, LineColor);

    const auto fraction = [&](ResourceType type, Position position) {
        const auto& cell = world.cell(type, position);
        return cell.maximum_energy() == 0
            ? 0.0f
            : static_cast<float>(cell.available_energy()) / static_cast<float>(cell.maximum_energy());
    };

    for (std::uint16_t y = 0; y < world.height(); ++y) {
        for (std::uint16_t x = 0; x < world.width(); ++x) {
            const sf::Vector2f corner{ GridOrigin.x + x * CellSize, GridOrigin.y + y * CellSize };
            const sf::Vector2f size{ CellSize - 1.0f, CellSize - 1.0f };

            draw_rectangle(target, corner, size, PanelColor);
            draw_rectangle(target, corner, size, sf::Color(LightColor.r, LightColor.g, LightColor.b,
                static_cast<std::uint8_t>(150.0f * fraction(ResourceType::Light, { x, y }))));
            draw_rectangle(target, corner, size, sf::Color(ChemicalColor.r, ChemicalColor.g, ChemicalColor.b,
                static_cast<std::uint8_t>(150.0f * fraction(ResourceType::Chemical, { x, y }))));
        }
    }
}

// ---- Panels ----

void draw_bar(sf::RenderTarget& target, float y, double fraction, sf::Color color) {
    draw_rectangle(target, { PanelX, y }, { PanelWidth, 12.0f }, LineColor);
    draw_rectangle(target, { PanelX, y }, { PanelWidth * static_cast<float>(std::clamp(fraction, 0.0, 1.0)), 12.0f }, color);
}

// Draws the last GraphSamples values; every series is already scaled to 0..1.
void draw_graph(sf::RenderTarget& target, float top, float height,
                const std::vector<std::vector<double>>& series, const std::vector<sf::Color>& colors) {
    draw_rectangle(target, { PanelX, top }, { PanelWidth, height }, PanelColor);

    for (std::size_t s = 0; s < series.size(); ++s) {
        const auto& values = series[s];
        const auto first = values.size() > GraphSamples ? values.size() - GraphSamples : 0;
        sf::VertexArray line(sf::PrimitiveType::LineStrip, values.size() - first);

        for (std::size_t i = first; i < values.size(); ++i) {
            const float y = top + height * (1.0f - static_cast<float>(std::clamp(values[i], 0.0, 1.0)));
            line[i - first] = sf::Vertex{ { PanelX + static_cast<float>(i - first), y }, colors[s] };
        }
        target.draw(line);
    }
}

std::string format_stats(const PopulationSnapshot& snapshot, const SimulationConfig& config, int speed, bool paused) {
    std::ostringstream text;
    text << std::fixed << std::setprecision(2)
         << "Tick: " << snapshot.tick << '\n'
         << "Population: " << snapshot.population << '\n'
         << "Genomes: " << snapshot.distinct_genomes << '\n'
         << "Diversity: " << snapshot.shannon_diversity << '\n'
         << "Max generation: " << snapshot.max_generation << '\n'
         << "Speed: " << speed << " ticks/s" << (paused ? " (paused)" : "");

    if (config.season.enabled) {
        const auto season = SeasonCycle(config.season.season_ticks, config.season.transition_ticks)
            .state_at(snapshot.tick);
        text << "\nSeason: " << Seasons[season.index].name
             << " (" << std::setprecision(0) << season.progress * 100.0 << "%)";
    }
    return text.str();
}

// The most common genomes with their organism counts and one representative organism id (used to
// look up the legend's color), most common first.
struct GenomeTally {
    Genome genome;
    std::size_t count{};
    std::uint64_t representative_id{};
};

std::vector<GenomeTally> top_genomes(const std::vector<Organism>& organisms, std::size_t limit) {
    std::map<std::vector<std::uint8_t>, GenomeTally> tallies;
    for (const auto& organism : organisms) {
        auto& tally = tallies[organism.genome.instructions];
        if (tally.count++ == 0) {
            tally.genome = organism.genome;
            tally.representative_id = organism.id;
        }
    }

    std::vector<GenomeTally> genomes;
    genomes.reserve(tallies.size());
    for (auto& [bytes, tally] : tallies) {
        genomes.push_back(std::move(tally));
    }

    std::stable_sort(genomes.begin(), genomes.end(), [](const auto& left, const auto& right) {
        return left.count > right.count;
    });
    genomes.resize(std::min(genomes.size(), limit));
    return genomes;
}

void draw_genome_legend(sf::RenderTarget& target, const TextRenderer& text, float top,
                        const std::vector<Organism>& organisms, const LineageColorTracker& colors) {
    text.draw(target, "GENOME COLORS", { PanelX, top }, 14, DimTextColor);

    float y = top + 24.0f;
    for (const auto& tally : top_genomes(organisms, LegendGenomes)) {
        draw_circle(target, { PanelX + 8.0f, y + 9.0f }, 7.0f, organism_color(colors, tally.representative_id));
        text.draw(target, std::to_string(tally.count) + "  " + strategy_name(strategy_index(tally.genome)),
                  { PanelX + 24.0f, y }, 14, TextColor);
        y += 22.0f;
    }
}

std::string inspector_text(const Simulation& simulation, const LineageTracker& lineage, std::uint64_t selected) {
    if (selected == 0) {
        return "INSPECTOR\n\nClick an organism to see its\ngenome as a program and the\nmutations that made it differ\nfrom its ancestors.";
    }

    const auto& organisms = simulation.organisms();
    const auto it = std::find_if(organisms.begin(), organisms.end(),
                                 [selected](const Organism& organism) { return organism.id == selected; });
    if (it != organisms.end()) {
        return inspect_organism(*it, lineage);
    }

    std::ostringstream text;
    text << "ORGANISM #" << selected << "\n\n";
    if (const auto* record = lineage.find(selected); record != nullptr && record->death_tick) {
        text << "Died at tick " << *record->death_tick << "\nGeneration: " << record->generation;
    }
    text << "\n\nClick another organism.";
    return text.str();
}

// First-time help: what the picture means and what to look at.
void draw_help(sf::RenderTarget& target, const TextRenderer& text) {
    draw_rectangle(target, { 0.0f, 0.0f }, { WindowWidth, WindowHeight }, sf::Color(8, 10, 18, 238));

    struct Line { std::string string; unsigned size; sf::Color color; };
    const Line lines[] = {
        { "DIGITAL ECOSYSTEM", 28, PopulationColor },
        { "Every circle is a living program. It harvests energy from the cell it stands in, pays for every\n"
          "instruction it runs, and copies itself when it has enough. Copies can mutate.", 16, TextColor },
        { "WHAT YOU SEE", 18, LightColor },
        { "Map            yellow cells hold light energy (brighter: more left); chemical energy is green\n"
          "Circle size    energy of the organism: bigger means richer\n"
          "Circle color   its lineage: related organisms share close colors, an exact copy keeps it exactly\n"
          "Color drift    a mutation happened: the hue shifts a little from the parent's\n"
          "Tiny dot       a newborn, it grows as it ages\n"
          "Bars, graph    total energy left in the world; white line: population", 16, TextColor },
        { "WHAT TO WATCH", 18, LightColor },
        { "- Food is scarce: a few springs and light that drops into random cells. Most cells are empty.\n"
          "- Foragers walk towards light and wanderers walk at random. A mutant can learn to walk too.\n"
          "- Hunters take energy from another organism in their cell and can kill it; parasites only drain it.\n"
          "- A color that spreads is a successful strategy; a color that vanishes failed.", 16, TextColor },
        { "TRY IT", 18, LightColor },
        { "Click a circle to read its genome and the mutations in its family line.\n"
          "Space: pause     Up / Down: simulation speed     S / L: save / load world.eco     H: show or hide this help", 16, TextColor },
        { "Press H to start", 20, ChemicalColor },
    };

    float y = 50.0f;
    for (const auto& line : lines) {
        text.draw(target, line.string, { 90.0f, y }, line.size, line.color);

        const auto rows = 1 + std::count(line.string.begin(), line.string.end(), '\n');
        y += 1.3f * line.size * static_cast<float>(rows) + 16.0f;
    }
}

// The energy left in all cells as a fraction of what the cells could hold.
double energy_stock(const World& world, ResourceType type) {
    // Summed per cell: barren cells (capacity 0) make the capacity differ between cells.
    std::uint64_t capacity = 0;
    for (const auto& cell : world.cells(type)) {
        capacity += cell.maximum_energy();
    }
    return capacity > 0 ? static_cast<double>(world.total_energy(type)) / static_cast<double>(capacity) : 0.0;
}

constexpr const char* SaveFile = "world.eco";

void save_world(const Simulation& simulation, const LineageTracker& lineage) {
    std::ofstream file(SaveFile);
    write_snapshot(file, make_snapshot(simulation, lineage));
    if (!file) {
        throw std::runtime_error(std::string("Cannot write ") + SaveFile);
    }
}

// The running simulation is replaced only if the whole file is valid.
void load_world(Simulation& simulation, LineageTracker& lineage, LineageColorTracker& colors) {
    std::ifstream file(SaveFile);
    if (!file) {
        throw std::runtime_error(std::string("Cannot open ") + SaveFile);
    }

    auto snapshot = read_snapshot(file);
    simulation = Simulation(std::move(snapshot.simulation));
    colors = LineageColorTracker(snapshot.lineage);    // read before the records are moved below
    lineage = LineageTracker(std::move(snapshot.lineage));
    simulation.add_observer(lineage);
    simulation.add_observer(colors);
}

} // namespace

int main() {
    auto demo = make_demo_snapshot();
    Simulation simulation(std::move(demo.simulation));
    LineageColorTracker colors(demo.lineage);    // read before the records are moved below
    LineageTracker lineage(std::move(demo.lineage));
    simulation.add_observer(lineage);
    simulation.add_observer(colors);
    sf::ContextSettings settings;
    settings.antiAliasingLevel = 4;
    sf::RenderWindow window(sf::VideoMode({ WindowWidth, WindowHeight }), "Digital Ecosystem",
                            sf::Style::Default, sf::State::Windowed, settings);
    window.setFramerateLimit(60);

    const TextRenderer text;
    std::vector<std::vector<double>> history(3);   // population, light, chemical (each scaled to 0..1)
    std::uint64_t selected = 0;
    bool show_help = true;
    bool paused = false;
    int ticks_per_second = DefaultTicksPerSecond;
    float tick_budget = 0.0f;   // ticks that are due; ticks are paid for by the time that passes between frames
    std::string status;         // the result of the last save or load, shown for a few seconds
    float status_until = 0.0f;
    sf::Clock clock;
    sf::Clock frame_clock;

    const auto report = [&](const std::string& message) {
        status = message;
        status_until = clock.getElapsedTime().asSeconds() + 4.0f;
    };

    while (window.isOpen()) {
        const float seconds = clock.getElapsedTime().asSeconds();
        const float frame_seconds = std::min(frame_clock.restart().asSeconds(), 0.1f);

        while (const auto event = window.pollEvent()) {
            if (event->is<sf::Event::Closed>()) {
                window.close();
            } else if (const auto* key = event->getIf<sf::Event::KeyPressed>()) {
                if (key->code == sf::Keyboard::Key::H) {
                    show_help = !show_help;
                } else if (key->code == sf::Keyboard::Key::Space) {
                    paused = !paused;
                } else if (key->code == sf::Keyboard::Key::Up) {
                    ticks_per_second = std::min(ticks_per_second * 2, MaxTicksPerSecond);
                } else if (key->code == sf::Keyboard::Key::Down) {
                    ticks_per_second = std::max(ticks_per_second / 2, 1);
                } else if (key->code == sf::Keyboard::Key::S) {
                    try {
                        save_world(simulation, lineage);
                        report(std::string("Saved to ") + SaveFile);
                    } catch (const std::exception& error) {
                        report(error.what());
                    }
                } else if (key->code == sf::Keyboard::Key::L) {
                    try {
                        load_world(simulation, lineage, colors);
                        history = std::vector<std::vector<double>>(3);
                        selected = 0;
                        report(std::string("Loaded ") + SaveFile);
                    } catch (const std::exception& error) {
                        report(error.what());
                    }
                }
            } else if (const auto* click = event->getIf<sf::Event::MouseButtonPressed>()) {
                if (click->button == sf::Mouse::Button::Left && !show_help) {
                    selected = pick_organism(simulation.organisms(), sf::Vector2f(click->position), seconds);
                }
            }
        }

        tick_budget = paused || show_help ? 0.0f : tick_budget + frame_seconds * static_cast<float>(ticks_per_second);

        for (; tick_budget >= 1.0f; tick_budget -= 1.0f) {
            simulation.tick();
            history[0].push_back(static_cast<double>(simulation.organisms().size()) / simulation.config().maximum_population);
            history[1].push_back(energy_stock(simulation.world(), ResourceType::Light));
            history[2].push_back(energy_stock(simulation.world(), ResourceType::Chemical));
        }

        window.clear(Background);

        draw_world(window, simulation.world());
        for (const auto& organism : simulation.organisms()) {
            draw_organism(window, organism, colors, seconds, organism.id == selected);
        }

        const auto snapshot = take_snapshot(simulation);
        text.draw(window, "Digital Ecosystem", { PanelX, 20.0f }, 24, PopulationColor);
        text.draw(window, format_stats(snapshot, simulation.config(), ticks_per_second, paused), { PanelX, 60.0f }, 16, TextColor);

        text.draw(window, "Light energy left", { PanelX, 190.0f }, 14, LightColor);
        draw_bar(window, 210.0f, history[1].empty() ? 0.0 : history[1].back(), LightColor);
        text.draw(window, "Chemical energy left", { PanelX, 235.0f }, 14, ChemicalColor);
        draw_bar(window, 255.0f, history[2].empty() ? 0.0 : history[2].back(), ChemicalColor);

        draw_graph(window, 295.0f, 130.0f, history, { PopulationColor, LightColor, ChemicalColor });
        text.draw(window, "population", { PanelX, 430.0f }, 13, PopulationColor);
        text.draw(window, "light", { PanelX + 100.0f, 430.0f }, 13, LightColor);
        text.draw(window, "chemical", { PanelX + 160.0f, 430.0f }, 13, ChemicalColor);

        draw_genome_legend(window, text, 470.0f, simulation.organisms(), colors);
        text.draw(window, "Click: inspect   H: help\nSpace: pause   Up/Down: speed\nS: save   L: load", { PanelX, 625.0f }, 13, DimTextColor);
        if (seconds < status_until) {
            text.draw(window, status, { PanelX, 595.0f }, 14, ChemicalColor);
        }

        draw_rectangle(window, { InspectorX, 20.0f }, { InspectorWidth, WindowHeight - 40.0f }, PanelColor);
        text.draw(window, inspector_text(simulation, lineage, selected), { InspectorX + 14.0f, 32.0f }, 14, TextColor);

        if (show_help) {
            draw_help(window, text);
        }

        window.display();
    }
}
