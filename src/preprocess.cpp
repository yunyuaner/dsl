#include "preprocess.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>

Preprocessor::Preprocessor(const std::string& src)
    : src_(src) {}

bool Preprocessor::current_active() const {
    if (if_stack_.empty()) return true;
    const IfFrame& f = if_stack_.back();
    return f.parent_active && f.taking;
}

bool Preprocessor::run(std::string& out) {
    err_.ok = true;
    out.clear();

    // normalize Windows newlines to avoid double-writing CRLF on output
    std::string cleaned = src_;
    cleaned.erase(std::remove(cleaned.begin(), cleaned.end(), '\r'), cleaned.end());

    size_t pos = 0;
    int line_no = 1;
    while (pos < cleaned.size()) {
        size_t nl = cleaned.find('\n', pos);
        std::string line;
        if (nl == std::string::npos) {
            line = cleaned.substr(pos);
            pos = cleaned.size();
        } else {
            line = cleaned.substr(pos, nl - pos + 1); // keep newline
            pos = nl + 1;
        }

        if (!process_line(line, line_no, out)) return false;
        line_no++;
    }

    if (!if_stack_.empty()) {
        err_.ok = false;
        err_.message = "%endif missing";
        err_.line = line_no;
        err_.col = 1;
        return false;
    }

    return true;
}

bool Preprocessor::process_line(const std::string& line, int line_no, std::string& out) {
    // detect directive: optional spaces then '%'
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
    if (i < line.size() && line[i] == '%') {
        std::string body = line.substr(i + 1);
        if (!handle_directive(body, line_no)) return false;
        return true;
    }

    // normal line: emit if active with substitution
    if (current_active()) {
        std::string sub;
        if (!substitute(line, line_no, sub)) return false;
        bool all_ws = true;
        for (size_t j = 0; j < sub.size(); ++j) {
            if (!std::isspace(static_cast<unsigned char>(sub[j]))) { all_ws = false; break; }
        }
        if (!all_ws) out.append(sub);
    }
    return true;
}

static std::string trim(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) b++;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) e--;
    return s.substr(b, e - b);
}

bool Preprocessor::handle_directive(const std::string& body, int line_no) {
    std::string t = trim(body);
    if (t.empty()) return true;

    // split first word
    size_t sp = 0;
    while (sp < t.size() && !std::isspace(static_cast<unsigned char>(t[sp]))) sp++;
    std::string head = t.substr(0, sp);
    std::string rest = trim(sp < t.size() ? t.substr(sp) : std::string());

    if (head == "define") {
        size_t sp2 = 0;
        while (sp2 < rest.size() && !std::isspace(static_cast<unsigned char>(rest[sp2]))) sp2++;
        std::string name = rest.substr(0, sp2);
        std::string val = trim(sp2 < rest.size() ? rest.substr(sp2) : std::string());
        if (name.empty()) { set_error("%define missing name", line_no, 1); return false; }
        macros_[name] = val;
        return true;
    }

    if (head == "set") {
        size_t sp2 = 0;
        while (sp2 < rest.size() && !std::isspace(static_cast<unsigned char>(rest[sp2]))) sp2++;
        std::string name = rest.substr(0, sp2);
        std::string expr = trim(sp2 < rest.size() ? rest.substr(sp2) : std::string());
        if (name.empty()) { set_error("%set missing name", line_no, 1); return false; }
        long long val = 0;
        ExprParser p(expr, macros_, err_);
        if (!p.parse(val)) { err_.line = line_no; if (err_.col == 0) err_.col = 1; return false; }
        macros_[name] = std::to_string(val);
        return true;
    }

    if (head == "if") {
        long long cond = 0;
        ExprParser p(rest, macros_, err_);
        if (!p.parse(cond)) { err_.line = line_no; if (err_.col == 0) err_.col = 1; return false; }
        bool parent = current_active();
        bool taking = parent && (cond != 0);
        if_stack_.push_back({parent, taking, taking});
        return true;
    }

    if (head == "elif") {
        if (if_stack_.empty()) { set_error("%elif without %if", line_no, 1); return false; }
        IfFrame& f = if_stack_.back();
        if (f.branch_taken || !f.parent_active) {
            f.taking = false;
            return true;
        }
        long long cond = 0;
        ExprParser p(rest, macros_, err_);
        if (!p.parse(cond)) { err_.line = line_no; if (err_.col == 0) err_.col = 1; return false; }
        f.taking = (cond != 0);
        f.branch_taken = f.taking;
        return true;
    }

    if (head == "else") {
        if (if_stack_.empty()) { set_error("%else without %if", line_no, 1); return false; }
        IfFrame& f = if_stack_.back();
        if (f.branch_taken || !f.parent_active) {
            f.taking = false;
        } else {
            f.taking = true;
            f.branch_taken = true;
        }
        return true;
    }

    if (head == "endif") {
        if (if_stack_.empty()) { set_error("%endif without %if", line_no, 1); return false; }
        if_stack_.pop_back();
        return true;
    }

    // Unknown directive: ignore if inactive, else error
    if (current_active()) { set_error("unknown directive: %" + head, line_no, 1); return false; }
    return true;
}

