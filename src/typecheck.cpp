#include "typecheck.h"
#include <utility>

static bool is_int(Type t)
{
    return t == Type::Int;
}
static bool is_bytes(Type t)
{
    return t == Type::Bytes;
}
static bool is_unknown(Type t)
{
    return t == Type::Unknown;
}

bool TypeChecker::check(Program &prog)
{
    errors_.clear();
    env_.clear();
    bool ok = true;
    for (size_t i = 0; i < prog.stmts.size(); ++i) {
        if (!check_stmt(prog.stmts[i].get()))
            ok = false;
    }
    return ok;
}

void TypeChecker::add_error(const std::string &msg, const SourceSpan &s)
{
    TypeError e;
    e.message = msg;
    e.line = s.start.line;
    e.col = s.start.col;
    errors_.push_back(e);
}

bool TypeChecker::check_stmt(Stmt *s)
{
    if (AssignStmt *a = dynamic_cast<AssignStmt *>(s)) {
        Type rhs = check_expr(a->rhs.get());
        Type prev = env_[a->name];
        if (!is_unknown(prev) && !is_unknown(rhs) && prev != rhs) {
            add_error("type mismatch for variable '" + a->name + "'", a->span);
            return false;
        }
        if (!is_unknown(rhs))
            env_[a->name] = rhs;
        return true;
    }
    if (ExprStmt *e = dynamic_cast<ExprStmt *>(s)) {
        (void)check_expr(e->expr.get());
        return true;
    }
    if (BlockStmt *b = dynamic_cast<BlockStmt *>(s))
        return check_block(b);
    if (LoopStmt *l = dynamic_cast<LoopStmt *>(s))
        return check_loop(l);
    if (IfStmt *i = dynamic_cast<IfStmt *>(s))
        return check_if(i);
    if (WhileStmt *w = dynamic_cast<WhileStmt *>(s))
        return check_while(w);
    if (ForStmt *f = dynamic_cast<ForStmt *>(s))
        return check_for(f);
    if (dynamic_cast<BreakStmt *>(s)) {
        if (loop_depth_ == 0) {
            add_error("break outside loop", s->span);
            return false;
        }
        return true;
    }
    add_error("unknown statement", s->span);
    return false;
}

bool TypeChecker::check_block(BlockStmt *b)
{
    bool ok = true;
    for (size_t i = 0; i < b->stmts.size(); ++i) {
        if (!check_stmt(b->stmts[i].get()))
            ok = false;
    }
    return ok;
}

bool TypeChecker::check_loop(LoopStmt *l)
{
    loop_depth_++;
    bool ok = check_block(l->body.get());
    loop_depth_--;
    return ok;
}

bool TypeChecker::check_if(IfStmt *i)
{
    Type c = check_expr(i->cond.get());
    if (!is_unknown(c) && !is_int(c))
        add_error("if condition must be int", i->cond->span);
    bool ok = true;
    if (!check_block(i->then_block.get()))
        ok = false;
    if (i->else_body && !check_stmt(i->else_body.get()))
        ok = false;
    return ok;
}

bool TypeChecker::check_while(WhileStmt *w)
{
    Type c = check_expr(w->cond.get());
    if (!is_unknown(c) && !is_int(c))
        add_error("while condition must be int", w->cond->span);
    loop_depth_++;
    bool ok = check_block(w->body.get());
    loop_depth_--;
    return ok;
}

bool TypeChecker::check_for(ForStmt *f)
{
    // Check init assignment: init_var = init_expr
    Type init_t = check_expr(f->init_expr.get());
    Type prev = env_[f->init_var];
    if (!is_unknown(prev) && !is_unknown(init_t) && prev != init_t) {
        add_error("type mismatch for variable '" + f->init_var + "' in for init", f->span);
        return false;
    }
    if (!is_unknown(init_t))
        env_[f->init_var] = init_t;

    // Check condition: must be int
    Type cond_t = check_expr(f->cond.get());
    if (!is_unknown(cond_t) && !is_int(cond_t))
        add_error("for condition must be int", f->cond->span);

    // Check step assignment: step_var = step_expr
    Type step_t = check_expr(f->step_expr.get());
    Type step_prev = env_[f->step_var];
    if (!is_unknown(step_prev) && !is_unknown(step_t) && step_prev != step_t) {
        add_error("type mismatch for variable '" + f->step_var + "' in for step", f->span);
        return false;
    }
    if (!is_unknown(step_t))
        env_[f->step_var] = step_t;

    loop_depth_++;
    bool ok = check_block(f->body.get());
    loop_depth_--;
    return ok;
}

