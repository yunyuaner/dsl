// preprocess.cpp — Implementation of the DSL macro preprocessor.
//
// See preprocess.h for the design overview and the meaning of each directive.

#include "preprocess.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>

// ---------------------------------------------------------------------------
// Preprocessor — constructor and public interface
// ---------------------------------------------------------------------------

Preprocessor::Preprocessor(const std::string &src) : src_(src)
{
}

// current_active — returns true when the current position is inside an
// active (non-suppressed) conditional branch.
//
// Logic: look at the top frame on the if_stack_.
//   - If the stack is empty, we are at the top level → always active.
//   - Otherwise, both parent_active AND taking must be true.
//     parent_active ensures we only emit in an active parent scope.
//     taking        tells us whether the current branch was chosen.
bool Preprocessor::current_active() const
{
    if (if_stack_.empty())
        return true;
    const IfFrame &f = if_stack_.back();
    return f.parent_active && f.taking;
}

// run — the main preprocessing pass.
//
// Splits the source into lines, processes each line, and accumulates
// the output in `out`.
// Returns true on success; false on any preprocessing error.
bool Preprocessor::run(std::string &out)
{
    err_.ok = true;
    out.clear();

    // normalize Windows newlines to avoid double-writing CRLF on output.
    // We strip '\r' so every line ending is simply '\n', making the
    // line-by-line splitting below straightforward.
    std::string cleaned = src_;
    cleaned.erase(std::remove(cleaned.begin(), cleaned.end(), '\r'), cleaned.end());

    size_t pos = 0;
    int line_no = 1;
    while (pos < cleaned.size()) {
        // Find the next newline to extract one complete line.
        size_t nl = cleaned.find('\n', pos);
        std::string line;
        if (nl == std::string::npos) {
            // Last line without a trailing newline.
            line = cleaned.substr(pos);
            pos = cleaned.size();
        } else {
            line = cleaned.substr(pos, nl - pos + 1); // keep newline character
            pos = nl + 1;
        }

        if (!process_line(line, line_no, out))
            return false;
        line_no++;
    }

    // Verify all %if blocks were properly closed with %endif.
    if (!if_stack_.empty()) {
        err_.ok = false;
        err_.message = "%endif missing";
        err_.line = line_no;
        err_.col = 1;
        return false;
    }

    return true;
}

// process_line — processes one source line.
//
// If the line (after skipping leading spaces/tabs) starts with '%', it is
// a directive and is handled by handle_directive().
// Otherwise, if the current scope is active, macro substitution is applied
// and the result is appended to `out`.  Pure-whitespace lines are dropped.
bool Preprocessor::process_line(const std::string &line, int line_no, std::string &out)
{
    // detect directive: optional spaces then '%'
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
        i++;
    if (i < line.size() && line[i] == '%') {
        // This is a preprocessor directive.  Pass the text after '%' to
        // handle_directive, which will parse the directive name and arguments.
        std::string body = line.substr(i + 1);
        if (!handle_directive(body, line_no))
            return false;
        return true; // directives never produce output
    }

    // normal line: emit if active with substitution.
    // Only emit lines inside active conditional branches.
    if (current_active()) {
        std::string sub;
        if (!substitute(line, line_no, sub))
            return false;
        // Suppress pure-whitespace lines (they would create empty
        // statements that confuse the lexer/parser).
        bool all_ws = true;
        for (size_t j = 0; j < sub.size(); ++j) {
            if (!std::isspace(static_cast<unsigned char>(sub[j]))) {
                all_ws = false;
                break;
            }
        }
        if (!all_ws)
            out.append(sub);
    }
    return true;
}

// ---------------------------------------------------------------------------
// Helper: trim leading and trailing whitespace from a string.
// Used to clean up directive arguments before processing them.
// ---------------------------------------------------------------------------
static std::string trim(const std::string &s)
{
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b])))
        b++;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1])))
        e--;
    return s.substr(b, e - b);
}

