# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Commands

```bash
make              # Build dslc compiler (g++ -std=c++11 -O2 -Wall -Wextra)
make clean        # Remove build artifacts
make test         # Run all tests via run_tests.sh
python3 run_tests.py  # Cross-platform test runner with detailed output
```

Run a single test manually:
```bash
./dslc tests/ok_foo.dsl                   # Parse, type-check, and dump AST
./dslc --run tests/ok_run_foo.dsl         # Execute
./dslc --pp-only tests/ok_pp_foo.dsl      # Preprocessor output only
./dslc --dump-tokens tests/foo.dsl        # Token stream
./dslc --dump-ast tests/foo.dsl           # AST dump
```

## Architecture

The compiler is a sequential pipeline: **Preprocessor → Lexer → Parser → TypeChecker → Interpreter**

All source is under [src/](src/):

| Module | Files | Role |
|--------|-------|------|
| CLI | [main.cpp](src/main.cpp) | Parses flags (`--run`, `--pp-only`, `--dump-tokens`, `--dump-ast`, `--debug`), wires pipeline |
| Preprocessor | [preprocess.h](src/preprocess.h) / [preprocess.cpp](src/preprocess.cpp) | Expands `%define`/`%set`/`%if`/`%elif`/`%else`/`%endif` and `${VAR}` substitutions before lexing |
| Lexer | [lexer.h](src/lexer.h) / [lexer.cpp](src/lexer.cpp) | Converts preprocessed text to token stream |
| Parser | [parser.h](src/parser.h) / [parser.cpp](src/parser.cpp) | Recursive-descent parser; produces AST; uses 1-token lookahead for assignment vs expression disambiguation |
| AST | [ast.h](src/ast.h) / [ast.cpp](src/ast.cpp) | Node types for `Expr` and `Stmt`; supports `.dump()` (text) and `.dump_json()` output |
| TypeChecker | [typecheck.h](src/typecheck.h) / [typecheck.cpp](src/typecheck.cpp) | Static type checker; validates variable types, function argument types, break placement; runs after parsing, before execution |
| Interpreter | [interp.h](src/interp.h) / [interp.cpp](src/interp.cpp) | Tree-walking executor; loop guard (100,000 iterations max); short-circuit `&&`/`||`; supports `break` |

## Language Overview

- **Types**: `int64_t` integers (decimal, `0x…` hex, `0o…` octal), byte strings, string literals
- **Keywords**: `loop`, `if`, `else`, `while`, `for`, `break`
- **Built-ins**: `rand_int(lo,hi)`, `rand_bytes(n)`, `sleep(ms)`, `len(x)`, `crc32(data)`, `crc16(data)`, `byte_at(data,idx)`, `hexdump(data)`, `printf(fmt,...)`, `print(...)`
- **Member methods**: `udp.send(payload,port?)`, `udp.recv(max_len,timeout_ms?,port?)`, `udp.ready()`
- **Preprocessor**: `%define NAME VALUE` (string macros), `%set VAR expr` (numeric), conditional blocks

## Tests

Tests live in [tests/](tests/) with naming conventions:
- `ok_*.dsl` — valid DSL; compared against `*.ast.txt` (AST dump)
- `bad_*.dsl` — expected parse/type-check failures (exit 3)
- `ok_pp_*.dsl` — preprocessor tests; compared against `*.out.dsl`
- `ok_run_*.dsl` — runtime tests; compared against `*.out.txt`
- `bad_run_*.dsl` — expected runtime failures (exit 4)

Exit codes: `0` success, `2` file error, `3` parse/lex/preprocess/type error, `4` runtime error.
