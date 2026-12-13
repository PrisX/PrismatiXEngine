#include "Engine/Text/GlyphEffects.h"

#include "Engine/Diagnostics/Diagnostic.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace px::text {

namespace {

constexpr double kPi = 3.14159265358979323846;

// Story text tags and reveal tags: an extension's tag cannot take their names.
constexpr std::array kReservedNames{
    std::string_view("b"), std::string_view("i"), std::string_view("u"), std::string_view("s"),
    std::string_view("br"), std::string_view("font"), std::string_view("size"),
    std::string_view("color"), std::string_view("ruby"), std::string_view("link"),
    std::string_view("w"), std::string_view("nw"), std::string_view("extend"),
    std::string_view("speed"), std::string_view("nowait"), std::string_view("if"),
    std::string_view("else")};

Status Failure(std::string message, std::string details = {}) {
    return Status::Fail(diag::Diagnostic{.severity = diag::Severity::Error,
                                         .code = "PXTEXT1301",
                                         .category = "Text.Tags",
                                         .message = std::move(message),
                                         .details = std::move(details)});
}

bool ValidName(const std::string_view name) {
    if (name.empty() || name.size() > 32 || name.front() < 'a' || name.front() > 'z') return false;
    return std::ranges::all_of(name, [](const char character) {
        return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') ||
               character == '-';
    });
}

double Hash(std::int64_t value) {
    auto bits = static_cast<std::uint64_t>(value) + 0x9e3779b97f4a7c15ULL;
    bits = (bits ^ (bits >> 30)) * 0xbf58476d1ce4e5b9ULL;
    bits = (bits ^ (bits >> 27)) * 0x94d049bb133111ebULL;
    bits ^= bits >> 31;
    return static_cast<double>(bits >> 11) * 0x1.0p-53 * 2.0 - 1.0;
}

// Smooth value noise in -1..1, the same on every platform.
double Noise(const double x) {
    if (!std::isfinite(x)) return 0.0;
    const double floor = std::floor(x);
    const double fraction = x - floor;
    const double smooth = fraction * fraction * (3.0 - 2.0 * fraction);
    const auto cell = static_cast<std::int64_t>(std::clamp(floor, -1e15, 1e15));
    return Hash(cell) + (Hash(cell + 1) - Hash(cell)) * smooth;
}

struct Node {
    enum class Kind : std::uint8_t { Number, Slot, Negate, Binary, Call } kind = Kind::Number;
    double value = 0.0;
    int slot = 0;
    char op = 0;
    std::string function;
    std::vector<Node> arguments;
};

struct FunctionInfo {
    std::string_view name;
    int arity;
};
constexpr std::array kFunctions{
    FunctionInfo{"sin", 1}, FunctionInfo{"cos", 1}, FunctionInfo{"tan", 1}, FunctionInfo{"abs", 1},
    FunctionInfo{"min", 2}, FunctionInfo{"max", 2}, FunctionInfo{"floor", 1}, FunctionInfo{"ceil", 1},
    FunctionInfo{"round", 1}, FunctionInfo{"fract", 1}, FunctionInfo{"sqrt", 1}, FunctionInfo{"pow", 2},
    FunctionInfo{"clamp", 3}, FunctionInfo{"mix", 3}, FunctionInfo{"noise", 1}};

// Slots: 0 i, 1 n, 2 t, 3 pi, 4 + k the k-th parameter.
class Parser {
public:
    Parser(const std::string_view text, const std::vector<std::string>& parameters)
        : m_text(text), m_parameters(parameters) {}

