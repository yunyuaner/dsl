// parser.cpp — Implementation of the recursive-descent DSL parser.
//
// See parser.h for the design overview, grammar rules, and lookahead strategy.

#include "parser.h"
#include <iostream>

// ---------------------------------------------------------------------------
// Debug helper — prints one token to stdout with a label prefix.
// Only called when dbg_ == true (enabled by --debug CLI flag).
// ---------------------------------------------------------------------------
static void dbg_tok(const char *prefix, const Token &t)
{
    std::cout << prefix << " [" << t.line << ":" << t.col << "] " << tok_name(t.kind);
    if (t.kind == TokKind::IDENT || t.kind == TokKind::KW_LOOP)
        std::cout << " \"" << t.text << "\"";
    else if (t.kind == TokKind::INT)
        std::cout << " " << t.int_val;
    else if (!t.text.empty())
        std::cout << " \"" << t.text << "\"";
    std::cout << "\n";
}

// span_from — builds a SourceSpan from a token's position.
static SourceSpan span_from(const Token &t)
{
    SourceSpan s;
    s.start.line = t.line;
    s.start.col  = t.col;
    return s;
}

// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------

// Initialise the lexer, debug flag, and prime cur_ with the first token.
Parser::Parser(const std::string &src, bool debug) : lx_(src), dbg_(debug)
{
    cur_ = lx_.next(); // fetch the very first token into the lookahead slot
    if (dbg_)
        dbg_tok("[init cur]", cur_);
}

// ---------------------------------------------------------------------------
// Error recording and recovery
// ---------------------------------------------------------------------------

// set_error_here — records a parse error at the current token position.
// The error is appended to `errors_` (multi-error list) and also stored
// in `err_` (the "last error" field, used for quick status checks).
void Parser::set_error_here(const std::string &msg)
{
    ParseError e;
    e.ok = false;
    e.message = msg;
    e.line = cur_.line;
    e.col = cur_.col;
    errors_.push_back(e); // accumulate — don't stop at first error
    err_ = e;
}

// recover — panic-mode error recovery.
//
// After a parse error, this method fast-forwards the token stream to a
// "synchronisation point" — a position where parsing can safely restart:
//   NEWLINE → end of a statement
//   RBRACE  → end of a block
//   EOF_TOK → end of file
//
// After finding the sync point, the token is consumed and err_ is cleared
// so the parse loop in parse_program() continues to the next statement.
void Parser::recover()
{
    if (cur_.kind == TokKind::EOF_TOK)
        return;
    has_peeked_ = false; // discard any buffered lookahead; it may be stale

    // Skip tokens until a boundary or end-of-file is found.
    while (cur_.kind != TokKind::EOF_TOK && cur_.kind != TokKind::NEWLINE &&
           cur_.kind != TokKind::RBRACE) {
        advance1();
    }

    // Consume the boundary token itself so the next statement can start fresh.
    if (cur_.kind == TokKind::NEWLINE || cur_.kind == TokKind::RBRACE) {
        advance1();
    }

    err_.ok = true; // clear the error flag so parsing continues
}

// ---------------------------------------------------------------------------
// Token-stream operations
// ---------------------------------------------------------------------------

// peek1 — returns the next token WITHOUT consuming cur_.
// The result is buffered in peeked_ so subsequent calls are free.
// This provides the 1-token lookahead needed to distinguish
//   x = expr    (assignment — next token after IDENT is EQUAL)
//   x + ...     (expression — next token is not EQUAL)
Token Parser::peek1()
{
    if (!has_peeked_) {
        peeked_ = lx_.next(); // fetch one token from the lexer
        has_peeked_ = true;
        if (dbg_)
            dbg_tok("[peek1]", peeked_);
    }
    return peeked_;
}

