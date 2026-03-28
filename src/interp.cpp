// interp.cpp — Implementation of the DSL tree-walking interpreter.
//
// See interp.h for the design overview, Value type description, and
// built-in function documentation.

#include "interp.h"
#include <cctype>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <sstream>
#include <thread>

// ---------------------------------------------------------------------------
// CRC-32 implementation (anonymous namespace — file-private)
//
// CRC-32 is a widely-used checksum algorithm (IEEE 802.3 / Ethernet standard).
// It processes the input byte by byte through a 256-entry lookup table.
// The polynomial used is 0xEDB88320 (the bit-reversed form of 0x04C11DB7).
//
// Algorithm overview:
//   1. Initialise a 32-bit register c to 0xFFFFFFFF.
//   2. For each input byte b:
//        c = table[(c XOR b) & 0xFF] XOR (c >> 8)
//   3. Final XOR with 0xFFFFFFFF gives the CRC.
//
// The table is computed lazily (once, on first call) using the reflected
// polynomial to avoid needing a pre-computed constant table.
// ---------------------------------------------------------------------------
namespace
{
// Computes one entry in the CRC-32 lookup table for index `i`.
// The inner loop applies 8 iterations of the LFSR (Linear Feedback Shift
// Register) that corresponds to the reflected polynomial 0xEDB88320.
uint32_t crc32_table_entry(uint32_t i)
{
    uint32_t c = i;
    for (int k = 0; k < 8; ++k)
        c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    return c;
}

// Computes the CRC-32 checksum of `data`.
// The lookup table is initialised on the first call (static, thread-unsafe
// in general but acceptable here since access is single-threaded).
uint32_t crc32(const std::string &data)
{
    static uint32_t table[256]; // 256 pre-computed polynomial remainders
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i)
            table[i] = crc32_table_entry(i);
        init = true;
    }
    uint32_t c = 0xFFFFFFFFu; // initial register value
    for (size_t i = 0; i < data.size(); ++i) {
        // Mix the next byte into the low 8 bits of c and look up the result.
        c = table[(c ^ static_cast<unsigned char>(data[i])) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu; // final XOR to invert all bits
}
// Computes the CRC-16/ARC (IBM) checksum of `data`.
// Polynomial: 0x8005, reflected as 0xA001.  Initial value: 0x0000.
// This is the same variant used by many embedded protocols (Modbus, ARC, LHA).
uint16_t crc16(const std::string &data)
{
    static uint16_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? (0xA001u ^ (c >> 1)) : (c >> 1);
            table[i] = static_cast<uint16_t>(c);
        }
        init = true;
    }
    uint16_t crc = 0x0000u;
    for (size_t i = 0; i < data.size(); ++i)
        crc = table[(crc ^ static_cast<unsigned char>(data[i])) & 0xFFu] ^ (crc >> 8);
    return crc;
}
} // namespace

// ---------------------------------------------------------------------------
// Constructor and top-level run
// ---------------------------------------------------------------------------

// Initialise the Mersenne-Twister RNG from a hardware entropy source.
// std::random_device provides a non-deterministic seed on most platforms.
Interpreter::Interpreter()
{
    std::random_device rd;
    rng_.seed(rd());
}

// set_error — records the first runtime error.
// Subsequent errors are silently ignored (first error wins) to avoid
// overwriting the root cause with a cascade of secondary failures.
void Interpreter::set_error(const std::string &msg)
{
    if (!err_.ok)
        return; // already have an error — keep the first one
    err_.ok = false;
    err_.message = msg;
}

// run — entry point: execute all top-level statements in `prog`.
bool Interpreter::run(const Program &prog)
{
    err_.ok = true; // reset error state for a fresh run
    for (size_t i = 0; i < prog.stmts.size(); ++i) {
        if (!exec_stmt(prog.stmts[i].get()))
            return false; // stop at first runtime error
    }
    return true;
}

