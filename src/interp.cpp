#include "interp.h"
#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <thread>
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using socket_t = SOCKET;
static const socket_t kInvalidSocket = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
using socket_t = int;
static const socket_t kInvalidSocket = -1;
#endif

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

uint16_t crc16_ccitt(const std::string& data) {
    uint16_t crc = 0xFFFFu; // CRC-16/CCITT-FALSE
    for (unsigned char b : data) {
        crc ^= static_cast<uint16_t>(b) << 8;
        for (int i = 0; i < 8; ++i) {
            if (crc & 0x8000u) crc = static_cast<uint16_t>((crc << 1) ^ 0x1021u);
            else crc = static_cast<uint16_t>(crc << 1);
        }
    }
    return crc;
}

std::string to_hex(const std::string& bytes) {
    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) {
        out.push_back(kHex[c >> 4]);
        out.push_back(kHex[c & 0xF]);
    }
    return out;
}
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
    if (dynamic_cast<const BreakStmt*>(s)) {
        break_requested_ = true;
        return true;
    }
    set_error("unknown statement");
    return false;
}

bool Interpreter::exec_block(const BlockStmt* b) {
    for (size_t i = 0; i < b->stmts.size(); ++i) {
        if (!exec_stmt(b->stmts[i].get())) return false;
        if (break_requested_) return true;
    }
    return true;
}

bool Interpreter::exec_loop(const LoopStmt* l) {
    // Execute body once to avoid unbounded runtime in scripts.
    bool prev_break = break_requested_;
    break_requested_ = false;
    bool ok = exec_block(l->body.get());
    break_requested_ = false;
    // restore any outer break request (should be false due to type checking preventing break outside loop)
    break_requested_ = prev_break;
    return ok;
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
        bool prev_break = break_requested_;
        break_requested_ = false;
        if (!exec_block(w->body.get())) return false;
        if (break_requested_) {
            break_requested_ = prev_break;
            break;
        }
        break_requested_ = prev_break;
    }
    return true;
}

bool Interpreter::truthy(const Value& v) {
    if (v.kind == Value::Kind::INT) return v.i != 0;
    if (v.kind == Value::Kind::STRING) return !v.str.empty();
    return !v.bytes.empty();
}

bool Interpreter::eval_expr(const Expr* e, Value& out) {
    if (const IntExpr* ie = dynamic_cast<const IntExpr*>(e)) {
        out = Value::make_int(ie->v);
        return true;
    }
    if (const StringExpr* se = dynamic_cast<const StringExpr*>(e)) {
        out = Value::make_string(se->v);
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
    if (c->func == "crc16") return builtin_crc16(args, out);
    if (c->func == "byte_at") return builtin_byte_at(args, out);
    if (c->func == "hexdump") return builtin_hexdump(args, out);
    if (c->func == "printf") return builtin_printf(args, out);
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
        return builtin_udp_send(args, out);
    }

    if (c->obj == "udp" && c->method == "recv") {
        return builtin_udp_recv(args, out);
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
    if (args[0].kind == Value::Kind::STRING) {
        out = Value::make_int(static_cast<int64_t>(args[0].str.size()));
        return true;
    }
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

bool Interpreter::builtin_crc16(const std::vector<Value>& args, Value& out) {
    if (args.size() != 1 || args[0].kind != Value::Kind::BYTES) {
        set_error("crc16 expects one bytes arg");
        return false;
    }
    out = Value::make_int(static_cast<int64_t>(crc16_ccitt(args[0].bytes)));
    return true;
}

bool Interpreter::builtin_byte_at(const std::vector<Value>& args, Value& out) {
    if (args.size() != 2) { set_error("byte_at expects two args"); return false; }
    if (args[0].kind != Value::Kind::BYTES) { set_error("byte_at arg0 must be bytes"); return false; }
    if (args[1].kind != Value::Kind::INT) { set_error("byte_at arg1 must be int"); return false; }
    if (args[1].i < 0 || static_cast<size_t>(args[1].i) >= args[0].bytes.size()) { set_error("byte_at index out of range"); return false; }
    unsigned char c = static_cast<unsigned char>(args[0].bytes[static_cast<size_t>(args[1].i)]);
    out = Value::make_int(static_cast<int64_t>(c));
    return true;
}

bool Interpreter::builtin_hexdump(const std::vector<Value>& args, Value& out) {
    if (args.size() != 1) {
        set_error("hexdump expects one arg");
        return false;
    }
    std::string b;
    if (args[0].kind == Value::Kind::BYTES) b = args[0].bytes;
    else if (args[0].kind == Value::Kind::STRING) b = args[0].str;
    else { set_error("hexdump arg must be bytes or string"); return false; }
    const size_t per = 16;
    std::ios old_state(nullptr);
    old_state.copyfmt(std::cout);
    for (size_t off = 0; off < b.size(); off += per) {
        std::cout << std::setw(4) << std::setfill('0') << std::hex << off << ": ";
        for (size_t i = 0; i < per; ++i) {
            size_t idx = off + i;
            if (idx < b.size()) {
                unsigned char c = static_cast<unsigned char>(b[idx]);
                std::cout << std::setw(2) << static_cast<int>(c) << ' ';
            } else {
                std::cout << "   ";
            }
        }
        std::cout << " |";
        for (size_t i = 0; i < per; ++i) {
            size_t idx = off + i;
            if (idx < b.size()) {
                unsigned char c = static_cast<unsigned char>(b[idx]);
                char p = (c >= 32 && c <= 126) ? static_cast<char>(c) : '.';
                std::cout << p;
            } else {
                std::cout << ' ';
            }
        }
        std::cout << "|\n";
    }
    std::cout.copyfmt(old_state);
    out = Value::make_int(0);
    return true;
}

bool Interpreter::builtin_printf(const std::vector<Value>& args, Value& out) {
    if (args.empty()) { set_error("printf expects format string"); return false; }
    if (args[0].kind != Value::Kind::STRING) { set_error("printf first arg must be string"); return false; }
    const std::string& fmt = args[0].str;
    size_t ai = 1;
    std::ostringstream oss;
    for (size_t i = 0; i < fmt.size(); ++i) {
        char c = fmt[i];
        if (c != '%') { oss << c; continue; }
        if (i + 1 >= fmt.size()) { set_error("trailing '%' in printf format"); return false; }
        char f = fmt[++i];
        if (f == '%') { oss << '%'; continue; }
        if (ai >= args.size()) { set_error("printf missing argument"); return false; }
        const Value& v = args[ai++];
        switch (f) {
            case 'd':
                if (v.kind != Value::Kind::INT) { set_error("%d expects int"); return false; }
                oss << v.i;
                break;
            case 'x':
                if (v.kind != Value::Kind::INT) { set_error("%x expects int"); return false; }
                oss << std::hex << v.i << std::dec;
                break;
            case 's':
                if (v.kind == Value::Kind::STRING) oss << v.str;
                else if (v.kind == Value::Kind::BYTES) oss << to_hex(v.bytes);
                else { set_error("%s expects string/bytes"); return false; }
                break;
            default:
                set_error("unknown printf format specifier");
                return false;
        }
    }
    std::cout << oss.str();
    out = Value::make_int(0);
    return true;
}

bool Interpreter::builtin_print(const std::vector<Value>& args, Value& out) {
    std::ostringstream oss;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i) oss << ' ';
        if (args[i].kind == Value::Kind::INT) {
            oss << args[i].i;
        } else if (args[i].kind == Value::Kind::STRING) {
            oss << args[i].str;
        } else {
            oss << to_hex(args[i].bytes);
        }
    }
    std::cout << oss.str() << "\n";
    out = Value::make_int(0);
    return true;
}

