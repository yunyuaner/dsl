// main.cpp — Entry point and pipeline orchestration for the dslc compiler.
//
// This file wires all five compiler phases together in sequence:
//
//   1. Read the source file into a string.
//   2. Run the Preprocessor  → expand macros / conditionals.
//   3. (optional) Run the Lexer in token-dump mode (--dump-tokens).
//   4. Run the Parser         → build the AST.
//   5. (optional) Dump the AST (--dump-ast or default behaviour).
//   6. (optional) Run the Interpreter (--run).
//
// Exit codes:
//   0 — success
//   2 — file read error or no input file given
//   3 — preprocessor / lexer / parser error
//   4 — runtime error (only when --run is used)

#include "interp.h"
#include "lexer.h"
#include "parser.h"
#include "preprocess.h"
#include "typecheck.h"
#include <fstream>
#include <iostream>
#include <sstream>

// ---------------------------------------------------------------------------
// read_file_all — reads an entire file into a std::string.
// Opens in binary mode to preserve the raw bytes (including \r\n on Windows).
// Returns false if the file cannot be opened.
// ---------------------------------------------------------------------------
static bool read_file_all(const std::string &path, std::string &out)
{
    std::ifstream ifs(path.c_str(), std::ios::binary);
    if (!ifs)
        return false;
    std::ostringstream oss;
    oss << ifs.rdbuf(); // read the entire file via the stream buffer
    out = oss.str();
    return true;
}

// ---------------------------------------------------------------------------
// usage — prints help to stderr and returns exit code 2.
// Called when no file argument is supplied or when an argument is missing.
// ---------------------------------------------------------------------------
static int usage(const char *argv0)
{
    std::cerr << "Usage:\n"
              << "  " << argv0
              << " <file.dsl> [--dump-tokens] [--dump-ast|--dump-ast=json] [--pp-only] [--run] "
                 "[--debug]\n"
              << "\n"
              << "Exit codes:\n"
              << "  0: success\n"
              << "  2: file read error\n"
              << "  3: preprocess/lexer/parser error\n"
              << "  4: runtime error (when using --run)\n";
    return 2;
}

// ---------------------------------------------------------------------------
// main — parse CLI flags, then execute each compiler phase in order.
// ---------------------------------------------------------------------------
int main(int argc, char **argv)
{
    if (argc < 2)
        return usage(argv[0]);

    // ---- Parse command-line flags ----
    std::string file;          // path to the .dsl source file
    bool dump_tokens = false;  // --dump-tokens: print token stream and exit
    bool dump_ast = false;     // --dump-ast / --dump-ast=json: serialise AST
    bool dump_ast_json = false; // when true, dump in JSON instead of text
    bool debug = false;        // --debug: verbose parse trace to stdout
    bool run_mode = false;     // --run: execute the program after parsing
    bool pp_only = false;      // --pp-only: print preprocessed text and exit

    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--dump-tokens")
            dump_tokens = true;
        else if (a == "--dump-ast")
            dump_ast = true;
        else if (a == "--dump-ast=json") {
            dump_ast = true;
            dump_ast_json = true; // JSON format overrides plain-text format
        } else if (a == "--pp-only")
            pp_only = true;
        else if (a == "--run")
            run_mode = true;
        else if (a == "--debug")
            debug = true;
        else if (!a.empty() && a[0] != '-')
            file = a; // first non-flag argument is the source file path
    }

    if (file.empty())
        return usage(argv[0]);

    // ---- Phase 0: Read source file ----
    std::string src;
    if (!read_file_all(file, src)) {
        std::cerr << "failed to read file: " << file << "\n";
        return 2;
    }

    // ---- Phase 1: Preprocessing ----
    // Expand macros, evaluate %if / %set, perform ${VAR} substitution.
    // The result is a plain text string with all directives removed.
    std::string pre;
    {
        Preprocessor pp(src);
        if (!pp.run(pre)) {
            std::cerr << "[pp error] " << pp.error().line << ":" << pp.error().col << " "
                      << pp.error().message << "\n";
            return 3;
        }
    }

    // If --pp-only was requested, print the preprocessed text and stop.
    // Useful for debugging macro expansion without invoking the parser.
    if (pp_only) {
        std::cout << pre;
        return 0;
    }

    // ---- Phase 2 (optional): Token dump ----
    // If --dump-tokens was requested, run the lexer in a standalone loop,
    // print every token with its source location, then exit.
    // This is the cheapest way to verify that lexing is working correctly.
    if (dump_tokens) {
        Lexer lx(pre);
        while (true) {
            Token t = lx.next();
            // Print location and kind.
            std::cout << t.line << ":" << t.col << " " << tok_name(t.kind);
            // Print additional payload depending on the token kind.
            if (t.kind == TokKind::IDENT || t.kind == TokKind::KW_LOOP)
                std::cout << " \"" << t.text << "\""; // show identifier text
            else if (t.kind == TokKind::INT)
                std::cout << " " << t.int_val; // show integer value
            else if (!t.text.empty())
                std::cout << " \"" << t.text << "\""; // show operator / newline text
            std::cout << "\n";
            if (t.kind == TokKind::EOF_TOK)
                break; // stop at end-of-input
        }
        if (!lx.error().ok) {
            std::cerr << "[lexer error] " << lx.error().line << ":" << lx.error().col << " "
                      << lx.error().message << "\n";
            return 3;
        }
        return 0;
    }

    // ---- Phase 3: Parsing ----
    // Build the AST from the preprocessed source.
    // The Parser creates its own Lexer internally; it pulls tokens on demand.
    Parser p(pre, debug);
    Program prog = p.parse_program();

    // Report all parse errors (the parser collects multiple errors).
    const std::vector<ParseError> &errs = p.errors();
    if (!errs.empty()) {
        for (size_t i = 0; i < errs.size(); ++i) {
            const ParseError &e = errs[i];
            std::cerr << "[parse error] " << e.line << ":" << e.col << " " << e.message << "\n";
        }
        return 3;
    }

    // ---- Phase 3b: Type checking ----
    // check() returns false only when a check_stmt itself returns false;
    // some violations (e.g. break-outside-loop, wrong arg type) add to errors()
    // while still returning true.  Always gate on errors().empty().
    {
        TypeChecker tc;
        tc.check(prog);
        const std::vector<TypeError> &terrs = tc.errors();
        if (!terrs.empty()) {
            for (size_t i = 0; i < terrs.size(); ++i) {
                const TypeError &e = terrs[i];
                std::cerr << "[type error] " << e.line << ":" << e.col << " " << e.message << "\n";
            }
            return 3;
        }
    }

    // Default behavior: dump AST unless run mode requested.
    // If --run was not specified and --dump-ast was not explicitly requested,
    // default to dumping the AST (so the bare  `dslc file.dsl`  command shows
    // something useful rather than producing no output).
    if (run_mode)
        dump_ast = dump_ast; // keep whatever the user set
    else if (!dump_ast)
        dump_ast = true; // default: show AST

    // ---- Phase 5 (optional): Execution ----
    // Only runs when --run is specified.
    if (run_mode) {
        Interpreter itp;
        if (!itp.run(prog)) {
            std::cerr << "[runtime error] " << itp.error().message << "\n";
            return 4;
        }
    }

    // ---- Phase 4 (optional): AST dump ----
    // Serialise the AST either as indented text or as JSON, depending on flags.
    if (dump_ast) {
        if (dump_ast_json)
            prog.dump_json(std::cout); // JSON format: --dump-ast=json
        else
            prog.dump(std::cout); // text format: --dump-ast (or default)
    }
    return 0;
}
