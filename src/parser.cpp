#include "parser.h"
#include <iostream>

static void dbg_tok(const char* prefix, const Token& t) {
    std::cout << prefix << " [" << t.line << ":" << t.col << "] " << tok_name(t.kind);
    if (t.kind == TokKind::IDENT || t.kind == TokKind::KW_LOOP) std::cout << " \"" << t.text << "\"";
    else if (t.kind == TokKind::INT) std::cout << " " << t.int_val;
    else if (!t.text.empty()) std::cout << " \"" << t.text << "\"";
    std::cout << "\n";
}

Parser::Parser(const std::string& src, bool debug)
    : lx_(src), dbg_(debug) {
    cur_ = lx_.next();
    if (dbg_) dbg_tok("[init cur]", cur_);
}

void Parser::set_error_here(const std::string& msg) {
    ParseError e;
    e.ok = false;
    e.message = msg;
    e.line = cur_.line;
    e.col  = cur_.col;
    errors_.push_back(e);
    err_ = e;
}

void Parser::recover() {
    if (cur_.kind == TokKind::EOF_TOK) return;
    has_peeked_ = false;

    while (cur_.kind != TokKind::EOF_TOK &&
           cur_.kind != TokKind::NEWLINE &&
           cur_.kind != TokKind::RBRACE) {
        advance1();
    }

    if (cur_.kind == TokKind::NEWLINE || cur_.kind == TokKind::RBRACE) {
        advance1();
    }

    err_.ok = true;
}

Token Parser::peek1() {
    if (!has_peeked_) {
        peeked_ = lx_.next();
        has_peeked_ = true;
        if (dbg_) dbg_tok("[peek1]", peeked_);
    }
    return peeked_;
}

void Parser::advance1() {
    if (has_peeked_) {
        if (dbg_) dbg_tok("[adv->]", peeked_);
        cur_ = peeked_;
        has_peeked_ = false;
    } else {
        Token t = lx_.next();
        if (dbg_) dbg_tok("[adv->]", t);
        cur_ = t;
    }
}

bool Parser::consume1(TokKind k, const char* what) {
    if (!err_.ok) return false;

    if (dbg_) {
        std::cout << "consume(" << tok_name(k) << ") for " << what << "\n";
        dbg_tok("  cur", cur_);
    }

    if (cur_.kind != k) {
        set_error_here(std::string("expected ") + tok_name(k) + " while parsing " + what);
        return false;
    }
    advance1();
    return true;
}

void Parser::skip_newlines() {
    while (err_.ok && cur_.kind == TokKind::NEWLINE) {
        if (dbg_) dbg_tok("[skipNL]", cur_);
        advance1();
    }
}

SourceSpan Parser::span_from_token(const Token& t) const {
    int len = t.text.empty() ? 1 : static_cast<int>(t.text.size());
    SourceSpan s;
    s.start.line = t.line;
    s.start.col = t.col;
    s.end.line = t.line;
    s.end.col = t.col + len - 1;
    return s;
}

SourceSpan Parser::merge_spans(const SourceSpan& a, const SourceSpan& b) const {
    SourceSpan s = a;
    s.end = b.end;
    return s;
}

std::unique_ptr<Expr> Parser::make_error_expr() {
    return std::unique_ptr<Expr>(new VarExpr("<error>", span_from_token(cur_)));
}

Program Parser::parse_program() {
    Program p;

    // lexer fatal?
    if (!lx_.error().ok) {
        err_.ok = false;
        err_.message = std::string("lexer error: ") + lx_.error().message;
        err_.line = lx_.error().line;
        err_.col  = lx_.error().col;
        errors_.push_back(err_);
        return p;
    }

    skip_newlines();

    while (cur_.kind != TokKind::EOF_TOK) {
        if (!err_.ok) {
            recover();
            if (cur_.kind == TokKind::EOF_TOK) break;
        }
        p.stmts.emplace_back(parse_stmt());
        skip_newlines();
    }

    // If lexer error happened during parsing, surface it.
    if (!lx_.error().ok) {
        ParseError lexErr;
        lexErr.ok = false;
        lexErr.message = std::string("lexer error: ") + lx_.error().message;
        lexErr.line = lx_.error().line;
        lexErr.col  = lx_.error().col;
        errors_.push_back(lexErr);
        err_ = lexErr;
    }

    if (!errors_.empty()) err_.ok = false;

    return p;
}

