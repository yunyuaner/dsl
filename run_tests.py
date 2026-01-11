#!/usr/bin/env python3
import difflib
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
BIN_CANDIDATES = [ROOT / "dslc", ROOT / "dslc.exe"]


def find_compiler():
    for cand in BIN_CANDIDATES:
        if cand.exists() and os.access(str(cand), os.X_OK):
            return cand
    return None


def read_text(path):
    return path.read_text(encoding="utf-8")


def write_text(path, data):
    path.write_text(data, encoding="utf-8")


def run_cmd(cmd):
    return subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)


def run_ok_tests(bin_path, test_dir):
    fail = False
    for dsl in sorted(test_dir.glob("ok_*.dsl")):
        if dsl.name.startswith("ok_run_") or dsl.name.startswith("ok_pp_"):
            continue
        base = dsl.stem
        expect = test_dir / f"{base}.ast.txt"
        got = test_dir / f"{base}.got.txt"

        print(f"[OK ] {base}")
        res = run_cmd([str(bin_path), str(dsl), "--dump-ast"])
        if res.returncode != 0:
            sys.stderr.write(res.stderr)
            print("  -> FAIL: compiler returned non-zero")
            fail = True
            continue

        write_text(got, res.stdout)
        if not expect.exists():
            print("  -> FAIL: missing expected file", expect)
            fail = True
            continue

        exp_text = read_text(expect)
        if res.stdout != exp_text:
            diff = difflib.unified_diff(
                exp_text.splitlines(keepends=True),
                res.stdout.splitlines(keepends=True),
                fromfile=str(expect),
                tofile=str(got),
            )
            sys.stdout.writelines(diff)
            print("  -> FAIL: diff mismatch")
            fail = True
        else:
            try:
                got.unlink()
            except OSError:
                pass
    return fail


def run_bad_tests(bin_path, test_dir):
    fail = False
    for dsl in sorted(test_dir.glob("bad_*.dsl")):
        if dsl.name.startswith("bad_run_") or dsl.name.startswith("bad_pp_"):
            continue
        base = dsl.stem
        print(f"[BAD] {base}")
        res = run_cmd([str(bin_path), str(dsl), "--dump-ast"])
        if res.returncode == 0:
            print("  -> FAIL: expected parse failure but succeeded")
            fail = True
        else:
            print("  -> PASS: failed as expected")
    return fail


def run_run_ok_tests(bin_path, test_dir):
    fail = False
    for dsl in sorted(test_dir.glob("ok_run_*.dsl")):
        base = dsl.stem
        expect = test_dir / f"{base}.out.txt"
        print(f"[RUN OK] {base}")
        res = run_cmd([str(bin_path), str(dsl), "--run"])
        if res.returncode != 0:
            sys.stderr.write(res.stderr)
            print("  -> FAIL: runtime returned non-zero")
            fail = True
            continue
        if not expect.exists():
            print("  -> FAIL: missing expected file", expect)
            fail = True
            continue
        exp_text = read_text(expect)
        if res.stdout != exp_text:
            diff = difflib.unified_diff(
                exp_text.splitlines(keepends=True),
                res.stdout.splitlines(keepends=True),
                fromfile=str(expect),
                tofile=f"{base}.got",
            )
            sys.stdout.writelines(diff)
            print("  -> FAIL: output mismatch")
            fail = True
    return fail


def run_pp_ok_tests(bin_path, test_dir):
    fail = False
    for dsl in sorted(test_dir.glob("ok_pp_*.dsl")):
        name = dsl.name
        if name.endswith(".got.dsl") or name.endswith(".out.dsl"):
            continue
        base = dsl.stem
        expect = test_dir / f"{base}.out.dsl"
        got = test_dir / f"{base}.got.dsl"
        print(f"[PP OK] {base}")
        res = run_cmd([str(bin_path), str(dsl), "--pp-only"])
        if res.returncode != 0:
            sys.stderr.write(res.stderr)
            print("  -> FAIL: preprocessor returned non-zero")
            fail = True
            continue
        if not expect.exists():
            print("  -> FAIL: missing expected file", expect)
            fail = True
            continue
        write_text(got, res.stdout)
        exp_text = read_text(expect)
        if res.stdout != exp_text:
            diff = difflib.unified_diff(
                exp_text.splitlines(keepends=True),
                res.stdout.splitlines(keepends=True),
                fromfile=str(expect),
                tofile=str(got),
            )
            sys.stdout.writelines(diff)
            print("  -> FAIL: pp mismatch")
            fail = True
        else:
            try:
                got.unlink()
            except OSError:
                pass
    return fail


def run_pp_bad_tests(bin_path, test_dir):
    fail = False
    for dsl in sorted(test_dir.glob("bad_pp_*.dsl")):
        base = dsl.stem
        print(f"[PP BAD] {base}")
        res = run_cmd([str(bin_path), str(dsl), "--pp-only"])
        if res.returncode == 0:
            print("  -> FAIL: expected pp failure but succeeded")
            fail = True
        else:
            print("  -> PASS: failed as expected")
    return fail


def run_run_bad_tests(bin_path, test_dir):
    fail = False
    for dsl in sorted(test_dir.glob("bad_run_*.dsl")):
        base = dsl.stem
        print(f"[RUN BAD] {base}")
        res = run_cmd([str(bin_path), str(dsl), "--run"])
        if res.returncode == 0:
            print("  -> FAIL: expected runtime failure but succeeded")
            fail = True
        else:
            print("  -> PASS: failed as expected")
    return fail


def main():
    bin_path = find_compiler()
    if not bin_path:
        print("[TEST] compiler not found (dslc or dslc.exe)", file=sys.stderr)
        return 1

    test_dir = ROOT / "tests"
    print(f"[TEST] Using compiler: {bin_path}")
    print()

    fail = False
    fail |= run_ok_tests(bin_path, test_dir)
    print()
    fail |= run_bad_tests(bin_path, test_dir)
    print()
    fail |= run_pp_ok_tests(bin_path, test_dir)
    print()
    fail |= run_pp_bad_tests(bin_path, test_dir)
    print()
    fail |= run_run_ok_tests(bin_path, test_dir)
    print()
    fail |= run_run_bad_tests(bin_path, test_dir)
    print()

    if fail:
        print("[TEST] FAILED")
        return 1
    print("[TEST] PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
