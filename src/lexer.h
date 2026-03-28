// lexer.h — Lexical analyzer (tokenizer) for the DSL compiler.
//
// The lexer is the second phase of the compiler pipeline (after preprocessing).
// It reads the preprocessed source text and breaks it into a stream of
// "tokens" — the smallest meaningful units the parser will work with.
//
// For example, the input text:
//   x = rand_int(1, 100) + 2
//
// Becomes the token stream:
//   IDENT "x"  →  EQUAL  →  IDENT "rand_int"  →  LPAREN  →  INT 1
//   →  COMMA  →  INT 100  →  RPAREN  →  PLUS  →  INT 2  →  NEWLINE
//
// Design notes:
//   - Pull-based: the parser calls next() one token at a time, rather than
//     the lexer building a full token list up front.  This saves memory and
//     lets the parser "peek ahead" simply by calling next() and buffering.
//   - The lexer holds a const reference to the preprocessed string; it does
//     not copy it.
//   - Error model: on the first lex error, err_.ok is set to false and every
//     subsequent next() call returns EOF_TOK immediately (fail-fast).

#pragma once
#include <cstdint>
#include <string>

// ---------------------------------------------------------------------------
// TokKind — every distinct token type the lexer can produce.
// ---------------------------------------------------------------------------
enum class TokKind {
    EOF_TOK = 0, // end of input; always the very last token in any stream
    NEWLINE,     // '\n', '\r\n', or ';' — used as statement terminators

    // ---- Language keywords ----
    // Each keyword gets its own TokKind so the parser can branch on kind
    // rather than comparing strings at parse time.
    KW_LOOP,  // "loop"
    KW_IF,    // "if"
    KW_ELSE,  // "else"
    KW_WHILE, // "while"
    KW_FOR,   // "for"

    // ---- Identifiers and literals ----
    IDENT, // [a-zA-Z_][a-zA-Z0-9_]*  that is not a keyword
    INT,   // decimal integer; numeric value stored in Token::int_val

    // ---- Punctuators / delimiters ----
    LBRACE,  // {
    RBRACE,  // }
    LPAREN,  // (
    RPAREN,  // )
    EQUAL,   // =   (assignment; not to be confused with EQEQ for comparison)
    COMMA,   // ,
    DOT,     // .   (used for member-call syntax: udp.send)

    // ---- Arithmetic operators ----
    PLUS,  // +
    MINUS, // -
    STAR,  // *
    SLASH, // /

    // ---- Unary logical NOT ----
    BANG, // !

    // ---- Comparison operators ----
    LT,   // <
    GT,   // >
    LTE,  // <=
    GTE,  // >=
    EQEQ, // ==
    NEQ,  // !=

    // ---- Logical operators ----
    AND_AND, // &&
    OR_OR,   // ||

    STRING,   // "..." double-quoted string literal
    KW_BREAK  // "break"
};

// Returns a human-readable C-string name for a TokKind, e.g. "PLUS", "IDENT".
// Used in error messages and the --dump-tokens debug output.
const char *tok_name(TokKind k);

// ---------------------------------------------------------------------------
// Token — one lexical unit produced by the lexer.
// ---------------------------------------------------------------------------
struct Token {
    TokKind kind = TokKind::EOF_TOK;

    // Textual content of the token.
    // Set for IDENT, keyword tokens (KW_*), and single-char punctuators.
    // For INT tokens this field is empty; use int_val instead.
    std::string text; // IDENT / KW_LOOP / punct text / newline text

    // Numeric value for INT tokens.  Zero for all other token kinds.
    int64_t int_val = 0; // INT

    // Source location (1-based) recorded at the start of this token.
    // Used exclusively for error messages; not consulted during execution.
    int line = 1;
    int col = 1;

    Token()
    {
    }
    Token(TokKind k, const std::string &t, int64_t v, int ln, int cl)
        : kind(k), text(t), int_val(v), line(ln), col(cl)
    {
    }
};

// ---------------------------------------------------------------------------
// LexError — result struct for lexer errors.
// ---------------------------------------------------------------------------
struct LexError {
    bool ok = true;      // true → no error yet;  false → a lex error occurred
    std::string message; // human-readable description
    int line = 1;        // source line where the error was detected
    int col = 1;         // source column where the error was detected
};

