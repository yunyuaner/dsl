// ast.h — Abstract Syntax Tree (AST) node definitions.
//
// The AST is the data structure produced by the parser and consumed by the
// interpreter.  It is a tree where:
//   - Leaf nodes represent concrete values: integer literals, variable names.
//   - Interior nodes represent operations, control flow, and statements.
//
// The word "abstract" means we have discarded irrelevant syntax details
// (parentheses, whitespace, newlines) and kept only the semantic structure.
//
// Example: the source line  a = 1 + 2 * 3  becomes:
//
//   AssignStmt("a")
//     └── BinaryExpr("+")
//           ├── IntExpr(1)
//           └── BinaryExpr("*")
//                 ├── IntExpr(2)
//                 └── IntExpr(3)
//
// Note that multiplication is nested deeper — operator precedence is
// encoded by the tree structure itself, so the interpreter never needs
// to reconsider it.
//
// Memory management:
//   All AST nodes are heap-allocated and owned by their parent via
//   std::unique_ptr<>.  Destroying the root (Program) automatically
//   destroys the entire tree.  No manual delete calls are needed.
//
// Serialisation:
//   Every node implements dump() (indented text) and dump_json() (JSON).
//   These are used by the --dump-ast and --dump-ast=json CLI flags.

#pragma once
#include <cstdint>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

// ===========================================================================
// Expression nodes — represent computations that produce a Value at runtime.
// ===========================================================================

enum class Type { Unknown, Int, Bytes, String };

struct SourcePos {
    int line = 1;
    int col = 1;
};

struct SourceSpan {
    SourcePos start;
};

// Base class for all expression nodes.
// Pure-virtual dump/dump_json allow polymorphic serialisation.
struct Expr {
    virtual ~Expr()
    {
    }
    Type type = Type::Unknown;
    SourceSpan span;
    // Writes a human-readable indented representation to `os`.
    // `indent` is the number of leading spaces to prepend.
    virtual void dump(std::ostream &os, int indent) const = 0;
    // Writes a JSON representation to `os` (no indentation applied inside).
    virtual void dump_json(std::ostream &os, int indent) const = 0;
};