// advance1 — moves cur_ forward by one token.
// If a peeked token is buffered, use it (avoiding a second lexer call).
// Otherwise, fetch a fresh token from the lexer.
void Parser::advance1()
{
    if (has_peeked_) {
        if (dbg_)
            dbg_tok("[adv->]", peeked_);
        cur_ = peeked_;
        has_peeked_ = false; // the buffer is now consumed
    } else {
        Token t = lx_.next();
        if (dbg_)
            dbg_tok("[adv->]", t);
        cur_ = t;
    }
}

// consume1 — assert and consume a specific token kind.
// If the current token matches `k`: advance and return true.
// If it doesn't: record an error, return false (do not advance).
// `what` is included in the error message to indicate which construct
// was being parsed when the mismatch occurred.
bool Parser::consume1(TokKind k, const char *what)
{
    if (!err_.ok)
        return false; // already in error state — don't compound errors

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

// skip_newlines — consume consecutive NEWLINE tokens.
// Needed because the grammar allows blank lines between statements and
// between the closing ')' of a condition and the opening '{' of a block.
void Parser::skip_newlines()
{
    while (err_.ok && cur_.kind == TokKind::NEWLINE) {
        if (dbg_)
            dbg_tok("[skipNL]", cur_);
        advance1();
    }
}

// ---------------------------------------------------------------------------
// Top-level parse entry point
// ---------------------------------------------------------------------------

// parse_program — parses the entire source file and returns the root AST.
//
// Algorithm:
//   1. Check for a lexer error that happened during the initial token fetch.
//   2. Skip leading blank lines.
//   3. Loop: parse one statement at a time, skipping blank lines between them.
//      On error, call recover() and continue — we want all errors, not just one.
//   4. After the loop, check if a lexer error surfaced during parsing.
//   5. If any errors were recorded, ensure err_.ok is false.
Program Parser::parse_program()
{
    Program p;

    // lexer fatal? — check if the lexer already failed before we even start.
    if (!lx_.error().ok) {
        err_.ok = false;
        err_.message = std::string("lexer error: ") + lx_.error().message;
        err_.line = lx_.error().line;
        err_.col = lx_.error().col;
        errors_.push_back(err_);
        return p;
    }

    skip_newlines();

    // Main parsing loop: consume statements until end-of-file.
    while (cur_.kind != TokKind::EOF_TOK) {
        if (!err_.ok) {
            // A parse error occurred in the previous iteration.
            // Recover to the next sync point, then continue.
            recover();
            if (cur_.kind == TokKind::EOF_TOK)
                break;
        }
        p.stmts.emplace_back(parse_stmt());
        skip_newlines();
    }

    // If lexer error happened during parsing, surface it.
    // The lexer can fail mid-stream (e.g. on an invalid character), so we
    // must check again after the main loop finishes.
    if (!lx_.error().ok) {
        ParseError lexErr;
        lexErr.ok = false;
        lexErr.message = std::string("lexer error: ") + lx_.error().message;
        lexErr.line = lx_.error().line;
        lexErr.col = lx_.error().col;
        errors_.push_back(lexErr);
        err_ = lexErr;
    }

    if (!errors_.empty())
        err_.ok = false;

    return p;
}

// ---------------------------------------------------------------------------
// Statement parsers
// ---------------------------------------------------------------------------

// parse_stmt — dispatches to the right statement parser based on cur_.kind.
//
// The grammar for a statement is:
//   stmt := loop_stmt | if_stmt | while_stmt | assign_stmt | expr_stmt
//
// Assignment is the tricky case: it looks like an expression statement at
// first glance.  We use 1-token lookahead to peek at the token after the
// identifier.  If that token is '=', it's an assignment; otherwise it's an
// expression statement.
// stmt := loop_stmt | assign_stmt | expr_stmt
std::unique_ptr<Stmt> Parser::parse_stmt()
{
    if (cur_.kind == TokKind::KW_LOOP) {
        return parse_loop_stmt();
    }

    if (cur_.kind == TokKind::KW_IF) {
        return parse_if_stmt();
    }

    if (cur_.kind == TokKind::KW_WHILE) {
        return parse_while_stmt();
    }

    if (cur_.kind == TokKind::KW_FOR) {
        return parse_for_stmt();
    }

    if (cur_.kind == TokKind::KW_BREAK) {
        Token tok = cur_;
        advance1();
        auto b = std::unique_ptr<Stmt>(new BreakStmt());
        b->span = span_from(tok);
        return b;
    }

    // assignment detection: IDENT '='
    // Peek one token ahead to see if the token after the identifier is '='.
    // If so, this is  name = expr ; otherwise it falls through to expr_stmt.
    if (cur_.kind == TokKind::IDENT) {
        Token id = cur_;
        Token p1 = peek1(); // peek WITHOUT consuming cur_
        if (p1.kind == TokKind::EQUAL) {
            // Confirmed: this is an assignment statement.
            if (!consume1(TokKind::IDENT, "assignment LHS ident"))
                return std::unique_ptr<Stmt>(
                    new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
            if (!consume1(TokKind::EQUAL, "assignment '='"))
                return std::unique_ptr<Stmt>(
                    new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
            std::unique_ptr<Expr> rhs = parse_expr();
            auto a = std::unique_ptr<Stmt>(new AssignStmt(id.text, std::move(rhs)));
            a->span = span_from(id);
            return a;
        }
    }

    // expr statement: evaluate the expression for its side effects.
    std::unique_ptr<Expr> e = parse_expr();
    return std::unique_ptr<Stmt>(new ExprStmt(std::move(e)));
}

// parse_loop_stmt — parses  'loop' IDENT? '{' ... '}'
// The loop name is optional; if absent, name is left empty.
std::unique_ptr<Stmt> Parser::parse_loop_stmt()
{
    if (!consume1(TokKind::KW_LOOP, "loop statement")) {
        return std::unique_ptr<Stmt>(new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
    }

    std::string loop_name;
    if (cur_.kind == TokKind::IDENT) {
        loop_name = cur_.text; // capture the optional name
        consume1(TokKind::IDENT, "loop name");
    }

    skip_newlines(); // allow blank lines between 'loop name' and '{'

    std::unique_ptr<BlockStmt> b = parse_block();
    return std::unique_ptr<Stmt>(new LoopStmt(loop_name, std::move(b)));
}

// parse_if_stmt — parses  'if' '(' expr ')' block ( 'else if' ... | 'else' block )?
// Handles arbitrarily deep else-if chains by recursing into parse_if_stmt.
std::unique_ptr<Stmt> Parser::parse_if_stmt()
{
    Token start = cur_;
    if (!consume1(TokKind::KW_IF, "if statement")) {
        return std::unique_ptr<Stmt>(new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
    }

    if (!consume1(TokKind::LPAREN, "if '('")) {
        return std::unique_ptr<Stmt>(new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
    }
    std::unique_ptr<Expr> cond = parse_expr();
    consume1(TokKind::RPAREN, "if ')'");

    skip_newlines();
    std::unique_ptr<BlockStmt> then_blk = parse_block();

    // Check for optional else / else-if branch.
    skip_newlines();
    std::unique_ptr<Stmt> else_body;
    if (cur_.kind == TokKind::KW_ELSE) {
        consume1(TokKind::KW_ELSE, "else");
        skip_newlines();
        if (cur_.kind == TokKind::KW_IF) {
            // else if — recurse: the nested IfStmt becomes the else body
            else_body = parse_if_stmt();
        } else {
            // plain else { }
            else_body = parse_block();
        }
    }

    auto node = std::unique_ptr<Stmt>(
        new IfStmt(std::move(cond), std::move(then_blk), std::move(else_body)));
    node->span = span_from(start);
    return node;
}

// parse_while_stmt — parses  'while' '(' expr ')' block
std::unique_ptr<Stmt> Parser::parse_while_stmt()
{
    if (!consume1(TokKind::KW_WHILE, "while statement")) {
        return std::unique_ptr<Stmt>(new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
    }

    if (!consume1(TokKind::LPAREN, "while '('")) {
        return std::unique_ptr<Stmt>(new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
    }
    std::unique_ptr<Expr> cond = parse_expr(); // loop-continuation condition
    consume1(TokKind::RPAREN, "while ')'");

    skip_newlines();
    std::unique_ptr<BlockStmt> body = parse_block(); // loop body
    return std::unique_ptr<Stmt>(new WhileStmt(std::move(cond), std::move(body)));
}

// parse_for_stmt — parses  'for' '(' var '=' init ';' cond ';' var '=' step ')' block
// ';' is emitted by the lexer as NEWLINE, so we call skip_newlines() between clauses.
std::unique_ptr<Stmt> Parser::parse_for_stmt()
{
    Token start = cur_;
    if (!consume1(TokKind::KW_FOR, "for statement")) {
        return std::unique_ptr<Stmt>(new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
    }
    if (!consume1(TokKind::LPAREN, "for '('")) {
        return std::unique_ptr<Stmt>(new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
    }

    skip_newlines(); // tolerate whitespace before init

    // ---- Init clause: var = expr ----
    if (cur_.kind != TokKind::IDENT) {
        set_error_here("expected variable name in for init");
        return std::unique_ptr<Stmt>(new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
    }
    Token init_id = cur_;
    consume1(TokKind::IDENT, "for init var");
    if (!consume1(TokKind::EQUAL, "for init '='")) {
        return std::unique_ptr<Stmt>(new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
    }
    std::unique_ptr<Expr> init_expr = parse_expr();

    skip_newlines(); // consume the ';' (lexed as NEWLINE)

    // ---- Condition clause: expr ----
    std::unique_ptr<Expr> cond_expr = parse_expr();

    skip_newlines(); // consume the ';'

    // ---- Step clause: var = expr ----
    if (cur_.kind != TokKind::IDENT) {
        set_error_here("expected variable name in for step");
        return std::unique_ptr<Stmt>(new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
    }
    Token step_id = cur_;
    consume1(TokKind::IDENT, "for step var");
    if (!consume1(TokKind::EQUAL, "for step '='")) {
        return std::unique_ptr<Stmt>(new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
    }
    std::unique_ptr<Expr> step_expr = parse_expr();

    skip_newlines();
    if (!consume1(TokKind::RPAREN, "for ')'")) {
        return std::unique_ptr<Stmt>(new ExprStmt(std::unique_ptr<Expr>(new VarExpr("<error>"))));
    }

    skip_newlines();
    std::unique_ptr<BlockStmt> body = parse_block();

    auto node = std::unique_ptr<Stmt>(
        new ForStmt(init_id.text, std::move(init_expr),
                    std::move(cond_expr),
                    step_id.text, std::move(step_expr),
                    std::move(body)));
    node->span = span_from(start);
    return node;
}

// parse_block — parses  '{' stmt* '}'
// Handles an unexpected EOF inside the block as a specific error case.
std::unique_ptr<BlockStmt> Parser::parse_block()
{
    std::unique_ptr<BlockStmt> b(new BlockStmt());

    if (!consume1(TokKind::LBRACE, "block '{'"))
        return b; // return empty block on error; caller checks err_.ok

    skip_newlines();
    // Parse statements until we see the closing '}' or run out of tokens.
    while (err_.ok && cur_.kind != TokKind::RBRACE) {
        if (cur_.kind == TokKind::EOF_TOK) {
            set_error_here("unexpected EOF inside block");
            return b;
        }
        b->stmts.emplace_back(parse_stmt());
        skip_newlines();
    }

    consume1(TokKind::RBRACE, "block '}'");
    return b;
}

// ---------------------------------------------------------------------------
// Expression parsers
// (ordered from lowest to highest binding strength — see parser.h overview)
// ---------------------------------------------------------------------------

// parse_expr — top-level entry point for all expressions.
// Delegates to parse_logical_or (the weakest-binding level).
// expr := logical_or
std::unique_ptr<Expr> Parser::parse_expr()
{
    return parse_logical_or();
}

// parse_logical_or — handles '||'.
// Grammar:  logical_and ('||' logical_and)*
//
// Each iteration wraps the accumulated lhs and new rhs into a BinaryExpr.
// The while loop handles left-associativity:  a || b || c  becomes
// BinaryExpr("||", BinaryExpr("||", a, b), c)
// logical_or := logical_and ('||' logical_and)*
std::unique_ptr<Expr> Parser::parse_logical_or()
{
    std::unique_ptr<Expr> lhs = parse_logical_and();
    while (err_.ok && cur_.kind == TokKind::OR_OR) {
        Token op_tok = cur_;
        std::string op = "||";
        consume1(cur_.kind, "'||'");
        std::unique_ptr<Expr> rhs = parse_logical_and();
        // Wrap into a new BinaryExpr; the old lhs becomes the left child.
        auto node = new BinaryExpr(op, std::move(lhs), std::move(rhs));
        node->span = span_from(op_tok);
        lhs.reset(node);
    }
    return lhs;
}

// parse_logical_and — handles '&&'.
// Grammar:  equality ('&&' equality)*
// logical_and := equality ('&&' equality)*
std::unique_ptr<Expr> Parser::parse_logical_and()
{
    std::unique_ptr<Expr> lhs = parse_equality();
    while (err_.ok && cur_.kind == TokKind::AND_AND) {
        Token op_tok = cur_;
        std::string op = "&&";
        consume1(cur_.kind, "'&&'");
        std::unique_ptr<Expr> rhs = parse_equality();
        auto node = new BinaryExpr(op, std::move(lhs), std::move(rhs));
        node->span = span_from(op_tok);
        lhs.reset(node);
    }
    return lhs;
}

// parse_equality — handles '==' and '!='.
// Grammar:  relational (('==' | '!=') relational)*
// equality := relational (('==' | '!=') relational)*
std::unique_ptr<Expr> Parser::parse_equality()
{
    std::unique_ptr<Expr> lhs = parse_relational();
    while (err_.ok && (cur_.kind == TokKind::EQEQ || cur_.kind == TokKind::NEQ)) {
        Token op_tok = cur_;
        std::string op = (cur_.kind == TokKind::EQEQ) ? "==" : "!=";
        consume1(cur_.kind, "equality op");
        std::unique_ptr<Expr> rhs = parse_relational();
        auto node = new BinaryExpr(op, std::move(lhs), std::move(rhs));
        node->span = span_from(op_tok);
        lhs.reset(node);
    }
    return lhs;
}

// parse_relational — handles '<', '>', '<=', '>='.
// Grammar:  add (('<' | '>' | '<=' | '>=') add)*
// relational := add (('<' | '>' | '<=' | '>=') add)*
std::unique_ptr<Expr> Parser::parse_relational()
{
    std::unique_ptr<Expr> lhs = parse_add();
    while (err_.ok && (cur_.kind == TokKind::LT || cur_.kind == TokKind::GT ||
                       cur_.kind == TokKind::LTE || cur_.kind == TokKind::GTE)) {
        Token op_tok = cur_;
        std::string op;
        if (cur_.kind == TokKind::LT)
            op = "<";
        else if (cur_.kind == TokKind::GT)
            op = ">";
        else if (cur_.kind == TokKind::LTE)
            op = "<=";
        else
            op = ">=";
        consume1(cur_.kind, "relational op");
        std::unique_ptr<Expr> rhs = parse_add();
        auto node = new BinaryExpr(op, std::move(lhs), std::move(rhs));
        node->span = span_from(op_tok);
        lhs.reset(node);
    }
    return lhs;
}

// parse_add — handles '+' and '-'.
// Grammar:  mul (('+' | '-') mul)*
//
// Because this calls parse_mul for each operand, * and / always bind
// tighter than + and -.  The grammar structure enforces precedence.
// add := mul (('+' | '-') mul)*
std::unique_ptr<Expr> Parser::parse_add()
{
    std::unique_ptr<Expr> lhs = parse_mul();
    while (err_.ok && (cur_.kind == TokKind::PLUS || cur_.kind == TokKind::MINUS)) {
        Token op_tok = cur_;
        std::string op = (cur_.kind == TokKind::PLUS) ? "+" : "-";
        consume1(cur_.kind, "add op");
        std::unique_ptr<Expr> rhs = parse_mul();
        auto node = new BinaryExpr(op, std::move(lhs), std::move(rhs));
        node->span = span_from(op_tok);
        lhs.reset(node);
    }
    return lhs;
}

// parse_mul — handles '*' and '/'.
// Grammar:  unary (('*' | '/') unary)*
// mul := unary (('*' | '/') unary)*
std::unique_ptr<Expr> Parser::parse_mul()
{
    std::unique_ptr<Expr> lhs = parse_unary();
    while (err_.ok && (cur_.kind == TokKind::STAR || cur_.kind == TokKind::SLASH)) {
        Token op_tok = cur_;
        std::string op = (cur_.kind == TokKind::STAR) ? "*" : "/";
        consume1(cur_.kind, "mul op");
        std::unique_ptr<Expr> rhs = parse_unary();
        auto node = new BinaryExpr(op, std::move(lhs), std::move(rhs));
        node->span = span_from(op_tok);
        lhs.reset(node);
    }
    return lhs;
}

// parse_unary — handles prefix '!', '-', '+'.
// Grammar:  ('!' | '-' | '+') unary | primary
//
// Right-recursive: calling parse_unary again allows  !!x  and  --n.
// Each call creates a new UnaryExpr wrapping the inner expression.
// unary := ('!' | '-' | '+') unary | primary
std::unique_ptr<Expr> Parser::parse_unary()
{
    if (cur_.kind == TokKind::BANG) {
        Token op_tok = cur_;
        consume1(TokKind::BANG, "'!'");
        std::unique_ptr<Expr> e = parse_unary(); // recursive for !!x
        auto u = std::unique_ptr<Expr>(new UnaryExpr("!", std::move(e)));
        u->span = span_from(op_tok);
        return u;
    }
    if (cur_.kind == TokKind::MINUS) {
        Token op_tok = cur_;
        consume1(TokKind::MINUS, "unary '-'");
        std::unique_ptr<Expr> e = parse_unary();
        auto u = std::unique_ptr<Expr>(new UnaryExpr("-", std::move(e)));
        u->span = span_from(op_tok);
        return u;
    }
    if (cur_.kind == TokKind::PLUS) {
        Token op_tok = cur_;
        consume1(TokKind::PLUS, "unary '+'");
        std::unique_ptr<Expr> e = parse_unary();
        auto u = std::unique_ptr<Expr>(new UnaryExpr("+", std::move(e)));
        u->span = span_from(op_tok);
        return u;
    }
    return parse_primary();
}

// parse_primary — the highest-precedence "atoms".
// Grammar:  INT
//         | IDENT '.' IDENT '(' args ')'   — member call
//         | IDENT '(' args ')'             — free function call
//         | IDENT                          — variable reference
//         | '(' expr ')'                  — parenthesised sub-expression
//
// After consuming an IDENT, we look at the next token to decide which
// of the three IDENT forms applies.
// primary := INT | IDENT (call/member/var) | '(' expr ')'
std::unique_ptr<Expr> Parser::parse_primary()
{
    Token start_tok = cur_;

    if (!err_.ok)
        return std::unique_ptr<Expr>(new VarExpr("<error>")); // already failed; bail out

    // ---- Integer literal ----
    if (cur_.kind == TokKind::INT) {
        int64_t v = cur_.int_val;
        if (!consume1(TokKind::INT, "int literal"))
            return std::unique_ptr<Expr>(new VarExpr("<error>"));
        auto e = std::unique_ptr<Expr>(new IntExpr(v));
        e->span = span_from(start_tok);
        return e;
    }

    // ---- String literal ----
    if (cur_.kind == TokKind::STRING) {
        Token tok = cur_;
        if (!consume1(TokKind::STRING, "string literal"))
            return std::unique_ptr<Expr>(new VarExpr("<error>"));
        auto e = std::unique_ptr<Expr>(new StringExpr(tok.text));
        e->span = span_from(tok);
        return e;
    }

    // ---- IDENT: could be a variable, a function call, or a member call ----
    if (cur_.kind == TokKind::IDENT) {
        std::string first = cur_.text; // capture the name before advancing
        Token ident_tok = cur_;
        if (!consume1(TokKind::IDENT, "identifier"))
            return std::unique_ptr<Expr>(new VarExpr("<error>"));

        // member call: IDENT '.' IDENT '(' args ')'
        // e.g.  udp.send(payload)
        if (cur_.kind == TokKind::DOT) {
            if (!consume1(TokKind::DOT, "member '.'"))
                return std::unique_ptr<Expr>(new VarExpr("<error>"));
            if (cur_.kind != TokKind::IDENT) {
                set_error_here("expected method name after '.'");
                return std::unique_ptr<Expr>(new VarExpr("<error>"));
            }
            std::string method = cur_.text;
            consume1(TokKind::IDENT, "member method");

            std::vector<std::unique_ptr<Expr>> args = parse_call_args();
            auto e = std::unique_ptr<Expr>(new MemberCallExpr(first, method, std::move(args)));
            e->span = span_from(ident_tok);
            return e;
        }

        // call: IDENT '(' args ')'
        // e.g.  rand_int(1, 100)
        if (cur_.kind == TokKind::LPAREN) {
            std::vector<std::unique_ptr<Expr>> args = parse_call_args();
            auto e = std::unique_ptr<Expr>(new CallExpr(first, std::move(args)));
            e->span = span_from(ident_tok);
            return e;
        }

        // plain variable reference: IDENT with no following '.' or '('
        auto e = std::unique_ptr<Expr>(new VarExpr(first));
        e->span = span_from(ident_tok);
        return e;
    }

    // ---- Parenthesised expression:  '(' expr ')' ----
    if (cur_.kind == TokKind::LPAREN) {
        consume1(TokKind::LPAREN, "'('");
        std::unique_ptr<Expr> e = parse_expr(); // recurse fully — any expression is valid
        consume1(TokKind::RPAREN, "')'");
        return e;
    }

    // Nothing matched — unexpected token.
    set_error_here(std::string("expected expression, got ") + tok_name(cur_.kind));
    return std::unique_ptr<Expr>(new VarExpr("<error>"));
}

// parse_call_args — parses the argument list of any function or method call.
// Grammar:  '(' (expr (',' expr)*)? ')'
// Returns an empty vector for zero-argument calls like  sleep().
std::vector<std::unique_ptr<Expr>> Parser::parse_call_args()
{
    std::vector<std::unique_ptr<Expr>> args;
    if (!consume1(TokKind::LPAREN, "call '('"))
        return args; // error already recorded; return empty

    // Zero-argument call.
    if (cur_.kind == TokKind::RPAREN) {
        consume1(TokKind::RPAREN, "call ')'");
        return args;
    }

    // One or more arguments, separated by commas.
    args.emplace_back(parse_expr()); // first argument
    while (err_.ok && cur_.kind == TokKind::COMMA) {
        consume1(TokKind::COMMA, "call ','");
        args.emplace_back(parse_expr()); // subsequent arguments
    }

    consume1(TokKind::RPAREN, "call ')'");
    return args;
}