    std::optional<Node> Parse() {
        auto node = Expression(0);
        Skip();
        if (node && m_position != m_text.size()) Fail("unexpected '" + std::string(1, m_text[m_position]) + "'");
        if (!m_error.empty()) return std::nullopt;
        return node;
    }
    [[nodiscard]] const std::string& Error() const { return m_error; }

private:
    void Skip() {
        while (m_position < m_text.size() && std::isspace(static_cast<unsigned char>(m_text[m_position])))
            ++m_position;
    }
    void Fail(std::string message) {
        if (m_error.empty()) m_error = message + " at character " + std::to_string(m_position + 1);
    }
    std::optional<Node> Expression(const int depth) {
        if (depth > 32) { Fail("too deeply nested"); return std::nullopt; }
        auto left = Term(depth);
        while (left) {
            Skip();
            if (m_position >= m_text.size() || (m_text[m_position] != '+' && m_text[m_position] != '-'))
                break;
            const char op = m_text[m_position++];
            auto right = Term(depth);
            if (!right) return std::nullopt;
            left = Node{.kind = Node::Kind::Binary, .op = op,
                        .arguments = {std::move(*left), std::move(*right)}};
        }
        return left;
    }
    std::optional<Node> Term(const int depth) {
        auto left = Factor(depth);
        while (left) {
            Skip();
            if (m_position >= m_text.size() ||
                (m_text[m_position] != '*' && m_text[m_position] != '/' && m_text[m_position] != '%'))
                break;
            const char op = m_text[m_position++];
            auto right = Factor(depth);
            if (!right) return std::nullopt;
            left = Node{.kind = Node::Kind::Binary, .op = op,
                        .arguments = {std::move(*left), std::move(*right)}};
        }
        return left;
    }
    std::optional<Node> Factor(const int depth) {
        Skip();
        if (m_position < m_text.size() && (m_text[m_position] == '-' || m_text[m_position] == '+')) {
            const bool negate = m_text[m_position++] == '-';
            auto inner = Factor(depth + 1);
            if (!inner || !negate) return inner;
            return Node{.kind = Node::Kind::Negate, .arguments = {std::move(*inner)}};
        }
        return Primary(depth);
    }
    std::optional<Node> Primary(const int depth) {
        Skip();
        if (m_position >= m_text.size()) { Fail("an expression ends too early"); return std::nullopt; }
        const char first = m_text[m_position];
        if (first == '(') {
            ++m_position;
            auto inner = Expression(depth + 1);
            Skip();
            if (!inner) return std::nullopt;
            if (m_position >= m_text.size() || m_text[m_position] != ')') { Fail("missing ')'"); return std::nullopt; }
            ++m_position;
            return inner;
        }
        if (std::isdigit(static_cast<unsigned char>(first)) || first == '.') {
            const auto start = m_position;
            while (m_position < m_text.size() &&
                   (std::isdigit(static_cast<unsigned char>(m_text[m_position])) || m_text[m_position] == '.'))
                ++m_position;
            double value = 0.0;
            const auto digits = m_text.substr(start, m_position - start);
            const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), value);
            if (parsed.ec != std::errc{} || parsed.ptr != digits.data() + digits.size() || !std::isfinite(value)) {
                Fail("'" + std::string(digits) + "' is not a number");
                return std::nullopt;
            }
            return Node{.kind = Node::Kind::Number, .value = value};
        }
        if (std::isalpha(static_cast<unsigned char>(first)) || first == '_') {
            const auto start = m_position;
            while (m_position < m_text.size() &&
                   (std::isalnum(static_cast<unsigned char>(m_text[m_position])) || m_text[m_position] == '_'))
                ++m_position;
            const std::string name(m_text.substr(start, m_position - start));
            Skip();
            if (m_position < m_text.size() && m_text[m_position] == '(') {
                const auto function = std::ranges::find(kFunctions, std::string_view(name), &FunctionInfo::name);
                if (function == kFunctions.end()) { Fail("unknown function " + name); return std::nullopt; }
                ++m_position;
                Node call{.kind = Node::Kind::Call, .function = name};
                Skip();
                if (m_position < m_text.size() && m_text[m_position] == ')') ++m_position;
                else {
                    while (true) {
                        auto argument = Expression(depth + 1);
                        if (!argument) return std::nullopt;
                        call.arguments.push_back(std::move(*argument));
                        Skip();
                        if (m_position < m_text.size() && m_text[m_position] == ',') { ++m_position; continue; }
                        if (m_position < m_text.size() && m_text[m_position] == ')') { ++m_position; break; }
                        Fail("missing ')' after the arguments of " + name);
                        return std::nullopt;
                    }
                }
                if (static_cast<int>(call.arguments.size()) != function->arity) {
                    Fail(name + " takes " + std::to_string(function->arity) + " argument" +
                         (function->arity == 1 ? "" : "s"));
                    return std::nullopt;
                }
                return call;
            }
            int slot = -1;
            if (name == "i") slot = 0;
            else if (name == "n") slot = 1;
            else if (name == "t") slot = 2;
            else if (name == "pi") slot = 3;
            else if (const auto found = std::ranges::find(m_parameters, name); found != m_parameters.end())
                slot = 4 + static_cast<int>(found - m_parameters.begin());
            if (slot < 0) { Fail("unknown name " + name); return std::nullopt; }
            return Node{.kind = Node::Kind::Slot, .slot = slot};
        }
        Fail("unexpected '" + std::string(1, first) + "'");
        return std::nullopt;
    }

    std::string_view m_text;
    const std::vector<std::string>& m_parameters;
    std::size_t m_position = 0;
    std::string m_error;
};

