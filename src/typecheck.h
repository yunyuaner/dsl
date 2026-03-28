#pragma once
#include "ast.h"
#include <map>
#include <string>
#include <vector>

struct TypeError {
    std::string message;
    int line = 1;
    int col = 1;
};

class TypeChecker
{
  public:
    bool check(Program &prog);
    const std::vector<TypeError> &errors() const
    {
        return errors_;
    }

  private:
    std::vector<TypeError> errors_;
    std::map<std::string, Type> env_;
    int loop_depth_ = 0;

    void add_error(const std::string &msg, const SourceSpan &s);

    bool check_stmt(Stmt *s);
    bool check_block(BlockStmt *b);
    bool check_loop(LoopStmt *l);
    bool check_if(IfStmt *i);
    bool check_while(WhileStmt *w);
    bool check_for(ForStmt *f);

    Type check_expr(Expr *e);
    Type check_unary(UnaryExpr *u);
    Type check_binary(BinaryExpr *b);
    Type check_call(CallExpr *c);
    Type check_member_call(MemberCallExpr *c);
};
