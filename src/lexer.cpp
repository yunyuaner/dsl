#include "lexer.h"
#include <cctype>
#include <climits>

const char* tok_name(TokKind k) {
    switch (k) {
        case TokKind::EOF_TOK: return "EOF";
        case TokKind::NEWLINE: return "NEWLINE";
        case TokKind::KW_LOOP: return "KW_LOOP";
        case TokKind::KW_IF:   return "KW_IF";
        case TokKind::KW_ELSE: return "KW_ELSE";
        case TokKind::KW_WHILE:return "KW_WHILE";
        case TokKind::KW_BREAK:return "KW_BREAK";
        case TokKind::IDENT:   return "IDENT";
        case TokKind::INT:     return "INT";
        case TokKind::STRING:  return "STRING";
        case TokKind::LBRACE:  return "LBRACE";
        case TokKind::RBRACE:  return "RBRACE";
        case TokKind::LPAREN:  return "LPAREN";
        case TokKind::RPAREN:  return "RPAREN";
        case TokKind::EQUAL:   return "EQUAL";
        case TokKind::COMMA:   return "COMMA";
        case TokKind::DOT:     return "DOT";
        case TokKind::PLUS:    return "PLUS";
        case TokKind::MINUS:   return "MINUS";
        case TokKind::STAR:    return "STAR";
        case TokKind::SLASH:   return "SLASH";
        case TokKind::BANG:    return "BANG";
        case TokKind::LT:      return "LT";
        case TokKind::GT:      return "GT";
        case TokKind::LTE:     return "LTE";
        case TokKind::GTE:     return "GTE";
        case TokKind::EQEQ:    return "EQEQ";
        case TokKind::NEQ:     return "NEQ";
        case TokKind::AND_AND: return "AND_AND";
        case TokKind::OR_OR:   return "OR_OR";
    }
    return "UNKNOWN";
}

Lexer::Lexer(const std::string& src)
    : s_(src), n_((int)src.size()) {
    // Skip UTF-8 BOM if present
    if (n_ >= 3 &&
        (unsigned char)s_[0] == 0xEF &&
        (unsigned char)s_[1] == 0xBB &&
        (unsigned char)s_[2] == 0xBF) {
        i_ = 3;
        col_ = 4;
    }
}

bool Lexer::eof() const { return i_ >= n_; }
char Lexer::peek() const { return eof() ? '\0' : s_[i_]; }
char Lexer::peek2() const { return (i_ + 1 < n_) ? s_[i_ + 1] : '\0'; }

void Lexer::advance() {
    if (eof()) return;
    char c = s_[i_++];
    if (c == '\n') { line_++; col_ = 1; }
    else { col_++; }
}

bool Lexer::is_ident_start(char c) const {
    return std::isalpha((unsigned char)c) || c == '_';
}
bool Lexer::is_ident_char(char c) const {
    return std::isalnum((unsigned char)c) || c == '_';
}

void Lexer::skip_spaces_except_newline() {
    while (!eof()) {
        char c = peek();
        if (c == ' ' || c == '\t' || c == '\v' || c == '\f') {
            advance();
            continue;
        }
        break;
    }
}

void Lexer::skip_line_comment() {
    // consume '//'
    advance(); advance();
    while (!eof()) {
        char c = peek();
        if (c == '\n' || c == '\r') break;
        advance();
    }
}

Token Lexer::make_tok(TokKind k) const {
    Token t;
    t.kind = k;
    t.line = line_;
    t.col  = col_;
    return t;
}

Token Lexer::one_char(TokKind k) {
    int l = line_, cc = col_;
    char c = peek();
    advance();
    Token t;
    t.kind = k;
    t.text = std::string(1, c);
    t.line = l;
    t.col  = cc;
    return t;
}

Token Lexer::lex_error(const std::string& msg) {
    err_.ok = false;
    err_.message = msg;
    err_.line = line_;
    err_.col  = col_;

    // consume one char so we can progress; return EOF_TOK
    advance();
    Token t;
    t.kind = TokKind::EOF_TOK;
    t.text = "LEX_ERROR";
    t.line = err_.line;
    t.col  = err_.col;
    return t;
}

Token Lexer::lex_ident_or_kw() {
    int l = line_, cc = col_;
    int start = i_;
    advance(); // first char
    while (!eof() && is_ident_char(peek())) advance();
    std::string text = s_.substr(start, i_ - start);

    TokKind k = TokKind::IDENT;
    if (text == "loop") k = TokKind::KW_LOOP;
    else if (text == "if") k = TokKind::KW_IF;
    else if (text == "else") k = TokKind::KW_ELSE;
    else if (text == "while") k = TokKind::KW_WHILE;
    else if (text == "break") k = TokKind::KW_BREAK;

    Token t;
    t.kind = k;
    t.text = text;
    t.line = l;
    t.col  = cc;
    return t;
}

