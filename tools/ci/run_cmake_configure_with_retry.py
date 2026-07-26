#!/usr/bin/env python3
"""Run CMake configure with bounded retries for transient vcpkg download failures."""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import time
from collections import deque
from collections.abc import Sequence


_VCPKG_DOWNLOAD_CONTEXT = (
    "vcpkg_download_distfile",
    "vcpkg_from_gitlab",
    "reached maximum number of attempts",
    "download failed, halting portfile",
)

_TRANSIENT_NETWORK_MARKERS = (
    "could not resolve host",
    "failed to connect",
    "connection refused",
    "connection reset by peer",
    "connection timed out",
    "operation timed out",
    "network is unreachable",
    "temporary failure in name resolution",
    "tls connect error",
    "unexpected eof",
    "curl: (6)",
    "curl: (7)",
    "curl: (28)",
    "curl: (35)",
    "curl: (52)",
    "curl: (55)",
    "curl: (56)",
)

_TRANSIENT_HTTP_STATUS = re.compile(
    r"(?:curl operation failed|http[^\n]*|response[^\n]*)"
    r"(?:status|response|error|code)[^\n]{0,40}\b(?:408|429|5[0-9]{2})\b",
    re.IGNORECASE,
)


def is_transient_vcpkg_download_failure(output: str) -> bool:
    """Return true only for recognized transient network failures in vcpkg downloads."""

    lowered = output.lower()
    if not any(marker in lowered for marker in _VCPKG_DOWNLOAD_CONTEXT):
        return False

    if any(marker in lowered for marker in _TRANSIENT_NETWORK_MARKERS):
        return True

    return _TRANSIENT_HTTP_STATUS.search(output) is not None


def run_command(command: Sequence[str]) -> tuple[int, str]:
    """Run a command with live output and retain a bounded diagnostic tail."""

    output_tail: deque[str] = deque(maxlen=4000)
    process = subprocess.Popen(
        list(command),
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    if process.stdout is None:
        raise RuntimeError("subprocess output pipe was not created")

    for line in process.stdout:
        print(line, end="", flush=True)
        output_tail.append(line)

    return process.wait(), "".join(output_tail)


def _parse_arguments(argv: Sequence[str] | None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--max-attempts", type=int, default=2)
    parser.add_argument("--initial-delay-seconds", type=float, default=30.0)
    parser.add_argument("--backoff-multiplier", type=float, default=2.0)
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args(argv)

    if args.max_attempts < 1:
        parser.error("--max-attempts must be at least 1")
    if args.initial_delay_seconds < 0:
        parser.error("--initial-delay-seconds must be non-negative")
    if args.backoff_multiplier < 1:
        parser.error("--backoff-multiplier must be at least 1")

    if args.command and args.command[0] == "--":
        args.command = args.command[1:]
    if not args.command:
        parser.error("a command must be provided after --")

    return args


def main(argv: Sequence[str] | None = None) -> int:
    args = _parse_arguments(argv)
    delay_seconds = args.initial_delay_seconds

    for attempt in range(1, args.max_attempts + 1):
        print(
            f"Configure attempt {attempt}/{args.max_attempts}: {' '.join(args.command)}",
            flush=True,
        )
        return_code, output = run_command(args.command)
        if return_code == 0:
            return 0

        if not is_transient_vcpkg_download_failure(output):
            print(
                "Configure failed with a non-transient or unrecognized error; not retrying.",
                flush=True,
            )
            return return_code

        if attempt == args.max_attempts:
            print(
                "Configure exhausted its bounded transient-network retry budget.",
                flush=True,
            )
            return return_code

        print(
            "Recognized a transient vcpkg download failure; "
            f"retrying in {delay_seconds:g} seconds on the same runner.",
            flush=True,
        )
        time.sleep(delay_seconds)
        delay_seconds *= args.backoff_multiplier

    raise AssertionError("configure retry loop exited unexpectedly")


if __name__ == "__main__":
    raise SystemExit(main())
