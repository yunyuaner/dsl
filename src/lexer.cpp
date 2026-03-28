// lexer.cpp — Implementation of the DSL lexer (tokenizer).
//
// See lexer.h for the design overview.

#include "lexer.h"
#include <cctype>
#include <climits>

// ---------------------------------------------------------------------------
// tok_name — returns a printable name for any TokKind value.
// Used in error messages and the --dump-tokens debug output.
// ---------------------------------------------------------------------------
const char *tok_name(TokKind k)
{
    switch (k) {
    case TokKind::EOF_TOK:
        return "EOF";
    case TokKind::NEWLINE:
        return "NEWLINE";
    case TokKind::KW_LOOP:
        return "KW_LOOP";
    case TokKind::KW_IF:
        return "KW_IF";
    case TokKind::KW_ELSE:
        return "KW_ELSE";
    case TokKind::KW_WHILE:
        return "KW_WHILE";
    case TokKind::KW_FOR:
        return "KW_FOR";
    case TokKind::IDENT:
        return "IDENT";
    case TokKind::INT:
        return "INT";
    case TokKind::LBRACE:
        return "LBRACE";
    case TokKind::RBRACE:
        return "RBRACE";
    case TokKind::LPAREN:
        return "LPAREN";
    case TokKind::RPAREN:
        return "RPAREN";
    case TokKind::EQUAL:
        return "EQUAL";
    case TokKind::COMMA:
        return "COMMA";
    case TokKind::DOT:
        return "DOT";
    case TokKind::PLUS:
        return "PLUS";
    case TokKind::MINUS:
        return "MINUS";
    case TokKind::STAR:
        return "STAR";
    case TokKind::SLASH:
        return "SLASH";
    case TokKind::BANG:
        return "BANG";
    case TokKind::LT:
        return "LT";
    case TokKind::GT:
        return "GT";
    case TokKind::LTE:
        return "LTE";
    case TokKind::GTE:
        return "GTE";
    case TokKind::EQEQ:
        return "EQEQ";
    case TokKind::NEQ:
        return "NEQ";
    case TokKind::AND_AND:
        return "AND_AND";
    case TokKind::OR_OR:
        return "OR_OR";
    case TokKind::STRING:
        return "STRING";
    case TokKind::KW_BREAK:
        return "KW_BREAK";
    }
    return "UNKNOWN";
}

// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------
Lexer::Lexer(const std::string &src) : s_(src), n_((int)src.size())
{
    // Skip UTF-8 BOM if present.
    // The UTF-8 BOM is the three-byte sequence 0xEF 0xBB 0xBF.  Some Windows
    // text editors (e.g. Notepad) silently prepend it to UTF-8 files.
    // We skip it so it never reaches the parser as a mysterious leading token.
    if (n_ >= 3 && (unsigned char)s_[0] == 0xEF && (unsigned char)s_[1] == 0xBB &&
        (unsigned char)s_[2] == 0xBF) {
        i_ = 3;   // skip the three BOM bytes
        col_ = 4; // column starts at 4 to account for the skipped bytes
    }
}

// ---------------------------------------------------------------------------
// Low-level navigation helpers
// ---------------------------------------------------------------------------

// Returns true when we have consumed all characters in the source string.
bool Lexer::eof() const
{
    return i_ >= n_;
}

// Returns the current character without advancing.
// Safe to call at EOF — returns '\0'.
char Lexer::peek() const
{
    return eof() ? '\0' : s_[i_];
}

// Returns the character one position ahead without advancing.
// Used to recognise two-character operators like '==', '!=', '&&', '||'.
char Lexer::peek2() const
{
    return (i_ + 1 < n_) ? s_[i_ + 1] : '\0';
}

// Advances the read cursor by one character.
// Tracks line and column: newline increments line_ and resets col_ to 1;
// any other character increments col_.
void Lexer::advance()
{
    if (eof())
        return;
    char c = s_[i_++];
    if (c == '\n') {
        line_++; // new line
        col_ = 1;
    } else {
        col_++;
    }
}