// handle_directive — parses and executes one preprocessor directive.
//
// `body` is the raw text following the '%' character on the directive line,
// e.g. for "%define FOO 42" the body is "define FOO 42".
//
// The function splits `body` into a head (directive name) and a rest
// (arguments), then dispatches on the head.
bool Preprocessor::handle_directive(const std::string &body, int line_no)
{
    std::string t = trim(body);
    if (t.empty())
        return true; // empty directive line — ignore

    // Split the directive name from its arguments.
    // `head` = first word (e.g. "define"), `rest` = everything after.
    size_t sp = 0;
    while (sp < t.size() && !std::isspace(static_cast<unsigned char>(t[sp])))
        sp++;
    std::string head = t.substr(0, sp);
    std::string rest = trim(sp < t.size() ? t.substr(sp) : std::string());

    // ---- %define NAME value ----
    // Stores `value` (the rest after NAME) as a text macro.
    // Example:  %define HOST 127.0.0.1  →  macros_["HOST"] = "127.0.0.1"
    if (head == "define") {
        // Split `rest` into the macro name and the value.
        size_t sp2 = 0;
        while (sp2 < rest.size() && !std::isspace(static_cast<unsigned char>(rest[sp2])))
            sp2++;
        std::string name = rest.substr(0, sp2);
        std::string val = trim(sp2 < rest.size() ? rest.substr(sp2) : std::string());
        if (name.empty()) {
            set_error("%define missing name", line_no, 1);
            return false;
        }
        macros_[name] = val; // store the macro
        return true;
    }

    // ---- %set NAME expr ----
    // Evaluates the integer expression `expr` and stores the decimal string
    // result as a macro.
    // Example:  %set PORT 8000 + 80  →  macros_["PORT"] = "8080"
    if (head == "set") {
        size_t sp2 = 0;
        while (sp2 < rest.size() && !std::isspace(static_cast<unsigned char>(rest[sp2])))
            sp2++;
        std::string name = rest.substr(0, sp2);
        std::string expr = trim(sp2 < rest.size() ? rest.substr(sp2) : std::string());
        if (name.empty()) {
            set_error("%set missing name", line_no, 1);
            return false;
        }
        long long val = 0;
        ExprParser p(expr, macros_, err_);
        if (!p.parse(val)) {
            err_.line = line_no;
            if (err_.col == 0)
                err_.col = 1;
            return false;
        }
        macros_[name] = std::to_string(val); // store the integer result as text
        return true;
    }

    // ---- %if expr ----
    // Begins a conditional block.  Evaluates `expr` and pushes an IfFrame.
    //
    // parent = current_active() captures whether the *enclosing* scope is
    // active.  If the parent is inactive, none of this %if's branches will
    // ever be active (nested dead code).
    if (head == "if") {
        long long cond = 0;
        ExprParser p(rest, macros_, err_);
        if (!p.parse(cond)) {
            err_.line = line_no;
            if (err_.col == 0)
                err_.col = 1;
            return false;
        }
        bool parent = current_active();
        bool taking = parent && (cond != 0); // active only if parent is AND condition is true
        if_stack_.push_back({parent, taking, taking});
        return true;
    }

    // ---- %elif expr ----
    // Alternative condition.  Only checked if:
    //   (a) no previous branch in this %if chain was taken, AND
    //   (b) the parent scope is active.
    if (head == "elif") {
        if (if_stack_.empty()) {
            set_error("%elif without %if", line_no, 1);
            return false;
        }
        IfFrame &f = if_stack_.back();
        if (f.branch_taken || !f.parent_active) {
            // A branch was already taken, or the parent scope is inactive.
            // Either way, suppress this branch.
            f.taking = false;
            return true;
        }
        long long cond = 0;
        ExprParser p(rest, macros_, err_);
        if (!p.parse(cond)) {
            err_.line = line_no;
            if (err_.col == 0)
                err_.col = 1;
            return false;
        }
        f.taking = (cond != 0);
        f.branch_taken = f.taking; // mark as taken if this condition is true
        return true;
    }

    // ---- %else ----
    // Unconditional fallback.  Active only if no prior branch was taken
    // and the parent scope is active.
    if (head == "else") {
        if (if_stack_.empty()) {
            set_error("%else without %if", line_no, 1);
            return false;
        }
        IfFrame &f = if_stack_.back();
        if (f.branch_taken || !f.parent_active) {
            f.taking = false; // suppress: a branch was already taken
        } else {
            f.taking = true;       // take this branch
            f.branch_taken = true; // prevent any further %elif from activating
        }
        return true;
    }

    // ---- %endif ----
    // Ends the current conditional block by popping the top IfFrame.
    if (head == "endif") {
        if (if_stack_.empty()) {
            set_error("%endif without %if", line_no, 1);
            return false;
        }
        if_stack_.pop_back();
        return true;
    }

    // Unknown directive: ignore if inside an inactive scope (the user might
    // be writing unsupported directives inside dead code), but error otherwise.
    if (current_active()) {
        set_error("unknown directive: %" + head, line_no, 1);
        return false;
    }
    return true;
}

