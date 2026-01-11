#include "lexer.h"
#include "parser.h"
#include "interp.h"
#include "preprocess.h"
#include "typecheck.h"
#include <fstream>
#include <sstream>
#include <iostream>

static bool read_file_all(const std::string& path, std::string& out) {
    std::ifstream ifs(path.c_str(), std::ios::binary);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    out = oss.str();
    return true;
}

static int usage(const char* argv0) {
    std::cerr << "Usage:\n"
              << "  " << argv0 << " <file.dsl> [--dump-tokens] [--dump-ast|--dump-ast=json] [--pp-only] [--run] [--debug]\n"
              << "\n"
              << "Exit codes:\n"
              << "  0: success\n"
              << "  2: file read error\n"
              << "  3: preprocess/lexer/parser error\n"
              << "  4: runtime error (when using --run)\n";
    return 2;
}

int main(int argc, char** argv) {
    if (argc < 2) return usage(argv[0]);

    std::string file;
    bool dump_tokens = false;
    bool dump_ast = false;
    bool dump_ast_json = false;
    bool debug = false;
    bool run_mode = false;
    bool pp_only = false;

    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--dump-tokens") dump_tokens = true;
        else if (a == "--dump-ast") dump_ast = true;
        else if (a == "--dump-ast=json") { dump_ast = true; dump_ast_json = true; }
        else if (a == "--pp-only") pp_only = true;
        else if (a == "--run") run_mode = true;
        else if (a == "--debug") debug = true;
        else if (!a.empty() && a[0] != '-') file = a;
    }

    if (file.empty()) return usage(argv[0]);

    std::string src;
    if (!read_file_all(file, src)) {
        std::cerr << "failed to read file: " << file << "\n";
        return 2;
    }

    std::string pre;
    {
        Preprocessor pp(src);
        if (!pp.run(pre)) {
            std::cerr << "[pp error] " << pp.error().line << ":" << pp.error().col
                      << " " << pp.error().message << "\n";
            return 3;
        }
    }

    if (pp_only) {
        std::cout << pre;
        return 0;
    }

    if (dump_tokens) {
        Lexer lx(pre);
        while (true) {
            Token t = lx.next();
            std::cout << t.line << ":" << t.col << " " << tok_name(t.kind);
            if (t.kind == TokKind::IDENT || t.kind == TokKind::KW_LOOP) std::cout << " \"" << t.text << "\"";
            else if (t.kind == TokKind::INT) std::cout << " " << t.int_val;
            else if (!t.text.empty()) std::cout << " \"" << t.text << "\"";
            std::cout << "\n";
            if (t.kind == TokKind::EOF_TOK) break;
        }
        if (!lx.error().ok) {
            std::cerr << "[lexer error] " << lx.error().line << ":" << lx.error().col
                      << " " << lx.error().message << "\n";
            return 3;
        }
        return 0;
    }

    Parser p(pre, debug);
    Program prog = p.parse_program();

    const std::vector<ParseError>& errs = p.errors();
    if (!errs.empty()) {
        for (size_t i = 0; i < errs.size(); ++i) {
            const ParseError& e = errs[i];
            std::cerr << "[parse error] " << e.line << ":" << e.col
                      << " " << e.message << "\n";
        }
        return 3;
    }

    // Type check and annotate types
    TypeChecker tc;
    if (!tc.check(prog)) {
        const std::vector<TypeError>& tes = tc.errors();
        for (size_t i = 0; i < tes.size(); ++i) {
            std::cerr << "[type error] " << tes[i].line << ":" << tes[i].col
                      << " " << tes[i].message << "\n";
        }
        return 3;
    }

    // Default behavior: dump AST unless run mode requested
    if (run_mode) dump_ast = dump_ast; else if (!dump_ast) dump_ast = true;

    if (run_mode) {
        Interpreter itp;
        if (!itp.run(prog)) {
            std::cerr << "[runtime error] " << itp.error().message << "\n";
            return 4;
        }
    }

    if (dump_ast) {
        if (dump_ast_json) prog.dump_json(std::cout);
        else prog.dump(std::cout);
    }
    return 0;
}
