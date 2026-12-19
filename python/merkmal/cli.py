"""The ``merkmal`` command-line interface (python/README.md, Command line)."""

from __future__ import annotations

import argparse
import json
import os
import sys
from typing import Any

import merkmal

_EXIT_OK = 0
_EXIT_USAGE = 1

# The exceptions that report a mistake in the input, printed by _print_error
# rather than as a traceback. The package raises Python's own types for these
# (KeyError for an unknown system, ValueError for an unknown grapheme), and
# NativeError, which is not a base class of any of them, for the remaining
# statuses, so all of them must be listed.
_USER_ERRORS = (ValueError, KeyError, NotImplementedError, merkmal.NativeError)


# Output modes. The human output (the default) may change between releases;
# --json, --jsonl and --tsv are the stable, documented contract for scripts
# (python/README.md, Command line).
_FORMATS = ("json", "jsonl", "tsv")


def _add_format_options(parser: argparse.ArgumentParser, default: Any) -> None:
    """Add the mutually exclusive output modes, before or after a subcommand."""
    group = parser.add_mutually_exclusive_group()
    for name in _FORMATS:
        group.add_argument(
            f"--{name}",
            dest="format",
            action="store_const",
            const=name,
            default=default,
            help=f"machine-readable {name.upper()} output (stable)",
        )


def _add_node_weights_option(parser: argparse.ArgumentParser, default: Any) -> None:
    parser.add_argument(
        "-w",
        "--node-weights",
        dest="node_weights",
        default=default,
        help="geometry weight preset name (for distance and fingerprint)",
    )


def _build_parser() -> argparse.ArgumentParser:
    """Create the parser: global options, then one subcommand."""
    parser = argparse.ArgumentParser(prog="merkmal")
    parser.add_argument(
        "--version",
        action="version",
        version=(
            f"merkmal {merkmal.__version__} (C library {merkmal._native.LIBRARY_VERSION}, "
            f"data profile {merkmal.DATA_PROFILE}, Unicode {merkmal.UNICODE_VERSION})"
        ),
    )
    parser.add_argument(
        "-s",
        "--system",
        default=None,
        help=f"feature system name; defaults to {merkmal.DEFAULT_SYSTEM}",
    )
    _add_node_weights_option(parser, default=None)
    _add_format_options(parser, default=None)
    sub = parser.add_subparsers(dest="command", required=True)

    systems_cmd = sub.add_parser("systems", help="list built-in feature systems")
    _add_format_options(systems_cmd, default=argparse.SUPPRESS)

    features_cmd = sub.add_parser("features", help="print features for one grapheme")
    features_cmd.add_argument("grapheme")
    _add_format_options(features_cmd, default=argparse.SUPPRESS)

    diagnose_cmd = sub.add_parser(
        "diagnose",
        help="diagnose one or more graphemes (or read lines from stdin when '-' or piped)",
    )
    diagnose_cmd.add_argument("graphemes", nargs="*")
    _add_format_options(diagnose_cmd, default=argparse.SUPPRESS)

    distance_cmd = sub.add_parser("distance", help="print segment distance")
    distance_cmd.add_argument("a")
    distance_cmd.add_argument("b")
    _add_node_weights_option(distance_cmd, default=argparse.SUPPRESS)
    _add_format_options(distance_cmd, default=argparse.SUPPRESS)

    normalize_cmd = sub.add_parser(
        "normalize", help="normalize one grapheme (independent of the system)"
    )
    normalize_cmd.add_argument("grapheme")
    _add_format_options(normalize_cmd, default=argparse.SUPPRESS)

    segment_cmd = sub.add_parser(
        "segment",
        help=(
            "segment IPA text (or stdin when '-' or piped): "
            "by base character, or as --system reads it"
        ),
    )
    segment_cmd.add_argument("text", nargs="?", default=None)
    _add_format_options(segment_cmd, default=argparse.SUPPRESS)

    fingerprint_cmd = sub.add_parser(
        "fingerprint",
        help="print the semantic fingerprint (or operation fingerprint with --node-weights)",
    )
    _add_node_weights_option(fingerprint_cmd, default=argparse.SUPPRESS)
    _add_format_options(fingerprint_cmd, default=argparse.SUPPRESS)

    return parser


def _print_error(exc: Exception) -> int:
    """Print a user-facing error and return the command-line failure code."""
    # KeyError renders its argument with repr(), which would wrap a message
    # written for a person in quotes.
    message = exc.args[0] if isinstance(exc, KeyError) and exc.args else exc
    print(f"error: {message}", file=sys.stderr)
    return _EXIT_USAGE


def _tsv_field(value: object) -> str:
    """One TSV field. Backslash, tab and newline are escaped as \\, \\t and
    \\n so that a value can never add a column or a row."""
    text = repr(value) if isinstance(value, float) else str(value)
    return text.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n")


def _emit(fmt: str, result: dict[str, Any], records: list[dict[str, Any]]) -> None:
    """Write `result` as one JSON object, or `records` as JSONL or TSV."""
    if fmt == "json":
        print(json.dumps(result, ensure_ascii=False))
    elif fmt == "jsonl":
        for record in records:
            print(json.dumps(record, ensure_ascii=False))
    else:
        columns = list(records[0]) if records else []
        print("\t".join(columns))
        for record in records:
            print("\t".join(_tsv_field(record[column]) for column in columns))


