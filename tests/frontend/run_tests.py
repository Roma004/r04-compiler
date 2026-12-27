#!/usr/bin/env python3
"""Black-box test runner for the C-like language compiler.

The compiler is treated as a black box: only its process exit code is
observed to decide pass/fail.  Compiler stdout and stderr are captured
and, when a test fails (FAIL, TIMEOUT, or CRASH), printed in full below
the failing test's report line.

Directory contract (relative to --tests-dir):

    pass/semantic/  parse-only: 0,  full: 0
    fail/semantic/  parse-only: 0,  full: != 0
    fail/syntax/    parse-only: != 0
    pass/syntax/    parse-only: 0  (full mode not asserted)
    pass/compile/   the compiler generates a target program, that program is
                    built, run, and must print the same text as the C reference
                    implementation of the same algorithm

A test from pass/compile/ is checked against a C program that implements the
same algorithm, taken from

    <--reference-dir>/<kind>/<category>/<name>.c

i.e. the path of the test file relative to --tests-dir with the ".c"
extension instead of ".r04" and the --tests-dir part replaced by
--reference-dir (which defaults to the "reference" directory next to
--tests-dir).  The language has no i/o of its own, so a program prints its
result through the `printf` of the standard library (included as
"stdlib/printf.r04"), which reaches the target with the `#syscall` macro; the
compiler is given `--r04-include` so that this include resolves.  The reference
program prints the same text with the C `printf`.  The two programs are compared
on their standard output and on the status they terminate with.

Mode semantics:

    full     runs every directory above.
    syntax   runs only pass/syntax and fail/syntax (parse-only invocation).
             Both semantic directories and pass/compile are skipped.
    compile  runs only pass/compile.

Skipped files are not reported per-file unless --filter was given; they
are still counted in the summary.

Usage:
    python3 run_tests.py --compiler PATH [--mode {syntax,compile,full}]
                         [--timeout N] [--filter REGEX] [--tests-dir DIR]
                         [--reference-dir DIR] [--cxx PATH] [--cc PATH]
                         [--vm-include DIR] [--vm-linker-script FILE]
                         [--r04-include DIR]
"""

import argparse
import os
import re
import signal
import subprocess
import sys
import tempfile

PARSE_ONLY = "--syntax"

EXIT_OK = 0
EXIT_TEST_FAILURE = 1
EXIT_CONFIG_ERROR = 2

VALID_LAYOUTS = {
    ("pass", "semantic"),
    ("pass", "syntax"),
    ("pass", "compile"),
    ("fail", "semantic"),
    ("fail", "syntax"),
}

# Layout that is not checked by running the compiler alone.
PROGRAM_LAYOUT = ("pass", "compile")

# Flags the generated target program is built with. They mirror the ones
# lib/vm/vm_program.cmake passes to the programs of the virtual machine: a
# program carries the interpreter of the machine, so it is optimized for size
# and stripped.
TARGET_BUILD_FLAGS = [
    "-std=gnu++20",
    "-Os",
    "-ffunction-sections",
    "-fdata-sections",
    "-Wl,--gc-sections",
    "-Wl,-z,noseparate-code",
    "-Wl,--build-id=none",
    "-s",
]

# Flags the C reference implementation of a program is built with.
REFERENCE_BUILD_FLAGS = ["-std=c11"]

PROJECT_ROOT = os.path.dirname(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
)