double Evaluate(const Node& node, const std::vector<double>& slots) {
    switch (node.kind) {
        case Node::Kind::Number: return node.value;
        case Node::Kind::Slot:
            return static_cast<std::size_t>(node.slot) < slots.size() ? slots[static_cast<std::size_t>(node.slot)] : 0.0;
        case Node::Kind::Negate: return -Evaluate(node.arguments[0], slots);
        case Node::Kind::Binary: {
            const double left = Evaluate(node.arguments[0], slots);
            const double right = Evaluate(node.arguments[1], slots);
            switch (node.op) {
                case '+': return left + right;
                case '-': return left - right;
                case '*': return left * right;
                case '/': return right == 0.0 ? 0.0 : left / right;
                case '%': return right == 0.0 ? 0.0 : std::fmod(left, right);
                default: return 0.0;
            }
        }
        case Node::Kind::Call: {
            const auto argument = [&](const std::size_t index) { return Evaluate(node.arguments[index], slots); };
            const std::string& name = node.function;
            if (name == "sin") return std::sin(argument(0));
            if (name == "cos") return std::cos(argument(0));
            if (name == "tan") return std::tan(argument(0));
            if (name == "abs") return std::abs(argument(0));
            if (name == "min") return std::min(argument(0), argument(1));
            if (name == "max") return std::max(argument(0), argument(1));
            if (name == "floor") return std::floor(argument(0));
            if (name == "ceil") return std::ceil(argument(0));
            if (name == "round") return std::round(argument(0));
            if (name == "fract") { const double value = argument(0); return value - std::floor(value); }
            if (name == "sqrt") return std::sqrt(std::max(0.0, argument(0)));
            if (name == "pow") return std::pow(argument(0), argument(1));
            if (name == "clamp") return std::clamp(argument(0), std::min(argument(1), argument(2)),
                                                   std::max(argument(1), argument(2)));
            if (name == "mix") return argument(0) + (argument(1) - argument(0)) * argument(2);
            if (name == "noise") return Noise(argument(0));
            return 0.0;
        }
    }
    return 0.0;
}

}  // namespace

struct GlyphEffectRegistry::Compiled {
    GlyphEffectDefinition definition;
    std::optional<Node> x;
    std::optional<Node> y;
    std::optional<Node> alpha;
};

GlyphEffectRegistry::GlyphEffectRegistry() {
    for (auto& definition : BuiltinDefinitions())
        if (const Status registered = Register(std::move(definition)); !registered)
            for (const auto& diagnostic : registered.Diagnostics()) diag::Emit(diagnostic);
}

GlyphEffectRegistry::~GlyphEffectRegistry() = default;

GlyphEffectRegistry& GlyphEffectRegistry::Global() {
    static GlyphEffectRegistry registry;
    return registry;
}