Type TypeChecker::check_expr(Expr *e)
{
    if (!e)
        return Type::Unknown;
    if (dynamic_cast<IntExpr *>(e)) {
        e->type = Type::Int;
        return Type::Int;
    }
    if (dynamic_cast<StringExpr *>(e)) {
        e->type = Type::String;
        return Type::String;
    }
    if (VarExpr *ve = dynamic_cast<VarExpr *>(e)) {
        Type t = env_[ve->name];
        ve->type = t;
        return t;
    }
    if (UnaryExpr *u = dynamic_cast<UnaryExpr *>(e))
        return check_unary(u);
    if (BinaryExpr *b = dynamic_cast<BinaryExpr *>(e))
        return check_binary(b);
    if (CallExpr *c = dynamic_cast<CallExpr *>(e))
        return check_call(c);
    if (MemberCallExpr *m = dynamic_cast<MemberCallExpr *>(e))
        return check_member_call(m);
    if (Expr *other = e) {
        other->type = Type::Unknown;
    }
    return Type::Unknown;
}

Type TypeChecker::check_unary(UnaryExpr *u)
{
    Type t = check_expr(u->operand.get());
    if (!is_unknown(t) && !is_int(t) && u->op != "!") {
        add_error("unary operator expects int", u->span);
    }
    u->type = Type::Int;
    return u->type;
}

Type TypeChecker::check_binary(BinaryExpr *b)
{
    Type lt = check_expr(b->lhs.get());
    Type rt = check_expr(b->rhs.get());

    auto require_int = [&](const char *opname) {
        if (is_unknown(lt) || is_unknown(rt))
            return;
        if (!is_int(lt) || !is_int(rt))
            add_error(std::string(opname) + " expects int", b->span);
    };

    if (b->op == "&&" || b->op == "||") {
        require_int(b->op.c_str());
        b->type = Type::Int;
        return b->type;
    }

    if (b->op == "+" || b->op == "-" || b->op == "*" || b->op == "/") {
        require_int(b->op.c_str());
        b->type = Type::Int;
        return b->type;
    }

    if (b->op == "==" || b->op == "!=" || b->op == "<" || b->op == ">" || b->op == "<=" ||
        b->op == ">=") {
        if (!(is_unknown(lt) || is_unknown(rt)) && (!is_int(lt) || !is_int(rt))) {
            add_error("comparison expects int", b->span);
        }
        b->type = Type::Int;
        return b->type;
    }

    b->type = Type::Unknown;
    add_error("unknown binary operator", b->span);
    return b->type;
}