def build_arg_parser():
    parser = argparse.ArgumentParser(
        prog="run_tests.py",
        description="Run the black-box compiler test suite.",
    )
    parser.add_argument(
        "--compiler",
        required=True,
        help="path to the compiler executable",
    )
    parser.add_argument(
        "--mode",
        choices=("syntax", "compile", "full"),
        default="full",
        help="which expectations to verify (default: full)",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=10.0,
        help="per-invocation timeout in seconds (default: 10)",
    )
    parser.add_argument(
        "--filter",
        default=None,
        help="only run test files whose path matches this regex",
    )
    parser.add_argument(
        "--tests-dir",
        default="tests/frontend/inputs",
        help="root directory of the test corpus (default: tests/frontend/inputs)",
    )
    parser.add_argument(
        "--reference-dir",
        default=None,
        help="root of the C reference implementations "
        "(default: <tests-dir>/../reference)",
    )
    parser.add_argument(
        "--cxx",
        default=os.environ.get("CXX") or "c++",
        help="C++ compiler used to build the generated programs (default: $CXX or c++)",
    )
    parser.add_argument(
        "--cc",
        default=os.environ.get("CC") or "cc",
        help="C compiler used to build the reference programs (default: $CC or cc)",
    )
    parser.add_argument(
        "--vm-include",
        default=os.path.join(PROJECT_ROOT, "lib", "vm", "include"),
        help="include directory of the vm64_16 runtime",
    )
    parser.add_argument(
        "--vm-linker-script",
        default=os.path.join(PROJECT_ROOT, "lib", "vm", "linker", "linker.ld"),
        help="linker script of the vm64_16 runtime",
    )
    parser.add_argument(
        "--r04-include",
        default=os.path.join(PROJECT_ROOT, "lib", "r04", "include"),
        help="include directory of the r04 standard library",
    )
    parser.add_argument(
        "--optimize",
        action="store_true",
        help="wether to use optimizations",
    )
    return parser


def is_executable(path):
    return os.path.isfile(path) and os.access(path, os.X_OK)


def classify(parts):
    """Return (kind, category) for a relative path, or None if not a test."""
    if len(parts) < 3:
        return None
    key = (parts[0], parts[1])
    if key in VALID_LAYOUTS:
        return key
    return None


def invocations_for(mode, kind, category, compiler, source):
    """Return a list of (label, argv, expect_failure) or None to skip."""
    if (kind, category) == PROGRAM_LAYOUT:
        # these need a target program to be built and run, see program_test
        return None

    parse_cmd = [compiler, PARSE_ONLY, source]
    full_cmd = [compiler, source]

    if (kind, category) == ("pass", "semantic"):
        if mode == "syntax":
            return None
        return [
            ("parse-only", parse_cmd, False),
            ("full", full_cmd, False),
        ]

    if (kind, category) == ("fail", "semantic"):
        if mode == "syntax":
            return None
        return [
            ("parse-only", parse_cmd, False),
            ("full", full_cmd, True),
        ]

    if (kind, category) == ("fail", "syntax"):
        # In full mode, only the parse-only invocation is required.
        return [("parse-only", parse_cmd, True)]

    if (kind, category) == ("pass", "syntax"):
        # The full run is intentionally not asserted for these files.
        return [("parse-only", parse_cmd, False)]

    return None


def signal_name(signum):
    try:
        return signal.Signals(signum).name
    except ValueError:
        return "SIG{}".format(signum)


def format_timeout(value):
    seconds = float(value)
    if seconds.is_integer():
        return str(int(seconds))
    return str(seconds)


def decode_output(value):
    """Normalize captured subprocess output to a string."""
    if value is None:
        return ""
    if isinstance(value, bytes):
        return value.decode("utf-8", errors="replace")
    return value


def run_invocation(cmd, timeout, cwd):
    """Run one compiler invocation.

    Returns (kind, payload, stdout, stderr):
        ("done", returncode, stdout, stderr)
        ("timeout", None, partial_stdout, partial_stderr)
        ("error", message, "", "")
    """
    try:
        proc = subprocess.run(
            cmd,
            cwd=cwd,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            timeout=timeout,
        )
    except subprocess.TimeoutExpired as exc:
        return (
            "timeout",
            None,
            decode_output(getattr(exc, "stdout", None)),
            decode_output(getattr(exc, "stderr", None)),
        )
    except OSError as exc:
        return "error", str(exc), "", ""
    except Exception as exc:  # pragma: no cover - defensive
        return "error", "{}: {}".format(type(exc).__name__, exc), "", ""
    return (
        "done",
        proc.returncode,
        decode_output(proc.stdout),
        decode_output(proc.stderr),
    )