Token Lexer::lex_int() {
    int l = line_, cc = col_;
    int start = i_;
    long long v = 0;
    bool overflow = false;

    while (!eof() && std::isdigit((unsigned char)peek())) {
        int d = peek() - '0';
        if (v > (LLONG_MAX - d) / 10) overflow = true;
        if (!overflow) v = v * 10 + d;
        advance();
    }

    std::string text = s_.substr(start, i_ - start);

    Token t;
    t.kind = TokKind::INT;
    t.text = text;
    t.int_val = overflow ? 0 : v;
    t.line = l;
    t.col  = cc;

    if (overflow) {
        // Not fatal for lexer; but record a warning-style error as fatal for simplicity.
        err_.ok = false;
        err_.message = "integer overflow";
        err_.line = l;
        err_.col  = cc;
    }
    return t;
}

Token Lexer::lex_string() {
    int l = line_, cc = col_;
    advance(); // skip opening quote
    std::string out;
    while (!eof()) {
        char c = peek();
        if (c == '"') { advance(); break; }
        if (c == '\\') {
            advance();
            if (eof()) return lex_error("unterminated escape in string");
            char esc = peek();
            advance();
            switch (esc) {
                case 'n': out.push_back('\n'); break;
                case 't': out.push_back('\t'); break;
                case 'r': out.push_back('\r'); break;
                case '\\': out.push_back('\\'); break;
                case '"': out.push_back('"'); break;
                default: return lex_error("unknown escape in string");
            }
        } else {
            out.push_back(c);
            advance();
        }
    }
    Token t;
    t.kind = TokKind::STRING;
    t.text = out;
    t.line = l;
    t.col = cc;
    return t;
}

Token Lexer::next() {
    if (!err_.ok) {
        // Once in error state, stop producing meaningful tokens.
        return make_tok(TokKind::EOF_TOK);
    }

    skip_spaces_except_newline();
    if (eof()) return make_tok(TokKind::EOF_TOK);

    char c = peek();

    // newline: \n or \r\n
    if (c == '\n') {
        int l = line_, cc = col_;
        advance();
        Token t{TokKind::NEWLINE, "\\n", 0, l, cc};
        return t;
    }
    if (c == '\r') {
        int l = line_, cc = col_;
        advance();
        if (!eof() && peek() == '\n') advance();
        Token t{TokKind::NEWLINE, "\\n", 0, l, cc};
        return t;
    }

    // comment
    if (c == '/' && peek2() == '/') {
        skip_line_comment();
        return next();
    }

    // ident/kw
    if (is_ident_start(c)) return lex_ident_or_kw();

    // int
    if (std::isdigit((unsigned char)c)) return lex_int();

    // string literal
    if (c == '"') return lex_string();

    // multi-char punctuators
    if (c == '=' && peek2() == '=') { int l=line_, cc=col_; advance(); advance(); return Token(TokKind::EQEQ, "==", 0, l, cc); }
    if (c == '!' && peek2() == '=') { int l=line_, cc=col_; advance(); advance(); return Token(TokKind::NEQ, "!=", 0, l, cc); }
    if (c == '<' && peek2() == '=') { int l=line_, cc=col_; advance(); advance(); return Token(TokKind::LTE, "<=", 0, l, cc); }
    if (c == '>' && peek2() == '=') { int l=line_, cc=col_; advance(); advance(); return Token(TokKind::GTE, ">=", 0, l, cc); }
    if (c == '&' && peek2() == '&') { int l=line_, cc=col_; advance(); advance(); return Token(TokKind::AND_AND, "&&", 0, l, cc); }
    if (c == '|' && peek2() == '|') { int l=line_, cc=col_; advance(); advance(); return Token(TokKind::OR_OR, "||", 0, l, cc); }

    // single-char punct
    switch (c) {
        case '{': return one_char(TokKind::LBRACE);
        case '}': return one_char(TokKind::RBRACE);
        case '(': return one_char(TokKind::LPAREN);
        case ')': return one_char(TokKind::RPAREN);
        case '=': return one_char(TokKind::EQUAL);
        case ',': return one_char(TokKind::COMMA);
        case '.': return one_char(TokKind::DOT);
        case '+': return one_char(TokKind::PLUS);
        case '-': return one_char(TokKind::MINUS);
        case '*': return one_char(TokKind::STAR);
        case '/': return one_char(TokKind::SLASH);
        case '!': return one_char(TokKind::BANG);
        case '<': return one_char(TokKind::LT);
        case '>': return one_char(TokKind::GT);
        case ';': {
            int l = line_, cc = col_;
            advance();
            Token t{TokKind::NEWLINE, ";", 0, l, cc};
            return t;
        }
        default:
            return lex_error(std::string("unexpected char: ") + c);
    }
}
