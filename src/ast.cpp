// ast.cpp — AST node serialisation (dump and dump_json implementations).
//
// Every node type defined in ast.h has two serialisation methods:
//   dump()      — indented plain-text output (used by --dump-ast)
//   dump_json() — compact JSON output        (used by --dump-ast=json)
//
// These are debug/diagnostic tools.  The interpreter never calls them.

#include "ast.h"

// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------

// pad — writes `n` space characters to `os`.
// Used to create indented output in the text dump format.
static void pad(std::ostream &os, int n)
{
    for (int i = 0; i < n; i++)
        os << ' ';
}

// json_pad — same as pad but used in JSON output paths.
// (Currently identical to pad; kept separate in case JSON formatting changes.)
static void json_pad(std::ostream &os, int n)
{
    for (int i = 0; i < n; i++)
        os << ' ';
}

// json_string — writes `s` as a properly-escaped JSON string literal.
// Handles the characters that must be escaped inside JSON strings:
//   double-quote   -> backslash-quote
//   backslash      -> double-backslash
//   newline        -> \n
//   carriage-return -> \r
//   tab            -> \t
//   other control chars (< 0x20) -> \u00xx Unicode escape
static void json_string(std::ostream &os, const std::string &s)
{
    os << '"';
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == '"' || c == '\\') {
            os << '\\' << s[i]; // escape backslash and double-quote
        } else if (c == '\n') {
            os << "\\n";
        } else if (c == '\r') {
            os << "\\r";
        } else if (c == '\t') {
            os << "\\t";
        } else if (c < 0x20) {
            // Other control characters: use \u00xx Unicode escape.
            const char hex[] = "0123456789abcdef";
            os << "\\u00" << hex[(c >> 4) & 0xF] << hex[c & 0xF];
        } else {
            os << s[i]; // printable ASCII — copy verbatim
        }
    }
    os << '"';
}

// ===========================================================================
// IntExpr — integer literal node  e.g.  42
// ===========================================================================

void IntExpr::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "Int(" << v << ")\n";
}

void IntExpr::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"Int\",\"value\":" << v << "}";
}

// ===========================================================================
// VarExpr — variable reference node  e.g.  x
// ===========================================================================

void VarExpr::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "Var(\"" << name << "\")\n";
}

void VarExpr::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"Var\",\"name\":";
    json_string(os, name);
    os << "}";
}

// ===========================================================================
// CallExpr — free function call  e.g.  rand_int(1, 100)
// ===========================================================================

void CallExpr::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "Call(\"" << func << "\")\n";
    // Each argument is dumped at `indent + 2` to show it is a child of the call.
    for (auto &a : args)
        a->dump(os, indent + 2);
}

void CallExpr::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"Call\",\"func\":";
    json_string(os, func);
    os << ",\"args\":[";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i)
            os << ","; // comma-separate array elements
        args[i]->dump_json(os, 0);
    }
    os << "]}";
}

// ===========================================================================
// MemberCallExpr — method call on an object  e.g.  udp.send(payload)
// ===========================================================================

void MemberCallExpr::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "MemberCall(obj=\"" << obj << "\", method=\"" << method << "\")\n";
    for (auto &a : args)
        a->dump(os, indent + 2);
}

void MemberCallExpr::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"MemberCall\",\"obj\":";
    json_string(os, obj);
    os << ",\"method\":";
    json_string(os, method);
    os << ",\"args\":[";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i)
            os << ",";
        args[i]->dump_json(os, 0);
    }
    os << "]}";
}

// ===========================================================================
// BinaryExpr — two-operand expression  e.g.  a + b,  x == y
// ===========================================================================

void BinaryExpr::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "Binary(op=\"" << op << "\")\n";
    lhs->dump(os, indent + 2); // left operand indented one level deeper
    rhs->dump(os, indent + 2); // right operand at the same depth as left
}

void BinaryExpr::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"Binary\",\"op\":";
    json_string(os, op);
    os << ",\"lhs\":";
    lhs->dump_json(os, 0);
    os << ",\"rhs\":";
    rhs->dump_json(os, 0);
    os << "}";
}

// ===========================================================================
// UnaryExpr — single-operand expression  e.g.  !x,  -n
// ===========================================================================

void UnaryExpr::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "Unary(op=\"" << op << "\")\n";
    operand->dump(os, indent + 2);
}

void UnaryExpr::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"Unary\",\"op\":";
    json_string(os, op);
    os << ",\"expr\":";
    operand->dump_json(os, 0);
    os << "}";
}

// ===========================================================================
// StringExpr — string literal node  e.g.  "hello"
// ===========================================================================

void StringExpr::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "String(\"" << val << "\")\n";
}

