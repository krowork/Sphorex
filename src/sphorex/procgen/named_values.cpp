#include "sphorex/procgen/named_values.hpp"

#include <charconv>
#include <cstdio>
#include <istream>
#include <ostream>
#include <stdexcept>
#include <system_error>

namespace sphorex::procgen {

namespace {

std::string_view trim(std::string_view s) {
    constexpr const char* kSpaces = " \t\r\n";
    const auto first = s.find_first_not_of(kSpaces);
    if (first == std::string_view::npos) return {};
    return s.substr(first, s.find_last_not_of(kSpaces) - first + 1);
}

/// A number of all the text, within the range of the field.
template <class T>
T number_in(const NamedValue& field, std::string_view text) {
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || !(value >= field.least && value <= field.most)) {
        char range[64];
        std::snprintf(range, sizeof range, " (from %g to %g)", field.least, field.most);
        throw std::invalid_argument("bad value '" + std::string(text) + "' for " + std::string(field.name) + range);
    }
    return value;
}

}  // namespace

std::string_view assigned_name(std::string_view assignment) { return trim(assignment.substr(0, assignment.find('='))); }

void set_named_value(std::span<const NamedValue> table, std::string_view assignment) {
    const auto eq = assignment.find('=');
    if (eq == std::string_view::npos) {
        throw std::invalid_argument("expected name=value, got '" + std::string(assignment) + "'");
    }
    const std::string_view name = assigned_name(assignment), text = trim(assignment.substr(eq + 1));
    for (const NamedValue& field : table) {
        if (name != field.name) continue;
        if (auto* const value = std::get_if<double*>(&field.value)) {
            **value = field.off && text == "off" ? -1.0 : number_in<double>(field, text);
        } else if (auto* const whole = std::get_if<int*>(&field.value)) {
            **whole = number_in<int>(field, text);
        } else if (auto* const on = std::get_if<bool*>(&field.value)) {
            if (text == "true" || text == "1" || text == "on") **on = true;
            else if (text == "false" || text == "0" || text == "off") **on = false;
            else throw std::invalid_argument("bad value '" + std::string(text) + "' for " + std::string(name) +
                                             " (true or false)");
        } else {
            *std::get<std::string*>(field.value) = std::string(text);
        }
        return;
    }
    throw std::invalid_argument("unknown parameter '" + std::string(name) + "'");
}

std::string value_text(const NamedValue& field) {
    if (const auto* const value = std::get_if<double*>(&field.value)) {
        if (field.off && **value < 0.0) return "off";
        char text[64];
        std::snprintf(text, sizeof text, "%.10g", **value);
        return text;
    }
    if (const auto* const whole = std::get_if<int*>(&field.value)) return std::to_string(**whole);
    if (const auto* const on = std::get_if<bool*>(&field.value)) return **on ? "true" : "false";
    return *std::get<std::string*>(field.value);
}

void save_named_values(std::span<const NamedValue> table, std::ostream& out) {
    for (const NamedValue& field : table) {
        out << field.name << " = " << value_text(field) << "  # " << field.description << '\n';
    }
}

void for_each_assignment(std::istream& in, const std::function<void(std::string_view)>& set) {
    std::string line;
    for (int number = 1; std::getline(in, line); ++number) {
        const std::string_view text = trim(std::string_view(line).substr(0, line.find('#')));
        if (text.empty()) continue;
        try {
            set(text);
        } catch (const std::invalid_argument& e) {
            throw std::invalid_argument("line " + std::to_string(number) + ": " + e.what());
        }
    }
}

}  // namespace sphorex::procgen