// An integer literal, e.g.  42  or  0.
struct IntExpr : public Expr {
    int64_t v = 0; // the literal value
    explicit IntExpr(int64_t x) : v(x)
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// A string literal, e.g. "hello"
struct StringExpr : public Expr {
    std::string val;
    explicit StringExpr(const std::string &v) : val(v)
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// A variable reference, e.g.  x  or  payload.
// At runtime the interpreter looks up `name` in its variable environment.
struct VarExpr : public Expr {
    std::string name; // the variable name as it appeared in source
    explicit VarExpr(const std::string &n) : name(n)
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// A free function call, e.g.  rand_int(1, 100)  or  print(x, y).
struct CallExpr : public Expr {
    std::string func;                         // function name
    std::vector<std::unique_ptr<Expr>> args;  // evaluated left-to-right at runtime
    CallExpr(const std::string &f, std::vector<std::unique_ptr<Expr>> a)
        : func(f), args(std::move(a))
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// A method call on an object, e.g.  udp.send(payload).
// Currently only the synthetic "udp" object is supported.
struct MemberCallExpr : public Expr {
    std::string obj;                          // object name (e.g. "udp")
    std::string method;                       // method name (e.g. "send")
    std::vector<std::unique_ptr<Expr>> args;  // call arguments
    MemberCallExpr(const std::string &o, const std::string &m, std::vector<std::unique_ptr<Expr>> a)
        : obj(o), method(m), args(std::move(a))
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// A binary (two-operand) expression, e.g.  a + b,  x == y,  p && q.
// The `op` string stores the operator as text ("+", "==", "&&", etc.).
struct BinaryExpr : public Expr {
    std::string op;              // operator string: "+", "-", "*", "/",
                                 // "==", "!=", "<", ">", "<=", ">=", "&&", "||"
    std::unique_ptr<Expr> lhs;   // left-hand side operand
    std::unique_ptr<Expr> rhs;   // right-hand side operand
    BinaryExpr(const std::string &o, std::unique_ptr<Expr> l, std::unique_ptr<Expr> r)
        : op(o), lhs(std::move(l)), rhs(std::move(r))
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// A unary (single-operand) expression, e.g.  !x,  -n,  +v.
// `op` is one of "!", "-", "+".
struct UnaryExpr : public Expr {
    std::string op;               // operator: "!", "-", or "+"
    std::unique_ptr<Expr> operand; // the single operand
    UnaryExpr(const std::string &o, std::unique_ptr<Expr> e) : op(o), operand(std::move(e))
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// ===========================================================================
// Statement nodes — represent actions that are executed for their side effects.
// ===========================================================================

// Base class for all statement nodes.
struct Stmt {
    virtual ~Stmt()
    {
    }
    SourceSpan span;
    virtual void dump(std::ostream &os, int indent) const = 0;
    virtual void dump_json(std::ostream &os, int indent) const = 0;
};

// Variable assignment:  name = rhs
// Evaluates `rhs` and stores the result in the interpreter's variable table.
struct AssignStmt : public Stmt {
    std::string name;           // left-hand side variable name
    std::unique_ptr<Expr> rhs;  // right-hand side expression to evaluate
    AssignStmt(const std::string &n, std::unique_ptr<Expr> e) : name(n), rhs(std::move(e))
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// An expression used as a statement (called for side effects, result discarded).
// Example:  udp.send(payload)  or  print(x)
struct ExprStmt : public Stmt {
    std::unique_ptr<Expr> expr; // the expression to evaluate
    explicit ExprStmt(std::unique_ptr<Expr> e) : expr(std::move(e))
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// A braced block of statements:  { stmt; stmt; ... }
// Blocks are the bodies of loop, if, while, and also appear as standalone
// units when the parser emits error-recovery placeholders.
struct BlockStmt : public Stmt {
    std::vector<std::unique_ptr<Stmt>> stmts; // ordered list of statements
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// A named loop block:  loop [name] { ... }
// In the current interpreter, the body executes exactly once.
// The optional `name` is stored for diagnostic / dump purposes only.
struct LoopStmt : public Stmt {
    std::string name;                // optional label (may be empty)
    std::unique_ptr<BlockStmt> body; // the block to execute
    LoopStmt(const std::string &n, std::unique_ptr<BlockStmt> b) : name(n), body(std::move(b))
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// An if / else if / else statement.
// `else_body` is null (no else), a BlockStmt (plain else), or an IfStmt (else if).
struct IfStmt : public Stmt {
    std::unique_ptr<Expr> cond;            // condition expression
    std::unique_ptr<BlockStmt> then_block; // branch taken when cond is truthy
    std::unique_ptr<Stmt> else_body;       // null | BlockStmt | IfStmt
    IfStmt(std::unique_ptr<Expr> c, std::unique_ptr<BlockStmt> t, std::unique_ptr<Stmt> e)
        : cond(std::move(c)), then_block(std::move(t)), else_body(std::move(e))
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// A while loop:  while (cond) { ... }
// The interpreter re-evaluates `cond` before each iteration.
// A guard of 100,000 iterations prevents infinite loops from hanging.
struct WhileStmt : public Stmt {
    std::unique_ptr<Expr> cond;           // loop-continuation condition
    std::unique_ptr<BlockStmt> body;      // loop body
    WhileStmt(std::unique_ptr<Expr> c, std::unique_ptr<BlockStmt> b)
        : cond(std::move(c)), body(std::move(b))
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// A break statement: break
struct BreakStmt : public Stmt {
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// A C-style for loop:  for (var = init; cond; var = step) { ... }
// Both the init and step are simple variable assignments (same var or different).
struct ForStmt : public Stmt {
    std::string init_var;              // variable assigned in init clause
    std::unique_ptr<Expr> init_expr;   // initial value expression
    std::unique_ptr<Expr> cond;        // loop-continuation condition
    std::string step_var;              // variable assigned in step clause
    std::unique_ptr<Expr> step_expr;   // step value expression
    std::unique_ptr<BlockStmt> body;   // loop body
    ForStmt(const std::string &iv, std::unique_ptr<Expr> ie,
            std::unique_ptr<Expr> c,
            const std::string &sv, std::unique_ptr<Expr> se,
            std::unique_ptr<BlockStmt> b)
        : init_var(iv), init_expr(std::move(ie)), cond(std::move(c)),
          step_var(sv), step_expr(std::move(se)), body(std::move(b))
    {
    }
    void dump(std::ostream &os, int indent) const override;
    void dump_json(std::ostream &os, int indent) const override;
};

// ===========================================================================
// Program — the root node of the AST.
// Holds the top-level list of statements parsed from the source file.
// ===========================================================================
struct Program {
    std::vector<std::unique_ptr<Stmt>> stmts; // top-level statement list

    // Writes the entire tree as indented text to `os`.
    void dump(std::ostream &os) const;

    // Writes the entire tree as a JSON object to `os`.
    void dump_json(std::ostream &os) const;
};