std::vector<GlyphEffectDefinition> GlyphEffectRegistry::BuiltinDefinitions() {
    // The engine's own tags are written the way an extension writes one.
    return {
        {.name = "wave", .source = {},
         .parameters = {{.name = "amp", .defaultValue = 4.0, .minimum = 0.0, .maximum = 64.0},
                        {.name = "speed", .defaultValue = 1.0, .minimum = 0.0, .maximum = 20.0},
                        {.name = "spread", .defaultValue = 0.5, .minimum = 0.0, .maximum = 6.3}},
         .x = {}, .y = "-amp * sin(2 * pi * speed * t - i * spread)", .alpha = {}},
        {.name = "shake", .source = {},
         .parameters = {{.name = "amp", .defaultValue = 2.0, .minimum = 0.0, .maximum = 64.0},
                        {.name = "speed", .defaultValue = 18.0, .minimum = 0.0, .maximum = 120.0}},
         .x = "amp * noise(i * 7.31 + t * speed)", .y = "amp * noise(i * 3.17 + t * speed + 101)",
         .alpha = {}},
    };
}

std::optional<std::string> CheckGlyphExpression(const std::string_view expression,
                                                const std::vector<std::string>& parameters) {
    if (expression.size() > 512) return std::string("an expression is at most 512 characters");
    Parser parser(expression, parameters);
    if (parser.Parse()) return std::nullopt;
    return parser.Error();
}

std::optional<GlyphEffectArguments> ParseGlyphEffectArguments(std::string_view text) {
    GlyphEffectArguments arguments;
    while (!text.empty()) {
        const auto start = text.find_first_not_of(" \t");
        if (start == std::string_view::npos) break;
        text.remove_prefix(start);
        const auto end = std::min(text.find_first_of(" \t"), text.size());
        const auto word = text.substr(0, end);
        text.remove_prefix(end);
        const auto equals = word.find('=');
        if (equals == std::string_view::npos || equals == 0) return std::nullopt;
        double value = 0.0;
        const auto number = word.substr(equals + 1);
        const auto parsed = std::from_chars(number.data(), number.data() + number.size(), value);
        if (parsed.ec != std::errc{} || parsed.ptr != number.data() + number.size() || !std::isfinite(value))
            return std::nullopt;
        arguments.emplace_back(std::string(word.substr(0, equals)), value);
    }
    return arguments;
}

Status GlyphEffectRegistry::Register(GlyphEffectDefinition definition) {
    if (!ValidName(definition.name))
        return Failure("A text tag is named with lower case letters, digits and '-', starting with a letter",
                       definition.name);
    if (std::ranges::find(kReservedNames, std::string_view(definition.name)) != kReservedNames.end())
        return Failure("[" + definition.name + "] is a Story text tag already", definition.name);
    std::vector<std::string> names;
    for (const auto& parameter : definition.parameters) {
        if (parameter.name.empty() || parameter.name.size() > 32 ||
            !std::isalpha(static_cast<unsigned char>(parameter.name.front())) ||
            !std::ranges::all_of(parameter.name, [](const char c) {
                return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
            }) ||
            parameter.name == "i" || parameter.name == "n" || parameter.name == "t" || parameter.name == "pi" ||
            std::ranges::find(names, parameter.name) != names.end())
            return Failure("[" + definition.name + "] has an invalid or repeated parameter name", parameter.name);
        if (!std::isfinite(parameter.defaultValue) ||
            (parameter.minimum && parameter.maximum && *parameter.minimum > *parameter.maximum))
            return Failure("[" + definition.name + "] parameter " + parameter.name + " has an invalid range");
        names.push_back(parameter.name);
    }
    auto compiled = std::make_shared<Compiled>();
    for (const auto& [text, slot, what] :
         {std::tuple{&definition.x, &compiled->x, "x"}, std::tuple{&definition.y, &compiled->y, "y"},
          std::tuple{&definition.alpha, &compiled->alpha, "alpha"}}) {
        if (text->empty()) continue;
        if (text->size() > 512)
            return Failure("[" + definition.name + "] " + what + " is longer than 512 characters");
        Parser parser(*text, names);
        auto node = parser.Parse();
        if (!node) return Failure("[" + definition.name + "] " + what + ": " + parser.Error(), *text);
        *slot = std::move(node);
    }
    compiled->definition = std::move(definition);
    std::unique_lock lock(m_mutex);
    if (const auto existing = m_effects.find(compiled->definition.name);
        existing != m_effects.end() && existing->second->definition.source != compiled->definition.source)
        return Failure("[" + compiled->definition.name + "] is declared by " +
                       (existing->second->definition.source.empty() ? std::string("the engine")
                                                                     : existing->second->definition.source) +
                       " already");
    m_effects[compiled->definition.name] = std::move(compiled);
    return Status::Ok();
}

