#pragma once
#include "ast.h"
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

struct RuntimeError {
    bool ok = true;
    std::string message;
};

struct Value {
    enum class Kind { INT, BYTES, STRING };
    Kind kind = Kind::INT;
    int64_t i = 0;
    std::string bytes;
    std::string str;

    static Value make_int(int64_t v) { Value x; x.kind = Kind::INT; x.i = v; return x; }
    static Value make_bytes(const std::string& b) { Value x; x.kind = Kind::BYTES; x.bytes = b; return x; }
    static Value make_string(const std::string& s) { Value x; x.kind = Kind::STRING; x.str = s; return x; }
};

class Interpreter {
public:
    Interpreter();
    ~Interpreter();
    bool run(const Program& prog);
    const RuntimeError& error() const { return err_; }

private:
    RuntimeError err_;
    std::map<std::string, Value> env_;
    std::mt19937 rng_;
    bool break_requested_ = false;

    void set_error(const std::string& msg);
    bool exec_stmt(const Stmt* s);
    bool exec_block(const BlockStmt* b);
    bool exec_loop(const LoopStmt* l);
    bool exec_if(const IfStmt* i);
    bool exec_while(const WhileStmt* w);

    bool eval_expr(const Expr* e, Value& out);
    bool eval_binary(const BinaryExpr* b, Value& out);
    bool eval_unary(const UnaryExpr* u, Value& out);
    bool eval_call(const CallExpr* c, Value& out);
    bool eval_member_call(const MemberCallExpr* c, Value& out);

    // builtins
    bool builtin_rand_int(const std::vector<Value>& args, Value& out);
    bool builtin_rand_bytes(const std::vector<Value>& args, Value& out);
    bool builtin_sleep(const std::vector<Value>& args, Value& out);
    bool builtin_len(const std::vector<Value>& args, Value& out);
    bool builtin_crc32(const std::vector<Value>& args, Value& out);
    bool builtin_crc16(const std::vector<Value>& args, Value& out);
    bool builtin_byte_at(const std::vector<Value>& args, Value& out);
    bool builtin_print(const std::vector<Value>& args, Value& out);
    bool builtin_hexdump(const std::vector<Value>& args, Value& out);
    bool builtin_printf(const std::vector<Value>& args, Value& out);
    bool builtin_udp_send(const std::vector<Value>& args, Value& out);
    bool builtin_udp_recv(const std::vector<Value>& args, Value& out);

    static bool truthy(const Value& v);

    // udp runtime
    struct UdpHelper;
    std::unique_ptr<UdpHelper> udp_;
};