Type TypeChecker::check_call(CallExpr *c)
{
    std::vector<Type> argt;
    argt.reserve(c->args.size());
    for (size_t i = 0; i < c->args.size(); ++i)
        argt.push_back(check_expr(c->args[i].get()));

    auto need_args = [&](size_t n) {
        if (c->args.size() != n)
            add_error("function '" + c->func + "' expects " + std::to_string(n) + " args", c->span);
    };

    if (c->func == "rand_int") {
        need_args(2);
        if (!(argt.size() < 2) && !is_unknown(argt[0]) && !is_int(argt[0]))
            add_error("rand_int arg0 must be int", c->args[0]->span);
        if (!(argt.size() < 2) && !is_unknown(argt[1]) && !is_int(argt[1]))
            add_error("rand_int arg1 must be int", c->args[1]->span);
        c->type = Type::Int;
        return c->type;
    }
    if (c->func == "rand_bytes") {
        need_args(1);
        if (!(argt.size() < 1) && !is_unknown(argt[0]) && !is_int(argt[0]))
            add_error("rand_bytes length must be int", c->args[0]->span);
        c->type = Type::Bytes;
        return c->type;
    }
    if (c->func == "sleep") {
        need_args(1);
        if (!(argt.size() < 1) && !is_unknown(argt[0]) && !is_int(argt[0]))
            add_error("sleep arg must be int", c->args[0]->span);
        c->type = Type::Int;
        return c->type;
    }
    if (c->func == "len") {
        need_args(1);
        c->type = Type::Int;
        return c->type;
    }
    if (c->func == "crc32") {
        need_args(1);
        if (!(argt.size() < 1) && !is_unknown(argt[0]) && !is_bytes(argt[0]))
            add_error("crc32 arg must be bytes", c->args[0]->span);
        c->type = Type::Int;
        return c->type;
    }
    if (c->func == "byte_at") {
        need_args(2);
        if (!(argt.size() < 1) && !is_unknown(argt[0]) && !is_bytes(argt[0]))
            add_error("byte_at arg0 must be bytes", c->args[0]->span);
        if (!(argt.size() < 2) && !is_unknown(argt[1]) && argt[1] != Type::Int)
            add_error("byte_at arg1 must be int", c->args[1]->span);
        c->type = Type::Int;
        return c->type;
    }
    if (c->func == "crc16") {
        need_args(1);
        if (!(argt.size() < 1) && !is_unknown(argt[0]) && !is_bytes(argt[0]))
            add_error("crc16 arg must be bytes", c->args[0]->span);
        c->type = Type::Int;
        return c->type;
    }
    if (c->func == "hexdump") {
        need_args(1);
        if (!(argt.size() < 1) && !is_unknown(argt[0]) &&
            !(is_bytes(argt[0]) || argt[0] == Type::String))
            add_error("hexdump arg must be bytes or string", c->args[0]->span);
        c->type = Type::Int;
        return c->type;
    }
    if (c->func == "printf") {
        if (c->args.size() < 1)
            add_error("printf needs at least a format string", c->span);
        if (!argt.empty() && !is_unknown(argt[0]) && argt[0] != Type::String)
            add_error("printf first arg must be string", c->args[0]->span);
        c->type = Type::Int;
        return c->type;
    }
    if (c->func == "print") {
        c->type = Type::Int;
        return c->type;
    }
    if (c->func == "init") {
        // init() — user-defined or built-in setup call; accept any arg count
        c->type = Type::Int;
        return c->type;
    }

    c->type = Type::Unknown;
    add_error("unknown function '" + c->func + "'", c->span);
    return c->type;
}

Type TypeChecker::check_member_call(MemberCallExpr *c)
{
    std::vector<Type> argt;
    argt.reserve(c->args.size());
    for (size_t i = 0; i < c->args.size(); ++i)
        argt.push_back(check_expr(c->args[i].get()));

    if (c->obj == "udp" && c->method == "send") {
        if (!(argt.size() < 1) && !is_unknown(argt[0]) && !is_bytes(argt[0]))
            add_error("udp.send payload must be bytes", c->args[0]->span);
        if (c->args.size() > 1 && !(argt.size() < 2) && !is_unknown(argt[1]) && !is_int(argt[1]))
            add_error("udp.send port must be int", c->args[1]->span);
        c->type = Type::Int;
        return c->type;
    }

    if (c->obj == "udp" && c->method == "ready") {
        // udp.ready() — returns 1 if data is available, 0 otherwise
        if (!argt.empty())
            add_error("udp.ready takes no args", c->span);
        c->type = Type::Int;
        return c->type;
    }
    if (c->obj == "udp" && c->method == "recv") {
        if (!(argt.size() < 1) && !is_unknown(argt[0]) && !is_int(argt[0]))
            add_error("udp.recv max_len must be int", c->args[0]->span);
        if (c->args.size() > 1 && !(argt.size() < 2) && !is_unknown(argt[1]) && !is_int(argt[1]))
            add_error("udp.recv timeout must be int", c->args[1]->span);
        if (c->args.size() > 2 && !(argt.size() < 3) && !is_unknown(argt[2]) && !is_int(argt[2]))
            add_error("udp.recv port must be int", c->args[2]->span);
        c->type = Type::Bytes;
        return c->type;
    }

    // Generic worker.* dispatch — accept any method with any args
    if (c->obj == "worker") {
        c->type = Type::Int;
        return c->type;
    }

    c->type = Type::Unknown;
    add_error("unknown member call '" + c->obj + "." + c->method + "'", c->span);
    return c->type;
}