Status GlyphEffectRegistry::ReplaceSource(const std::string_view source,
                                          std::vector<GlyphEffectDefinition> definitions) {
    if (source.empty()) return Failure("An extension's text tags need its id");
    RemoveSource(source);
    for (auto& definition : definitions) {
        definition.source = std::string(source);
        if (Status registered = Register(std::move(definition)); !registered) {
            RemoveSource(source);
            return registered;
        }
    }
    return Status::Ok();
}

void GlyphEffectRegistry::RemoveSource(const std::string_view source) {
    if (source.empty()) return;
    std::unique_lock lock(m_mutex);
    std::erase_if(m_effects, [source](const auto& entry) { return entry.second->definition.source == source; });
}

bool GlyphEffectRegistry::Has(const std::string_view name) const {
    std::shared_lock lock(m_mutex);
    return m_effects.contains(std::string(name));
}

std::vector<GlyphEffectDefinition> GlyphEffectRegistry::Definitions() const {
    std::shared_lock lock(m_mutex);
    std::vector<GlyphEffectDefinition> result;
    for (const auto& [_, compiled] : m_effects) result.push_back(compiled->definition);
    std::ranges::sort(result, {}, &GlyphEffectDefinition::name);
    return result;
}

std::optional<GlyphState> GlyphEffectRegistry::Evaluate(const std::string_view name,
                                                        const GlyphEffectArguments& arguments,
                                                        const int index, const int count,
                                                        const double seconds) const {
    std::shared_ptr<const Compiled> compiled;
    bool reduced = false;
    {
        std::shared_lock lock(m_mutex);
        const auto found = m_effects.find(std::string(name));
        if (found == m_effects.end()) return std::nullopt;
        compiled = found->second;
        reduced = m_reducedMotion;
    }
    std::vector<double> slots{static_cast<double>(index), static_cast<double>(count),
                              reduced ? 0.0 : seconds, kPi};
    for (const auto& parameter : compiled->definition.parameters) {
        double value = parameter.defaultValue;
        for (const auto& [key, given] : arguments)
            if (key == parameter.name) value = given;
        if (parameter.minimum) value = std::max(value, *parameter.minimum);
        if (parameter.maximum) value = std::min(value, *parameter.maximum);
        slots.push_back(value);
    }
    GlyphState state;
    const auto finite = [](const double value, const double fallback) {
        return std::isfinite(value) ? value : fallback;
    };
    // Reduced motion: the text draws plain, as if it had no tag.
    if (reduced) return state;
    if (compiled->x && !reduced)
        state.x = static_cast<float>(std::clamp(finite(px::text::Evaluate(*compiled->x, slots), 0.0), -512.0, 512.0));
    if (compiled->y && !reduced)
        state.y = static_cast<float>(std::clamp(finite(px::text::Evaluate(*compiled->y, slots), 0.0), -512.0, 512.0));
    if (compiled->alpha)
        state.alpha = static_cast<float>(std::clamp(finite(px::text::Evaluate(*compiled->alpha, slots), 1.0), 0.0, 1.0));
    return state;
}

void GlyphEffectRegistry::SetReducedMotion(const bool reduced) {
    std::unique_lock lock(m_mutex);
    m_reducedMotion = reduced;
}

bool GlyphEffectRegistry::ReducedMotion() const {
    std::shared_lock lock(m_mutex);
    return m_reducedMotion;
}

double GlyphEffectRegistry::Now() const {
    {
        std::shared_lock lock(m_mutex);
        if (m_fixedClock) return *m_fixedClock;
    }
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

void GlyphEffectRegistry::SetFixedClock(const std::optional<double> seconds) {
    std::unique_lock lock(m_mutex);
    m_fixedClock = seconds;
}

}  // namespace px::text