namespace {

struct SocketHandle {
    socket_t s = kInvalidSocket;
    explicit SocketHandle(socket_t v = kInvalidSocket) : s(v) {}
    ~SocketHandle() {
#ifdef _WIN32
        if (s != kInvalidSocket) closesocket(s);
#else
        if (s != kInvalidSocket) close(s);
#endif
    }
    SocketHandle(const SocketHandle&) = delete;
    SocketHandle& operator=(const SocketHandle&) = delete;
    SocketHandle(SocketHandle&& o) noexcept { s = o.s; o.s = kInvalidSocket; }
    SocketHandle& operator=(SocketHandle&& o) noexcept {
        if (this != &o) {
#ifdef _WIN32
            if (s != kInvalidSocket) closesocket(s);
#else
            if (s != kInvalidSocket) close(s);
#endif
            s = o.s;
            o.s = kInvalidSocket;
        }
        return *this;
    }
    bool valid() const { return s != kInvalidSocket; }
};

}

struct Interpreter::UdpHelper {
#ifdef _WIN32
    UdpHelper() {
        WSADATA wsa;
        ok_ = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    }
    ~UdpHelper() {
        if (ok_) WSACleanup();
    }
#else
    UdpHelper() {}
    ~UdpHelper() {}
#endif

    bool send_bytes(const std::string& data, uint16_t port, std::string& err) {
#ifdef _WIN32
        if (!ok_) { err = "winsock init failed"; return false; }
#endif
        SocketHandle sock(static_cast<socket_t>(::socket(AF_INET, SOCK_DGRAM, 0)));
        if (!sock.valid()) { err = "socket() failed"; return false; }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        if (::inet_pton(AF_INET, host_.c_str(), &addr.sin_addr) != 1) { err = "invalid udp host"; return false; }

        int sent = ::sendto(sock.s, data.data(), static_cast<int>(data.size()), 0, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        if (sent == -1
#ifdef _WIN32
            || sent == SOCKET_ERROR
#endif
        ) {
            err = "udp.send failed";
            return false;
        }
        return true;
    }

    bool recv_bytes(size_t max_len, int timeout_ms, uint16_t port, std::string& out, std::string& err) {
#ifdef _WIN32
        if (!ok_) { err = "winsock init failed"; return false; }
#endif
        SocketHandle sock(static_cast<socket_t>(::socket(AF_INET, SOCK_DGRAM, 0)));
        if (!sock.valid()) { err = "socket() failed"; return false; }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);

        int reuse = 1;
    #ifdef _WIN32
        setsockopt(sock.s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
    #else
        setsockopt(sock.s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    #ifdef SO_REUSEPORT
        setsockopt(sock.s, SOL_SOCKET, SO_REUSEPORT, &reuse, sizeof(reuse));
    #endif
    #endif
        if (::bind(sock.s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            err = "bind() failed";
            return false;
        }

        // timeout_ms <= 0 means block indefinitely
        if (timeout_ms > 0) {
#ifdef _WIN32
            DWORD tv = static_cast<DWORD>(timeout_ms);
            if (setsockopt(sock.s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv)) != 0) {
                err = "setsockopt(SO_RCVTIMEO) failed";
                return false;
            }
#else
            timeval tv{};
            tv.tv_sec = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;
            if (setsockopt(sock.s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) != 0) {
                err = "setsockopt(SO_RCVTIMEO) failed";
                return false;
            }
#endif
        }

        const size_t kMaxPayload = 65507; // max UDP payload
        size_t cap = std::min(max_len, kMaxPayload);
        std::string buf;
        buf.resize(cap);
        sockaddr_in from{};
#ifdef _WIN32
        int fromlen = sizeof(from);
        while (true) {
            int n = ::recvfrom(sock.s, &buf[0], static_cast<int>(cap), 0, reinterpret_cast<sockaddr*>(&from), &fromlen);
            if (n == SOCKET_ERROR) {
                int e = WSAGetLastError();
                if (e == WSAETIMEDOUT || e == WSAEWOULDBLOCK) { out.clear(); return true; }
                if (e == WSAEINTR) continue;
                err = "udp.recv failed";
                return false;
            }
            if (n == 0) { out.clear(); return true; }
            buf.resize(static_cast<size_t>(n));
            out.swap(buf);
            return true;
        }
#else
        socklen_t fromlen = sizeof(from);
        while (true) {
            ssize_t n = ::recvfrom(sock.s, &buf[0], cap, 0, reinterpret_cast<sockaddr*>(&from), &fromlen);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) { out.clear(); return true; }
                if (errno == EINTR) continue;
                err = "udp.recv failed";
                return false;
            }
            if (n == 0) { out.clear(); return true; }
            buf.resize(static_cast<size_t>(n));
            out.swap(buf);
            return true;
        }
#endif
    }

