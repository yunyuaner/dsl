#include "ast.h"

static void pad(std::ostream& os, int n) {
    for (int i = 0; i < n; i++) os << ' ';
}

static void json_pad(std::ostream& os, int n) {
    for (int i = 0; i < n; i++) os << ' ';
}

static void json_string(std::ostream& os, const std::string& s) {
    os << '"';
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == '"' || c == '\\') {
            os << '\\' << s[i];
        } else if (c == '\n') {
            os << "\\n";
        } else if (c == '\r') {
            os << "\\r";
        } else if (c == '\t') {
            os << "\\t";
        } else if (c < 0x20) {
            const char hex[] = "0123456789abcdef";
            os << "\\u00" << hex[(c >> 4) & 0xF] << hex[c & 0xF];
        } else {
            os << s[i];
        }
    }
    os << '"';
}

void IntExpr::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "Int(" << v << ")\n";
}

void IntExpr::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"Int\",\"value\":" << v << "}";
}

void VarExpr::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "Var(\"" << name << "\")\n";
}

void VarExpr::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"Var\",\"name\":"; json_string(os, name); os << "}";
}

void StringExpr::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "String(\"" << v << "\")\n";
}

void StringExpr::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"String\",\"value\":"; json_string(os, v); os << "}";
}

void CallExpr::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "Call(\"" << func << "\")\n";
    for (auto& a : args) a->dump(os, indent + 2);
}

void CallExpr::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"Call\",\"func\":"; json_string(os, func); os << ",\"args\":[";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i) os << ",";
        args[i]->dump_json(os, 0);
    }
    os << "]}";
}

void MemberCallExpr::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "MemberCall(obj=\"" << obj << "\", method=\"" << method << "\")\n";
    for (auto& a : args) a->dump(os, indent + 2);
}

void MemberCallExpr::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"MemberCall\",\"obj\":"; json_string(os, obj);
    os << ",\"method\":"; json_string(os, method); os << ",\"args\":[";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i) os << ",";
        args[i]->dump_json(os, 0);
    }
    os << "]}";
}

void BinaryExpr::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "Binary(op=\"" << op << "\")\n";
    lhs->dump(os, indent + 2);
    rhs->dump(os, indent + 2);
}

void BinaryExpr::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"Binary\",\"op\":"; json_string(os, op); os << ",\"lhs\":";
    lhs->dump_json(os, 0);
    os << ",\"rhs\":";
    rhs->dump_json(os, 0);
    os << "}";
}

void UnaryExpr::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "Unary(op=\"" << op << "\")\n";
    operand->dump(os, indent + 2);
}

void UnaryExpr::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"Unary\",\"op\":"; json_string(os, op); os << ",\"expr\":";
    operand->dump_json(os, 0);
    os << "}";
}

void AssignStmt::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "Assign(\"" << name << "\")\n";
    rhs->dump(os, indent + 2);
}

void AssignStmt::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"Assign\",\"name\":"; json_string(os, name);
    os << ",\"rhs\":";
    rhs->dump_json(os, 0);
    os << "}";
}

void ExprStmt::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "ExprStmt\n";
    expr->dump(os, indent + 2);
}

void ExprStmt::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"ExprStmt\",\"expr\":";
    expr->dump_json(os, 0);
    os << "}";
}

void BreakStmt::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "Break\n";
}

void BreakStmt::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"Break\"}";
}

void BlockStmt::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "Block\n";
    for (auto& s : stmts) s->dump(os, indent + 2);
}

void BlockStmt::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"Block\",\"stmts\":[";
    for (size_t i = 0; i < stmts.size(); ++i) {
        if (i) os << ",";
        stmts[i]->dump_json(os, 0);
    }
    os << "]}";
}

void LoopStmt::dump(std::ostream& os, int indent) const {
    pad(os, indent);
    if (name.empty()) os << "Loop\n";
    else os << "Loop(name=\"" << name << "\")\n";
    body->dump(os, indent + 2);
}

void LoopStmt::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"Loop\"";
    if (!name.empty()) {
        os << ",\"name\":";
        json_string(os, name);
    }
    os << ",\"body\":";
    body->dump_json(os, 0);
    os << "}";
}

void IfStmt::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "If\n";
    cond->dump(os, indent + 2);
    then_block->dump(os, indent + 2);
    if (else_block) {
        pad(os, indent + 2); os << "Else\n";
        else_block->dump(os, indent + 4);
    }
}

void IfStmt::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"If\",\"cond\":";
    cond->dump_json(os, 0);
    os << ",\"then\":";
    then_block->dump_json(os, 0);
    if (else_block) {
        os << ",\"else\":";
        else_block->dump_json(os, 0);
    }
    os << "}";
}

void WhileStmt::dump(std::ostream& os, int indent) const {
    pad(os, indent); os << "While\n";
    cond->dump(os, indent + 2);
    body->dump(os, indent + 2);
}

void WhileStmt::dump_json(std::ostream& os, int indent) const {
    json_pad(os, indent); os << "{\"type\":\"While\",\"cond\":";
    cond->dump_json(os, 0);
    os << ",\"body\":";
    body->dump_json(os, 0);
    os << "}";
}

void Program::dump(std::ostream& os) const {
    os << "Program\n";
    for (auto& s : stmts) s->dump(os, 2);
}

void Program::dump_json(std::ostream& os) const {
    os << "{\"type\":\"Program\",\"stmts\":[";
    for (size_t i = 0; i < stmts.size(); ++i) {
        if (i) os << ",";
        stmts[i]->dump_json(os, 0);
    }
    os << "]}";
}