// ---------------------------------------------------------------------------
// Lexer — converts a preprocessed source string into a token stream.
//
// Typical usage:
//   Lexer lx(preprocessed_source);
//   while (true) {
//       Token t = lx.next();
//       // ... process token ...
//       if (t.kind == TokKind::EOF_TOK) break;
//   }
//   if (!lx.error().ok) { /* handle lex error */ }
// ---------------------------------------------------------------------------
class Lexer
{
  public:
    // Constructs a Lexer bound to `src`.
    // The string must outlive this Lexer.
    // Automatically skips a UTF-8 BOM (0xEF 0xBB 0xBF) if one is present
    // at the start of the text (some Windows text editors add this).
    explicit Lexer(const std::string &src);

    // Returns the next token from the input stream.
    // Once a lex error has occurred, always returns EOF_TOK; distinguish a
    // real end-of-input from an error by checking error().ok afterward.
    // Get next token; if lex error occurs, returns EOF_TOK and sets error().
    Token next();

    // Returns the current error state (ok==true means no error).
    const LexError &error() const
    {
        return err_;
    }

  private:
    const std::string &s_; // reference to the source text (not owned)
    int n_ = 0;            // cached length of s_ to avoid repeated .size() calls
    int i_ = 0;            // current read position (byte index into s_)
    int line_ = 1;         // current line number (1-based), incremented on '\n'
    int col_ = 1;          // current column number (1-based), reset to 1 on '\n'
    LexError err_;         // error state; ok=true until the first lex error

    // ---- Low-level navigation ----

    // Returns true when i_ has reached or passed the end of the string.
    bool eof() const;

    // Returns the character at position i_ without consuming it.
    // Returns '\0' when at end-of-input (safe to call at EOF).
    char peek() const;

    // Returns the character at position i_+1 without consuming it.
    // Returns '\0' if there is no second character available.
    // Used to detect two-character operators: ==, !=, <=, >=, &&, ||.
    char peek2() const;

    // Consumes the character at i_, advancing the position.
    // Updates line_/col_: increments line_ and resets col_ on '\n'.
    void advance();

    // ---- Whitespace / comment handling ----

    // Skips horizontal whitespace (space, tab, \v, \f).
    // Newlines are intentionally NOT skipped here because they are significant
    // statement terminators and are emitted as NEWLINE tokens.
    void skip_spaces_except_newline();

    // Skips a '//' line comment from the current position to end-of-line.
    // Consumes the two '/' characters but stops before the '\n'.
    void skip_line_comment();

    // ---- Character classification ----

    // Returns true if `c` may start an identifier: [a-zA-Z_]
    bool is_ident_start(char c) const;

    // Returns true if `c` may appear inside an identifier: [a-zA-Z0-9_]
    bool is_ident_char(char c) const;

    // ---- Token construction helpers ----

    // Creates a Token of the given kind at the current source position,
    // with empty text and zero int_val.  Used for EOF_TOK.
    Token make_tok(TokKind k) const;

    // Consumes exactly one character and returns a token of the given kind
    // whose text field contains that single character.
    Token one_char(TokKind k);

    // ---- Specialised sub-lexers ----

    // Lexes an identifier or keyword starting at the current position.
    // Collects characters matching is_ident_char, then checks against the
    // keyword table ("loop", "if", "else", "while") and sets kind accordingly.
    Token lex_ident_or_kw();

    // Lexes an integer literal: decimal, hex (0x/0X), or octal (0o/0O).
    // Detects int64_t overflow with the guard:
    //   v > (LLONG_MAX - digit) / base
    // Sets a fatal lex error on overflow or invalid prefix (int_val is 0).
    Token lex_int();

    // Lexes a double-quoted string literal starting at '"'.
    Token lex_string();

    // Records a fatal lex error with `msg`, consumes one character to allow
    // forward progress, and returns an EOF_TOK.
    // After this, err_.ok == false and all future next() calls return EOF_TOK.
    Token lex_error(const std::string &msg);
};
