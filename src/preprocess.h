#pragma once
#include <string>
#include <map>
#include <vector>

struct PPError {
    bool ok = true;
    std::string message;
    int line = 1;
    int col = 1;
};

// Lightweight preprocessor: supports %define, %set (int expr), %if/%elif/%else/%endif, and ${NAME} substitution.
class Preprocessor {
public:
    explicit Preprocessor(const std::string& src);

    // Run preprocessing; on success, returns true and fills out.
    bool run(std::string& out);
    const PPError& error() const { return err_; }

private:
    struct IfFrame {
        bool parent_active;
        bool taking;
        bool branch_taken;
    };

    const std::string& src_;
    PPError err_;
    std::map<std::string, std::string> macros_;
    std::vector<IfFrame> if_stack_;

    bool current_active() const;
    bool process_line(const std::string& line, int line_no, std::string& out);
    bool handle_directive(const std::string& body, int line_no);
    bool substitute(const std::string& line, int line_no, std::string& out_line);

    void set_error(const std::string& msg, int line, int col);

    // expr eval for %set and %if conditions
    struct Tok {
        enum Kind {
            END, INT, IDENT,
            PLUS, MINUS, STAR, SLASH,
            BANG,
            LT, GT, LTE, GTE, EQEQ, NEQ,
            AND_AND, OR_OR,
            LPAREN, RPAREN
        } k;
        std::string text;
        long long ival;
    };

    struct Lexer {
        explicit Lexer(const std::string& s) : s_(s) {}
        Tok next();
        std::string s_;
        size_t i = 0;
    };

    class ExprParser {
    public:
        ExprParser(const std::string& src, const std::map<std::string, std::string>& macros, PPError& err);
        bool parse(long long& out);
    private:
        Tok cur_;
        Lexer lx_;
        const std::map<std::string, std::string>& macros_;
        PPError& err_;

        void adv();
        bool expect(Tok::Kind k, const char* msg);

        bool parse_or(long long& out);
        bool parse_and(long long& out);
        bool parse_eq(long long& out);
        bool parse_rel(long long& out);
        bool parse_add(long long& out);
        bool parse_mul(long long& out);
        bool parse_unary(long long& out);
        bool parse_primary(long long& out);
    };
};