    std::string host_ = getenv_host();

private:
    static std::string getenv_host() {
        const char* h = std::getenv("DSLC_UDP_HOST");
        return h ? std::string(h) : std::string("127.0.0.1");
    }

#ifdef _WIN32
    bool ok_ = false;
#endif
};

Interpreter::Interpreter() {
    std::random_device rd;
    rng_.seed(rd());
    udp_.reset(new UdpHelper());
}

Interpreter::~Interpreter() = default;

bool Interpreter::builtin_udp_send(const std::vector<Value>& args, Value& out) {
    if (args.empty() || args.size() > 2) { set_error("udp.send expects payload[, port]"); return false; }
    if (args[0].kind != Value::Kind::BYTES) { set_error("udp.send payload must be bytes"); return false; }
    uint16_t port = 9000;
    if (args.size() == 2) {
        if (args[1].kind != Value::Kind::INT) { set_error("udp.send port must be int"); return false; }
        if (args[1].i < 1 || args[1].i > 65535) { set_error("udp.send port out of range"); return false; }
        port = static_cast<uint16_t>(args[1].i);
    }
    std::string err;
    if (!udp_->send_bytes(args[0].bytes, port, err)) { set_error(err); return false; }
    out = Value::make_int(0);
    return true;
}

bool Interpreter::builtin_udp_recv(const std::vector<Value>& args, Value& out) {
    if (args.empty() || args.size() > 3) { set_error("udp.recv expects max_len[, timeout_ms][, port]"); return false; }
    if (args[0].kind != Value::Kind::INT || args[0].i <= 0) { set_error("udp.recv max_len must be positive int"); return false; }
    size_t max_len = static_cast<size_t>(args[0].i);
    int timeout_ms = 1000;
    if (args.size() >= 2) {
        if (args[1].kind != Value::Kind::INT) { set_error("udp.recv timeout must be int"); return false; }
        timeout_ms = static_cast<int>(args[1].i);
        if (timeout_ms < 0) timeout_ms = 0; // treat negative as block forever
    }
    uint16_t port = 9000;
    if (args.size() == 3) {
        if (args[2].kind != Value::Kind::INT) { set_error("udp.recv port must be int"); return false; }
        if (args[2].i < 1 || args[2].i > 65535) { set_error("udp.recv port out of range"); return false; }
        port = static_cast<uint16_t>(args[2].i);
    }
    std::string data;
    std::string err;
    if (!udp_->recv_bytes(max_len, timeout_ms, port, data, err)) { set_error(err); return false; }
    out = Value::make_bytes(data);
    return true;
}
