// SFML visualization. Click an organism to inspect it. H: help, Space: pause, Up/Down: speed.

#include "analytics/evolution_analytics.hpp"
#include "analytics/lineage_tracker.hpp"
#include "analytics/organism_inspector.hpp"
#include "core/energy_costs.hpp"
#include "experiments/strategies.hpp"
#include "simulation/simulation.hpp"

#include <SFML/Graphics.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr unsigned WindowWidth = 1390;
constexpr unsigned WindowHeight = 700;

constexpr float DishRadius = 300.0f;
constexpr sf::Vector2f DishCenter{ 310.0f, 350.0f };
constexpr float PanelX = 640.0f;
constexpr float PanelWidth = 260.0f;
constexpr float InspectorX = 930.0f;
constexpr float InspectorWidth = 440.0f;
constexpr std::size_t GraphSamples = 260;
constexpr std::size_t LegendGenomes = 5;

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

sf::Color from_hue(float hue, std::uint8_t alpha) {
    // Fixed saturation and brightness keep every genome color bright and distinct from the dark background.
    const float h = hue * 6.0f;
    const float x = 1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f);
    const float rgb[6][3] = { {1, x, 0}, {x, 1, 0}, {0, 1, x}, {0, x, 1}, {x, 0, 1}, {1, 0, x} };
    const auto* c = rgb[static_cast<int>(h) % 6];
    const auto channel = [](float value) { return static_cast<std::uint8_t>(110 + 135 * value); };
    return sf::Color(channel(c[0]), channel(c[1]), channel(c[2]), alpha);
}

// The same genome always gets the same color.
sf::Color genome_color(const Genome& genome, std::uint8_t alpha = 255) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto byte : genome.instructions) {
        hash = (hash ^ byte) * 1099511628211ULL;
    }
    return from_hue(unit(mix(hash), 0), alpha);
}

// The organism has no position in the simulation, so it floats around a fixed random spot inside the dish.
sf::Vector2f organism_position(const Organism& organism, float seconds) {
    const auto hash = mix(organism.id);
    const float angle = unit(hash, 0) * 6.2831853f;
    const float distance = std::sqrt(unit(hash, 16)) * (DishRadius - 30.0f);
    const float phase = unit(hash, 32) * 6.2831853f;

    return {
        DishCenter.x + distance * std::cos(angle) + 5.0f * std::sin(seconds * 0.9f + phase),
        DishCenter.y + distance * std::sin(angle) + 5.0f * std::cos(seconds * 1.1f + phase)
    };
}

// Size shows the energy; newborns grow from a small dot.
float organism_radius(const Organism& organism) {
    const float growth = std::min(1.0f, (organism.age + 1) / 12.0f);
    const float energy = static_cast<float>(organism.energy) / EnergyCosts::MaximumEnergy;
    return (6.0f + 12.0f * energy) * growth;
}

void draw_organism(sf::RenderTarget& target, const Organism& organism, float seconds, bool selected) {
    const auto position = organism_position(organism, seconds);
    const float radius = organism_radius(organism);

    draw_circle(target, position, radius * 1.8f, genome_color(organism.genome, 35));
    draw_circle(target, position, radius, genome_color(organism.genome, 220), genome_color(organism.genome), 1.5f);
    draw_circle(target, { position.x - radius * 0.25f, position.y - radius * 0.25f }, radius * 0.35f,
                sf::Color(255, 255, 255, 120));

    if (selected) {
        draw_circle(target, position, radius + 6.0f, sf::Color::Transparent, sf::Color::White, 2.0f);
    }
}

// Returns the id of the organism under the point, or 0 if there is none.
std::uint64_t pick_organism(const std::vector<Organism>& organisms, sf::Vector2f point, float seconds) {
    std::uint64_t best_id = 0;
    float best_distance = 0.0f;

    for (const auto& organism : organisms) {
        const auto position = organism_position(organism, seconds);
        const float distance = std::hypot(position.x - point.x, position.y - point.y);

        // Small organisms are hard to hit, so every one gets at least a 10 pixel target.
        if (distance <= std::max(organism_radius(organism), 10.0f) && (best_id == 0 || distance < best_distance)) {
            best_id = organism.id;
            best_distance = distance;
        }
    }
    return best_id;
}

