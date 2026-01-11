#include "interp.h"
#include <chrono>
#include <iostream>
#include <sstream>
#include <thread>

namespace {
uint32_t crc32_table_entry(uint32_t i) {
    uint32_t c = i;
    for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    return c;
}

uint32_t crc32(const std::string& data) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) table[i] = crc32_table_entry(i);
        init = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < data.size(); ++i) {
        c = table[(c ^ static_cast<unsigned char>(data[i])) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}
}

Interpreter::Interpreter() {
    std::random_device rd;
    rng_.seed(rd());
}

void Interpreter::set_error(const std::string& msg) {
    if (!err_.ok) return;
    err_.ok = false;
    err_.message = msg;
}

bool Interpreter::run(const Program& prog) {
    err_.ok = true;
    for (size_t i = 0; i < prog.stmts.size(); ++i) {
        if (!exec_stmt(prog.stmts[i].get())) return false;
    }
    return true;
}

bool Interpreter::exec_stmt(const Stmt* s) {
    if (const AssignStmt* a = dynamic_cast<const AssignStmt*>(s)) {
        Value v;
        if (!eval_expr(a->rhs.get(), v)) return false;
        env_[a->name] = v;
        return true;
    }
    if (const ExprStmt* e = dynamic_cast<const ExprStmt*>(s)) {
        Value v;
        return eval_expr(e->expr.get(), v);
    }
    if (const BlockStmt* b = dynamic_cast<const BlockStmt*>(s)) {
        return exec_block(b);
    }
    if (const LoopStmt* l = dynamic_cast<const LoopStmt*>(s)) {
        return exec_loop(l);
    }
    if (const IfStmt* i = dynamic_cast<const IfStmt*>(s)) {
        return exec_if(i);
    }
    if (const WhileStmt* w = dynamic_cast<const WhileStmt*>(s)) {
        return exec_while(w);
    }
    set_error("unknown statement");
    return false;
}

bool Interpreter::exec_block(const BlockStmt* b) {
    for (size_t i = 0; i < b->stmts.size(); ++i) {
        if (!exec_stmt(b->stmts[i].get())) return false;
    }
    return true;
}

bool Interpreter::exec_loop(const LoopStmt* l) {
    // Execute body once to avoid unbounded runtime in scripts.
    return exec_block(l->body.get());
}

bool Interpreter::exec_if(const IfStmt* i) {
    Value cond;
    if (!eval_expr(i->cond.get(), cond)) return false;
    if (truthy(cond)) return exec_block(i->then_block.get());
    if (i->else_block) return exec_block(i->else_block.get());
    return true;
}

bool Interpreter::exec_while(const WhileStmt* w) {
    // Add a simple iteration guard to avoid infinite loops.
    const int max_iters = 100000;
    int it = 0;
    while (true) {
        if (it++ > max_iters) {
            set_error("while loop exceeded iteration limit");
            return false;
        }
        Value cond;
        if (!eval_expr(w->cond.get(), cond)) return false;
        if (!truthy(cond)) break;
        if (!exec_block(w->body.get())) return false;
    }
    return true;
}

bool Interpreter::truthy(const Value& v) {
    if (v.kind == Value::Kind::INT) return v.i != 0;
    return !v.bytes.empty();
}

bool Interpreter::eval_expr(const Expr* e, Value& out) {
    if (const IntExpr* ie = dynamic_cast<const IntExpr*>(e)) {
        out = Value::make_int(ie->v);
        return true;
    }
    if (const VarExpr* ve = dynamic_cast<const VarExpr*>(e)) {
        std::map<std::string, Value>::const_iterator it = env_.find(ve->name);
        if (it == env_.end()) { set_error("undefined variable: " + ve->name); return false; }
        out = it->second;
        return true;
    }
    if (const BinaryExpr* be = dynamic_cast<const BinaryExpr*>(e)) return eval_binary(be, out);
    if (const UnaryExpr* ue = dynamic_cast<const UnaryExpr*>(e)) return eval_unary(ue, out);
    if (const CallExpr* ce = dynamic_cast<const CallExpr*>(e)) return eval_call(ce, out);
    if (const MemberCallExpr* me = dynamic_cast<const MemberCallExpr*>(e)) return eval_member_call(me, out);
    set_error("unknown expression");
    return false;
}