// stmt := loop_stmt | assign_stmt | expr_stmt
std::unique_ptr<Stmt> Parser::parse_stmt() {
    if (cur_.kind == TokKind::KW_LOOP) {
        return parse_loop_stmt();
    }

    if (cur_.kind == TokKind::KW_IF) {
        return parse_if_stmt();
    }

    if (cur_.kind == TokKind::KW_WHILE) {
        return parse_while_stmt();
    }

    if (cur_.kind == TokKind::KW_BREAK || (cur_.kind == TokKind::IDENT && cur_.text == "break")) {
        Token br = cur_;
        // Accept IDENT "break" as fallback in case lexer failed to classify keyword.
        if (cur_.kind == TokKind::KW_BREAK) consume1(TokKind::KW_BREAK, "break statement");
        else consume1(TokKind::IDENT, "break statement");
        return std::unique_ptr<Stmt>(new BreakStmt(span_from_token(br)));
    }

    // assignment detection: IDENT '='
    if (cur_.kind == TokKind::IDENT) {
        Token id = cur_;
        Token p1 = peek1();
        if (p1.kind == TokKind::EQUAL) {
            if (!consume1(TokKind::IDENT, "assignment LHS ident")) return std::unique_ptr<Stmt>(new ExprStmt(make_error_expr(), span_from_token(cur_)));
            if (!consume1(TokKind::EQUAL, "assignment '='")) return std::unique_ptr<Stmt>(new ExprStmt(make_error_expr(), span_from_token(cur_)));
            std::unique_ptr<Expr> rhs = parse_expr();
            SourceSpan s = span_from_token(id);
            if (rhs) s = merge_spans(s, rhs->span);
            return std::unique_ptr<Stmt>(new AssignStmt(id.text, std::move(rhs), s));
        }
    }

    // expr statement
    std::unique_ptr<Expr> e = parse_expr();
    SourceSpan s = e ? e->span : span_from_token(cur_);
    return std::unique_ptr<Stmt>(new ExprStmt(std::move(e), s));
}

std::unique_ptr<Stmt> Parser::parse_loop_stmt() {
    Token loop_tok = cur_;
    if (!consume1(TokKind::KW_LOOP, "loop statement")) {
        return std::unique_ptr<Stmt>(new ExprStmt(make_error_expr(), span_from_token(cur_)));
    }

    std::string loop_name;
    if (cur_.kind == TokKind::IDENT) {
        loop_name = cur_.text;
        consume1(TokKind::IDENT, "loop name");
    }

    skip_newlines();

    std::unique_ptr<BlockStmt> b = parse_block();
    SourceSpan s = span_from_token(loop_tok);
    if (b) s = merge_spans(s, b->span);
    return std::unique_ptr<Stmt>(new LoopStmt(loop_name, std::move(b), s));
}

std::unique_ptr<Stmt> Parser::parse_if_stmt() {
    Token if_tok = cur_;
    if (!consume1(TokKind::KW_IF, "if statement")) {
        return std::unique_ptr<Stmt>(new ExprStmt(make_error_expr(), span_from_token(cur_)));
    }

    if (!consume1(TokKind::LPAREN, "if '('") ) {
        return std::unique_ptr<Stmt>(new ExprStmt(make_error_expr(), span_from_token(cur_)));
    }
    std::unique_ptr<Expr> cond = parse_expr();
    consume1(TokKind::RPAREN, "if ')'");

    skip_newlines();
    std::unique_ptr<BlockStmt> then_blk = parse_block();

    skip_newlines();
    std::unique_ptr<BlockStmt> else_blk;
    if (cur_.kind == TokKind::KW_ELSE) {
        consume1(TokKind::KW_ELSE, "else");
        skip_newlines();
        else_blk = parse_block();
    }

    SourceSpan s = span_from_token(if_tok);
    if (else_blk) s = merge_spans(s, else_blk->span);
    else if (then_blk) s = merge_spans(s, then_blk->span);
    return std::unique_ptr<Stmt>(new IfStmt(std::move(cond), std::move(then_blk), std::move(else_blk), s));
}

