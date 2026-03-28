// preprocess.h — Macro preprocessor for the DSL compiler.
//
// The preprocessor is the very first pass in the pipeline. It reads the raw
// source text line by line and produces a clean, fully-expanded text string
// that the lexer will tokenize next.
//
// It handles two kinds of work:
//   1. Directives — lines that begin with '%'.  They are consumed here and
//      never reach the lexer.
//   2. Macro substitution — in active lines, occurrences of ${NAME} are
//      replaced with the macro's stored value.
//
// Supported directives:
//   %define  NAME  value   — store `value` as a text macro named NAME
//   %set     NAME  expr    — evaluate integer expression `expr` and store
//                            the result (as decimal text) as macro NAME
//   %if      expr          — begin conditional block; push a scope frame
//   %elif    expr          — alternative condition for the current frame
//   %else                  — unconditional fallback for the current frame
//   %endif                 — end conditional block; pop the scope frame
//
// Macro substitution syntax used inside normal lines:
//   ${NAME}  — replaced in-line with the macro's current text value

#pragma once
#include <map>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// PPError — result/error state for a preprocessing run.
// ---------------------------------------------------------------------------
struct PPError {
    bool ok = true;       // true  → no error yet; false → an error occurred
    std::string message;  // human-readable description of the error
    int line = 1;         // source line number (1-based) where error occurred
    int col = 1;          // source column (1-based) where error occurred
};

// ---------------------------------------------------------------------------
// Preprocessor — processes directives and expands macros in the source text.
//
// Usage:
//   Preprocessor pp(raw_source_text);
//   std::string expanded;
//   if (!pp.run(expanded)) {
//       // pp.error() has line/col/message
//   }
//   // `expanded` is now ready to hand to the Lexer
// ---------------------------------------------------------------------------
class Preprocessor
{
  public:
    // Constructs a preprocessor bound to `src`.
    // The string must outlive this Preprocessor instance.
    explicit Preprocessor(const std::string &src);

    // Runs the full preprocessing pass over the source text.
    // Returns true on success (fills `out`).
    // Returns false on error; call error() for details.
    bool run(std::string &out);

    // Returns the first error recorded during preprocessing.
    const PPError &error() const
    {
        return err_;
    }

  private:
    // -----------------------------------------------------------------------
    // IfFrame — one entry on the conditional-scope stack.
    //
    // Every %if directive pushes a frame; %endif pops it.
    // This is how nested conditionals are tracked:
    //
    //   %if A          ← push {parent=true, taking=A,       taken=A}
    //     %if B        ← push {parent=A,    taking=A&&B,    taken=A&&B}
    //       ...
    //     %endif       ← pop
    //   %endif         ← pop
    //
    // current_active() returns true only when every frame on the stack
    // is in the "taking" state — i.e., we are inside an active branch.
    // -----------------------------------------------------------------------
    struct IfFrame {
        bool parent_active;  // was the enclosing scope active when %if was seen?
        bool taking;         // is the current branch being forwarded to output?
        bool branch_taken;   // has any branch already been taken for this %if?
                             // Once true, all subsequent %elif/%else are skipped.
    };

    const std::string &src_;                    // raw source text (not owned)
    PPError err_;                               // accumulated error state
    std::map<std::string, std::string> macros_; // macro name → text value table
    std::vector<IfFrame> if_stack_;             // stack of conditional scopes

    // Returns true when output should be emitted at the current position.
    // A position is active only if every IfFrame on the stack has taking==true.
    // An empty stack (top level) counts as active.
    bool current_active() const;

    // Processes one source line.
    // If it starts with '%' it is a directive → dispatches to handle_directive.
    // Otherwise, if the scope is active, applies ${VAR} substitution and
    // appends the result to `out`.  Pure-whitespace lines are suppressed.
    bool process_line(const std::string &line, int line_no, std::string &out);