def _run(args: argparse.Namespace) -> tuple[list[str], dict[str, Any], list[dict[str, Any]]]:
    """Compute one command: human lines, the JSON result, the JSONL/TSV records."""
    system = args.system or merkmal.DEFAULT_SYSTEM
    if args.command == "systems":
        names = list(merkmal.list_systems())
        return names, {"systems": names}, [{"system": name} for name in names]
    if args.command == "features":
        features = sorted(merkmal.get_features(args.grapheme, system=system))
        result = {"system": system, "grapheme": args.grapheme, "features": features}
        records = [{"grapheme": args.grapheme, "feature": f} for f in features]
        return features, result, records
    if args.command == "diagnose":
        targets = (
            [line for line in sys.stdin.read().splitlines() if line]
            if not args.graphemes or args.graphemes == ["-"]
            else list(args.graphemes)
        )
        records = []
        lines = []
        for grapheme in targets:
            diag = merkmal.diagnose(grapheme, system=system)
            records.append(
                {
                    "system": system,
                    "grapheme": grapheme,
                    "ok": diag.ok,
                    "status": diag.status,
                    "valid_prefix": diag.valid_prefix,
                    "offset": diag.offset,
                    "offending": diag.offending,
                }
            )
            if diag.ok:
                lines.append(f"{grapheme}\tok")
            else:
                lines.append(
                    f"{grapheme}\t{diag.status}"
                    f"\tvalid_prefix={diag.valid_prefix!r}"
                    f"\toffending={diag.offending!r}"
                )
        return lines, {"system": system, "diagnoses": records}, records
    if args.command == "distance":
        comparison = merkmal.distance_with_coverage(
            args.a, args.b, system=system, node_weights=args.node_weights
        )
        record: dict[str, Any] = {"system": system}
        if args.node_weights is not None:
            record["node_weights"] = args.node_weights
        record.update(
            {
                "a": args.a,
                "b": args.b,
                "distance": comparison.distance,
                "coverage": comparison.coverage,
                "comparability": comparison.comparability,
            }
        )
        return [str(comparison.distance)], record, [record]
    if args.command == "normalize":
        normalized = merkmal.normalize(args.grapheme)
        record = {"input": args.grapheme, "normalized": normalized}
        return [normalized], record, [record]
    if args.command == "fingerprint":
        if args.node_weights is None:
            payload, digest = merkmal.system_fingerprint(system=system)
            record = {"system": system, "sha256": digest, "payload": payload}
        else:
            payload, digest = merkmal.operation_fingerprint(
                system=system, node_weights=args.node_weights
            )
            record = {
                "system": system,
                "node_weights": args.node_weights,
                "sha256": digest,
                "payload": payload,
            }
        return [*payload.splitlines(), f"sha256={digest}"], record, [record]
    text = (
        sys.stdin.read().rstrip("\r\n")
        if args.text is None or args.text == "-"
        else args.text
    )
    # Orthographic segmentation needs no system; with --system the text is cut
    # as that system reads it, so the option is never silently ignored.
    if args.system is None:
        segments = list(merkmal.segment_ipa(text))
        result = {"text": text, "segments": segments}
    else:
        segments = list(merkmal.system_segment_ipa(text, system=args.system))
        result = {"system": args.system, "text": text, "segments": segments}
    records = [{"index": i, "segment": segment} for i, segment in enumerate(segments)]
    return segments, result, records


def main(argv: list[str] | None = None) -> int:
    """Run the command line given by ``argv`` (default ``sys.argv[1:]``).

    Returns the exit status: 0 on success, 1 when the input is rejected (the
    message goes to stderr). argparse exits with status 2 on a usage error.
    """
    parser = _build_parser()
    args = parser.parse_args(argv)
    if args.command == "normalize" and args.system is not None:
        parser.error("normalize does not depend on a system; drop --system")
    if args.node_weights is not None and args.command not in ("distance", "fingerprint"):
        parser.error("--node-weights applies only to distance and fingerprint")
    if args.command == "diagnose" and not args.graphemes and sys.stdin.isatty():
        parser.error("diagnose requires at least one grapheme or piped standard input")
    if args.command == "segment" and args.text is None and sys.stdin.isatty():
        parser.error("segment requires text or piped standard input")

    try:
        # Computed in full before anything is written, so a failure leaves
        # stdout empty rather than half a document.
        lines, result, records = _run(args)
    except _USER_ERRORS as exc:
        return _print_error(exc)

    try:
        if args.format is None:
            for line in lines:
                print(line)
        else:
            _emit(args.format, result, records)
        sys.stdout.flush()
    except BrokenPipeError:
        # The reader stopped early (`| head`). Point stdout at nothing so that
        # the interpreter's own flush at exit does not raise again.
        devnull = os.open(os.devnull, os.O_WRONLY)
        os.dup2(devnull, sys.stdout.fileno())
        return _EXIT_OK
    return _EXIT_OK


if __name__ == "__main__":
    raise SystemExit(main())