std::unique_ptr<Stmt> Parser::parse_while_stmt() {
    Token while_tok = cur_;
    if (!consume1(TokKind::KW_WHILE, "while statement")) {
        return std::unique_ptr<Stmt>(new ExprStmt(make_error_expr(), span_from_token(cur_)));
    }

    if (!consume1(TokKind::LPAREN, "while '('") ) {
        return std::unique_ptr<Stmt>(new ExprStmt(make_error_expr(), span_from_token(cur_)));
    }
    std::unique_ptr<Expr> cond = parse_expr();
    consume1(TokKind::RPAREN, "while ')'");

    skip_newlines();
    std::unique_ptr<BlockStmt> body = parse_block();
    SourceSpan s = span_from_token(while_tok);
    if (body) s = merge_spans(s, body->span);
    return std::unique_ptr<Stmt>(new WhileStmt(std::move(cond), std::move(body), s));
}

std::unique_ptr<BlockStmt> Parser::parse_block() {
    Token lbrace = cur_;
    std::unique_ptr<BlockStmt> b(new BlockStmt(span_from_token(lbrace)));

    if (!consume1(TokKind::LBRACE, "block '{'")) return b;

    skip_newlines();
    while (err_.ok && cur_.kind != TokKind::RBRACE) {
        if (cur_.kind == TokKind::EOF_TOK) {
            set_error_here("unexpected EOF inside block");
            return b;
        }
        b->stmts.emplace_back(parse_stmt());
        skip_newlines();
    }

    Token rbrace = cur_;
    consume1(TokKind::RBRACE, "block '}'");
    b->span = merge_spans(b->span, span_from_token(rbrace));
    return b;
}

// expr := logical_or
std::unique_ptr<Expr> Parser::parse_expr() {
    return parse_logical_or();
}

// logical_or := logical_and ('||' logical_and)*
std::unique_ptr<Expr> Parser::parse_logical_or() {
    std::unique_ptr<Expr> lhs = parse_logical_and();
    while (err_.ok && cur_.kind == TokKind::OR_OR) {
        std::string op = "||";
        Token op_tok = cur_;
        consume1(cur_.kind, "'||'");
        std::unique_ptr<Expr> rhs = parse_logical_and();
        SourceSpan s = lhs ? lhs->span : span_from_token(op_tok);
        if (rhs) s = merge_spans(s, rhs->span);
        lhs.reset(new BinaryExpr(op, std::move(lhs), std::move(rhs), s));
    }
    return lhs;
}

// logical_and := equality ('&&' equality)*
std::unique_ptr<Expr> Parser::parse_logical_and() {
    std::unique_ptr<Expr> lhs = parse_equality();
    while (err_.ok && cur_.kind == TokKind::AND_AND) {
        std::string op = "&&";
        Token op_tok = cur_;
        consume1(cur_.kind, "'&&'");
        std::unique_ptr<Expr> rhs = parse_equality();
        SourceSpan s = lhs ? lhs->span : span_from_token(op_tok);
        if (rhs) s = merge_spans(s, rhs->span);
        lhs.reset(new BinaryExpr(op, std::move(lhs), std::move(rhs), s));
    }
    return lhs;
}

