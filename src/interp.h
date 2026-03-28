// interp.h — Tree-walking interpreter for the DSL compiler.
//
// The interpreter is the final phase of the compiler pipeline.  It receives
// the Program AST produced by the parser and executes it directly by
// recursively walking the tree nodes.
//
// This approach is called a "tree-walking interpreter" (or AST interpreter).
// It is the simplest way to execute a language once you have an AST:
//   - No separate code-generation step is needed.
//   - The AST itself is the "executable representation".
//   - Easy to implement and debug.
//
// The trade-off is performance: each operation requires pointer chasing
// through heap-allocated nodes.  For a scripting DSL that sleeps between
// network operations, this is entirely acceptable.
//
// Runtime value system
// ─────────────────────
// Every expression evaluates to a Value.  There are two value types:
//   INT   — a 64-bit signed integer (used for arithmetic, comparisons,
//            loop counters, and boolean results: 0 = false, non-zero = true)
//   BYTES — an arbitrary byte string (returned by rand_bytes(); used as
//            UDP payloads and CRC32 inputs)
//
// Variable environment
// ─────────────────────
// Variables are stored in a flat std::map<string, Value> called env_.
// There is no scope nesting — all variables are global within a script run.
//
// Built-in functions (dispatched by name in eval_call):
//   rand_int(lo, hi)  — uniform random integer in [lo, hi]
//   rand_bytes(n)     — n random bytes
//   sleep(ms)         — no-op in current impl (does not actually sleep)
//   len(x)            — 0 for INT, byte count for BYTES
//   crc32(data)       — CRC-32 checksum of a BYTES value
//   print(...)        — print space-separated values to stdout

#pragma once
#include "ast.h"
#include <map>
#include <random>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// RuntimeError — error state for one interpreter run.
// ---------------------------------------------------------------------------
struct RuntimeError {
    bool ok = true;      // true → no error;  false → a runtime error occurred
    std::string message; // human-readable description of the error
};

// ---------------------------------------------------------------------------
// Value — a runtime value that an expression can evaluate to.
//
// This is a tagged union: `kind` tells you which field is active.
// ---------------------------------------------------------------------------
struct Value {
    // The two value types supported by the DSL runtime.
    enum class Kind { INT, BYTES };

    Kind kind = Kind::INT; // active type tag
    int64_t i = 0;         // integer value (valid when kind == INT)
    std::string bytes;     // byte string  (valid when kind == BYTES)

    // Factory helpers — cleaner than setting fields directly.
    static Value make_int(int64_t v)
    {
        Value x;
        x.kind = Kind::INT;
        x.i = v;
        return x;
    }
    static Value make_bytes(const std::string &b)
    {
        Value x;
        x.kind = Kind::BYTES;
        x.bytes = b;
        return x;
    }
};

// ---------------------------------------------------------------------------
// Interpreter — walks the AST and executes each node.
//
// Usage:
//   Interpreter itp;
//   if (!itp.run(prog)) {
//       std::cerr << itp.error().message << "\n";
//   }
// ---------------------------------------------------------------------------
class Interpreter
{
  public:
    // Constructs an Interpreter and seeds the RNG from std::random_device.
    Interpreter();

    // Executes all top-level statements in `prog`.
    // Returns true on success; false if a runtime error occurs.
    bool run(const Program &prog);

    // Returns the first runtime error that was recorded, if any.
    const RuntimeError &error() const
    {
        return err_;
    }

  private:
    RuntimeError err_;                   // accumulated runtime error state
    std::map<std::string, Value> env_;   // variable environment: name → Value
    std::mt19937 rng_;                   // Mersenne-Twister RNG for rand_int/rand_bytes
    bool break_pending_ = false;         // set true by BreakStmt; cleared by loop executors

    // Records a runtime error (only the first one is kept).
    // Sets err_.ok = false so the caller can propagate false up the call stack.
    void set_error(const std::string &msg);

    // ---- Statement executors ----
    // Each exec_* function corresponds to one statement node type.
    // Returns false (and sets err_) on error; returns true on success.

