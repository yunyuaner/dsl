// parser.h — Recursive-descent parser for the DSL compiler.
//
// The parser is the third phase of the compiler pipeline.  It reads the
// token stream produced by the Lexer and builds an Abstract Syntax Tree
// (AST) that represents the grammatical structure of the program.
//
// Technique: recursive-descent parsing
// ─────────────────────────────────────
// Each grammar rule is implemented as one private method.  Rules that can
// contain sub-rules call those methods recursively, forming a call tree that
// mirrors the grammar.  Operator precedence is enforced by the call chain:
//
//   parse_expr
//     → parse_logical_or        (lowest precedence: ||)
//       → parse_logical_and     (&&)
//         → parse_equality      (== !=)
//           → parse_relational  (< > <= >=)
//             → parse_add       (+ -)
//               → parse_mul     (* /)
//                 → parse_unary (! unary- unary+)
//                   → parse_primary  (highest: literals, calls, (expr))
//
// A rule that appears LOWER in the chain binds MORE TIGHTLY.  For example,
// parse_mul calls parse_unary — so * and / group their operands before
// parse_add ever gets a chance to use them.
//
// 1-token lookahead
// ──────────────────
// The Lexer is pull-based: it delivers one token at a time.  The parser
// normally looks at cur_ (the current token) to decide what to do.  There
// is one situation where a single token of lookahead is needed: detecting
// assignment  x = expr  vs. a plain expression that starts with x.  The
// peek1() / has_peeked_ mechanism buffers one extra token on demand.
//
// Error recovery
// ───────────────
// Instead of stopping at the first error, the parser collects all parse
// errors into `errors_` and tries to recover after each one via recover().
// Recovery skips tokens forward to the next NEWLINE or '}' (a "sync point")
// so parsing can continue on the next statement.

#pragma once
#include "ast.h"
#include "lexer.h"
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// ParseError — one error entry recorded during parsing.
// ---------------------------------------------------------------------------
struct ParseError {
    bool ok = true;      // true → placeholder default; false when used as an error
    std::string message; // human-readable error description
    int line = 1;        // source line where the error occurred (1-based)
    int col = 1;         // source column where the error occurred (1-based)
};

// ---------------------------------------------------------------------------
// Parser — turns a token stream into a Program AST.
//
// Usage:
//   Parser p(preprocessed_source_text);
//   Program prog = p.parse_program();
//   if (!p.errors().empty()) { /* report p.errors() */ }
// ---------------------------------------------------------------------------
class Parser
{
  public:
    // Constructs a Parser over the preprocessed source text.
    // If `debug` is true, every token consumed and every peek is printed to
    // stdout — useful when tracing unexpected parse errors.
    Parser(const std::string &src, bool debug = false);

    // Parses the entire program and returns the root AST node.
    // On failure, returns ok=false and error() contains details.
    // Parse entire program. On failure, returns ok=false and error() contains details.
    Program parse_program();

    // Returns the most recent ParseError (last error recorded).
    const ParseError &error() const
    {
        return err_;
    }

    // Returns all errors recorded during parsing.
    // If this vector is non-empty, the parse failed.
    const std::vector<ParseError> &errors() const
    {
        return errors_;
    }

    // Debug helpers
    void set_debug(bool en)
    {
        dbg_ = en;
    }

  private:
    Lexer lx_;   // token source (the lexer is owned by the parser)
    Token cur_;  // the current lookahead token (most recently fetched)

    // 1-token lookahead buffer (to detect IDENT '=' assignment)
    // When has_peeked_ is true, peeked_ holds one unconsumed token that was
    // fetched by peek1() but not yet consumed by advance1().
    bool has_peeked_ = false;
    Token peeked_;

    bool dbg_ = false;  // when true, print token trace to stdout
    ParseError err_;    // most recently recorded error

    // ---- Token-stream operations ----

    // Peeks at the next token without consuming it.
    // If the lookahead buffer is already filled, returns the buffered token.
    // Otherwise fetches one token from the lexer, stores it in peeked_, and
    // sets has_peeked_ = true.
    Token peek1();

    // Advances cur_ to the next token.
    // If a peeked token is buffered, uses that; otherwise asks the lexer.
    void advance1();

    // Asserts that cur_.kind == k.
    // On match   : advances cur_ and returns true.
    // On mismatch: calls set_error_here() and returns false.
    // `what` is a human-readable description used in the error message.
    bool consume1(TokKind k, const char *what);

    // Advances past all consecutive NEWLINE tokens.
    // Used to allow blank lines between statements and before '{'.
    void skip_newlines();

    // ---- Statement parsers ----

    // Dispatches to the appropriate sub-parser based on cur_.kind:
    //   KW_LOOP  → parse_loop_stmt
    //   KW_IF    → parse_if_stmt
    //   KW_WHILE → parse_while_stmt
    //   KW_FOR   → parse_for_stmt
    //   IDENT + EQUAL lookahead → assignment
    //   anything else → expression statement
    std::unique_ptr<Stmt> parse_stmt();

    // Parses:  'loop' IDENT? block
    std::unique_ptr<Stmt> parse_loop_stmt();

    // Parses:  'if' '(' expr ')' block ( ('else if' '(' expr ')' block)* ('else' block)? )?
    std::unique_ptr<Stmt> parse_if_stmt();

    // Parses:  'while' '(' expr ')' block
    std::unique_ptr<Stmt> parse_while_stmt();

    // Parses:  'for' '(' var '=' expr ';' expr ';' var '=' expr ')' block
    std::unique_ptr<Stmt> parse_for_stmt();

    // Parses:  '{' stmt* '}'
    // Handles the case where an unexpected EOF occurs inside the block.
    std::unique_ptr<BlockStmt> parse_block();

    // ---- Expression parsers (in ascending binding strength) ----

    // Top-level entry point for expressions; delegates to parse_logical_or.
    std::unique_ptr<Expr> parse_expr();

    // logical_or  := logical_and ('||' logical_and)*
    std::unique_ptr<Expr> parse_logical_or();

    // logical_and := equality ('&&' equality)*
    std::unique_ptr<Expr> parse_logical_and();

    // equality    := relational (('==' | '!=') relational)*
    std::unique_ptr<Expr> parse_equality();

    // relational  := add (('<' | '>' | '<=' | '>=') add)*
    std::unique_ptr<Expr> parse_relational();

    // add         := mul (('+' | '-') mul)*
    std::unique_ptr<Expr> parse_add();

    // mul         := unary (('*' | '/') unary)*
    std::unique_ptr<Expr> parse_mul();

    // unary       := ('!' | '-' | '+') unary | primary
    // Right-recursive so  !!x  and  --x  work as expected.
    std::unique_ptr<Expr> parse_unary();

    // primary     := INT
    //              | IDENT '.' IDENT '(' args ')'   (member call)
    //              | IDENT '(' args ')'              (function call)
    //              | IDENT                           (variable)
    //              | '(' expr ')'                   (grouped expression)
    std::unique_ptr<Expr> parse_primary();

    // Parses the argument list of a function or member call:  '(' expr* ')'
    // Returns an empty vector for calls with no arguments.
    std::vector<std::unique_ptr<Expr>> parse_call_args();

    // ---- Error handling ----

    // Records a ParseError at the current token position, pushes it into
    // `errors_`, and also updates `err_` (the "last error" field).
    void set_error_here(const std::string &msg);

    // Panic-mode error recovery: skip tokens forward until a NEWLINE, '}',
    // or EOF_TOK is found, then consume that token and reset err_.ok = true
    // so parsing can continue from the next statement.
    void recover();

    std::vector<ParseError> errors_; // all errors accumulated so far
};
