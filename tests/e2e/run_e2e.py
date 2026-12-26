#!/usr/bin/env python3
"""Test runner for Krust compiler E2E, diagnostics, LLVM IR, and example suites."""

import argparse
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path


def parse_directives(path: Path) -> dict[str, list[str]]:
    directives: dict[str, list[str]] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        m = re.match(r"^\s*//\s*([A-Z_]+):\s*(.*)$", line)
        if m:
            directives.setdefault(m.group(1), []).append(m.group(2))
    return directives


def run_cmd(args: list[str], cwd: Path | None = None, env: dict[str, str] | None = None) -> subprocess.CompletedProcess:
    return subprocess.run(args, cwd=cwd, env=env, capture_output=True, text=True, timeout=30)


def check_e2e_file(krustc: Path, path: Path, tmp: Path, opt_flag: str, root: Path) -> tuple[bool, str]:
    dirs = parse_directives(path)
    out_bin = tmp / (path.stem + opt_flag.replace("-", "_"))
    inputs = [str(path)]
    extra_flags: list[str] = []

    # Compile companion C helper if specified
    for c_rel in dirs.get("C_HELPER", []):
        c_src = path.parent / c_rel.strip()
        c_obj = tmp / (c_src.stem + ".o")
        r = run_cmd(["clang", "-c", "-O2", "-fPIC", str(c_src), "-o", str(c_obj)])
        if r.returncode != 0:
            return False, f"clang failed on {c_src}: {r.stderr}"
        inputs.append(str(c_obj))

    for flag in dirs.get("KRUST_FLAGS", []):
        extra_flags.extend(flag.split())

    cmd = [str(krustc), *inputs, opt_flag, *extra_flags, "-o", str(out_bin)]
    r = run_cmd(cmd, cwd=root)
    if r.returncode != 0:
        return False, f"krustc failed ({' '.join(cmd)}):\n{r.stderr}"

    run_res = run_cmd([str(out_bin)])
    expected_rc = int(dirs["EXPECT_EXIT"][0]) if "EXPECT_EXIT" in dirs else 0
    if run_res.returncode != expected_rc:
        return False, f"exit code mismatch: expected {expected_rc}, got {run_res.returncode}\nstdout={run_res.stdout}\nstderr={run_res.stderr}"

    if "EXPECT_STDOUT" in dirs:
        expected_out = "\n".join(dirs["EXPECT_STDOUT"]) + "\n"
        if run_res.stdout != expected_out:
            return False, f"stdout mismatch:\nexpected:\n{expected_out!r}\ngot:\n{run_res.stdout!r}"

    for substr in dirs.get("EXPECT_STDOUT_CONTAINS", []):
        if substr not in run_res.stdout:
            return False, f"stdout missing {substr!r}; got {run_res.stdout!r}"

    return True, "ok"


def run_suite_e2e(krustc: Path, root: Path) -> int:
    e2e_dir = root / "tests" / "e2e"
    tests = sorted(p for p in e2e_dir.glob("*.kr") if p.is_file())
    # Also include multi-file import test
    import_main = e2e_dir / "multi_file_import" / "main.kr"
    if import_main.exists():
        tests.append(import_main)

    passed = failed = 0
    with tempfile.TemporaryDirectory(prefix="krust_e2e_") as td:
        tmp = Path(td)
        for t in tests:
            for opt in ("-O0", "-O2"):
                ok, msg = check_e2e_file(krustc, t, tmp, opt, root)
                label = f"{t.relative_to(root)} [{opt}]"
                if ok:
                    print(f"[PASS] {label}")
                    passed += 1
                else:
                    print(f"[FAIL] {label}: {msg}")
                    failed += 1
    print(f"\nE2E summary: {passed} passed, {failed} failed.")
    return 0 if failed == 0 else 1