// ---------------------------------------------------------------------------
// Statement executors
// ---------------------------------------------------------------------------

// exec_stmt — dispatches to the appropriate exec_* handler.
//
// Uses dynamic_cast<> to safely determine the concrete type of a Stmt pointer.
// dynamic_cast<const T*>(ptr) returns a non-null pointer only when `ptr`
// actually points to an object of type T (or a class derived from T).
// This is C++'s built-in runtime type identification (RTTI).
//
// Pattern:  if (const X* p = dynamic_cast<const X*>(s)) { ... use p ... }
// This both checks the type and casts in a single expression.
bool Interpreter::exec_stmt(const Stmt *s)
{
    // Assignment:  name = expr
    if (const AssignStmt *a = dynamic_cast<const AssignStmt *>(s)) {
        Value v;
        if (!eval_expr(a->rhs.get(), v))
            return false;
        env_[a->name] = v; // store (or overwrite) the variable in env_
        return true;
    }
    // Expression statement: evaluate for side effects, discard result.
    if (const ExprStmt *e = dynamic_cast<const ExprStmt *>(s)) {
        Value v;
        return eval_expr(e->expr.get(), v);
    }
    // Block statement: execute contained statements in order.
    if (const BlockStmt *b = dynamic_cast<const BlockStmt *>(s)) {
        return exec_block(b);
    }
    // Loop statement: execute body (current impl: exactly once).
    if (const LoopStmt *l = dynamic_cast<const LoopStmt *>(s)) {
        return exec_loop(l);
    }
    // If statement: evaluate condition, execute the appropriate branch.
    if (const IfStmt *i = dynamic_cast<const IfStmt *>(s)) {
        return exec_if(i);
    }
    // While loop: repeatedly evaluate condition and execute body.
    if (const WhileStmt *w = dynamic_cast<const WhileStmt *>(s)) {
        return exec_while(w);
    }
    // For loop: init, cond, step.
    if (const ForStmt *f = dynamic_cast<const ForStmt *>(s)) {
        return exec_for(f);
    }
    // Break: signal the enclosing loop to stop.
    if (dynamic_cast<const BreakStmt *>(s)) {
        break_pending_ = true;
        return true;
    }
    set_error("unknown statement");
    return false;
}

// exec_block — executes each statement in a block in order.
// Returns false immediately when any statement fails.
bool Interpreter::exec_block(const BlockStmt *b)
{
    for (size_t i = 0; i < b->stmts.size(); ++i) {
        if (break_pending_)
            return true; // propagate break upward without an error
        if (!exec_stmt(b->stmts[i].get()))
            return false;
    }
    return true;
}

// exec_loop — executes a 'loop' block.
// In the current design, the body executes exactly once.
// The 'loop' keyword acts as a named section marker rather than an actual loop.
bool Interpreter::exec_loop(const LoopStmt *l)
{
    bool ok = exec_block(l->body.get());
    break_pending_ = false; // break inside loop {} exits the loop, not the program
    return ok;
}

// exec_for — evaluates init, then loops while cond is truthy, executing body+step.
// Same 100,000-iteration guard as exec_while.  Supports break.
bool Interpreter::exec_for(const ForStmt *f)
{
    // Evaluate and store the init value.
    Value init_val;
    if (!eval_expr(f->init_expr.get(), init_val))
        return false;
    env_[f->init_var] = init_val;

    const int max_iters = 100000;
    int it = 0;
    while (true) {
        if (it++ > max_iters) {
            set_error("for loop exceeded iteration limit");
            return false;
        }
        Value cond;
        if (!eval_expr(f->cond.get(), cond))
            return false;
        if (!truthy(cond))
            break;
        if (!exec_block(f->body.get()))
            return false;
        if (break_pending_) {
            break_pending_ = false;
            break;
        }
        // Evaluate and store the step value.
        Value step_val;
        if (!eval_expr(f->step_expr.get(), step_val))
            return false;
        env_[f->step_var] = step_val;
    }
    return true;
}