def run_stage(label, cmd, workdir, timeout):
    """Run one build step of a program test, which has to succeed.

    Returns (failure, blocks): `failure` is None when the step succeeded and
    a ready to return (status, details, suffix, blocks) tuple otherwise.
    """
    outcome, payload, out, err = run_invocation(cmd, timeout, workdir)
    blocks = [(label, out, err)]
    if outcome == "timeout":
        return (
            "TIMEOUT",
            [],
            "  ({}, >{}s)".format(label, format_timeout(timeout)),
            blocks,
        ), blocks
    if outcome == "error":
        return (
            "FAIL",
            ["{}: could not run: {}".format(label, payload)],
            "",
            blocks,
        ), blocks
    if payload < 0:
        return (
            "CRASH",
            [],
            "  ({}, signal {})".format(label, signal_name(-payload)),
            blocks,
        ), blocks
    if payload != 0:
        return (
            "FAIL",
            ["{}: exited with {}".format(label, payload)],
            "",
            blocks,
        ), blocks
    return None, blocks


def run_program(label, cmd, workdir, timeout):
    """Run a program that reports its result on the standard output.

    Returns (status, output, failure, blocks). Any exit status, including a
    non-zero one, is a result; only a signal, a timeout or a failure to start
    is an error.
    """
    outcome, payload, out, err = run_invocation(cmd, timeout, workdir)
    blocks = [(label, out, err)]
    if outcome == "timeout":
        return (
            None,
            out,
            (
                "TIMEOUT",
                [],
                "  ({}, >{}s)".format(label, format_timeout(timeout)),
                blocks,
            ),
            blocks,
        )
    if outcome == "error":
        return (
            None,
            out,
            ("FAIL", ["{}: could not run: {}".format(label, payload)], "", blocks),
            blocks,
        )
    if payload < 0:
        return (
            None,
            out,
            (
                "CRASH",
                [],
                "  ({}, signal {})".format(label, signal_name(-payload)),
                blocks,
            ),
            blocks,
        )
    return payload, out, None, blocks


def describe_output(label, text):
    """Report program output so that a difference in whitespace stays visible."""
    lines = ["{} ({} bytes):".format(label, len(text))]
    for line in text.split("\n"):
        lines.append("  " + repr(line))
    return lines


def reference_source(source, options):
    """Path of the C reference implementation of a test program."""
    rel = os.path.relpath(source, options["tests_dir"])
    name = os.path.splitext(rel)[0] + ".c"
    return os.path.normpath(os.path.join(options["reference_dir"], name))