    // Parses and executes one directive.
    // `body` is the text after the leading '%' character (already trimmed of
    // leading whitespace by process_line).
    bool handle_directive(const std::string &body, int line_no);

    // Scans `line` for ${NAME} patterns and replaces each one with the
    // macro's stored value.  An undefined macro name is a hard error.
    bool substitute(const std::string &line, int line_no, std::string &out_line);

    // Fills err_ with an error and sets err_.ok = false.
    void set_error(const std::string &msg, int line, int col);

    // =======================================================================
    // Mini-compiler embedded inside the preprocessor.
    //
    // The %set and %if directives must evaluate integer expressions such as:
    //   "${BASE_PORT} + 100"   or   "${VERSION} >= 2 && ${FEATURE} == 1"
    //
    // A small self-contained lexer (Preprocessor::Lexer) and a
    // recursive-descent parser (ExprParser) handle this.  The parser encodes
    // operator precedence through a chain of mutually-recursive functions:
    //
    //   parse_or → parse_and → parse_eq → parse_rel
    //           → parse_add → parse_mul → parse_unary → parse_primary
    //
    // Functions lower in the chain bind more tightly (higher precedence).
    // =======================================================================

    // ---- Token type for preprocessor expressions ----
    struct Tok {
        enum Kind {
            END,    // end of expression string
            INT,    // decimal integer literal
            IDENT,  // identifier (looked up in macros_)
            PLUS,
            MINUS,
            STAR,
            SLASH,   // arithmetic operators
            BANG,    // logical NOT (prefix)
            LT,
            GT,
            LTE,
            GTE,      // comparison operators
            EQEQ,
            NEQ,      // equality operators
            AND_AND,
            OR_OR,    // logical AND / OR
            LPAREN,
            RPAREN    // grouping parentheses
        } k;
        std::string text;  // raw text of the token (for error reporting)
        long long ival;    // numeric value for INT tokens; 0 otherwise
    };

    // ---- Preprocessor expression lexer ----
    // Converts the expression string into a stream of Tok values.
    // Simpler than the main Lexer: no line tracking, no identifier keywords.
    struct Lexer {
        explicit Lexer(const std::string &s) : s_(s)
        {
        }
        // Returns the next token, skipping leading whitespace.
        Tok next();
        std::string s_;  // expression text
        size_t i = 0;    // current byte position
    };

    // ---- Preprocessor expression parser ----
    // Evaluates an expression string and returns the integer result.
    // Errors are written to the shared `err` reference so they surface
    // through the parent Preprocessor's error() method.
    class ExprParser
    {
      public:
        // `src`   — the expression string to parse (e.g. "${A} + 1")
        // `macros`— macro table for resolving identifiers (read-only)
        // `err`   — error sink shared with the parent Preprocessor
        ExprParser(const std::string &src, const std::map<std::string, std::string> &macros,
                   PPError &err);

        // Evaluates the expression.
        // Returns true and stores the integer result in `out`.
        // Returns false on error (err_ already filled in).
        bool parse(long long &out);

      private:
        Tok cur_;                                           // current lookahead token
        Lexer lx_;                                          // token source
        const std::map<std::string, std::string> &macros_; // macro table (read-only)
        PPError &err_;                                      // shared error sink

        // Advances cur_ to the next token.
        void adv();

        // Asserts cur_.k == k.  On mismatch writes `msg` to err_ and returns false.
        bool expect(Tok::Kind k, const char *msg);

        // ---- Recursive-descent levels (lowest → highest precedence) ----
        bool parse_or(long long &out);      // handles ||
        bool parse_and(long long &out);     // handles &&
        bool parse_eq(long long &out);      // handles == !=
        bool parse_rel(long long &out);     // handles < > <= >=
        bool parse_add(long long &out);     // handles + -
        bool parse_mul(long long &out);     // handles * /  (and div-by-zero check)
        bool parse_unary(long long &out);   // handles unary ! - +
        bool parse_primary(long long &out); // INT literal, IDENT lookup, (expr)
    };
};