// substitute — performs ${NAME} macro expansion on one source line.
//
// Scans for "${" ... "}" patterns and replaces each one with the macro's
// stored value.  Text outside ${...} is copied verbatim.
// An undefined macro name is a hard error.
bool Preprocessor::substitute(const std::string &line, int line_no, std::string &out_line)
{
    out_line.clear();
    size_t i = 0;
    while (i < line.size()) {
        // Find the next "${" in the remainder of the line.
        size_t pos = line.find("${", i);
        if (pos == std::string::npos) {
            // No more substitutions — copy the rest of the line as-is.
            out_line.append(line.substr(i));
            break;
        }
        // Copy everything before the "${".
        out_line.append(line.substr(i, pos - i));
        // Find the closing '}'.
        size_t end = line.find('}', pos + 2);
        if (end == std::string::npos) {
            set_error("unterminated ${", line_no, static_cast<int>(pos + 1));
            return false;
        }
        // Extract the macro name between "${" and "}".
        std::string name = line.substr(pos + 2, end - (pos + 2));
        std::map<std::string, std::string>::const_iterator it = macros_.find(name);
        if (it == macros_.end()) {
            set_error("undefined macro: " + name, line_no, static_cast<int>(pos + 1));
            return false;
        }
        out_line.append(it->second); // replace ${NAME} with its value
        i = end + 1;                 // advance past the closing '}'
    }
    return true;
}

// set_error — records an error in err_ (fails silently if already set).
void Preprocessor::set_error(const std::string &msg, int line, int col)
{
    err_.ok = false;
    err_.message = msg;
    err_.line = line;
    err_.col = col;
}

// ===========================================================================
// Preprocessor expression lexer (Preprocessor::Lexer::next)
// ===========================================================================
// This mini-lexer tokenises simple arithmetic/comparison expressions that
// appear as arguments to %set and %if directives.
// It is separate from the main Lexer (which works on DSL source text) because:
//   - It operates on a local std::string copy (not the full source buffer).
//   - It doesn't need line/column tracking (only used internally).
//   - No keyword table is needed — all identifiers are macro names.
// ===========================================================================
Preprocessor::Tok Preprocessor::Lexer::next()
{
    // Skip leading whitespace.
    while (i < s_.size() && std::isspace(static_cast<unsigned char>(s_[i])))
        i++;
    if (i >= s_.size())
        return Tok{Tok::END, "", 0}; // end of expression

    char c = s_[i];

    // ---- Integer literal ----
    if (std::isdigit(static_cast<unsigned char>(c))) {
        size_t start = i;
        while (i < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i])))
            i++;
        std::string t = s_.substr(start, i - start);
        long long v = std::strtoll(t.c_str(), NULL, 10);
        return Tok{Tok::INT, t, v};
    }

    // ---- Identifier (macro name to look up) ----
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
        size_t start = i;
        while (i < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[i])) || s_[i] == '_'))
            i++;
        std::string t = s_.substr(start, i - start);
        return Tok{Tok::IDENT, t, 0};
    }

    // ---- Two-character operators ----
    // Must be checked before single-character operators for the same reason
    // as in the main lexer (e.g. '==' must win over '=').
    if (c == '=' && i + 1 < s_.size() && s_[i + 1] == '=') {
        i += 2;
        return Tok{Tok::EQEQ, "==", 0};
    }
    if (c == '!' && i + 1 < s_.size() && s_[i + 1] == '=') {
        i += 2;
        return Tok{Tok::NEQ, "!=", 0};
    }
    if (c == '<' && i + 1 < s_.size() && s_[i + 1] == '=') {
        i += 2;
        return Tok{Tok::LTE, "<=", 0};
    }
    if (c == '>' && i + 1 < s_.size() && s_[i + 1] == '=') {
        i += 2;
        return Tok{Tok::GTE, ">=", 0};
    }
    if (c == '&' && i + 1 < s_.size() && s_[i + 1] == '&') {
        i += 2;
        return Tok{Tok::AND_AND, "&&", 0};
    }
    if (c == '|' && i + 1 < s_.size() && s_[i + 1] == '|') {
        i += 2;
        return Tok{Tok::OR_OR, "||", 0};
    }

    // ---- Single-character operators ----
    i++;
    switch (c) {
    case '+':
        return Tok{Tok::PLUS, "+", 0};
    case '-':
        return Tok{Tok::MINUS, "-", 0};
    case '*':
        return Tok{Tok::STAR, "*", 0};
    case '/':
        return Tok{Tok::SLASH, "/", 0};
    case '!':
        return Tok{Tok::BANG, "!", 0};
    case '<':
        return Tok{Tok::LT, "<", 0};
    case '>':
        return Tok{Tok::GT, ">", 0};
    case '(':
        return Tok{Tok::LPAREN, "(", 0};
    case ')':
        return Tok{Tok::RPAREN, ")", 0};
    default:
        // Unknown character — return END to stop the expression parser.
        return Tok{Tok::END, std::string(1, c), 0};
    }
}