def program_test(compiler, source, options, timeout):
    """Generate a target program, build it and compare it with its reference.

    The generated program and the C reference implementation of the same
    algorithm are both run; they pass the test when they print the same text and
    terminate with the same status.

    Returns (status, details, status_suffix, output_blocks), the same shape
    as run_test.
    """
    reference = reference_source(source, options)
    if not os.path.isfile(reference):
        return "FAIL", ["missing C reference: {}".format(reference)], "", []

    captured = []
    try:
        with tempfile.TemporaryDirectory(prefix="r04-program-") as workdir:
            target = os.path.join(workdir, "target.cpp")
            program = os.path.join(workdir, "program")
            reference_program = os.path.join(workdir, "reference")

            stages = [
                (
                    "generate",
                    [
                        compiler,
                        "--target",
                        "-I",
                        options["r04_include"],
                        "--optimize" if options["optimize"] else "", 
                        source,
                        "-o",
                        target,
                    ],
                ),
                (
                    "build",
                    [
                        options["cxx"],
                        *TARGET_BUILD_FLAGS,
                        "-I",
                        options["vm_include"],
                        target,
                        "-Wl,-T,{}".format(options["vm_linker_script"]),
                        "-o",
                        program,
                    ],
                ),
                (
                    "reference",
                    [
                        options["cc"],
                        *REFERENCE_BUILD_FLAGS,
                        reference,
                        "-o",
                        reference_program,
                    ],
                ),
            ]
            for label, cmd in stages:
                failure, blocks = run_stage(label, cmd, workdir, timeout)
                captured += blocks
                if failure is not None:
                    return failure

            expected_status, expected_output, failure, blocks = run_program(
                "reference run", [reference_program], workdir, timeout
            )
            captured += blocks
            if failure is not None:
                return failure

            actual_status, actual_output, failure, blocks = run_program(
                "run", [program], workdir, timeout
            )
            captured += blocks
            if failure is not None:
                return failure
    except Exception as exc:  # pragma: no cover - defensive
        return (
            "FAIL",
            ["unexpected error: {}: {}".format(type(exc).__name__, exc)],
            "",
            [],
        )

    if actual_output != expected_output:
        details = ["run: output differs"]
        details += describe_output("expected", expected_output)
        details += describe_output("actual", actual_output)
        return "FAIL", details, "", captured

    if actual_status != expected_status:
        return (
            "FAIL",
            [
                "run: expected status {}, got {}".format(
                    expected_status, actual_status
                )
            ],
            "",
            captured,
        )
    return "PASS", [], "", []


def run_test(mode, kind, category, compiler, source, timeout, options):
    """Run all invocations for one file.

    Returns (status, detail_lines, status_suffix, output_blocks), where
    output_blocks is a list of (label, stdout, stderr) captured from the
    invocation that caused the failure (empty on PASS/SKIP).
    """
    if (kind, category) == PROGRAM_LAYOUT:
        if mode == "syntax":
            return "SKIP", [], "  (syntax mode)", []
        return program_test(compiler, source, options, timeout)

    if mode == "compile":
        return "SKIP", [], "  (compile mode)", []

    specs = invocations_for(mode, kind, category, compiler, source)
    if specs is None:
        return "SKIP", [], "  (syntax mode)", []

    try:
        with tempfile.TemporaryDirectory(prefix="r04-test-") as workdir:
            for label, cmd, expect_failure in specs:
                outcome, payload, out, err = run_invocation(cmd, timeout, workdir)
                captured = [(label, out, err)]

                if outcome == "timeout":
                    return (
                        "TIMEOUT",
                        [],
                        "  ({}, >{}s)".format(label, format_timeout(timeout)),
                        captured,
                    )
                if outcome == "error":
                    return (
                        "FAIL",
                        ["{}: could not run compiler: {}".format(label, payload)],
                        "",
                        captured,
                    )

                returncode = payload
                if returncode < 0:
                    return (
                        "CRASH",
                        [],
                        "  ({}, signal {})".format(label, signal_name(-returncode)),
                        captured,
                    )

                if expect_failure:
                    ok = returncode != 0
                    expected = "!= 0"
                else:
                    ok = returncode == 0
                    expected = "0"

                if not ok:
                    return (
                        "FAIL",
                        ["{}: expected {}, got {}".format(label, expected, returncode)],
                        "",
                        captured,
                    )
    except Exception as exc:  # pragma: no cover - defensive
        return (
            "FAIL",
            ["unexpected error: {}: {}".format(type(exc).__name__, exc)],
            "",
            [],
        )

    return "PASS", [], "", []


def indent_lines(text, prefix="      "):
    return [prefix + line for line in text.splitlines()]


def print_captured_output(blocks):
    """Print full compiler stdout/stderr captured from a failing invocation."""
    for label, out, err in blocks:
        if not out and not err:
            continue
        print("      {} output:".format(label))
        if out:
            print("      --- stdout ---")
            for line in indent_lines(out):
                print(line)
        if err:
            print("      --- stderr ---")
            for line in indent_lines(err):
                print(line)