// ---------------------------------------------------------------------------
// Character classification helpers
// ---------------------------------------------------------------------------

// An identifier starts with a letter or underscore.
bool Lexer::is_ident_start(char c) const
{
    return std::isalpha((unsigned char)c) || c == '_';
}

// An identifier may continue with letters, digits, or underscores.
bool Lexer::is_ident_char(char c) const
{
    return std::isalnum((unsigned char)c) || c == '_';
}

// ---------------------------------------------------------------------------
// Whitespace and comment skipping
// ---------------------------------------------------------------------------

// Skips spaces, tabs, and other horizontal whitespace.
// Newlines are NOT skipped here — they are significant statement terminators
// and are returned as NEWLINE tokens by next().
void Lexer::skip_spaces_except_newline()
{
    while (!eof()) {
        char c = peek();
        if (c == ' ' || c == '\t' || c == '\v' || c == '\f') {
            advance();
            continue;
        }
        break;
    }
}

// Skips a '//' line comment up to (but not including) the newline.
// The caller is responsible for detecting '//' via peek() + peek2().
void Lexer::skip_line_comment()
{
    // consume '//'
    advance();
    advance();
    while (!eof()) {
        char c = peek();
        if (c == '\n' || c == '\r')
            break; // stop at the newline; it will become a NEWLINE token
        advance();
    }
}

// ---------------------------------------------------------------------------
// Token construction helpers
// ---------------------------------------------------------------------------

// Creates a zero-argument token of the given kind at the current position.
// Only line_ and col_ are recorded; text and int_val are left at defaults.
Token Lexer::make_tok(TokKind k) const
{
    Token t;
    t.kind = k;
    t.line = line_;
    t.col = col_;
    return t;
}

// Consumes exactly one character and wraps it in a token.
// Records the position before consuming so the token's line/col
// point at the character itself (not the character after it).
Token Lexer::one_char(TokKind k)
{
    int l = line_, cc = col_;
    char c = peek();
    advance();
    Token t;
    t.kind = k;
    t.text = std::string(1, c); // single-character text
    t.line = l;
    t.col = cc;
    return t;
}

// ---------------------------------------------------------------------------
// Error recording
// ---------------------------------------------------------------------------

// Records a fatal lex error and returns an EOF_TOK sentinel.
// After this, err_.ok is false and every subsequent next() call returns
// EOF_TOK immediately (the lexer is in a "poisoned" state).
// One character is consumed to avoid an infinite loop in callers.
Token Lexer::lex_error(const std::string &msg)
{
    err_.ok = false;
    err_.message = msg;
    err_.line = line_;
    err_.col = col_;

    // consume one char so we can progress; return EOF_TOK
    advance();
    Token t;
    t.kind = TokKind::EOF_TOK;
    t.text = "LEX_ERROR"; // sentinel text; never reaches the parser normally
    t.line = err_.line;
    t.col = err_.col;
    return t;
}

// ---------------------------------------------------------------------------
// Sub-lexers for specific token classes
// ---------------------------------------------------------------------------

// Lexes an identifier or keyword.
// Collects [a-zA-Z_][a-zA-Z0-9_]* and then checks against the keyword table.
// If the collected text matches a keyword, the token kind is updated from
// IDENT to the appropriate KW_* value.
Token Lexer::lex_ident_or_kw()
{
    int l = line_, cc = col_;
    int start = i_;
    advance(); // consume the first character (already known to be ident_start)
    while (!eof() && is_ident_char(peek()))
        advance();
    std::string text = s_.substr(start, i_ - start);

    // Keyword lookup: compare the collected text against the four keywords.
    // Using individual if-else is fast enough for only four keywords.
    TokKind k = TokKind::IDENT;
    if (text == "loop")
        k = TokKind::KW_LOOP;
    else if (text == "if")
        k = TokKind::KW_IF;
    else if (text == "else")
        k = TokKind::KW_ELSE;
    else if (text == "while")
        k = TokKind::KW_WHILE;
    else if (text == "for")
        k = TokKind::KW_FOR;
    else if (text == "break")
        k = TokKind::KW_BREAK;

    Token t;
    t.kind = k;
    t.text = text;
    t.line = l;
    t.col = cc;
    return t;
}