// ===========================================================================
// Preprocessor expression parser (ExprParser)
// ===========================================================================
// Recursive-descent expression evaluator.
// Each parse_* method handles one precedence level.  The call chain encodes
// operator precedence: lower in the chain = higher precedence.
//
//   parse_or → parse_and → parse_eq → parse_rel
//           → parse_add → parse_mul → parse_unary → parse_primary
//
// All methods follow the same convention:
//   - On success: write the integer result into `out`, return true.
//   - On failure: write an error into err_, return false.
// ===========================================================================

// Constructor: initialises the lexer and fetches the first token.
Preprocessor::ExprParser::ExprParser(const std::string &src,
                                     const std::map<std::string, std::string> &macros, PPError &err)
    : lx_(src), macros_(macros), err_(err)
{
    cur_ = lx_.next(); // prime the lookahead
}

// adv — consume the current token and fetch the next one.
void Preprocessor::ExprParser::adv()
{
    cur_ = lx_.next();
}

// expect — assert the current token is of kind `k`.
// On mismatch: writes `msg` to err_ and returns false.
// On match:    advances the token stream and returns true.
bool Preprocessor::ExprParser::expect(Tok::Kind k, const char *msg)
{
    if (cur_.k != k) {
        err_.ok = false;
        err_.message = msg;
        err_.col = 1;
        return false;
    }
    adv();
    return true;
}

// parse — top-level entry point.
// Evaluates the full expression and checks that no trailing tokens remain.
bool Preprocessor::ExprParser::parse(long long &out)
{
    if (!parse_or(out))
        return false;
    // After the expression, nothing should remain.
    if (cur_.k != Tok::END) {
        err_.ok = false;
        err_.message = "unexpected token in expression";
        err_.col = 1;
        return false;
    }
    return true;
}

// parse_or — handles '||' (lowest precedence).
// Grammar:  parse_and ('||' parse_and)*
bool Preprocessor::ExprParser::parse_or(long long &out)
{
    if (!parse_and(out))
        return false;
    while (cur_.k == Tok::OR_OR) {
        adv();
        long long rhs = 0;
        if (!parse_and(rhs))
            return false;
        // Result is 1 (true) if either operand is non-zero.
        out = (out || rhs) ? 1 : 0;
    }
    return true;
}

// parse_and — handles '&&'.
// Grammar:  parse_eq ('&&' parse_eq)*
bool Preprocessor::ExprParser::parse_and(long long &out)
{
    if (!parse_eq(out))
        return false;
    while (cur_.k == Tok::AND_AND) {
        adv();
        long long rhs = 0;
        if (!parse_eq(rhs))
            return false;
        // Result is 1 (true) only if both operands are non-zero.
        out = (out && rhs) ? 1 : 0;
    }
    return true;
}

// parse_eq — handles '==' and '!='.
// Grammar:  parse_rel (('==' | '!=') parse_rel)*
bool Preprocessor::ExprParser::parse_eq(long long &out)
{
    if (!parse_rel(out))
        return false;
    while (cur_.k == Tok::EQEQ || cur_.k == Tok::NEQ) {
        Tok::Kind op = cur_.k;
        adv();
        long long rhs = 0;
        if (!parse_rel(rhs))
            return false;
        bool res = (out == rhs);
        if (op == Tok::NEQ)
            res = !res; // invert for !=
        out = res ? 1 : 0;
    }
    return true;
}

