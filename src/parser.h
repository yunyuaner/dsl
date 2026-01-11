#pragma once
#include "lexer.h"
#include "ast.h"
#include <string>
#include <vector>

struct ParseError {
    bool ok = true;
    std::string message;
    int line = 1;
    int col = 1;
};

class Parser {
public:
    Parser(const std::string& src, bool debug = false);

    // Parse entire program. On failure, returns ok=false and error() contains details.
    Program parse_program();
    const ParseError& error() const { return err_; }
    const std::vector<ParseError>& errors() const { return errors_; }

    // Debug helpers
    void set_debug(bool en) { dbg_ = en; }

private:
    Lexer lx_;
    Token cur_;

    // 1-token lookahead buffer (to detect IDENT '=' assignment)
    bool has_peeked_ = false;
    Token peeked_;

    bool dbg_ = false;
    ParseError err_;

    // token ops
    Token peek1();
    void advance1();
    bool consume1(TokKind k, const char* what);
    void skip_newlines();

    // spans
    SourceSpan span_from_token(const Token& t) const;
    SourceSpan merge_spans(const SourceSpan& a, const SourceSpan& b) const;

    // parsing
    std::unique_ptr<Stmt> parse_stmt();
    std::unique_ptr<Stmt> parse_loop_stmt();
    std::unique_ptr<Stmt> parse_if_stmt();
    std::unique_ptr<Stmt> parse_while_stmt();
    std::unique_ptr<BlockStmt> parse_block();

    std::unique_ptr<Expr> parse_expr();
    std::unique_ptr<Expr> parse_logical_or();
    std::unique_ptr<Expr> parse_logical_and();
    std::unique_ptr<Expr> parse_equality();
    std::unique_ptr<Expr> parse_relational();
    std::unique_ptr<Expr> parse_add();
    std::unique_ptr<Expr> parse_mul();
    std::unique_ptr<Expr> parse_unary();
    std::unique_ptr<Expr> parse_primary();
    std::vector<std::unique_ptr<Expr>> parse_call_args();
    std::unique_ptr<Expr> make_error_expr();

    // error
    void set_error_here(const std::string& msg);
    void recover();

    std::vector<ParseError> errors_;
};
