#include "core/Expression.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>

namespace {

// Stops input such as ten thousand parentheses from exhausting the stack.
constexpr int MaxDepth = 100;

struct Function
{
    const char *name;
    std::size_t argumentCount;
    double (*call)(const double *arguments);
};

constexpr std::array<Function, 7> Functions{{
    {"abs", 1, [](const double *a) { return std::fabs(a[0]); }},
    {"cos", 1, [](const double *a) { return std::cos(a[0]); }},
    {"max", 2, [](const double *a) { return std::fmax(a[0], a[1]); }},
    {"min", 2, [](const double *a) { return std::fmin(a[0], a[1]); }},
    {"pow", 2, [](const double *a) { return std::pow(a[0], a[1]); }},
    {"sin", 1, [](const double *a) { return std::sin(a[0]); }},
    {"sqrt", 1, [](const double *a) { return std::sqrt(a[0]); }},
}};

bool isDigit(char c)
{
    return c >= '0' && c <= '9';
}

bool isNameStart(char c)
{
    return c == '_' || std::isalpha(static_cast<unsigned char>(c));
}

std::string_view trimmed(std::string_view text)
{
    const std::size_t first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

} // namespace

// Recursive descent: sum > product > sign > operand.
class ExpressionParser
{
public:
    ExpressionParser(std::string_view text, Expression &result)
        : m_text(text)
        , m_result(result)
    {
    }

    void parse()
    {
        parseSum(0);
        skipSpace();
        if (m_position != m_text.size()) {
            fail();
        }
    }

private:
    using Step = Expression::Step;

    [[noreturn]] void fail() const
    {
        throw ExpressionError{ExpressionError::Kind::Syntax,
                              std::string(m_text.substr(std::min(m_position, m_text.size())))};
    }

    void skipSpace()
    {
        while (m_position < m_text.size() && (peek() == ' ' || peek() == '\t')) {
            ++m_position;
        }
    }
    char peek(std::size_t offset = 0) const
    {
        return m_position + offset < m_text.size() ? m_text[m_position + offset] : '\0';
    }
    bool accept(char c)
    {
        skipSpace();
        if (peek() != c) {
            return false;
        }
        ++m_position;
        return true;
    }
    void expect(char c)
    {
        if (!accept(c)) {
            fail();
        }
    }
    void push(Step step) { m_result.m_steps.push_back(step); }

    void parseSum(int depth)
    {
        if (depth > MaxDepth) {
            fail();
        }
        parseProduct(depth);
        for (;;) {
            if (accept('+')) {
                parseProduct(depth);
                push({Step::Kind::Add});
            } else if (accept('-')) {
                parseProduct(depth);
                push({Step::Kind::Subtract});
            } else {
                return;
            }
        }
    }

    void parseProduct(int depth)
    {
        parseSigned(depth);
        for (;;) {
            if (accept('*')) {
                parseSigned(depth);
                push({Step::Kind::Multiply});
            } else if (accept('/')) {
                parseSigned(depth);
                push({Step::Kind::Divide});
            } else {
                return;
            }
        }
    }

    void parseSigned(int depth)
    {
        bool negative = false;
        for (;;) {
            if (accept('-')) {
                negative = !negative;
            } else if (!accept('+')) {
                break;
            }
        }
        parseOperand(depth);
        if (negative) {
            push({Step::Kind::Negate});
        }
    }

    void parseOperand(int depth)
    {
        if (accept('(')) {
            parseSum(depth + 1);
            expect(')');
        } else if (isDigit(peek()) || (peek() == '.' && isDigit(peek(1)))) {
            parseNumber();
        } else if (isNameStart(peek())) {
            parseName(depth);
        } else {
            fail();
        }
    }

    void parseNumber()
    {
        const char *begin = m_text.data() + m_position;
        const char *end = m_text.data() + m_text.size();
        double value = 0;
        std::from_chars_result result{};
        if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
            std::uint64_t integer = 0;
            result = std::from_chars(begin + 2, end, integer, 16);
            value = static_cast<double>(integer);
        } else {
            result = std::from_chars(begin, end, value);
        }
        if (result.ec != std::errc()) {
            fail();
        }
        m_position = static_cast<std::size_t>(result.ptr - m_text.data());
        if (isNameStart(peek())) {
            fail(); // "12ab"
        }
        push({Step::Kind::Number, value});
    }