void draw_dish(sf::RenderTarget& target) {
    draw_circle(target, DishCenter, DishRadius + 6.0f, LineColor);
    draw_circle(target, DishCenter, DishRadius, PanelColor);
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

std::string format_stats(const PopulationSnapshot& snapshot, int speed, bool paused) {
    std::ostringstream text;
    text << std::fixed << std::setprecision(2)
         << "Tick: " << snapshot.tick << '\n'
         << "Population: " << snapshot.population << '\n'
         << "Genomes: " << snapshot.distinct_genomes << '\n'
         << "Diversity: " << snapshot.shannon_diversity << '\n'
         << "Max generation: " << snapshot.max_generation << '\n'
         << "Speed: x" << speed << (paused ? " (paused)" : "");
    return text.str();
}

// The most common genomes with their organism counts, most common first.
std::vector<std::pair<Genome, std::size_t>> top_genomes(const std::vector<Organism>& organisms, std::size_t limit) {
    std::map<std::vector<std::uint8_t>, std::size_t> counts;
    for (const auto& organism : organisms) {
        ++counts[organism.genome.instructions];
    }

    std::vector<std::pair<Genome, std::size_t>> genomes;
    for (const auto& [bytes, count] : counts) {
        genomes.push_back({ Genome{ bytes }, count });
    }

    std::stable_sort(genomes.begin(), genomes.end(), [](const auto& left, const auto& right) {
        return left.second > right.second;
    });
    genomes.resize(std::min(genomes.size(), limit));
    return genomes;
}

void draw_genome_legend(sf::RenderTarget& target, const TextRenderer& text, float top,
                        const std::vector<Organism>& organisms) {
    text.draw(target, "GENOME COLORS", { PanelX, top }, 14, DimTextColor);

    float y = top + 24.0f;
    for (const auto& [genome, count] : top_genomes(organisms, LegendGenomes)) {
        draw_circle(target, { PanelX + 8.0f, y + 9.0f }, 7.0f, genome_color(genome));
        text.draw(target, std::to_string(count) + "  " + strategy_name(strategy_index(genome)),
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
        { "Every circle is a living program. It harvests energy from the world, pays for every\n"
          "instruction it runs, and copies itself when it has enough. Copies can mutate.", 16, TextColor },
        { "WHAT YOU SEE", 18, LightColor },
        { "Circle size     energy of the organism: bigger means richer\n"
          "Circle color    its genome: the same color means the same program\n"
          "New color       a mutation happened and a new variant was born\n"
          "Tiny dot        a newborn, it grows as it ages\n"
          "Bars            energy left in the two food sources (an empty bar: all of it was eaten)\n"
          "Graph           white: population, yellow: light, green: chemical", 16, TextColor },
        { "WHAT TO WATCH", 18, LightColor },
        { "- Population grows when food is plentiful and crashes when it runs out.\n"
          "- A color that spreads is a successful strategy; a color that vanishes failed.\n"
          "- The light source weakens and recovers over time. Who adapts to it?\n"
          "- Organisms that harvest Chemical survive when light is scarce.", 16, TextColor },
        { "TRY IT", 18, LightColor },
        { "Click a circle to read its genome and the mutations in its family line.\n"
          "Space: pause     Up / Down: simulation speed     H: show or hide this help", 16, TextColor },
        { "Press H to start", 20, ChemicalColor },
    };

    float y = 50.0f;
    for (const auto& line : lines) {
        text.draw(target, line.string, { 90.0f, y }, line.size, line.color);

        const auto rows = 1 + std::count(line.string.begin(), line.string.end(), '\n');
        y += 1.3f * line.size * static_cast<float>(rows) + 16.0f;
    }
}

} // namespace

int main() {
    SimulationConfig config;
    config.mutation.probability_ppm = 5000;
    config.mutation.mode = MutationMode::ValidOperands;

    const Environment light{ 2000, 10000, 100, 10 };
    const Environment chemical{ 2000, 10000, 20, 10 };
    Simulation simulation(config, light, chemical);

    // Light goes through abundance, scarcity and abundance again.
    simulation.set_schedule(ResourceType::Light, EnvironmentScheduler({
        { 0, 100, 10 }, { 1001, 30, 10 }, { 2001, 150, 10 } }));

    LineageTracker lineage;
    simulation.add_observer(lineage);

    for (int i = 0; i < 5; ++i) {
        simulation.add_organism(make_farmer());
        simulation.add_organism(make_chemical_farmer());
    }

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
    int ticks_per_frame = 1;
    sf::Clock clock;

    while (window.isOpen()) {
        const float seconds = clock.getElapsedTime().asSeconds();

        while (const auto event = window.pollEvent()) {
            if (event->is<sf::Event::Closed>()) {
                window.close();
            } else if (const auto* key = event->getIf<sf::Event::KeyPressed>()) {
                if (key->code == sf::Keyboard::Key::H) {
                    show_help = !show_help;
                } else if (key->code == sf::Keyboard::Key::Space) {
                    paused = !paused;
                } else if (key->code == sf::Keyboard::Key::Up) {
                    ticks_per_frame = std::min(ticks_per_frame * 2, 64);
                } else if (key->code == sf::Keyboard::Key::Down) {
                    ticks_per_frame = std::max(ticks_per_frame / 2, 1);
                }
            } else if (const auto* click = event->getIf<sf::Event::MouseButtonPressed>()) {
                if (click->button == sf::Mouse::Button::Left && !show_help) {
                    selected = pick_organism(simulation.organisms(), sf::Vector2f(click->position), seconds);
                }
            }
        }

        for (int i = 0; i < ticks_per_frame && !paused && !show_help; ++i) {
            simulation.tick();
            history[0].push_back(static_cast<double>(simulation.organisms().size()) / config.maximum_population);
            history[1].push_back(static_cast<double>(simulation.environment(ResourceType::Light).available_energy())
                                 / light.maximum_energy());
            history[2].push_back(static_cast<double>(simulation.environment(ResourceType::Chemical).available_energy())
                                 / chemical.maximum_energy());
        }

        window.clear(Background);

        draw_dish(window);
        for (const auto& organism : simulation.organisms()) {
            draw_organism(window, organism, seconds, organism.id == selected);
        }

        const auto snapshot = take_snapshot(simulation);
        text.draw(window, "Digital Ecosystem", { PanelX, 20.0f }, 24, PopulationColor);
        text.draw(window, format_stats(snapshot, ticks_per_frame, paused), { PanelX, 60.0f }, 16, TextColor);

        text.draw(window, "Light energy left", { PanelX, 190.0f }, 14, LightColor);
        draw_bar(window, 210.0f, history[1].empty() ? 0.0 : history[1].back(), LightColor);
        text.draw(window, "Chemical energy left", { PanelX, 235.0f }, 14, ChemicalColor);
        draw_bar(window, 255.0f, history[2].empty() ? 0.0 : history[2].back(), ChemicalColor);

        draw_graph(window, 295.0f, 130.0f, history, { PopulationColor, LightColor, ChemicalColor });
        text.draw(window, "population", { PanelX, 430.0f }, 13, PopulationColor);
        text.draw(window, "light", { PanelX + 100.0f, 430.0f }, 13, LightColor);
        text.draw(window, "chemical", { PanelX + 160.0f, 430.0f }, 13, ChemicalColor);

        draw_genome_legend(window, text, 470.0f, simulation.organisms());
        text.draw(window, "Click: inspect   H: help\nSpace: pause   Up/Down: speed", { PanelX, 640.0f }, 13, DimTextColor);

        draw_rectangle(window, { InspectorX, 20.0f }, { InspectorWidth, WindowHeight - 40.0f }, PanelColor);
        text.draw(window, inspector_text(simulation, lineage, selected), { InspectorX + 14.0f, 32.0f }, 14, TextColor);

        if (show_help) {
            draw_help(window, text);
        }

        window.display();
    }
}
