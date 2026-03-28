# dslc — Design Document

## Table of Contents

1. [Project Overview](#1-project-overview)
2. [What Is a Compiler? (Background for Non-Experts)](#2-what-is-a-compiler-background-for-non-experts)
3. [The dslc Pipeline at a Glance](#3-the-dslc-pipeline-at-a-glance)
4. [Phase 1 — Preprocessor](#4-phase-1--preprocessor)
5. [Phase 2 — Lexer (Tokenizer)](#5-phase-2--lexer-tokenizer)
6. [Phase 3 — Parser](#6-phase-3--parser)
7. [Phase 3b — Type Checker](#7-phase-3b--type-checker)
8. [Phase 4 — Abstract Syntax Tree (AST)](#8-phase-4--abstract-syntax-tree-ast)
9. [Phase 5 — Interpreter](#9-phase-5--interpreter)
10. [Error Handling Strategy](#10-error-handling-strategy)
11. [The DSL Language Reference](#11-the-dsl-language-reference)
12. [CLI and Entry Point](#12-cli-and-entry-point)
13. [Testing Architecture](#13-testing-architecture)
14. [Key Design Decisions and Trade-offs](#14-key-design-decisions-and-trade-offs)

---

## 1. Project Overview

**dslc** is a small compiler and interpreter for a custom Domain-Specific Language (DSL). The language is designed for scripting network testing scenarios — for example, generating random payloads, computing checksums, sending UDP packets, and controlling timing with sleep calls.

The entire toolchain is written in C++11, in roughly 2,500 lines of code, and produces a single executable called `dslc` (or `dslc.exe` on Windows).

A typical DSL script looks like this:

```dsl
%define PAYLOAD_LEN 64

loop main {
  payload = rand_bytes(${PAYLOAD_LEN})
  cksum   = crc32(payload)
  udp.send(payload)
  sleep(10)
}
```

The compiler processes this script through **six sequential phases**:

```
Source File (.dsl)
     │
     ▼
 Preprocessor      ← expands %define / %if / ${VAR}
     │
     ▼
   Lexer            ← splits text into tokens (words/symbols)
     │
     ▼
   Parser           ← builds a tree structure from tokens
     │
     ▼
 Type Checker       ← validates types and built-in call signatures
     │
     ▼
     AST            ← the tree that represents the program
     │
     ▼
 Interpreter        ← walks the tree and executes it
```

---

## 2. What Is a Compiler? (Background for Non-Experts)

A **compiler** translates source code (human-readable text) into a form a computer can work with — either machine code, bytecode, or (in this project's case) direct execution.

Every compiler, no matter how large or small, does the same basic work in stages. Think of it like translating a sentence from Chinese to English:

1. **You first identify individual words** (lexing / tokenization)
2. **You figure out the grammar structure** — subject, verb, object (parsing)
3. **You check that the sentence makes semantic sense** (type checking / semantic analysis)
4. **You build a meaning from that structure** (AST)
5. **You produce the output** — translated text, or in our case, execution results (interpretation)

This project implements all of these stages plus a preparatory **preprocessor** step. Let's walk through each one.

---

## 3. The dslc Pipeline at a Glance

```
┌─────────────────────────────────────────────────────────────┐
│                        main.cpp                             │
│  reads file → calls each phase in sequence → reports errors │
└─────┬───────────────────────────────────────────────────────┘
      │ raw text (std::string)
      ▼
┌─────────────────────┐
│   Preprocessor      │  preprocess.h / preprocess.cpp
│  (text → text)      │  handles %define, %set, %if, ${VAR}
└─────┬───────────────┘
      │ expanded text (std::string)
      ▼
┌─────────────────────┐
│     Lexer           │  lexer.h / lexer.cpp
│  (text → tokens)   │  splits text into a stream of Token structs
└─────┬───────────────┘
      │ stream of Token (pulled on demand)
      ▼
┌─────────────────────┐
│     Parser          │  parser.h / parser.cpp
│  (tokens → AST)    │  recursive-descent parser
└─────┬───────────────┘
      │ Program (root AST node)
      ▼
┌─────────────────────┐
│   Type Checker      │  typecheck.h / typecheck.cpp
│  (AST → errors)    │  validates types, call signatures, break depth
└─────┬───────────────┘
      │ Program (same AST, annotated with types)
      ▼
┌─────────────────────┐
│   Interpreter       │  interp.h / interp.cpp
│  (AST → execution) │  tree-walking interpreter
└─────────────────────┘
```

Data flows strictly **downward** — no phase reaches back up to a previous one. This keeps the code clean and testable independently.

---

## 4. Phase 1 — Preprocessor

### What it does

The preprocessor runs **before** the compiler itself sees the source code. It processes special directives that start with `%` and produces a clean, expanded text string that the lexer will then tokenize.

This is the same concept as the C preprocessor (`#define`, `#ifdef`), but with `%` instead of `#`.

### Why is a preprocessor useful?

Without a preprocessor, every constant in a script would be "magic numbers" scattered throughout the code. The preprocessor lets you write:

```dsl
%define MAX_LEN 1400
payload = rand_bytes(${MAX_LEN})
```

...instead of hardcoding `1400` everywhere.

### Supported directives

| Directive | Syntax | Effect |
|-----------|--------|--------|
| `%define` | `%define NAME value` | Stores `value` as a text macro named `NAME` |
| `%set` | `%set NAME expr` | Evaluates integer expression `expr`, stores result as text |
| `%if` | `%if condition` | Begins a conditional block |
| `%elif` | `%elif condition` | Alternative condition |
| `%else` | `%else` | Fallback block |
| `%endif` | `%endif` | Ends conditional block |

Macro values are substituted in-line using `${NAME}` syntax:

```dsl
%define HOST 127.0.0.1
%set PORT 8000 + 80
connect(${HOST}, ${PORT})    // becomes: connect(127.0.0.1, 8080)
```

### How it works internally

The preprocessor processes the source **line by line** (in `process_line()`):

1. If a line starts with `%`, it is a directive → call `handle_directive()`.
2. Otherwise, if the current conditional scope is "active", apply `${VAR}` substitution and emit the line to the output.
3. If the current scope is "inactive" (inside a false `%if` branch), skip the line entirely.

#### Conditional scope tracking with a stack

This is the key data structure insight. The preprocessor maintains a stack (`if_stack_`) of `IfFrame` objects, one frame pushed per `%if`:

```cpp
struct IfFrame {
    bool parent_active;  // was the surrounding scope active?
    bool taking;         // is the current branch being emitted?
    bool branch_taken;   // has any branch been taken yet? (for %elif/%else)
};
```

Think of it like nesting parentheses: every `%if` pushes a frame, every `%endif` pops one. `current_active()` is true only when **all** frames on the stack are in `taking=true` state.

**Example trace for:**
```dsl
%if 0
  skipped line
%else
  visible line
%endif
```

| Event | Stack state |
|-------|-------------|
| `%if 0` pushed | `[{parent=true, taking=false, taken=false}]` |
| `skipped line` | `current_active()=false` → skip |
| `%else` | frame updated: `taking=true, taken=true` |
| `visible line` | `current_active()=true` → emit |
| `%endif` | frame popped |

#### Expression evaluator inside the preprocessor

The `%set` and `%if` directives need to evaluate integer arithmetic. The preprocessor has its own **mini-compiler inside** — a tiny lexer (`Preprocessor::Lexer`) and a recursive-descent expression parser (`ExprParser`) that handles:

```
or → and → equality → relational → addition → multiplication → unary → primary
```

This recursive structure encodes **operator precedence** directly: multiplication binds tighter than addition, which binds tighter than comparison, and so on. We explain this technique in detail in the Parser section.

---

## 5. Phase 2 — Lexer (Tokenizer)

### Concept: what is tokenization?

Raw source code is just a string of characters. The **lexer** (also called a *tokenizer* or *scanner*) breaks that string into a sequence of meaningful **tokens** — the smallest units the grammar cares about.

Think of it like breaking a sentence into individual words and punctuation marks before parsing its grammar.

**Example:**

Input text: `x = rand_int(1, 100) + 2`

Output token stream:
```
IDENT    "x"
EQUAL    "="
IDENT    "rand_int"
LPAREN   "("
INT      1
COMMA    ","
INT      100
RPAREN   ")"
PLUS     "+"
INT      2
NEWLINE
```

### Token types

All token kinds are defined in the `TokKind` enum ([src/lexer.h](src/lexer.h)):

| Category | Tokens |
|----------|--------|
| End-of-input | `EOF_TOK` |
| Statement terminator | `NEWLINE` (also `;`) |
| Keywords | `KW_LOOP`, `KW_IF`, `KW_ELSE`, `KW_WHILE`, `KW_FOR`, `KW_BREAK` |
| Identifiers | `IDENT` |
| Literals | `INT` (decimal / hex `0x` / octal `0o`; stored as `int64_t`), `STRING` (double-quoted string) |
| Arithmetic | `PLUS`, `MINUS`, `STAR`, `SLASH` |
| Comparison | `EQEQ`, `NEQ`, `LT`, `GT`, `LTE`, `GTE` |
| Logical | `AND_AND`, `OR_OR`, `BANG` |
| Delimiters | `LBRACE`, `RBRACE`, `LPAREN`, `RPAREN` |
| Other | `EQUAL`, `COMMA`, `DOT` |

Notice that `;` and `\n` both produce `NEWLINE` tokens. This means the language is newline-sensitive for statement termination, but also accepts semicolons (like C) as an alternative. The `for` loop header uses `;` as a clause separator — the lexer treats them identically, so `skip_newlines()` in the parser absorbs them.

### String literal lexing

String literals are enclosed in double quotes (`"..."`). The lexer processes escape sequences inside `lex_string()`:

| Escape | Result |
|--------|--------|
| `\n` | newline (0x0A) |
| `\r` | carriage return (0x0D) |
| `\t` | tab (0x09) |
| `\\` | backslash |
| `\"` | double quote |

Unrecognized escapes (e.g., `\z`) produce a lexer error.

### The Lexer class

The `Lexer` class ([src/lexer.h](src/lexer.h)) is a **pull-based** (on-demand) tokenizer. It does not produce all tokens at once; instead the parser calls `lx.next()` to get one token at a time. This design:

- Uses less memory (no buffering the entire token list)
- Enables the parser to "peek ahead" by simply calling `next()` and saving the result

The lexer holds:
- `s_` — reference to the source string
- `i_` — current byte position (the "cursor")
- `line_`, `col_` — current position for error messages

Key internal methods in `Lexer::next()`:

1. **Skip whitespace** (but not newlines — those are significant tokens)
2. **Match newlines** `\n` and `\r\n` → emit `NEWLINE`
3. **Skip `//` line comments** → call `next()` recursively
4. **Match identifiers/keywords**: consume chars while `isalnum || '_'`, then check against keyword table
5. **Match integers**: consume digits, check for overflow using `(v > (LLONG_MAX - d) / 10)`
6. **Match string literals**: call `lex_string()` when `"` is seen
7. **Match 2-character operators**: peek at `peek2()` to detect `==`, `!=`, `<=`, `>=`, `&&`, `||`
8. **Match single-character operators**: simple `switch`

**UTF-8 BOM handling**: the lexer silently skips the 3-byte UTF-8 BOM (`0xEF 0xBB 0xBF`) that some text editors add to the start of files.

### Error model

The lexer uses a **fail-fast, stop-on-first-error** model. Once `err_.ok` is set to false, all subsequent calls to `next()` return `EOF_TOK` immediately. The error is then surfaced to the parser which forwards it as a `ParseError`.

---

## 6. Phase 3 — Parser

### Concept: what is parsing?

The parser takes the flat stream of tokens from the lexer and builds a **tree** that reflects the grammatical structure of the program.

Consider the expression `1 + 2 * 3`. The tokens are `INT(1) PLUS INT(2) STAR INT(3)`. But the expression has structure — multiplication binds tighter than addition, so the *intended* meaning is `1 + (2 * 3)`, not `(1 + 2) * 3`. The parser's job is to recover that structure.

The output is a **Program** — a root node containing a list of statements, each of which may contain expressions, which may contain sub-expressions, forming a tree.

### Technique: Recursive-Descent Parsing

This project uses **recursive-descent parsing**, one of the simplest and most intuitive parsing techniques. The idea:

- Write one function per grammar rule
- Each function consumes exactly the tokens it needs from the stream
- Nested rules call each other recursively

The grammar for this DSL:

```
program     → stmt* EOF
stmt        → loop_stmt | if_stmt | while_stmt | for_stmt | break_stmt
            | assign_stmt | expr_stmt

loop_stmt   → 'loop' IDENT? block
if_stmt     → 'if' '(' expr ')' block else_clause?
else_clause → 'else' 'if' '(' expr ')' block else_clause?
            | 'else' block
while_stmt  → 'while' '(' expr ')' block
for_stmt    → 'for' '(' IDENT '=' expr ';' expr ';' IDENT '=' expr ')' block
break_stmt  → 'break'
assign_stmt → IDENT '=' expr
expr_stmt   → expr

block       → '{' stmt* '}'

expr        → logical_or
logical_or  → logical_and ('||' logical_and)*
logical_and → equality ('&&' equality)*
equality    → relational (('==' | '!=') relational)*
relational  → add (('<' | '>' | '<=' | '>=') add)*
add         → mul (('+' | '-') mul)*
mul         → unary (('*' | '/') unary)*
unary       → ('!' | '-' | '+') unary | primary
primary     → INT | STRING | IDENT ('(' args ')' | '.' IDENT '(' args ')' | ε)
            | '(' expr ')'
```

Each line of this grammar is implemented as one function in [src/parser.cpp](src/parser.cpp). For example, `parse_add()` calls `parse_mul()` repeatedly:

```cpp
// add := mul (('+' | '-') mul)*
std::unique_ptr<Expr> Parser::parse_add() {
    std::unique_ptr<Expr> lhs = parse_mul();
    while (cur_.kind == PLUS || cur_.kind == MINUS) {
        std::string op = (cur_.kind == PLUS) ? "+" : "-";
        consume1(cur_.kind, "add op");
        std::unique_ptr<Expr> rhs = parse_mul();
        lhs.reset(new BinaryExpr(op, std::move(lhs), std::move(rhs)));
    }
    return lhs;
}
```

**Why does this structure enforce operator precedence?**

The key insight: a rule that appears **lower** in the call chain binds **more tightly**. Here:

```
parse_expr → parse_logical_or → parse_logical_and → parse_equality
          → parse_relational → parse_add → parse_mul → parse_unary → parse_primary
```

`parse_mul` calls `parse_unary`, not `parse_add` — meaning `*` and `/` will always group their operands before `+` and `-` get a chance to absorb them. This naturally encodes the familiar rule that multiplication has higher precedence than addition.

### for loop parsing

The `for` loop header uses `;` as a clause separator:

```dsl
for (i = 0; i < 10; i = i + 1) { ... }
```

Since `;` is lexed as `NEWLINE`, the parser calls `skip_newlines()` between each clause — the same mechanism that handles whitespace between statements.

### else if chaining

`else if` is handled by making `IfStmt::else_body` a `unique_ptr<Stmt>` (rather than `unique_ptr<BlockStmt>`). After parsing `else`, the parser checks whether the next token is `if`:

```cpp
// In parse_if_stmt():
if (cur_.kind == KW_ELSE) {
    advance1();
    if (cur_.kind == KW_IF) {
        // Recurse — produces a nested IfStmt as the else body
        else_body = parse_if_stmt();
    } else {
        // Plain else block
        else_body = parse_block();
    }
}
```

This means `else if` chains are represented as a **linked list of nested IfStmt nodes** in the AST — there is no special `ElseIfStmt` type. The type checker and interpreter both handle this by dispatching on the concrete type of `else_body`.

### 1-token lookahead for assignment detection

One tricky case: how does the parser distinguish `x = 5` (assignment) from `x == 5` (comparison inside an expression)?

Both start with an `IDENT`. The parser uses a **1-token lookahead** — it peeks at the *next* token without consuming it:

```cpp
// In parse_stmt():
if (cur_.kind == TokKind::IDENT) {
    Token id = cur_;
    Token p1 = peek1();           // peek WITHOUT consuming
    if (p1.kind == TokKind::EQUAL) {
        // It's an assignment: consume IDENT, then '='
        consume1(IDENT, "..."); consume1(EQUAL, "...");
        auto rhs = parse_expr();
        return new AssignStmt(id.text, rhs);
    }
}
// Otherwise fall through to expression statement
```

The `peek1()` method buffers one token in `peeked_` so the next call to `advance1()` returns it without re-querying the lexer.

### Error recovery

After encountering a parse error, the parser tries to **recover** so it can continue and report multiple errors in one run:

```cpp
void Parser::recover() {
    // Skip tokens until we find a newline, '}', or EOF
    while (cur_.kind != EOF_TOK && cur_.kind != NEWLINE && cur_.kind != RBRACE) {
        advance1();
    }
    advance1();    // consume the terminator
    err_.ok = true; // reset error flag to continue
}
```

This is called **panic-mode error recovery** — the parser panics and "fast-forwards" to a known synchronization point (end of statement or end of block) and resumes from there.

---

## 7. Phase 3b — Type Checker

### What it does

The type checker runs **after** parsing and **before** execution. It walks the AST and validates:

1. **Variable types**: tracks the inferred type (`Int`, `Bytes`, `String`, `Unknown`) of each variable in a symbol table (`env_`)
2. **Built-in call signatures**: checks that functions like `crc32`, `crc16`, `byte_at` receive `Bytes` arguments, and `printf` receives a `String` as its first argument
3. **`break` scoping**: ensures `break` only appears inside a `loop`, `while`, or `for` body (tracked via `loop_depth_` counter)
4. **`else if` chains**: recurses through the `else_body` pointer to check nested `IfStmt` nodes

The type checker does **not** abort on the first error — it collects all type errors and returns them as a `vector<TypeError>`. This allows reporting multiple issues at once.

### Type inference

Types are inferred from assignments. The checker does not require explicit type annotations:

```dsl
x = 42           // → Int
buf = rand_bytes(16)  // → Bytes
msg = "hello"    // → String
```

When a variable is used before assignment, its type is `Unknown` (not an error by itself, but causes downstream type mismatches to be flagged).

### The TypeError struct

```cpp
struct TypeError {
    std::string message;
    int line = 0;
    int col  = 0;
};
```

Errors are collected in `errors_` and returned via `tc.errors()`. The gate in `main.cpp` checks `tc.errors().empty()` — if any errors exist, the program exits with code 3 (parse/semantic error).

### Whitelisted identifiers

The checker allows certain identifiers and member calls that are considered "opaque" (platform-provided) without tracking their types:

- Functions: `init`, `rand_int`, `rand_bytes`, `sleep`, `len`, `crc32`, `crc16`, `byte_at`, `hexdump`, `printf`, `print`
- Member calls: `udp.send`, `udp.recv`, `udp.ready`, `worker.*`

---

## 8. Phase 4 — Abstract Syntax Tree (AST)

### Concept: what is an AST?

An **Abstract Syntax Tree** is a tree where:
- **Leaf nodes** are literals and variable names
- **Interior nodes** are operations and control-flow constructs

The word "abstract" means we discard irrelevant syntax details (parentheses, whitespace, punctuation) and keep only the semantic structure.

**Example:** `a = 1 + 2 * 3` becomes:

```
AssignStmt("a")
  └── BinaryExpr("+")
        ├── IntExpr(1)
        └── BinaryExpr("*")
              ├── IntExpr(2)
              └── IntExpr(3)
```

Note that multiplication is already nested deeper — the tree encodes operator precedence by structure alone.

### Node types in this project

All node types are declared in [src/ast.h](src/ast.h). There are two hierarchies:

**Expression nodes** (inherit from `Expr`):

| Node | Fields | Meaning |
|------|--------|---------|
| `IntExpr` | `int64_t v` | An integer literal like `42` |
| `StringExpr` | `string val` | A string literal like `"hello"` |
| `VarExpr` | `string name` | A variable reference like `x` |
| `BinaryExpr` | `string op`, `Expr* lhs`, `Expr* rhs` | `a + b`, `x == y`, etc. |
| `UnaryExpr` | `string op`, `Expr* operand` | `!x`, `-n` |
| `CallExpr` | `string func`, `vector<Expr*> args` | `rand_int(1, 100)` |
| `MemberCallExpr` | `string obj`, `string method`, `vector<Expr*> args` | `udp.send(payload)` |

All `Expr` nodes carry a `SourceSpan span` (start line/col) and a `Type type` field that the type checker populates.

**Statement nodes** (inherit from `Stmt`):

| Node | Fields | Meaning |
|------|--------|---------|
| `AssignStmt` | `string name`, `Expr* rhs` | `x = expr` |
| `ExprStmt` | `Expr* expr` | An expression used as a statement (e.g., a function call) |
| `BlockStmt` | `vector<Stmt*> stmts` | `{ ... }` block |
| `LoopStmt` | `string name`, `BlockStmt* body` | `loop [name] { ... }` |
| `IfStmt` | `Expr* cond`, `BlockStmt* then_block`, `Stmt* else_body` | `if (...) { } else if (...) { } else { }` |
| `WhileStmt` | `Expr* cond`, `BlockStmt* body` | `while (...) { }` |
| `ForStmt` | `string init_var`, `Expr* init_expr`, `Expr* cond`, `string step_var`, `Expr* step_expr`, `BlockStmt* body` | `for (i=0; i<10; i=i+1) { }` |
| `BreakStmt` | — | `break` |

Note: `IfStmt::else_body` is a `unique_ptr<Stmt>` rather than `unique_ptr<BlockStmt>`. It holds either a `BlockStmt` (plain `else`) or a nested `IfStmt` (for `else if`). This represents `else if` chains as a linked list of nested nodes without any special AST type.

The top-level container is `Program`, which holds `vector<unique_ptr<Stmt>>`.

### Memory management

All AST nodes are heap-allocated and owned via `std::unique_ptr<>`. When a parent node is destroyed, its `unique_ptr` children are automatically destroyed too — no manual `delete` calls needed. This is standard C++11 RAII (Resource Acquisition Is Initialization) idiom.

### Source positions

Every `Expr` and `Stmt` node carries a `SourceSpan` with start line/col populated by the parser. This allows the type checker (and future error reporters) to give precise source locations for each diagnostic.

### Dump output

Every node implements two serialization methods:
- `dump(ostream, indent)` — human-readable indented text (for `--dump-ast`)
- `dump_json(ostream, indent)` — JSON format (for `--dump-ast=json`)

These are primarily diagnostic / debugging tools. Running `dslc ok_001.dsl` (without `--run`) dumps the AST by default, making it easy to verify that parsing worked correctly.

---

## 9. Phase 5 — Interpreter

### Concept: what is a tree-walking interpreter?

The simplest way to execute a program once you have an AST is to **walk the tree recursively** and perform the action at each node. This is called a **tree-walking interpreter** (also: AST interpreter).

It is simpler than compiling to bytecode or machine code, because:
- No separate "code generation" phase is needed
- The AST itself is the execution representation
- Easy to implement and debug

The trade-off is performance: a tree-walking interpreter is significantly slower than compiled code because every operation involves pointer chasing through the tree. For a scripting DSL handling network tests, this is entirely acceptable.

### The `Value` type

At runtime, every expression evaluates to a `Value`. The DSL has two runtime types:

```cpp
struct Value {
    enum class Kind { INT, BYTES };
    Kind kind = Kind::INT;
    int64_t i = 0;       // used when kind == INT
    std::string bytes;   // used when kind == BYTES
};
```

- **INT**: a 64-bit signed integer. Used for all arithmetic, comparisons, and loop counters.
- **BYTES**: an arbitrary byte string. Used for `rand_bytes()` results, string literals at runtime, and UDP payloads.

Note: `StringExpr` evaluates to a `Value::BYTES` at runtime (the string content is stored in `bytes`). The distinction between `Bytes` and `String` is tracked statically by the type checker but collapsed to one runtime kind.

### Variable environment

Variables are stored in a flat `std::map<string, Value>` called `env_`. There is **no scope management** — all variables are global within a script run. Assigning to a variable in a loop overwrites the previous value.

### Statement execution

`exec_stmt()` dispatches to the appropriate handler using `dynamic_cast<>`:

```cpp
bool Interpreter::exec_stmt(const Stmt* s) {
    if (const AssignStmt* a = dynamic_cast<const AssignStmt*>(s)) { ... }
    if (const ExprStmt* e  = dynamic_cast<const ExprStmt*>(s))  { ... }
    if (const LoopStmt* l  = dynamic_cast<const LoopStmt*>(s))  { ... }
    if (const ForStmt*  f  = dynamic_cast<const ForStmt*>(s))   { ... }
    if (const BreakStmt* b = dynamic_cast<const BreakStmt*>(s)) { ... }
    // etc.
}
```

`dynamic_cast<>` is C++'s way of asking "is this pointer actually pointing to a more specific derived type?" at runtime. It returns `nullptr` if the cast fails, so the `if (const X* p = ...)` pattern safely checks and casts in one step.

### break implementation

`break` sets a `break_pending_` flag on the interpreter rather than using C++ exceptions or `longjmp`. The flag propagates upward through `exec_block`:

```cpp
bool Interpreter::exec_block(const BlockStmt* b) {
    for (auto& s : b->stmts) {
        if (break_pending_) return true;   // stop executing further stmts
        if (!exec_stmt(s.get())) return false;
    }
    return true;
}
```

The enclosing loop (`exec_while`, `exec_for`, `exec_loop`) detects the flag and exits its loop, then **clears** `break_pending_` before returning, so the flag does not escape the loop body.

### for loop execution

`exec_for()` maps directly to the three-clause `ForStmt`:

```cpp
bool Interpreter::exec_for(const ForStmt* f) {
    // 1. Init: env_[f->init_var] = eval(f->init_expr)
    // 2. Loop: while eval(f->cond) is truthy:
    //      exec_block(f->body)
    //      if (break_pending_) { break_pending_ = false; break; }
    //      env_[f->step_var] = eval(f->step_expr)
    // 3. Respects the same 100,000-iteration guard as while loops
}
```

### Expression evaluation

`eval_expr()` works the same way — it dispatches based on the concrete type of the expression node:

- `IntExpr` → return its `int64_t` value as `Value::INT`
- `StringExpr` → return `Value::make_bytes(se->val)` (string content as BYTES at runtime)
- `VarExpr` → look up `name` in `env_`, error if not found
- `BinaryExpr` → evaluate both sides, apply the operator
- `UnaryExpr` → evaluate operand, apply the operator
- `CallExpr` → evaluate all arguments, dispatch to built-in function
- `MemberCallExpr` → dispatch to `udp.send()`, `udp.recv()`, `udp.ready()`

### Short-circuit evaluation

Logical operators `&&` and `||` use **short-circuit evaluation** — the right-hand side is only evaluated if necessary:

```cpp
// For &&: if left is false, result is false without evaluating right
if (b->op == "&&") {
    if (!truthy(lv)) { out = Value::make_int(0); return true; }
    eval_expr(b->rhs.get(), rv);
    ...
}
// For ||: if left is true, result is true without evaluating right
if (b->op == "||") {
    if (truthy(lv)) { out = Value::make_int(1); return true; }
    ...
}
```

### Truthiness

The `truthy()` function defines what counts as "true":
- INT: non-zero
- BYTES: non-empty string

### Built-in functions

| Function | Arguments | Return | Notes |
|----------|-----------|--------|-------|
| `rand_int(lo, hi)` | two INT | INT in `[lo, hi]` | `std::uniform_int_distribution<int64_t>` |
| `rand_bytes(n)` | one INT | BYTES of length `n` | uniform random bytes |
| `sleep(ms)` | one INT | INT 0 | no-op in current implementation |
| `len(x)` | any value | INT | 0 for INT; byte count for BYTES |
| `crc32(data)` | one BYTES | INT | CRC-32/IEEE 802.3, polynomial `0xEDB88320` |
| `crc16(data)` | one BYTES | INT | CRC-16/ARC (IBM), polynomial `0xA001` |
| `byte_at(data, idx)` | BYTES, INT | INT | extracts one byte (0-based); error if out of range |
| `hexdump(data)` | BYTES or INT | INT 0 | prints 16-byte rows: offset + hex + ASCII columns |
| `printf(fmt, ...)` | STRING, any... | INT 0 | `%d`/`%i` int, `%x` hex, `%s` string/bytes, `%%` literal `%` |
| `print(...)` | any values | INT 0 | space-separated: INTs as decimal, BYTES as hex string |

**Member calls:**

| Call | Effect |
|------|--------|
| `udp.send(payload)` | Simulated — always returns 0, does not send real UDP |
| `udp.recv(max_len, ...)` | Stub — always returns empty bytes |
| `udp.ready()` | Stub — always returns 0 |

### Loop semantics

`LoopStmt` (the `loop` keyword) executes its body **exactly once**:

```cpp
bool Interpreter::exec_loop(const LoopStmt* l) {
    bool ok = exec_block(l->body.get());
    break_pending_ = false;   // consume any break from inside
    return ok;
}
```

`loop` is a named block marker, not an infinite loop construct. The `while` and `for` statements handle actual iteration.

**Loop iteration guard**: to prevent infinite loops from hanging the process, both `while` and `for` enforce a hard limit of 100,000 iterations:

```cpp
const int max_iters = 100000;
int it = 0;
while (true) {
    if (it++ > max_iters) { set_error("loop exceeded iteration limit"); return false; }
    ...
}
```

---

## 10. Error Handling Strategy

Every phase uses the same pattern: a single `XxxError` struct with fields `bool ok`, `string message`, `int line`, `int col`.

### Phase-level error propagation

```
Preprocessor error  →  main.cpp prints "[pp error] line:col message"      → exit 3
Lexer error         →  surfaced through Parser as "[lexer error] ..."     → exit 3
Parser error        →  main.cpp prints all errors from p.errors()         → exit 3
Type checker error  →  main.cpp prints all errors from tc.errors()        → exit 3
Runtime error       →  main.cpp prints "[runtime error] message"          → exit 4
```

### Multi-error collection in the parser

Unlike other phases, the parser collects **multiple errors** via a `vector<ParseError> errors_`. After each error, `recover()` is called to skip to the next synchronization point and continue parsing. This gives the user all the syntax errors in one compiler run instead of stopping at the first one.

### Multi-error collection in the type checker

Similarly, the type checker collects all type errors into `vector<TypeError> errors_` before returning. The gate in `main.cpp` is:

```cpp
TypeChecker tc;
tc.check(prog);
if (!tc.errors().empty()) {
    for (const auto& e : tc.errors())
        std::cerr << "[type error] " << e.line << ":" << e.col << " " << e.message << "\n";
    return 3;
}
```

Note: the gate uses `tc.errors().empty()` rather than the return value of `tc.check()`, because some validation paths add errors to `errors_` while still returning `true` from `check_stmt()` (e.g., `break` outside a loop).

### Error recovery: "Synchronization Points"

A **synchronization point** is a position in the token stream where the parser can safely resume after an error. In this project, synchronization points are:
- A `NEWLINE` token (end of statement)
- A `RBRACE` token (`}`, end of block)
- `EOF_TOK`

The rationale: even if a statement is malformed, the next statement probably starts on a new line, so skipping to the next newline gets us back on solid ground.

---

## 11. The DSL Language Reference

### Statements

**Variable assignment:**
```dsl
x = expr
```

**Expression statement (function call for side effects):**
```dsl
udp.send(payload)
sleep(10)
```

**Named loop block** (executes body once):
```dsl
loop my_loop {
  ...
}
```

**Conditional:**
```dsl
if (condition) {
  ...
} else if (other_condition) {
  ...
} else {
  ...
}
```

The `else if` chain can be any length. Each `else if` is parsed as a nested `IfStmt` inside the previous `else_body`.

**While loop:**
```dsl
while (condition) {
  ...
}
```

**For loop:**
```dsl
for (i = 0; i < 10; i = i + 1) {
  ...
}
```

The `for` header always has the form `(var = init_expr; cond_expr; var = step_expr)`. Only simple variable assignment is supported for init and step — no compound expressions on the left-hand side.

**Break:**
```dsl
break
```

Exits the immediately enclosing `loop`, `while`, or `for`. Using `break` outside any loop is a type error (caught at compile time).

### Literals

| Literal | Example | Type |
|---------|---------|------|
| Decimal integer | `42`, `-1`, `0` | INT |
| Hex integer | `0xFF`, `0x1A2B`, `0XDEAD` | INT |
| Octal integer | `0o7`, `0o755`, `0O10` | INT |
| String | `"hello\nworld"` | STRING (BYTES at runtime) |

String literals support escape sequences: `\n`, `\r`, `\t`, `\\`, `\"`.

### Expressions and operators (highest to lowest precedence)

| Precedence | Operators | Notes |
|------------|-----------|-------|
| 1 (highest) | `!`, unary `-`, unary `+` | right-to-left |
| 2 | `*`, `/` | left-to-right |
| 3 | `+`, `-` | left-to-right |
| 4 | `<`, `>`, `<=`, `>=` | left-to-right |
| 5 | `==`, `!=` | left-to-right |
| 6 | `&&` | short-circuit, left-to-right |
| 7 (lowest) | `\|\|` | short-circuit, left-to-right |

### Preprocessor directives

```dsl
%define NAME string_value          // text macro
%set NAME integer_expression       // numeric macro
%if integer_or_comparison_expr     // conditional start
%elif integer_or_comparison_expr   // alternative branch
%else                              // fallback branch
%endif                             // end conditional
${NAME}                            // macro substitution
```

---

## 12. CLI and Entry Point

[src/main.cpp](src/main.cpp) is the entry point and wires all phases together. Its logic:

1. Parse command-line flags
2. Read source file into `std::string`
3. Run `Preprocessor` → exit 3 on error
4. If `--pp-only`: print preprocessed text and exit 0
5. If `--dump-tokens`: run `Lexer` in a loop, print all tokens and exit
6. Run `Parser::parse_program()`
7. If parse errors: print them all and exit 3
8. Run `TypeChecker::check(prog)` → if errors, print them and exit 3
9. If `--run`: run `Interpreter::run()` → exit 4 on error
10. If `--dump-ast` (or by default): call `prog.dump()` or `prog.dump_json()`

**Available flags:**

| Flag | Effect |
|------|--------|
| (none) | Parse, type-check, and dump AST in text format |
| `--dump-tokens` | Print token stream, stop before parsing |
| `--dump-ast` | Print AST in indented text format |
| `--dump-ast=json` | Print AST as JSON |
| `--pp-only` | Print preprocessed text, stop before lexing |
| `--run` | Execute the program |
| `--debug` | Print verbose token/parsing trace to stdout |

---

## 13. Testing Architecture

Tests live in the [tests/](tests/) directory. There are two test runners:

- [run_tests.py](run_tests.py) — Cross-platform Python runner; preferred
- [run_tests.sh](run_tests.sh) — Bash wrapper (calls the Python runner)

### Test categories and file naming convention

| File pattern | How it's tested | Expected output file |
|---|---|---|
| `ok_*.dsl` | `dslc <file>` must exit 0 | `ok_*.ast.txt` (AST dump comparison) |
| `bad_*.dsl` | `dslc <file>` must exit **non-zero** (exit 3 for parse/type errors) | — |
| `ok_pp_*.dsl` | `dslc --pp-only <file>` must exit 0 | `ok_pp_*.out.dsl` |
| `bad_pp_*.dsl` | `dslc --pp-only <file>` must exit **non-zero** | — |
| `ok_run_*.dsl` | `dslc --run <file>` must exit 0 | `ok_run_*.out.txt` (stdout comparison) |
| `bad_run_*.dsl` | `dslc --run <file>` must exit **non-zero** (exit 4 for runtime errors) | — |

This is a **golden-file testing** approach: the expected output is stored in a file alongside the test input. When the compiler output matches the stored file exactly, the test passes. To add a new test, you write the `.dsl` file and generate the expected output once, then commit both.

---

## 14. Key Design Decisions and Trade-offs

### Decision 1: Preprocessor runs as a pure text transform

The preprocessor works on raw text and knows nothing about the grammar of the DSL. The output is a plain string fed to the lexer. This keeps the two phases completely decoupled — you can run the preprocessor in isolation with `--pp-only` to debug macro issues without involving the parser.

**Trade-off**: macro substitution can produce syntactically invalid code that only fails later at the parse stage, which can make error messages confusing.

### Decision 2: Recursive-descent parser, hand-written

The parser is written by hand rather than generated by a parser-generator tool (like Bison or ANTLR). For a language of this size (~12 grammar rules), hand-writing is:
- Easier to understand and modify
- Easier to produce good error messages from
- No external tool dependencies

**Trade-off**: if the grammar grows significantly, a generated parser would be easier to maintain.

### Decision 3: Tree-walking interpreter (no bytecode)

The interpreter directly walks the AST rather than compiling to bytecode first. This is simpler to implement and sufficient for short scripts.

**Trade-off**: performance is much lower than a bytecode VM or compiled output. For a `for` or `while` loop running 100,000 iterations, every body statement involves pointer-based tree traversal. For this project's use case (network testing scripts that sleep between iterations) this is inconsequential.

### Decision 4: `loop` executes once

The `loop` keyword currently executes its body exactly once. This may seem counterintuitive given the name, but it serves as a labeled "main block" for the script. Actual looping is done with `while` or `for`.

### Decision 5: Global variable scope only

There is no concept of local variables or function scopes. All variables live in a single flat `env_` map for the duration of execution. This is simpler to implement and matches the scripting nature of the language.

### Decision 6: `sleep()` is a no-op

The `sleep(ms)` built-in does not actually sleep. This makes tests run fast (no real delays) without special test infrastructure. A real deployment would implement actual sleep here.

### Decision 7: `udp.send()` and `udp.recv()` are simulated

UDP send always succeeds and `udp.recv()` always returns empty bytes. There is no actual socket code. This keeps the compiler portable and testable without network infrastructure. The member-call syntax (`obj.method()`) is already wired up so a real implementation could be added here.

### Decision 8: Type checker uses error collection, not a return-value gate

Some type checks (e.g., `break` outside a loop) add errors to `errors_` while `check_stmt()` still returns `true` (because the statement itself is structurally sound). If `main.cpp` used `!tc.check()` as the gate, these errors would be silently ignored. The correct gate is `!tc.errors().empty()`, which catches every error regardless of the return value.

### Decision 9: `else if` chains as nested IfStmt, not a flat list

`else if` is represented by making `IfStmt::else_body` a `unique_ptr<Stmt>` that can hold either a `BlockStmt` or another `IfStmt`. This avoids introducing a new AST node type and keeps the grammar and parser simple, at the cost of recursion depth proportional to the chain length. For typical script code this is not a concern.