bool Preprocessor::substitute(const std::string& line, int line_no, std::string& out_line) {
    out_line.clear();
    size_t i = 0;
    while (i < line.size()) {
        size_t pos = line.find("${", i);
        if (pos == std::string::npos) {
            out_line.append(line.substr(i));
            break;
        }
        out_line.append(line.substr(i, pos - i));
        size_t end = line.find('}', pos + 2);
        if (end == std::string::npos) { set_error("unterminated ${", line_no, static_cast<int>(pos + 1)); return false; }
        std::string name = line.substr(pos + 2, end - (pos + 2));
        std::map<std::string, std::string>::const_iterator it = macros_.find(name);
        if (it == macros_.end()) { set_error("undefined macro: " + name, line_no, static_cast<int>(pos + 1)); return false; }
        out_line.append(it->second);
        i = end + 1;
    }
    return true;
}

void Preprocessor::set_error(const std::string& msg, int line, int col) {
    err_.ok = false;
    err_.message = msg;
    err_.line = line;
    err_.col = col;
}

// ==== Expr lexer ==== //
Preprocessor::Tok Preprocessor::Lexer::next() {
    while (i < s_.size() && std::isspace(static_cast<unsigned char>(s_[i]))) i++;
    if (i >= s_.size()) return Tok{Tok::END, "", 0};
    char c = s_[i];
    if (std::isdigit(static_cast<unsigned char>(c))) {
        size_t start = i;
        while (i < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i]))) i++;
        std::string t = s_.substr(start, i - start);
        long long v = std::strtoll(t.c_str(), NULL, 10);
        return Tok{Tok::INT, t, v};
    }
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
        size_t start = i;
        while (i < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[i])) || s_[i] == '_')) i++;
        std::string t = s_.substr(start, i - start);
        return Tok{Tok::IDENT, t, 0};
    }

    // multi-char
    if (c == '=' && i + 1 < s_.size() && s_[i + 1] == '=') { i += 2; return Tok{Tok::EQEQ, "==", 0}; }
    if (c == '!' && i + 1 < s_.size() && s_[i + 1] == '=') { i += 2; return Tok{Tok::NEQ, "!=", 0}; }
    if (c == '<' && i + 1 < s_.size() && s_[i + 1] == '=') { i += 2; return Tok{Tok::LTE, "<=", 0}; }
    if (c == '>' && i + 1 < s_.size() && s_[i + 1] == '=') { i += 2; return Tok{Tok::GTE, ">=", 0}; }
    if (c == '&' && i + 1 < s_.size() && s_[i + 1] == '&') { i += 2; return Tok{Tok::AND_AND, "&&", 0}; }
    if (c == '|' && i + 1 < s_.size() && s_[i + 1] == '|') { i += 2; return Tok{Tok::OR_OR, "||", 0}; }

    // single-char
    i++;
    switch (c) {
        case '+': return Tok{Tok::PLUS, "+", 0};
        case '-': return Tok{Tok::MINUS, "-", 0};
        case '*': return Tok{Tok::STAR, "*", 0};
        case '/': return Tok{Tok::SLASH, "/", 0};
        case '!': return Tok{Tok::BANG, "!", 0};
        case '<': return Tok{Tok::LT, "<", 0};
        case '>': return Tok{Tok::GT, ">", 0};
        case '(': return Tok{Tok::LPAREN, "(", 0};
        case ')': return Tok{Tok::RPAREN, ")", 0};
        default:  return Tok{Tok::END, std::string(1, c), 0};
    }
}

Preprocessor::ExprParser::ExprParser(const std::string& src, const std::map<std::string, std::string>& macros, PPError& err)
    : lx_(src), macros_(macros), err_(err) {
    cur_ = lx_.next();
}

void Preprocessor::ExprParser::adv() { cur_ = lx_.next(); }

bool Preprocessor::ExprParser::expect(Tok::Kind k, const char* msg) {
    if (cur_.k != k) {
        err_.ok = false;
        err_.message = msg;
        err_.col = 1;
        return false;
    }
    adv();
    return true;
}