bool Interpreter::eval_unary(const UnaryExpr* u, Value& out) {
    Value v;
    if (!eval_expr(u->operand.get(), v)) return false;
    if (u->op == "!") { out = Value::make_int(truthy(v) ? 0 : 1); return true; }
    if (u->op == "-") {
        if (v.kind != Value::Kind::INT) { set_error("unary '-' expects int"); return false; }
        out = Value::make_int(-v.i);
        return true;
    }
    if (u->op == "+") {
        if (v.kind != Value::Kind::INT) { set_error("unary '+' expects int"); return false; }
        out = v;
        return true;
    }
    set_error("unknown unary operator: " + u->op);
    return false;
}

bool Interpreter::eval_binary(const BinaryExpr* b, Value& out) {
    Value lv, rv;
    if (!eval_expr(b->lhs.get(), lv)) return false;
    // short-circuit for && and ||
    if (b->op == "&&") {
        if (!truthy(lv)) { out = Value::make_int(0); return true; }
        if (!eval_expr(b->rhs.get(), rv)) return false;
        out = Value::make_int(truthy(rv) ? 1 : 0);
        return true;
    }
    if (b->op == "||") {
        if (truthy(lv)) { out = Value::make_int(1); return true; }
        if (!eval_expr(b->rhs.get(), rv)) return false;
        out = Value::make_int(truthy(rv) ? 1 : 0);
        return true;
    }

    if (!eval_expr(b->rhs.get(), rv)) return false;

    // arithmetic on ints
    if (b->op == "+") {
        if (lv.kind == Value::Kind::INT && rv.kind == Value::Kind::INT) {
            out = Value::make_int(lv.i + rv.i);
            return true;
        }
        set_error("'+' expects ints");
        return false;
    }
    if (b->op == "-") {
        if (lv.kind == Value::Kind::INT && rv.kind == Value::Kind::INT) {
            out = Value::make_int(lv.i - rv.i);
            return true;
        }
        set_error("'-' expects ints");
        return false;
    }
    if (b->op == "*") {
        if (lv.kind == Value::Kind::INT && rv.kind == Value::Kind::INT) {
            out = Value::make_int(lv.i * rv.i);
            return true;
        }
        set_error("'*' expects ints");
        return false;
    }
    if (b->op == "/") {
        if (lv.kind == Value::Kind::INT && rv.kind == Value::Kind::INT) {
            if (rv.i == 0) { set_error("division by zero"); return false; }
            out = Value::make_int(lv.i / rv.i);
            return true;
        }
        set_error("'/' expects ints");
        return false;
    }

    // comparisons
    if (b->op == "==" || b->op == "!=") {
        if (lv.kind != rv.kind) { out = Value::make_int(b->op == "!=" ? 1 : 0); return true; }
        if (lv.kind == Value::Kind::INT) out = Value::make_int((lv.i == rv.i) ? 1 : 0);
        else out = Value::make_int((lv.bytes == rv.bytes) ? 1 : 0);
        if (b->op == "!=") out.i = out.i ? 0 : 1;
        return true;
    }
    if (b->op == "<" || b->op == ">" || b->op == "<=" || b->op == ">=") {
        if (lv.kind != Value::Kind::INT || rv.kind != Value::Kind::INT) { set_error("comparison expects ints"); return false; }
        bool res = false;
        if (b->op == "<") res = lv.i < rv.i;
        else if (b->op == ">") res = lv.i > rv.i;
        else if (b->op == "<=") res = lv.i <= rv.i;
        else res = lv.i >= rv.i;
        out = Value::make_int(res ? 1 : 0);
        return true;
    }

    set_error("unknown binary operator: " + b->op);
    return false;
}