// Lexes an integer literal (decimal, hex, or octal).
//
// Prefix detection:
//   0x / 0X  → hexadecimal digits [0-9a-fA-F]
//   0o / 0O  → octal digits       [0-7]
//   (none)   → decimal digits     [0-9]
//
// Overflow is detected without signed UB by using the guard:
//   v > (LLONG_MAX - digit) / base
// This works because v is always non-negative (it starts at 0 and we stop
// accumulating once overflow is detected, so v never wraps).
// On overflow the token's int_val is set to 0 and a fatal error is recorded.
Token Lexer::lex_int()
{
    int l = line_, cc = col_;
    long long v = 0;
    bool overflow = false;

    if (peek() == '0' && (peek2() == 'x' || peek2() == 'X')) {
        // ---- Hexadecimal literal: 0x[0-9a-fA-F]+ ----
        advance(); advance(); // consume '0x'
        if (eof() || !std::isxdigit((unsigned char)peek()))
            return lex_error("expected hex digits after '0x'");
        while (!eof() && std::isxdigit((unsigned char)peek())) {
            char ch = peek();
            int d = (ch >= '0' && ch <= '9') ? ch - '0'
                  : (ch >= 'a' && ch <= 'f') ? ch - 'a' + 10
                                              : ch - 'A' + 10;
            if (v > (LLONG_MAX - d) / 16)
                overflow = true;
            if (!overflow)
                v = v * 16 + d;
            advance();
        }
    } else if (peek() == '0' && (peek2() == 'o' || peek2() == 'O')) {
        // ---- Octal literal: 0o[0-7]+ ----
        advance(); advance(); // consume '0o'
        if (eof() || peek() < '0' || peek() > '7')
            return lex_error("expected octal digits after '0o'");
        while (!eof() && peek() >= '0' && peek() <= '7') {
            int d = peek() - '0';
            if (v > (LLONG_MAX - d) / 8)
                overflow = true;
            if (!overflow)
                v = v * 8 + d;
            advance();
        }
    } else {
        // ---- Decimal literal: [0-9]+ ----
        while (!eof() && std::isdigit((unsigned char)peek())) {
            int d = peek() - '0';
            if (v > (LLONG_MAX - d) / 10)
                overflow = true;
            if (!overflow)
                v = v * 10 + d;
            advance();
        }
    }

    Token t;
    t.kind = TokKind::INT;
    t.int_val = overflow ? 0 : v;
    t.line = l;
    t.col = cc;

    if (overflow) {
        err_.ok = false;
        err_.message = "integer overflow";
        err_.line = l;
        err_.col = cc;
    }
    return t;
}

// Lexes a double-quoted string literal.
// Supports backslash escape sequences: \n \r \t \\ \"
Token Lexer::lex_string()
{
    int l = line_, cc = col_;
    advance(); // consume opening '"'
    std::string val;
    while (!eof() && peek() != '"') {
        char ch = peek();
        if (ch == '\n' || ch == '\r')
            return lex_error("unterminated string literal");
        if (ch == '\\') {
            advance();
            if (eof())
                return lex_error("unterminated string literal");
            char esc = peek();
            advance();
            switch (esc) {
            case 'n':  val += '\n'; break;
            case 'r':  val += '\r'; break;
            case 't':  val += '\t'; break;
            case '\\': val += '\\'; break;
            case '"':  val += '"';  break;
            default:   val += esc;  break;
            }
        } else {
            val += ch;
            advance();
        }
    }
    if (eof())
        return lex_error("unterminated string literal");
    advance(); // consume closing '"'
    Token t;
    t.kind = TokKind::STRING;
    t.text = val;
    t.line = l;
    t.col  = cc;
    return t;
}

