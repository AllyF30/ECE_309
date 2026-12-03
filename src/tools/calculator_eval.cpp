// src/tools/calculator_eval.cpp — calc_evaluate: the two-stack algorithm
// (spec §4.6, worked trace in Appendix C).
//
// Two stacks: `values` holds numbers, `ops` holds operators and '('.
// Everything is a loop (no recursion), so 20,000 terms or 5,000 nested
// parentheses cannot overflow the call stack.

#include "tools/calculator.h"

#include <stack>

namespace {

using Kind = CalcToken::Kind;

// * and / bind tighter than + and -. Anything else ('(' ...) is 0: "not an
// operator", which is what stops the "apply while top has >= precedence" loop.
int precedence(Kind k) {
    switch (k) {
        case Kind::Times:
        case Kind::Divide: return 2;
        case Kind::Plus:
        case Kind::Minus:  return 1;
        default:           return 0;
    }
}

// Pop one operator and its two operands, compute, push the result.
// The FIRST value popped is the RIGHT operand (10 - 4: pop 4, then 10).
bool apply(std::stack<double>& values, std::stack<Kind>& ops, std::string* error) {
    if (ops.empty() || precedence(ops.top()) == 0 || values.size() < 2) {
        *error = "malformed expression";
        return false;
    }
    const Kind op = ops.top();
    ops.pop();
    const double right = values.top(); values.pop();
    const double left  = values.top(); values.pop();

    double result = 0.0;
    switch (op) {
        case Kind::Plus:   result = left + right; break;
        case Kind::Minus:  result = left - right; break;
        case Kind::Times:  result = left * right; break;
        case Kind::Divide:
            if (right == 0.0) {
                *error = "division by zero";
                return false;
            }
            result = left / right;
            break;
        default:  // unreachable: precedence(op) > 0 above
            *error = "malformed expression";
            return false;
    }
    values.push(result);
    return true;
}

}  // namespace

bool calc_evaluate(const std::vector<CalcToken>& tokens, double* out, std::string* error) {
    std::stack<double> values;
    std::stack<Kind>   ops;

    for (const CalcToken& t : tokens) {
        switch (t.kind) {
            case Kind::Number:
                values.push(t.value);
                break;

            case Kind::LParen:
                ops.push(Kind::LParen);
                break;

            case Kind::RParen:
                // Finish everything inside the parentheses, then drop the '('.
                while (!ops.empty() && ops.top() != Kind::LParen) {
                    if (!apply(values, ops, error)) return false;
                }
                if (ops.empty()) {                      // ')' with no matching '('
                    *error = "malformed expression: unbalanced parentheses";
                    return false;
                }
                ops.pop();                              // the '(' itself
                break;

            case Kind::Plus:
            case Kind::Minus:
            case Kind::Times:
            case Kind::Divide:
                // ">=" (not ">") makes equal-precedence operators run left to
                // right: 10 - 4 - 3 is (10 - 4) - 3.
                while (!ops.empty() && precedence(ops.top()) >= precedence(t.kind) &&
                       precedence(ops.top()) > 0) {
                    if (!apply(values, ops, error)) return false;
                }
                ops.push(t.kind);
                break;
        }
    }

    // Out of tokens: apply whatever is still waiting.
    while (!ops.empty()) {
        if (ops.top() == Kind::LParen) {                // '(' never closed
            *error = "malformed expression: unbalanced parentheses";
            return false;
        }
        if (!apply(values, ops, error)) return false;
    }

    if (values.size() != 1) {
        *error = "malformed expression";
        return false;
    }
    *out = values.top();
    return true;
}