// exec_if — evaluates the condition, executes the appropriate branch.
// else_body is null (no else), a BlockStmt (plain else), or a nested IfStmt (else if).
bool Interpreter::exec_if(const IfStmt *i)
{
    Value cond;
    if (!eval_expr(i->cond.get(), cond))
        return false;
    if (truthy(cond))
        return exec_block(i->then_block.get());
    if (i->else_body)
        return exec_stmt(i->else_body.get()); // BlockStmt or nested IfStmt
    return true;
}

// exec_while — repeated-execution loop.
//
// Safety mechanism: a hard limit of 100,000 iterations prevents scripts
// with infinite loops (e.g.  while(1){...} ) from hanging the process.
// If the limit is exceeded, a runtime error is reported.
bool Interpreter::exec_while(const WhileStmt *w)
{
    // Add a simple iteration guard to avoid infinite loops.
    const int max_iters = 100000;
    int it = 0;
    while (true) {
        if (it++ > max_iters) {
            set_error("while loop exceeded iteration limit");
            return false;
        }
        // Re-evaluate the condition before every iteration.
        Value cond;
        if (!eval_expr(w->cond.get(), cond))
            return false;
        if (!truthy(cond))
            break; // condition is false — normal loop exit
        if (!exec_block(w->body.get()))
            return false;
        if (break_pending_) {
            break_pending_ = false;
            break;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Truthiness
// ---------------------------------------------------------------------------

// truthy — converts a Value to a boolean.
// INT:   non-zero → true
// BYTES: non-empty → true
// This mirrors Python's truthiness convention.
bool Interpreter::truthy(const Value &v)
{
    if (v.kind == Value::Kind::INT)
        return v.i != 0;
    return !v.bytes.empty();
}

// ---------------------------------------------------------------------------
// Expression evaluators
// ---------------------------------------------------------------------------

// eval_expr — dispatches to the appropriate eval_* helper.
// Uses the same dynamic_cast pattern as exec_stmt.
bool Interpreter::eval_expr(const Expr *e, Value &out)
{
    // Integer literal: return its value directly.
    if (const IntExpr *ie = dynamic_cast<const IntExpr *>(e)) {
        out = Value::make_int(ie->v);
        return true;
    }
    // String literal: treat as a BYTES value at runtime.
    if (const StringExpr *se = dynamic_cast<const StringExpr *>(e)) {
        out = Value::make_bytes(se->val);
        return true;
    }
    // Variable reference: look up the name in env_.
    if (const VarExpr *ve = dynamic_cast<const VarExpr *>(e)) {
        std::map<std::string, Value>::const_iterator it = env_.find(ve->name);
        if (it == env_.end()) {
            set_error("undefined variable: " + ve->name);
            return false;
        }
        out = it->second;
        return true;
    }
    if (const BinaryExpr *be = dynamic_cast<const BinaryExpr *>(e))
        return eval_binary(be, out);
    if (const UnaryExpr *ue = dynamic_cast<const UnaryExpr *>(e))
        return eval_unary(ue, out);
    if (const CallExpr *ce = dynamic_cast<const CallExpr *>(e))
        return eval_call(ce, out);
    if (const MemberCallExpr *me = dynamic_cast<const MemberCallExpr *>(e))
        return eval_member_call(me, out);
    set_error("unknown expression");
    return false;
}

// eval_unary — evaluates a unary expression.
// Supported operators:
//   "!"  — logical NOT: truthy→0, falsy→1 (works on both INT and BYTES)
//   "-"  — arithmetic negation (INT only)
//   "+"  — identity / no-op (INT only)
bool Interpreter::eval_unary(const UnaryExpr *u, Value &out)
{
    Value v;
    if (!eval_expr(u->operand.get(), v))
        return false;
    if (u->op == "!") {
        out = Value::make_int(truthy(v) ? 0 : 1); // invert truthiness
        return true;
    }
    if (u->op == "-") {
        if (v.kind != Value::Kind::INT) {
            set_error("unary '-' expects int");
            return false;
        }
        out = Value::make_int(-v.i);
        return true;
    }
    if (u->op == "+") {
        if (v.kind != Value::Kind::INT) {
            set_error("unary '+' expects int");
            return false;
        }
        out = v; // no-op: return the value unchanged
        return true;
    }
    set_error("unknown unary operator: " + u->op);
    return false;
}

// eval_binary — evaluates a binary expression.
//
// Short-circuit evaluation for '&&' and '||':
//   '&&': if the left operand is false,  the result is 0  without evaluating
//         the right operand.
//   '||': if the left operand is true,   the result is 1  without evaluating
//         the right operand.
// This matches C/Java/Python behaviour and is important when the right-hand
// side has side effects or could cause errors.
bool Interpreter::eval_binary(const BinaryExpr *b, Value &out)
{
    Value lv, rv;
    if (!eval_expr(b->lhs.get(), lv)) // always evaluate the left side first
        return false;

    // short-circuit for && and ||
    if (b->op == "&&") {
        if (!truthy(lv)) {
            out = Value::make_int(0); // short-circuit: left is false → result is false
            return true;
        }
        if (!eval_expr(b->rhs.get(), rv))
            return false;
        out = Value::make_int(truthy(rv) ? 1 : 0);
        return true;
    }
    if (b->op == "||") {
        if (truthy(lv)) {
            out = Value::make_int(1); // short-circuit: left is true → result is true
            return true;
        }
        if (!eval_expr(b->rhs.get(), rv))
            return false;
        out = Value::make_int(truthy(rv) ? 1 : 0);
        return true;
    }

    // For all other operators, evaluate both sides before applying the op.
    if (!eval_expr(b->rhs.get(), rv))
        return false;

    // ---- Arithmetic: both operands must be INT ----
    if (b->op == "+") {
        if (lv.kind == Value::Kind::INT && rv.kind == Value::Kind::INT) {
            out = Value::make_int(lv.i + rv.i);
            return true;
        }
        set_error("'+' expects ints");
        return false;
    }
    if (b->op == "-") {
        if (lv.kind == Value::Kind::INT && rv.kind == Value::Kind::INT) {
            out = Value::make_int(lv.i - rv.i);
            return true;
        }
        set_error("'-' expects ints");
        return false;
    }
    if (b->op == "*") {
        if (lv.kind == Value::Kind::INT && rv.kind == Value::Kind::INT) {
            out = Value::make_int(lv.i * rv.i);
            return true;
        }
        set_error("'*' expects ints");
        return false;
    }
    if (b->op == "/") {
        if (lv.kind == Value::Kind::INT && rv.kind == Value::Kind::INT) {
            if (rv.i == 0) {
                set_error("division by zero");
                return false;
            }
            out = Value::make_int(lv.i / rv.i);
            return true;
        }
        set_error("'/' expects ints");
        return false;
    }

    // ---- Equality: works across different kinds (INT vs BYTES → not equal) ----
    if (b->op == "==" || b->op == "!=") {
        if (lv.kind != rv.kind) {
            // Different types are never equal (INT != BYTES always).
            out = Value::make_int(b->op == "!=" ? 1 : 0);
            return true;
        }
        if (lv.kind == Value::Kind::INT)
            out = Value::make_int((lv.i == rv.i) ? 1 : 0);
        else
            out = Value::make_int((lv.bytes == rv.bytes) ? 1 : 0);
        if (b->op == "!=")
            out.i = out.i ? 0 : 1; // invert the equality result for !=
        return true;
    }

    // ---- Ordered comparison: both operands must be INT ----
    if (b->op == "<" || b->op == ">" || b->op == "<=" || b->op == ">=") {
        if (lv.kind != Value::Kind::INT || rv.kind != Value::Kind::INT) {
            set_error("comparison expects ints");
            return false;
        }
        bool res = false;
        if (b->op == "<")
            res = lv.i < rv.i;
        else if (b->op == ">")
            res = lv.i > rv.i;
        else if (b->op == "<=")
            res = lv.i <= rv.i;
        else
            res = lv.i >= rv.i;
        out = Value::make_int(res ? 1 : 0);
        return true;
    }

    set_error("unknown binary operator: " + b->op);
    return false;
}

// eval_call — evaluates a free function call.
// First evaluates all arguments left-to-right, then dispatches to the
// appropriate built-in function by name.
bool Interpreter::eval_call(const CallExpr *c, Value &out)
{
    // Evaluate all arguments into a flat vector of Values.
    std::vector<Value> args;
    for (size_t i = 0; i < c->args.size(); ++i) {
        Value v;
        if (!eval_expr(c->args[i].get(), v))
            return false;
        args.push_back(v);
    }

    // Dispatch to the matching built-in function by name.
    if (c->func == "rand_int")
        return builtin_rand_int(args, out);
    if (c->func == "rand_bytes")
        return builtin_rand_bytes(args, out);
    if (c->func == "sleep")
        return builtin_sleep(args, out);
    if (c->func == "len")
        return builtin_len(args, out);
    if (c->func == "crc32")
        return builtin_crc32(args, out);
    if (c->func == "crc16")
        return builtin_crc16(args, out);
    if (c->func == "byte_at")
        return builtin_byte_at(args, out);
    if (c->func == "hexdump")
        return builtin_hexdump(args, out);
    if (c->func == "printf")
        return builtin_printf(args, out);
    if (c->func == "print")
        return builtin_print(args, out);

    set_error("unknown function: " + c->func);
    return false;
}

// eval_member_call — evaluates a method call on an object (e.g. udp.send).
// Arguments are evaluated first, then dispatched on the obj.method pair.
bool Interpreter::eval_member_call(const MemberCallExpr *c, Value &out)
{
    std::vector<Value> args;
    for (size_t i = 0; i < c->args.size(); ++i) {
        Value v;
        if (!eval_expr(c->args[i].get(), v))
            return false;
        args.push_back(v);
    }

    if (c->obj == "udp" && c->method == "send") {
        // Simulate send; succeed and return 0.
        // A real implementation would create a UDP socket and send `args[0].bytes`.
        out = Value::make_int(0);
        return true;
    }
    if (c->obj == "udp" && c->method == "recv") {
        // Stub: return empty bytes.
        // A real implementation would block on recvfrom() up to `timeout` ms.
        out = Value::make_bytes("");
        return true;
    }

    set_error("unknown member call: " + c->obj + "." + c->method);
    return false;
}

// ---------------------------------------------------------------------------
// Built-in function implementations
// ---------------------------------------------------------------------------

// builtin_rand_int — rand_int(lo, hi)
// Returns a uniformly distributed random int64 in the closed interval [lo, hi].
// std::uniform_int_distribution is the standard C++11 facility for this.
bool Interpreter::builtin_rand_int(const std::vector<Value> &args, Value &out)
{
    if (args.size() != 2 || args[0].kind != Value::Kind::INT || args[1].kind != Value::Kind::INT) {
        set_error("rand_int expects two int args");
        return false;
    }
    int64_t lo = args[0].i;
    int64_t hi = args[1].i;
    if (lo > hi) {
        set_error("rand_int: lo > hi");
        return false;
    }
    std::uniform_int_distribution<int64_t> dist(lo, hi);
    out = Value::make_int(dist(rng_)); // draw one sample from the distribution
    return true;
}

// builtin_rand_bytes — rand_bytes(n)
// Returns a BYTES value of length `n` filled with uniformly random bytes (0–255).
bool Interpreter::builtin_rand_bytes(const std::vector<Value> &args, Value &out)
{
    if (args.size() != 1 || args[0].kind != Value::Kind::INT || args[0].i < 0) {
        set_error("rand_bytes expects one non-negative int arg");
        return false;
    }
    size_t len = static_cast<size_t>(args[0].i);
    std::string s;
    s.resize(len); // pre-allocate the byte buffer
    std::uniform_int_distribution<int> dist(0, 255);
    for (size_t i = 0; i < len; ++i)
        s[i] = static_cast<char>(dist(rng_)); // fill each byte randomly
    out = Value::make_bytes(s);
    return true;
}

// builtin_sleep — sleep(ms)
// Validates the argument but does NOT actually sleep.
// This keeps tests fast and removes the need for mocking.
// A real deployment would add  std::this_thread::sleep_for(...)  here.
bool Interpreter::builtin_sleep(const std::vector<Value> &args, Value &out)
{
    if (args.size() != 1 || args[0].kind != Value::Kind::INT || args[0].i < 0) {
        set_error("sleep expects one non-negative int arg");
        return false;
    }
    // Keep it fast: no actual sleep.
    out = Value::make_int(0);
    return true;
}

// builtin_len — len(x)
// Returns the "length" of a value:
//   INT   → always 0 (integers have no meaningful length in this DSL)
//   BYTES → number of bytes in the string
bool Interpreter::builtin_len(const std::vector<Value> &args, Value &out)
{
    if (args.size() != 1) {
        set_error("len expects one arg");
        return false;
    }
    if (args[0].kind == Value::Kind::INT) {
        out = Value::make_int(0); // len of an integer is 0 by convention
        return true;
    }
    out = Value::make_int(static_cast<int64_t>(args[0].bytes.size()));
    return true;
}

// builtin_crc32 — crc32(data)
// Computes the CRC-32 checksum of `data` (must be BYTES).
// The result is returned as an INT (stored as int64_t; the value fits in
// uint32_t but is widened to avoid sign issues).
bool Interpreter::builtin_crc32(const std::vector<Value> &args, Value &out)
{
    if (args.size() != 1 || args[0].kind != Value::Kind::BYTES) {
        set_error("crc32 expects one bytes arg");
        return false;
    }
    out = Value::make_int(static_cast<int64_t>(crc32(args[0].bytes)));
    return true;
}

// builtin_print — print(arg1, arg2, ...)
// Writes space-separated values to stdout followed by a newline.
//   INT   values → printed as decimal numbers
//   BYTES values → printed as  <bytes len=N>  (raw bytes are not printed)
// Always returns INT 0.
bool Interpreter::builtin_print(const std::vector<Value> &args, Value &out)
{
    std::ostringstream oss;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i)
            oss << ' '; // space between values
        if (args[i].kind == Value::Kind::INT)
            oss << args[i].i;
        else
            oss << "<bytes len=" << args[i].bytes.size() << ">";
    }
    std::cout << oss.str() << "\n";
    out = Value::make_int(0);
    return true;
}

// builtin_crc16 — crc16(data)
// Computes the CRC-16/ARC (IBM) checksum of `data` (must be BYTES).
// Returns the 16-bit checksum widened to INT.
bool Interpreter::builtin_crc16(const std::vector<Value> &args, Value &out)
{
    if (args.size() != 1 || args[0].kind != Value::Kind::BYTES) {
        set_error("crc16 expects one bytes arg");
        return false;
    }
    out = Value::make_int(static_cast<int64_t>(crc16(args[0].bytes)));
    return true;
}

// builtin_byte_at — byte_at(data, idx)
// Returns the byte value (0–255) at position `idx` in `data` as an INT.
// Errors on out-of-range access.
bool Interpreter::builtin_byte_at(const std::vector<Value> &args, Value &out)
{
    if (args.size() != 2 || args[0].kind != Value::Kind::BYTES ||
        args[1].kind != Value::Kind::INT) {
        set_error("byte_at expects a bytes arg and an int index");
        return false;
    }
    int64_t idx = args[1].i;
    if (idx < 0 || static_cast<size_t>(idx) >= args[0].bytes.size()) {
        set_error("byte_at index out of range");
        return false;
    }
    out = Value::make_int(static_cast<unsigned char>(args[0].bytes[static_cast<size_t>(idx)]));
    return true;
}

// builtin_hexdump — hexdump(data)
// Prints `data` as a classic hex+ASCII dump to stdout (16 bytes per row):
//   0000  xx xx xx xx xx xx xx xx  xx xx xx xx xx xx xx xx  |................|
// Returns INT 0.
bool Interpreter::builtin_hexdump(const std::vector<Value> &args, Value &out)
{
    if (args.size() != 1 || args[0].kind != Value::Kind::BYTES) {
        set_error("hexdump expects one bytes arg");
        return false;
    }
    const std::string &data = args[0].bytes;
    static const char hex[] = "0123456789abcdef";
    size_t n = data.size();
    for (size_t off = 0; off < n; off += 16) {
        // Offset column (4 hex digits).
        char buf[8];
        std::snprintf(buf, sizeof(buf), "%04x  ", static_cast<unsigned>(off));
        std::cout << buf;
        // Hex column: two nibbles per byte, extra space after byte 7.
        for (size_t i = off; i < off + 16; ++i) {
            if (i < n) {
                unsigned char b = static_cast<unsigned char>(data[i]);
                std::cout << hex[b >> 4] << hex[b & 0xf] << ' ';
            } else {
                std::cout << "   "; // padding for short last row
            }
            if (i == off + 7)
                std::cout << ' '; // extra gap after 8 bytes
        }
        // ASCII column.
        std::cout << " |";
        for (size_t i = off; i < off + 16 && i < n; ++i) {
            unsigned char c = static_cast<unsigned char>(data[i]);
            std::cout << (std::isprint(c) ? static_cast<char>(c) : '.');
        }
        std::cout << "|\n";
    }
    out = Value::make_int(0);
    return true;
}

// builtin_printf — printf(fmt, arg1, arg2, ...)
// Minimal C-style formatted output.  Supported specifiers:
//   %d / %i  — print INT as decimal
//   %x       — print INT as lowercase hex
//   %s       — print BYTES as a raw string
//   %%       — literal percent sign
// Returns INT 0.
bool Interpreter::builtin_printf(const std::vector<Value> &args, Value &out)
{
    if (args.empty() || args[0].kind != Value::Kind::BYTES) {
        set_error("printf expects a format string as first arg");
        return false;
    }
    const std::string &fmt = args[0].bytes;
    size_t arg_idx = 1;
    std::ostringstream oss;
    for (size_t i = 0; i < fmt.size(); ++i) {
        if (fmt[i] != '%' || i + 1 >= fmt.size()) {
            oss << fmt[i];
            continue;
        }
        char spec = fmt[++i];
        if (spec == '%') {
            oss << '%';
        } else if (spec == 'd' || spec == 'i') {
            if (arg_idx >= args.size() || args[arg_idx].kind != Value::Kind::INT) {
                set_error("printf: expected int arg for %" + std::string(1, spec));
                return false;
            }
            oss << args[arg_idx++].i;
        } else if (spec == 'x') {
            if (arg_idx >= args.size() || args[arg_idx].kind != Value::Kind::INT) {
                set_error("printf: expected int arg for %x");
                return false;
            }
            oss << std::hex << args[arg_idx++].i << std::dec;
        } else if (spec == 's') {
            if (arg_idx >= args.size() || args[arg_idx].kind != Value::Kind::BYTES) {
                set_error("printf: expected string arg for %s");
                return false;
            }
            oss << args[arg_idx++].bytes;
        } else {
            oss << '%' << spec; // unknown specifier — pass through unchanged
        }
    }
    std::cout << oss.str();
    out = Value::make_int(0);
    return true;
}
