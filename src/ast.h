#pragma once
#include <memory>
#include <string>
#include <vector>
#include <ostream>
#include <cstdint>

struct SourceLoc {
    int line = 1;
    int col = 1;
};

struct SourceSpan {
    SourceLoc start;
    SourceLoc end;
};

enum class Type {
    Unknown,
    Int,
    Bytes,
    String,
    Bool,
    Void
};

struct Expr {
    SourceSpan span;
    Type type = Type::Unknown;
    virtual ~Expr() {}
    virtual void dump(std::ostream& os, int indent) const = 0;
    virtual void dump_json(std::ostream& os, int indent) const = 0;
};

struct IntExpr : public Expr {
    int64_t v = 0;
    IntExpr(int64_t x, const SourceSpan& s) : v(x) { span = s; type = Type::Int; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct VarExpr : public Expr {
    std::string name;
    VarExpr(const std::string& n, const SourceSpan& s) : name(n) { span = s; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct StringExpr : public Expr {
    std::string v;
    StringExpr(const std::string& x, const SourceSpan& s) : v(x) { span = s; type = Type::String; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct CallExpr : public Expr {
    std::string func;
    std::vector<std::unique_ptr<Expr>> args;
    CallExpr(const std::string& f, std::vector<std::unique_ptr<Expr>> a, const SourceSpan& s)
        : func(f), args(std::move(a)) { span = s; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct MemberCallExpr : public Expr {
    std::string obj;
    std::string method;
    std::vector<std::unique_ptr<Expr>> args;
    MemberCallExpr(const std::string& o, const std::string& m, std::vector<std::unique_ptr<Expr>> a, const SourceSpan& s)
        : obj(o), method(m), args(std::move(a)) { span = s; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct BinaryExpr : public Expr {
    std::string op;
    std::unique_ptr<Expr> lhs;
    std::unique_ptr<Expr> rhs;
    BinaryExpr(const std::string& o, std::unique_ptr<Expr> l, std::unique_ptr<Expr> r, const SourceSpan& s)
        : op(o), lhs(std::move(l)), rhs(std::move(r)) { span = s; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct UnaryExpr : public Expr {
    std::string op;
    std::unique_ptr<Expr> operand;
    UnaryExpr(const std::string& o, std::unique_ptr<Expr> e, const SourceSpan& s)
        : op(o), operand(std::move(e)) { span = s; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct Stmt {
    SourceSpan span;
    virtual ~Stmt() {}
    virtual void dump(std::ostream& os, int indent) const = 0;
    virtual void dump_json(std::ostream& os, int indent) const = 0;
};

struct AssignStmt : public Stmt {
    std::string name;
    std::unique_ptr<Expr> rhs;
    AssignStmt(const std::string& n, std::unique_ptr<Expr> e, const SourceSpan& s)
        : name(n), rhs(std::move(e)) { span = s; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct ExprStmt : public Stmt {
    std::unique_ptr<Expr> expr;
    ExprStmt(std::unique_ptr<Expr> e, const SourceSpan& s) : expr(std::move(e)) { span = s; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct BreakStmt : public Stmt {
    explicit BreakStmt(const SourceSpan& s) { span = s; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct BlockStmt : public Stmt {
    std::vector<std::unique_ptr<Stmt>> stmts;
    explicit BlockStmt(const SourceSpan& s = SourceSpan()) { span = s; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct LoopStmt : public Stmt {
    std::string name;
    std::unique_ptr<BlockStmt> body;
    LoopStmt(const std::string& n, std::unique_ptr<BlockStmt> b, const SourceSpan& s)
        : name(n), body(std::move(b)) { span = s; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct IfStmt : public Stmt {
    std::unique_ptr<Expr> cond;
    std::unique_ptr<BlockStmt> then_block;
    std::unique_ptr<BlockStmt> else_block; // may be null
    IfStmt(std::unique_ptr<Expr> c, std::unique_ptr<BlockStmt> t, std::unique_ptr<BlockStmt> e, const SourceSpan& s)
        : cond(std::move(c)), then_block(std::move(t)), else_block(std::move(e)) { span = s; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct WhileStmt : public Stmt {
    std::unique_ptr<Expr> cond;
    std::unique_ptr<BlockStmt> body;
    WhileStmt(std::unique_ptr<Expr> c, std::unique_ptr<BlockStmt> b, const SourceSpan& s)
        : cond(std::move(c)), body(std::move(b)) { span = s; }
    void dump(std::ostream& os, int indent) const override;
    void dump_json(std::ostream& os, int indent) const override;
};

struct Program {
    std::vector<std::unique_ptr<Stmt>> stmts;
    void dump(std::ostream& os) const;
    void dump_json(std::ostream& os) const;
};