// equality := relational (('==' | '!=') relational)*
std::unique_ptr<Expr> Parser::parse_equality() {
    std::unique_ptr<Expr> lhs = parse_relational();
    while (err_.ok && (cur_.kind == TokKind::EQEQ || cur_.kind == TokKind::NEQ)) {
        std::string op = (cur_.kind == TokKind::EQEQ) ? "==" : "!=";
        Token op_tok = cur_;
        consume1(cur_.kind, "equality op");
        std::unique_ptr<Expr> rhs = parse_relational();
        SourceSpan s = lhs ? lhs->span : span_from_token(op_tok);
        if (rhs) s = merge_spans(s, rhs->span);
        lhs.reset(new BinaryExpr(op, std::move(lhs), std::move(rhs), s));
    }
    return lhs;
}

// relational := add (('<' | '>' | '<=' | '>=') add)*
std::unique_ptr<Expr> Parser::parse_relational() {
    std::unique_ptr<Expr> lhs = parse_add();
    while (err_.ok && (cur_.kind == TokKind::LT || cur_.kind == TokKind::GT || cur_.kind == TokKind::LTE || cur_.kind == TokKind::GTE)) {
        std::string op;
        if (cur_.kind == TokKind::LT) op = "<";
        else if (cur_.kind == TokKind::GT) op = ">";
        else if (cur_.kind == TokKind::LTE) op = "<=";
        else op = ">=";
        Token op_tok = cur_;
        consume1(cur_.kind, "relational op");
        std::unique_ptr<Expr> rhs = parse_add();
        SourceSpan s = lhs ? lhs->span : span_from_token(op_tok);
        if (rhs) s = merge_spans(s, rhs->span);
        lhs.reset(new BinaryExpr(op, std::move(lhs), std::move(rhs), s));
    }
    return lhs;
}

// add := mul (('+' | '-') mul)*
std::unique_ptr<Expr> Parser::parse_add() {
    std::unique_ptr<Expr> lhs = parse_mul();
    while (err_.ok && (cur_.kind == TokKind::PLUS || cur_.kind == TokKind::MINUS)) {
        std::string op = (cur_.kind == TokKind::PLUS) ? "+" : "-";
        Token op_tok = cur_;
        consume1(cur_.kind, "add op");
        std::unique_ptr<Expr> rhs = parse_mul();
        SourceSpan s = lhs ? lhs->span : span_from_token(op_tok);
        if (rhs) s = merge_spans(s, rhs->span);
        lhs.reset(new BinaryExpr(op, std::move(lhs), std::move(rhs), s));
    }
    return lhs;
}

// mul := unary (('*' | '/') unary)*
std::unique_ptr<Expr> Parser::parse_mul() {
    std::unique_ptr<Expr> lhs = parse_unary();
    while (err_.ok && (cur_.kind == TokKind::STAR || cur_.kind == TokKind::SLASH)) {
        std::string op = (cur_.kind == TokKind::STAR) ? "*" : "/";
        Token op_tok = cur_;
        consume1(cur_.kind, "mul op");
        std::unique_ptr<Expr> rhs = parse_unary();
        SourceSpan s = lhs ? lhs->span : span_from_token(op_tok);
        if (rhs) s = merge_spans(s, rhs->span);
        lhs.reset(new BinaryExpr(op, std::move(lhs), std::move(rhs), s));
    }
    return lhs;
}

// unary := ('!' | '-' | '+') unary | primary
std::unique_ptr<Expr> Parser::parse_unary() {
    if (cur_.kind == TokKind::BANG) {
        Token op_tok = cur_;
        consume1(TokKind::BANG, "'!'");
        std::unique_ptr<Expr> e = parse_unary();
        SourceSpan s = e ? merge_spans(span_from_token(op_tok), e->span) : span_from_token(op_tok);
        return std::unique_ptr<Expr>(new UnaryExpr("!", std::move(e), s));
    }
    if (cur_.kind == TokKind::MINUS) {
        Token op_tok = cur_;
        consume1(TokKind::MINUS, "unary '-'");
        std::unique_ptr<Expr> e = parse_unary();
        SourceSpan s = e ? merge_spans(span_from_token(op_tok), e->span) : span_from_token(op_tok);
        return std::unique_ptr<Expr>(new UnaryExpr("-", std::move(e), s));
    }
    if (cur_.kind == TokKind::PLUS) {
        Token op_tok = cur_;
        consume1(TokKind::PLUS, "unary '+'");
        std::unique_ptr<Expr> e = parse_unary();
        SourceSpan s = e ? merge_spans(span_from_token(op_tok), e->span) : span_from_token(op_tok);
        return std::unique_ptr<Expr>(new UnaryExpr("+", std::move(e), s));
    }
    return parse_primary();
}