    std::string identifier()
    {
        if (!isNameStart(peek())) {
            fail();
        }
        const std::size_t start = m_position;
        while (isNameStart(peek()) || isDigit(peek())) {
            ++m_position;
        }
        return std::string(m_text.substr(start, m_position - start));
    }

    void parseName(int depth)
    {
        std::string name = identifier();
        skipSpace();
        if (peek() == '(') {
            parseCall(name, depth);
            return;
        }
        for (;;) {
            if (peek() == ':' && peek(1) == ':') {
                m_position += 2;
                name += "::" + identifier();
            } else if (accept('.')) {
                skipSpace();
                name += '.' + identifier();
            } else if (accept('[')) {
                skipSpace();
                const std::size_t start = m_position;
                while (isDigit(peek())) {
                    ++m_position;
                }
                if (start == m_position) {
                    fail(); // only fixed numbers can be an index
                }
                name += '[' + std::string(m_text.substr(start, m_position - start)) + ']';
                expect(']');
            } else {
                break;
            }
        }
        std::vector<std::string> &variables = m_result.m_variables;
        const auto it = std::find(variables.begin(), variables.end(), name);
        const auto index = static_cast<std::size_t>(it - variables.begin());
        if (it == variables.end()) {
            variables.push_back(std::move(name));
        }
        push({Step::Kind::Variable, 0, index});
    }

    void parseCall(const std::string &name, int depth)
    {
        const auto function = std::find_if(Functions.begin(), Functions.end(),
                                           [&](const Function &item) { return item.name == name; });
        if (function == Functions.end()) {
            throw ExpressionError{ExpressionError::Kind::UnknownFunction, name};
        }
        expect('(');
        std::size_t count = 0;
        if (!accept(')')) {
            do {
                parseSum(depth + 1);
                ++count;
            } while (accept(','));
            expect(')');
        }
        if (count != function->argumentCount) {
            throw ExpressionError{ExpressionError::Kind::ArgumentCount, name};
        }
        push({Step::Kind::Call, 0, static_cast<std::size_t>(function - Functions.begin())});
    }

    std::string_view m_text;
    Expression &m_result;
    std::size_t m_position = 0;
};

std::variant<Expression, ExpressionError> Expression::parse(std::string_view source)
{
    Expression result;
    std::string_view formula = trimmed(source);
    result.m_name = formula;
    if (const std::size_t equals = formula.find('='); equals != std::string_view::npos) {
        result.m_name = trimmed(formula.substr(0, equals));
        formula = trimmed(formula.substr(equals + 1));
        if (result.m_name.empty()) {
            return ExpressionError{ExpressionError::Kind::Syntax, std::string(source)};
        }
    }
    try {
        ExpressionParser(formula, result).parse();
    } catch (const ExpressionError &error) {
        return error;
    }
    return result;
}

std::vector<std::string> Expression::functionNames()
{
    std::vector<std::string> names;
    for (const Function &function : Functions) {
        names.emplace_back(function.name);
    }
    return names;
}

std::optional<std::string> Expression::singleVariable() const
{
    if (m_steps.size() == 1 && m_steps.front().kind == Step::Kind::Variable) {
        return m_variables.front();
    }
    return std::nullopt;
}

double Expression::evaluate(std::span<const double> values) const
{
    std::vector<double> stack;
    const auto pop = [&stack] {
        const double value = stack.back();
        stack.pop_back();
        return value;
    };
    for (const Step &step : m_steps) {
        switch (step.kind) {
        case Step::Kind::Number:
            stack.push_back(step.number);
            break;
        case Step::Kind::Variable:
            stack.push_back(values[step.index]);
            break;
        case Step::Kind::Negate:
            stack.back() = -stack.back();
            break;
        case Step::Kind::Call: {
            const Function &function = Functions[step.index];
            const std::size_t first = stack.size() - function.argumentCount;
            const double value = function.call(&stack[first]);
            stack.resize(first);
            stack.push_back(value);
            break;
        }
        default: {
            const double right = pop();
            double &left = stack.back();
            if (step.kind == Step::Kind::Add) {
                left += right;
            } else if (step.kind == Step::Kind::Subtract) {
                left -= right;
            } else if (step.kind == Step::Kind::Multiply) {
                left *= right;
            } else {
                left /= right;
            }
            break;
        }
        }
    }
    return stack.back();
}
