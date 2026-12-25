// Sphorex procgen — values set by name from text, each within its range.
//
// A table of NamedValue gives the fields of a struct their names, ranges and
// descriptions; set_named_value() sets one from `name = value`, and
// save_named_values() writes them all so that it reads them back. The
// parameters of a deep planet (deep_planet.hpp) are such a table, and a
// program can have others for its own, in the same files.
#pragma once

#include <functional>
#include <iosfwd>
#include <span>
#include <string>
#include <string_view>
#include <variant>

namespace sphorex::procgen {

/// A field: a number or a whole number within a range, a switch (true or
/// false) or a text; `off` also takes "off", for any number under 0.
struct NamedValue {
    std::string_view name;
    std::variant<double*, int*, bool*, std::string*> value;
    double least = 0.0, most = 0.0;  ///< of the numbers
    const char* description = "";
    bool off = false;
};

/// The name of "name = value" (or of a name alone), without the spaces around it.
[[nodiscard]] std::string_view assigned_name(std::string_view assignment);

/// Sets the field of "name = value" (spaces allowed). Throws
/// std::invalid_argument for an unknown name, or a value that cannot be read
/// or is out of its range, and then changes nothing.
void set_named_value(std::span<const NamedValue> table, std::string_view assignment);

/// The value of a field, as set_named_value() reads it.
[[nodiscard]] std::string value_text(const NamedValue& field);

/// Writes every field as `name = value  # description`.
void save_named_values(std::span<const NamedValue> table, std::ostream& out);

/// Calls `set` with each line of a file that holds something, without its
/// comment (from `#` on) and the spaces around it. A std::invalid_argument that
/// it throws goes on with the number of the line before its message.
void for_each_assignment(std::istream& in, const std::function<void(std::string_view)>& set);

}  // namespace sphorex::procgen