// parse_rel — handles '<', '>', '<=', '>='.
// Grammar:  parse_add (('<' | '>' | '<=' | '>=') parse_add)*
bool Preprocessor::ExprParser::parse_rel(long long &out)
{
    if (!parse_add(out))
        return false;
    while (cur_.k == Tok::LT || cur_.k == Tok::GT || cur_.k == Tok::LTE || cur_.k == Tok::GTE) {
        Tok::Kind op = cur_.k;
        adv();
        long long rhs = 0;
        if (!parse_add(rhs))
            return false;
        bool res = false;
        if (op == Tok::LT)
            res = out < rhs;
        else if (op == Tok::GT)
            res = out > rhs;
        else if (op == Tok::LTE)
            res = out <= rhs;
        else
            res = out >= rhs;
        out = res ? 1 : 0;
    }
    return true;
}

// parse_add — handles '+' and '-'.
// Grammar:  parse_mul (('+' | '-') parse_mul)*
bool Preprocessor::ExprParser::parse_add(long long &out)
{
    if (!parse_mul(out))
        return false;
    while (cur_.k == Tok::PLUS || cur_.k == Tok::MINUS) {
        Tok::Kind op = cur_.k;
        adv();
        long long rhs = 0;
        if (!parse_mul(rhs))
            return false;
        if (op == Tok::PLUS)
            out = out + rhs;
        else
            out = out - rhs;
    }
    return true;
}

// parse_mul — handles '*' and '/'.
// Grammar:  parse_unary (('*' | '/') parse_unary)*
// Division by zero is checked here and reported as an error.
bool Preprocessor::ExprParser::parse_mul(long long &out)
{
    if (!parse_unary(out))
        return false;
    while (cur_.k == Tok::STAR || cur_.k == Tok::SLASH) {
        Tok::Kind op = cur_.k;
        adv();
        long long rhs = 0;
        if (!parse_unary(rhs))
            return false;
        if (op == Tok::STAR)
            out = out * rhs;
        else {
            if (rhs == 0) {
                err_.ok = false;
                err_.message = "division by zero";
                err_.col = 1;
                return false;
            }
            out = out / rhs;
        }
    }
    return true;
}

// parse_unary — handles prefix '!', '-', '+'.
// Grammar:  ('!' | '-' | '+') parse_unary | parse_primary
// Right-recursive so  !!x  and  --x  compose correctly.
bool Preprocessor::ExprParser::parse_unary(long long &out)
{
    if (cur_.k == Tok::BANG) {
        adv();
        if (!parse_unary(out))
            return false;
        out = out ? 0 : 1; // logical NOT: non-zero → 0, zero → 1
        return true;
    }
    if (cur_.k == Tok::MINUS) {
        adv();
        if (!parse_unary(out))
            return false;
        out = -out; // arithmetic negation
        return true;
    }
    if (cur_.k == Tok::PLUS) {
        adv();
        if (!parse_unary(out))
            return false;
        return true; // unary '+' is a no-op
    }
    return parse_primary(out);
}

// parse_primary — handles the highest-precedence atoms:
//   INT literal    → use its value directly
//   IDENT          → look up in macros_ and convert to integer
//   '(' expr ')'  → grouped sub-expression
bool Preprocessor::ExprParser::parse_primary(long long &out)
{
    if (cur_.k == Tok::INT) {
        out = cur_.ival;
        adv();
        return true;
    }
    if (cur_.k == Tok::IDENT) {
        // Look up the identifier in the macro table.
        // The macro value is stored as text (e.g. "42"), so we convert it
        // to a long long with strtoll.  An undefined identifier is an error.
        std::map<std::string, std::string>::const_iterator it = macros_.find(cur_.text);
        if (it == macros_.end()) {
            err_.ok = false;
            err_.message = "undefined identifier in expr: " + cur_.text;
            err_.col = 1;
            return false;
        }
        out = std::strtoll(it->second.c_str(), NULL, 10);
        adv();
        return true;
    }
    if (cur_.k == Tok::LPAREN) {
        adv(); // consume '('
        if (!parse_or(out))
            return false;
        if (!expect(Tok::RPAREN, "expected ')'"))
            return false;
        return true;
    }
    // If none of the above matched, we have an unexpected token.
    err_.ok = false;
    err_.message = "expected expression";
    err_.col = 1;
    return false;
}
