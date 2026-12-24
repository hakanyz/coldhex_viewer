#ifndef COLDHEX_CORE_EXPRESSION_H
#define COLDHEX_CORE_EXPRESSION_H

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

struct ExpressionError
{
    enum class Kind {
        Syntax,          // `text` is where it went wrong, empty at the end
        UnknownFunction, // `text` is the name
        ArgumentCount,   // `text` is the function
    };

    Kind kind = Kind::Syntax;
    std::string text{};
};

// A calculation with variables of the target, such as
//
//   error = g_motor.target - g_motor.speed
//
// The name in front of "=" is optional. Supports + - * /, parentheses, decimal
// and 0x numbers, and the functions listed in functionNames(). Everything is
// calculated as double, so 5 / 2 is 2.5.
class Expression
{
public:
    static std::variant<Expression, ExpressionError> parse(std::string_view source);
    static std::vector<std::string> functionNames();

    // The part before "=", otherwise the expression itself.
    const std::string &name() const { return m_name; }

    // Each variable once, written like "ns::object.member[2]".
    const std::vector<std::string> &variables() const { return m_variables; }

    // The variable, if the expression is nothing but one variable.
    std::optional<std::string> singleVariable() const;

    // `values` belong to variables(). The result can be infinite or NaN.
    double evaluate(std::span<const double> values) const;

private:
    friend class ExpressionParser;

    struct Step
    {
        enum class Kind : std::uint8_t { Number, Variable, Negate, Add, Subtract, Multiply, Divide, Call };
        Kind kind = Kind::Number;
        double number = 0;
        std::size_t index = 0; // of the variable or function
    };

    std::string m_name;
    std::vector<std::string> m_variables;
    std::vector<Step> m_steps; // in reverse Polish notation
};

#endif // COLDHEX_CORE_EXPRESSION_H