bool Preprocessor::ExprParser::parse(long long& out) {
    if (!parse_or(out)) return false;
    if (cur_.k != Tok::END) {
        err_.ok = false;
        err_.message = "unexpected token in expression";
        err_.col = 1;
        return false;
    }
    return true;
}

bool Preprocessor::ExprParser::parse_or(long long& out) {
    if (!parse_and(out)) return false;
    while (cur_.k == Tok::OR_OR) {
        adv();
        long long rhs = 0;
        if (!parse_and(rhs)) return false;
        out = (out || rhs) ? 1 : 0;
    }
    return true;
}

bool Preprocessor::ExprParser::parse_and(long long& out) {
    if (!parse_eq(out)) return false;
    while (cur_.k == Tok::AND_AND) {
        adv();
        long long rhs = 0;
        if (!parse_eq(rhs)) return false;
        out = (out && rhs) ? 1 : 0;
    }
    return true;
}

bool Preprocessor::ExprParser::parse_eq(long long& out) {
    if (!parse_rel(out)) return false;
    while (cur_.k == Tok::EQEQ || cur_.k == Tok::NEQ) {
        Tok::Kind op = cur_.k;
        adv();
        long long rhs = 0;
        if (!parse_rel(rhs)) return false;
        bool res = (out == rhs);
        if (op == Tok::NEQ) res = !res;
        out = res ? 1 : 0;
    }
    return true;
}

bool Preprocessor::ExprParser::parse_rel(long long& out) {
    if (!parse_add(out)) return false;
    while (cur_.k == Tok::LT || cur_.k == Tok::GT || cur_.k == Tok::LTE || cur_.k == Tok::GTE) {
        Tok::Kind op = cur_.k;
        adv();
        long long rhs = 0;
        if (!parse_add(rhs)) return false;
        bool res = false;
        if (op == Tok::LT) res = out < rhs;
        else if (op == Tok::GT) res = out > rhs;
        else if (op == Tok::LTE) res = out <= rhs;
        else res = out >= rhs;
        out = res ? 1 : 0;
    }
    return true;
}

bool Preprocessor::ExprParser::parse_add(long long& out) {
    if (!parse_mul(out)) return false;
    while (cur_.k == Tok::PLUS || cur_.k == Tok::MINUS) {
        Tok::Kind op = cur_.k;
        adv();
        long long rhs = 0;
        if (!parse_mul(rhs)) return false;
        if (op == Tok::PLUS) out = out + rhs; else out = out - rhs;
    }
    return true;
}

bool Preprocessor::ExprParser::parse_mul(long long& out) {
    if (!parse_unary(out)) return false;
    while (cur_.k == Tok::STAR || cur_.k == Tok::SLASH) {
        Tok::Kind op = cur_.k;
        adv();
        long long rhs = 0;
        if (!parse_unary(rhs)) return false;
        if (op == Tok::STAR) out = out * rhs;
        else {
            if (rhs == 0) { err_.ok = false; err_.message = "division by zero"; err_.col = 1; return false; }
            out = out / rhs;
        }
    }
    return true;
}

bool Preprocessor::ExprParser::parse_unary(long long& out) {
    if (cur_.k == Tok::BANG) {
        adv();
        if (!parse_unary(out)) return false;
        out = out ? 0 : 1;
        return true;
    }
    if (cur_.k == Tok::MINUS) {
        adv();
        if (!parse_unary(out)) return false;
        out = -out;
        return true;
    }
    if (cur_.k == Tok::PLUS) {
        adv();
        if (!parse_unary(out)) return false;
        return true;
    }
    return parse_primary(out);
}

bool Preprocessor::ExprParser::parse_primary(long long& out) {
    if (cur_.k == Tok::INT) {
        out = cur_.ival;
        adv();
        return true;
    }
    if (cur_.k == Tok::IDENT) {
        std::map<std::string, std::string>::const_iterator it = macros_.find(cur_.text);
        if (it == macros_.end()) { err_.ok = false; err_.message = "undefined identifier in expr: " + cur_.text; err_.col = 1; return false; }
        out = std::strtoll(it->second.c_str(), NULL, 10);
        adv();
        return true;
    }
    if (cur_.k == Tok::LPAREN) {
        adv();
        if (!parse_or(out)) return false;
        if (!expect(Tok::RPAREN, "expected ')'") ) return false;
        return true;
    }
    err_.ok = false;
    err_.message = "expected expression";
    err_.col = 1;
    return false;
}