bool Interpreter::eval_call(const CallExpr* c, Value& out) {
    std::vector<Value> args;
    for (size_t i = 0; i < c->args.size(); ++i) {
        Value v;
        if (!eval_expr(c->args[i].get(), v)) return false;
        args.push_back(v);
    }

    if (c->func == "rand_int") return builtin_rand_int(args, out);
    if (c->func == "rand_bytes") return builtin_rand_bytes(args, out);
    if (c->func == "sleep") return builtin_sleep(args, out);
    if (c->func == "len") return builtin_len(args, out);
    if (c->func == "crc32") return builtin_crc32(args, out);
    if (c->func == "print") return builtin_print(args, out);

    set_error("unknown function: " + c->func);
    return false;
}

bool Interpreter::eval_member_call(const MemberCallExpr* c, Value& out) {
    std::vector<Value> args;
    for (size_t i = 0; i < c->args.size(); ++i) {
        Value v;
        if (!eval_expr(c->args[i].get(), v)) return false;
        args.push_back(v);
    }

    if (c->obj == "udp" && c->method == "send") {
        // Simulate send; succeed and return 0.
        out = Value::make_int(0);
        return true;
    }

    set_error("unknown member call: " + c->obj + "." + c->method);
    return false;
}

bool Interpreter::builtin_rand_int(const std::vector<Value>& args, Value& out) {
    if (args.size() != 2 || args[0].kind != Value::Kind::INT || args[1].kind != Value::Kind::INT) {
        set_error("rand_int expects two int args");
        return false;
    }
    int64_t lo = args[0].i;
    int64_t hi = args[1].i;
    if (lo > hi) { set_error("rand_int: lo > hi"); return false; }
    std::uniform_int_distribution<int64_t> dist(lo, hi);
    out = Value::make_int(dist(rng_));
    return true;
}

bool Interpreter::builtin_rand_bytes(const std::vector<Value>& args, Value& out) {
    if (args.size() != 1 || args[0].kind != Value::Kind::INT || args[0].i < 0) {
        set_error("rand_bytes expects one non-negative int arg");
        return false;
    }
    size_t len = static_cast<size_t>(args[0].i);
    std::string s;
    s.resize(len);
    std::uniform_int_distribution<int> dist(0, 255);
    for (size_t i = 0; i < len; ++i) s[i] = static_cast<char>(dist(rng_));
    out = Value::make_bytes(s);
    return true;
}

bool Interpreter::builtin_sleep(const std::vector<Value>& args, Value& out) {
    if (args.size() != 1 || args[0].kind != Value::Kind::INT || args[0].i < 0) {
        set_error("sleep expects one non-negative int arg");
        return false;
    }
    // Keep it fast: no actual sleep.
    out = Value::make_int(0);
    return true;
}

bool Interpreter::builtin_len(const std::vector<Value>& args, Value& out) {
    if (args.size() != 1) { set_error("len expects one arg"); return false; }
    if (args[0].kind == Value::Kind::INT) { out = Value::make_int(0); return true; }
    out = Value::make_int(static_cast<int64_t>(args[0].bytes.size()));
    return true;
}

bool Interpreter::builtin_crc32(const std::vector<Value>& args, Value& out) {
    if (args.size() != 1 || args[0].kind != Value::Kind::BYTES) {
        set_error("crc32 expects one bytes arg");
        return false;
    }
    out = Value::make_int(static_cast<int64_t>(crc32(args[0].bytes)));
    return true;
}

bool Interpreter::builtin_print(const std::vector<Value>& args, Value& out) {
    std::ostringstream oss;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i) oss << ' ';
        if (args[i].kind == Value::Kind::INT) oss << args[i].i;
        else oss << "<bytes len=" << args[i].bytes.size() << ">";
    }
    std::cout << oss.str() << "\n";
    out = Value::make_int(0);
    return true;
}