void StringExpr::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"String\",\"value\":";
    json_string(os, val);
    os << "}";
}

// ===========================================================================
// BreakStmt — break statement
// ===========================================================================

void BreakStmt::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "Break\n";
}

void BreakStmt::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"Break\"}";
}

// ===========================================================================
// AssignStmt — variable assignment  e.g.  x = expr
// ===========================================================================

void AssignStmt::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "Assign(\"" << name << "\")\n";
    rhs->dump(os, indent + 2); // the RHS expression is a child node
}

void AssignStmt::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"Assign\",\"name\":";
    json_string(os, name);
    os << ",\"rhs\":";
    rhs->dump_json(os, 0);
    os << "}";
}

// ===========================================================================
// ExprStmt — expression used as a statement (result discarded)
// ===========================================================================

void ExprStmt::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "ExprStmt\n";
    expr->dump(os, indent + 2);
}

void ExprStmt::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"ExprStmt\",\"expr\":";
    expr->dump_json(os, 0);
    os << "}";
}

// ===========================================================================
// BlockStmt — a braced block  { stmt; stmt; ... }
// ===========================================================================

void BlockStmt::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "Block\n";
    for (auto &s : stmts)
        s->dump(os, indent + 2); // each statement indented inside the block
}

void BlockStmt::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"Block\",\"stmts\":[";
    for (size_t i = 0; i < stmts.size(); ++i) {
        if (i)
            os << ",";
        stmts[i]->dump_json(os, 0);
    }
    os << "]}";
}

// ===========================================================================
// LoopStmt — named loop block  loop [name] { ... }
// ===========================================================================

void LoopStmt::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    if (name.empty())
        os << "Loop\n"; // anonymous loop
    else
        os << "Loop(name=\"" << name << "\")\n"; // named loop
    body->dump(os, indent + 2);
}

void LoopStmt::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"Loop\"";
    if (!name.empty()) {
        os << ",\"name\":";
        json_string(os, name);
    }
    os << ",\"body\":";
    body->dump_json(os, 0);
    os << "}";
}

// ===========================================================================
// IfStmt — if/else statement  if (cond) { ... } else { ... }
// ===========================================================================

void IfStmt::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "If\n";
    cond->dump(os, indent + 2);
    then_block->dump(os, indent + 2);
    if (else_body) {
        pad(os, indent + 2);
        os << "Else\n";
        else_body->dump(os, indent + 4);
    }
}

void IfStmt::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"If\",\"cond\":";
    cond->dump_json(os, 0);
    os << ",\"then\":";
    then_block->dump_json(os, 0);
    if (else_body) {
        os << ",\"else\":";
        else_body->dump_json(os, 0);
    }
    os << "}";
}

// ===========================================================================
// ForStmt — C-style for loop  for (var = init; cond; var = step) { ... }
// ===========================================================================

void ForStmt::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "For(init=\"" << init_var << "\", step=\"" << step_var << "\")\n";
    init_expr->dump(os, indent + 2); // initial value
    cond->dump(os, indent + 2);      // condition
    step_expr->dump(os, indent + 2); // step value
    body->dump(os, indent + 2);      // body
}

void ForStmt::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"For\",\"init_var\":";
    json_string(os, init_var);
    os << ",\"init\":";
    init_expr->dump_json(os, 0);
    os << ",\"cond\":";
    cond->dump_json(os, 0);
    os << ",\"step_var\":";
    json_string(os, step_var);
    os << ",\"step\":";
    step_expr->dump_json(os, 0);
    os << ",\"body\":";
    body->dump_json(os, 0);
    os << "}";
}

// ===========================================================================
// WhileStmt — while loop  while (cond) { ... }
// ===========================================================================

void WhileStmt::dump(std::ostream &os, int indent) const
{
    pad(os, indent);
    os << "While\n";
    cond->dump(os, indent + 2); // loop condition
    body->dump(os, indent + 2); // loop body
}

void WhileStmt::dump_json(std::ostream &os, int indent) const
{
    json_pad(os, indent);
    os << "{\"type\":\"While\",\"cond\":";
    cond->dump_json(os, 0);
    os << ",\"body\":";
    body->dump_json(os, 0);
    os << "}";
}

// ===========================================================================
// Program — the root of the AST, holding all top-level statements.
// ===========================================================================

void Program::dump(std::ostream &os) const
{
    os << "Program\n";
    for (auto &s : stmts)
        s->dump(os, 2); // top-level statements are indented by 2 spaces
}

void Program::dump_json(std::ostream &os) const
{
    os << "{\"type\":\"Program\",\"stmts\":[";
    for (size_t i = 0; i < stmts.size(); ++i) {
        if (i)
            os << ",";
        stmts[i]->dump_json(os, 0);
    }
    os << "]}";
}