// primary := INT | IDENT (call/member/var) | '(' expr ')'
std::unique_ptr<Expr> Parser::parse_primary() {
    if (!err_.ok) return make_error_expr();

    if (cur_.kind == TokKind::INT) {
        int64_t v = cur_.int_val;
        SourceSpan s = span_from_token(cur_);
        if (!consume1(TokKind::INT, "int literal")) return make_error_expr();
        return std::unique_ptr<Expr>(new IntExpr(v, s));
    }

    if (cur_.kind == TokKind::STRING) {
        std::string v = cur_.text;
        SourceSpan s = span_from_token(cur_);
        if (!consume1(TokKind::STRING, "string literal")) return make_error_expr();
        return std::unique_ptr<Expr>(new StringExpr(v, s));
    }

    if (cur_.kind == TokKind::IDENT) {
        std::string first = cur_.text;
        SourceSpan id_span = span_from_token(cur_);
        if (!consume1(TokKind::IDENT, "identifier")) return make_error_expr();

        // member call: IDENT '.' IDENT '(' args ')'
        if (cur_.kind == TokKind::DOT) {
            if (!consume1(TokKind::DOT, "member '.'")) return make_error_expr();
            if (cur_.kind != TokKind::IDENT) {
                set_error_here("expected method name after '.'");
                return make_error_expr();
            }
            std::string method = cur_.text;
            SourceSpan method_span = span_from_token(cur_);
            consume1(TokKind::IDENT, "member method");

            std::vector<std::unique_ptr<Expr>> args = parse_call_args();
            SourceSpan s = merge_spans(id_span, args.empty() ? method_span : args.back()->span);
            return std::unique_ptr<Expr>(new MemberCallExpr(first, method, std::move(args), s));
        }

        // call: IDENT '(' args ')'
        if (cur_.kind == TokKind::LPAREN) {
            std::vector<std::unique_ptr<Expr>> args = parse_call_args();
            SourceSpan s = id_span;
            if (!args.empty()) s = merge_spans(s, args.back()->span);
            return std::unique_ptr<Expr>(new CallExpr(first, std::move(args), s));
        }

        // variable
        return std::unique_ptr<Expr>(new VarExpr(first, id_span));
    }

    if (cur_.kind == TokKind::LPAREN) {
        Token lparen = cur_;
        consume1(TokKind::LPAREN, "'('");
        std::unique_ptr<Expr> e = parse_expr();
        consume1(TokKind::RPAREN, "')'");
        if (e) {
            e->span.start.line = lparen.line;
            e->span.start.col = lparen.col;
        }
        return e;
    }

    set_error_here(std::string("expected expression, got ") + tok_name(cur_.kind));
    return make_error_expr();

}

std::vector<std::unique_ptr<Expr>> Parser::parse_call_args() {
    std::vector<std::unique_ptr<Expr>> args;
    if (!consume1(TokKind::LPAREN, "call '('")) return args;

    if (cur_.kind == TokKind::RPAREN) {
        consume1(TokKind::RPAREN, "call ')'");
        return args;
    }

    args.emplace_back(parse_expr());
    while (err_.ok && cur_.kind == TokKind::COMMA) {
        consume1(TokKind::COMMA, "call ','");
        args.emplace_back(parse_expr());
    }

    consume1(TokKind::RPAREN, "call ')'");
    return args;
}