// ---------------------------------------------------------------------------
// next() — the main public entry point.
// Returns the next token from the input stream.
// ---------------------------------------------------------------------------
Token Lexer::next()
{
    // Once in error state, stop producing meaningful tokens.
    // Every call after an error returns EOF_TOK immediately.
    if (!err_.ok) {
        return make_tok(TokKind::EOF_TOK);
    }

    // Skip horizontal whitespace before attempting to match a token.
    skip_spaces_except_newline();
    if (eof())
        return make_tok(TokKind::EOF_TOK);

    char c = peek();

    // ---- Statement terminators ----
    // '\n' and '\r\n' both produce a single NEWLINE token.
    // The text field is set to "\\n" for display in --dump-tokens output.
    if (c == '\n') {
        int l = line_, cc = col_;
        advance();
        Token t{TokKind::NEWLINE, "\\n", 0, l, cc};
        return t;
    }
    if (c == '\r') {
        int l = line_, cc = col_;
        advance();
        if (!eof() && peek() == '\n')
            advance(); // consume the '\n' of a '\r\n' pair
        Token t{TokKind::NEWLINE, "\\n", 0, l, cc};
        return t;
    }

    // ---- Line comment '//' ----
    // Skip the comment and call next() recursively to return the token
    // that comes after the comment (which could be another comment, etc.).
    if (c == '/' && peek2() == '/') {
        skip_line_comment();
        return next();
    }

    // ---- Identifiers and keywords ----
    if (is_ident_start(c))
        return lex_ident_or_kw();

    // ---- Integer literals ----
    if (std::isdigit((unsigned char)c))
        return lex_int();

    // ---- String literals ----
    if (c == '"')
        return lex_string();

    // ---- Two-character operators ----
    // Must be checked BEFORE single-character operators because '=' alone
    // is EQUAL but '==' is EQEQ.  We use peek2() to look one character ahead
    // without advancing, so the two-char case wins over the single-char case.
    if (c == '=' && peek2() == '=') {
        int l = line_, cc = col_;
        advance();
        advance();
        return Token(TokKind::EQEQ, "==", 0, l, cc);
    }
    if (c == '!' && peek2() == '=') {
        int l = line_, cc = col_;
        advance();
        advance();
        return Token(TokKind::NEQ, "!=", 0, l, cc);
    }
    if (c == '<' && peek2() == '=') {
        int l = line_, cc = col_;
        advance();
        advance();
        return Token(TokKind::LTE, "<=", 0, l, cc);
    }
    if (c == '>' && peek2() == '=') {
        int l = line_, cc = col_;
        advance();
        advance();
        return Token(TokKind::GTE, ">=", 0, l, cc);
    }
    if (c == '&' && peek2() == '&') {
        int l = line_, cc = col_;
        advance();
        advance();
        return Token(TokKind::AND_AND, "&&", 0, l, cc);
    }
    if (c == '|' && peek2() == '|') {
        int l = line_, cc = col_;
        advance();
        advance();
        return Token(TokKind::OR_OR, "||", 0, l, cc);
    }

    // ---- Single-character punctuators ----
    // ';' is treated as an alternative statement terminator (same as newline).
    switch (c) {
    case '{':
        return one_char(TokKind::LBRACE);
    case '}':
        return one_char(TokKind::RBRACE);
    case '(':
        return one_char(TokKind::LPAREN);
    case ')':
        return one_char(TokKind::RPAREN);
    case '=':
        return one_char(TokKind::EQUAL);
    case ',':
        return one_char(TokKind::COMMA);
    case '.':
        return one_char(TokKind::DOT);
    case '+':
        return one_char(TokKind::PLUS);
    case '-':
        return one_char(TokKind::MINUS);
    case '*':
        return one_char(TokKind::STAR);
    case '/':
        return one_char(TokKind::SLASH);
    case '!':
        return one_char(TokKind::BANG);
    case '<':
        return one_char(TokKind::LT);
    case '>':
        return one_char(TokKind::GT);
    case ';': {
        // Semicolon is an explicit statement terminator, equivalent to newline.
        int l = line_, cc = col_;
        advance();
        Token t{TokKind::NEWLINE, ";", 0, l, cc};
        return t;
    }
    default:
        // Anything else is an illegal character — record an error.
        return lex_error(std::string("unexpected char: ") + c);
    }
}