def main(argv=None):
    args = build_arg_parser().parse_args(argv)

    if args.timeout <= 0:
        print("error: --timeout must be a positive number", file=sys.stderr)
        return EXIT_CONFIG_ERROR

    compiler = os.path.abspath(os.path.expanduser(args.compiler))
    if not is_executable(compiler):
        print(
            "error: compiler is missing or not executable: {}".format(args.compiler),
            file=sys.stderr,
        )
        return EXIT_CONFIG_ERROR

    tests_dir = os.path.abspath(os.path.expanduser(args.tests_dir))
    if not os.path.isdir(tests_dir):
        print(
            "error: tests directory does not exist or is not a directory: {}".format(
                args.tests_dir
            ),
            file=sys.stderr,
        )
        return EXIT_CONFIG_ERROR

    if args.reference_dir is None:
        reference_dir = os.path.join(os.path.dirname(tests_dir), "reference")
    else:
        reference_dir = os.path.abspath(os.path.expanduser(args.reference_dir))

    options = {
        "tests_dir": tests_dir,
        "reference_dir": reference_dir,
        "cxx": args.cxx,
        "cc": args.cc,
        "vm_include": os.path.abspath(os.path.expanduser(args.vm_include)),
        "vm_linker_script": os.path.abspath(
            os.path.expanduser(args.vm_linker_script)
        ),
        "r04_include": os.path.abspath(os.path.expanduser(args.r04_include)),
        "optimize": args.optimize,
    }

    pattern = None
    if args.filter is not None:
        try:
            pattern = re.compile(args.filter)
        except re.error as exc:
            print("error: invalid --filter regex: {}".format(exc), file=sys.stderr)
            return EXIT_CONFIG_ERROR

    discovered = []
    for dirpath, dirnames, filenames in os.walk(tests_dir):
        dirnames.sort()
        for name in sorted(filenames):
            if name.endswith(".r04"):
                discovered.append(os.path.join(dirpath, name))
    discovered.sort()

    if not discovered:
        print(
            "error: no .r04 test files found under {}".format(args.tests_dir),
            file=sys.stderr,
        )
        return EXIT_CONFIG_ERROR

    counts = {"PASS": 0, "FAIL": 0, "SKIP": 0, "TIMEOUT": 0, "CRASH": 0}
    total = 0

    for source in discovered:
        rel = os.path.relpath(source, tests_dir)
        rel_parts = rel.split(os.sep)
        rel_posix = rel.replace(os.sep, "/")

        info = classify(rel_parts)
        if info is None:
            continue

        display = os.path.join(args.tests_dir, rel)
        if pattern is not None:
            display_posix = display.replace(os.sep, "/")
            if not (
                pattern.search(rel_posix) or pattern.search(display_posix)
            ):
                continue

        kind, category = info
        total += 1

        status, details, suffix, output_blocks = run_test(
            args.mode, kind, category, compiler, source, args.timeout, options
        )
        counts[status] += 1

        # Mode-based skips stay silent unless the user asked for a filter,
        # in which case showing them makes the selection transparent.
        if status == "SKIP" and args.filter is None:
            continue

        print(status + "  " + display + suffix)
        for line in details:
            print("      " + line)
        if status in ("FAIL", "TIMEOUT", "CRASH"):
            print_captured_output(output_blocks)
        sys.stdout.flush()

    print()
    print(
        "Total: {}   PASS: {}   FAIL: {}   SKIP: {}   TIMEOUT: {}   CRASH: {}".format(
            total,
            counts["PASS"],
            counts["FAIL"],
            counts["SKIP"],
            counts["TIMEOUT"],
            counts["CRASH"],
        )
    )
    print("Compiler: {}".format(compiler))
    print("Mode: {}".format(args.mode))
    print("Optimizations: {}".format("on" if args.optimize else "off"))

    if counts["FAIL"] or counts["TIMEOUT"] or counts["CRASH"]:
        return EXIT_TEST_FAILURE
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
