#pragma once
#include <string>
#include <cstdint>

enum class TokKind {
    EOF_TOK = 0,
    NEWLINE,

    // Keywords
        KW_LOOP,
        KW_IF,
        KW_ELSE,
        KW_WHILE,
        KW_BREAK,

    // Identifiers and literals
    IDENT,
    INT,
    STRING,

    // Punctuators
    LBRACE,   // {
    RBRACE,   // }
    LPAREN,   // (
    RPAREN,   // )
    EQUAL,    // =
    COMMA,    // ,
    DOT,      // .
    PLUS,     // +
    MINUS,    // -
    STAR,     // *
    SLASH,    // /
    BANG,     // !
    LT,       // <
    GT,       // >
    LTE,      // <=
    GTE,      // >=
    EQEQ,     // ==
    NEQ,      // !=
    AND_AND,  // &&
    OR_OR     // ||
};

const char* tok_name(TokKind k);

struct Token {
    TokKind kind = TokKind::EOF_TOK;
    std::string text;      // IDENT / KW_LOOP / punct text / newline text
    int64_t int_val = 0;   // INT
    int line = 1;
    int col = 1;

    Token() {}
    Token(TokKind k, const std::string& t, int64_t v, int ln, int cl)
        : kind(k), text(t), int_val(v), line(ln), col(cl) {}
    Token(TokKind k, const std::string& t, int ln, int cl)
        : kind(k), text(t), line(ln), col(cl) {}
};

struct LexError {
    bool ok = true;
    std::string message;
    int line = 1;
    int col = 1;
};

class Lexer {
public:
    explicit Lexer(const std::string& src);

    // Get next token; if lex error occurs, returns EOF_TOK and sets error().
    Token next();

    const LexError& error() const { return err_; }

private:
    const std::string& s_;
    int n_ = 0;
    int i_ = 0;
    int line_ = 1;
    int col_ = 1;
    LexError err_;

    bool eof() const;
    char peek() const;
    char peek2() const;
    void advance();

    void skip_spaces_except_newline();
    void skip_line_comment();

    bool is_ident_start(char c) const;
    bool is_ident_char(char c) const;

    Token make_tok(TokKind k) const;
    Token one_char(TokKind k);

    Token lex_ident_or_kw();
    Token lex_int();
    Token lex_string();
    Token lex_error(const std::string& msg);
};