def run_suite_diagnostics(krustc: Path, root: Path) -> int:
    diag_dir = root / "tests" / "diagnostics"
    tests = sorted(diag_dir.glob("*.kr"))
    passed = failed = 0
    for t in tests:
        dirs = parse_directives(t)
        expect_warn = dirs.get("EXPECT_MODE", ["error"])[0] == "warning"
        # Tests for code generation diagnostics override the default front-end-only run.
        flags = dirs.get("KRUST_FLAGS", ["--emit=sema"])[0].split()
        cmd = [str(krustc), str(t), *flags]
        r = run_cmd(cmd)
        if not expect_warn and r.returncode == 0:
            print(f"[FAIL] {t.name}: expected compile error, but succeeded")
            failed += 1
            continue
        if expect_warn and r.returncode != 0:
            print(f"[FAIL] {t.name}: expected warning (exit 0), got exit {r.returncode}:\n{r.stderr}")
            failed += 1
            continue
        ok = True
        reason = ""
        for code in dirs.get("EXPECT_ERR", []):
            if code not in r.stderr:
                ok = False
                reason = f"missing diagnostic {code!r} in:\n{r.stderr}"
                break
        if ok:
            print(f"[PASS] {t.name}")
            passed += 1
        else:
            print(f"[FAIL] {t.name}: {reason}")
            failed += 1
    print(f"\nDiagnostics summary: {passed} passed, {failed} failed.")
    return 0 if failed == 0 else 1


def run_suite_llvm_ir(krustc: Path, root: Path) -> int:
    ir_dir = root / "tests" / "llvm_ir"
    tests = sorted(ir_dir.glob("*.kr"))
    passed = failed = 0
    for t in tests:
        dirs = parse_directives(t)
        flags = dirs.get("KRUST_FLAGS", ["-O0"])[0].split()
        r = run_cmd([str(krustc), str(t), "--emit=llvm-ir", *flags])
        if r.returncode != 0:
            print(f"[FAIL] {t.name}: krustc failed:\n{r.stderr}")
            failed += 1
            continue
        ok = True
        reason = ""
        for pat in dirs.get("CHECK", []):
            if pat not in r.stdout:
                ok = False
                reason = f"IR missing {pat!r}\n--- IR ---\n{r.stdout}"
                break
        for pat in dirs.get("CHECK_NOT", []):
            if pat in r.stdout:
                ok = False
                reason = f"IR unexpectedly contained {pat!r}"
                break
        if ok:
            print(f"[PASS] {t.name}")
            passed += 1
        else:
            print(f"[FAIL] {t.name}: {reason}")
            failed += 1
    print(f"\nLLVM IR summary: {passed} passed, {failed} failed.")
    return 0 if failed == 0 else 1


def run_suite_examples(krustc: Path, root: Path) -> int:
    ex_dir = root / "examples"
    tests = sorted(ex_dir.glob("*.kr"))
    passed = failed = 0
    with tempfile.TemporaryDirectory(prefix="krust_ex_") as td:
        tmp = Path(td)
        for t in tests:
            out_bin = tmp / t.stem
            r = run_cmd([str(krustc), str(t), "-O2", "-o", str(out_bin)])
            if r.returncode != 0:
                print(f"[FAIL] {t.name}: build failed:\n{r.stderr}")
                failed += 1
                continue
            run_args = [str(out_bin)]
            run_env = None
            if t.stem in ("snake", "tetris", "pong", "breakout"):
                run_args.extend(["--frames", "8"])
                run_env = os.environ.copy()
                run_env["SDL_VIDEODRIVER"] = "dummy"
            rr = run_cmd(run_args, env=run_env)
            if rr.returncode != 0:
                print(f"[FAIL] {t.name}: exited with {rr.returncode}\n{rr.stdout}\n{rr.stderr}")
                failed += 1
            else:
                print(f"[PASS] {t.name} -> {rr.stdout.strip()!r}")
                passed += 1
    print(f"\nExamples summary: {passed} passed, {failed} failed.")
    return 0 if failed == 0 else 1


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--krustc", required=True)
    ap.add_argument("--root", required=True)
    ap.add_argument("--suite", choices=["e2e", "diagnostics", "llvm_ir", "examples"], required=True)
    args = ap.parse_args()
    krustc = Path(args.krustc)
    root = Path(args.root)
    if args.suite == "e2e":
        return run_suite_e2e(krustc, root)
    if args.suite == "diagnostics":
        return run_suite_diagnostics(krustc, root)
    if args.suite == "llvm_ir":
        return run_suite_llvm_ir(krustc, root)
    return run_suite_examples(krustc, root)


if __name__ == "__main__":
    sys.exit(main())