    // Dispatches to the appropriate exec_* function using dynamic_cast<>.
    // dynamic_cast<> asks "is this base pointer actually pointing to type T?"
    // and returns nullptr if not — allowing safe runtime type-checking.
    bool exec_stmt(const Stmt *s);

    // Executes each statement in the block in order.
    bool exec_block(const BlockStmt *b);

    // Executes the loop body exactly once.
    // (In the current design, 'loop' is a named block marker, not a loop.)
    bool exec_loop(const LoopStmt *l);

    // Evaluates the condition and executes the appropriate branch.
    bool exec_if(const IfStmt *i);

    // Repeatedly evaluates the condition and executes the body.
    // Hard limit of 100,000 iterations prevents infinite loops from
    // hanging the process indefinitely.
    bool exec_while(const WhileStmt *w);

    // Evaluates init, then repeatedly checks cond and executes body+step.
    // Same iteration guard as exec_while.  Supports break.
    bool exec_for(const ForStmt *f);

    // ---- Expression evaluators ----
    // Each eval_* function corresponds to one expression node type.
    // On success, stores the result in `out` and returns true.
    // On error,   sets err_ and returns false.

    // Dispatches to the appropriate eval_* function via dynamic_cast<>.
    bool eval_expr(const Expr *e, Value &out);

    // Handles BinaryExpr: arithmetic, comparisons, and short-circuit &&/||.
    // Short-circuit: for &&, the RHS is only evaluated if the LHS is truthy.
    //                for ||, the RHS is only evaluated if the LHS is falsy.
    bool eval_binary(const BinaryExpr *b, Value &out);

    // Handles UnaryExpr: logical NOT (!), arithmetic negation (-), identity (+).
    bool eval_unary(const UnaryExpr *u, Value &out);

    // Handles CallExpr: evaluates all arguments, then dispatches to a builtin.
    bool eval_call(const CallExpr *c, Value &out);

    // Handles MemberCallExpr: evaluates arguments, dispatches on obj.method.
    // Currently only "udp.send" is recognised.
    bool eval_member_call(const MemberCallExpr *c, Value &out);

    // ---- Built-in function implementations ----

    // rand_int(lo, hi) — returns a uniformly distributed random int64 in [lo, hi].
    bool builtin_rand_int(const std::vector<Value> &args, Value &out);

    // rand_bytes(n) — returns a BYTES value of `n` random bytes (each 0–255).
    bool builtin_rand_bytes(const std::vector<Value> &args, Value &out);

    // sleep(ms) — argument-validated no-op (does not actually sleep).
    bool builtin_sleep(const std::vector<Value> &args, Value &out);

    // len(x) — returns 0 for INT values; byte count for BYTES values.
    bool builtin_len(const std::vector<Value> &args, Value &out);

    // crc32(data) — CRC-32 (IEEE 802.3 / Ethernet polynomial 0xEDB88320).
    bool builtin_crc32(const std::vector<Value> &args, Value &out);

    // print(...) — writes space-separated values to stdout, then a newline.
    //   INT   values are printed as decimal numbers.
    //   BYTES values are printed as  <bytes len=N>.
    bool builtin_print(const std::vector<Value> &args, Value &out);

    // crc16(data) — CRC-16/ARC (IBM) checksum, polynomial 0xA001 (reflected 0x8005).
    bool builtin_crc16(const std::vector<Value> &args, Value &out);

    // byte_at(data, idx) — byte value (0–255) at position idx in a BYTES value.
    bool builtin_byte_at(const std::vector<Value> &args, Value &out);

    // hexdump(data) — prints a hex+ASCII dump (16 bytes/row) to stdout.
    bool builtin_hexdump(const std::vector<Value> &args, Value &out);

    // printf(fmt, ...) — formatted print; supports %d/%i, %x, %s, %%.
    bool builtin_printf(const std::vector<Value> &args, Value &out);

    // ---- Helper ----

    // Returns true if `v` should be treated as a "true" value:
    //   INT   → non-zero
    //   BYTES → non-empty string
    // This mirrors Python's truthiness rules rather than requiring strict bool.
    static bool truthy(const Value &v);
};
