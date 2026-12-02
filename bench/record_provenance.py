#!/usr/bin/env python3
"""Record or verify the cryptographic fingerprints of all built-in systems.

Usage:
    bench/record_provenance.py             # print table
    bench/record_provenance.py --record    # write bench/system_fingerprints.tsv
    bench/record_provenance.py --check     # fail if bench/system_fingerprints.tsv differs
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PROVENANCE_TSV = ROOT / "bench" / "system_fingerprints.tsv"


def build_table() -> str:
    import merkmal

    lines = [
        "\t".join(
            [
                "SYSTEM",
                "KIND",
                "MODEL_VERSION",
                "BEHAVIOR_VERSION",
                "UNICODE_VERSION",
                "SYSTEM_FINGERPRINT",
                "OPERATION_FINGERPRINT",
            ]
        )
    ]
    for name in merkmal.list_systems():
        sys_payload, sys_digest = merkmal.system_fingerprint(system=name)
        _, op_digest = merkmal.operation_fingerprint(system=name)
        fields: dict[str, str] = {}
        for line in sys_payload.splitlines():
            if "=" in line and not line.startswith("{"):
                k, v = line.split("=", 1)
                fields.setdefault(k, v)
            elif line.startswith("inventory_count="):
                break
        lines.append(
            "\t".join(
                [
                    name,
                    fields.get("system_kind", ""),
                    fields.get("model_version", ""),
                    fields.get("behavior_version", ""),
                    merkmal.UNICODE_VERSION,
                    sys_digest,
                    op_digest,
                ]
            )
        )
    return "\n".join(lines) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("--record", action="store_true", help="write bench/system_fingerprints.tsv")
    parser.add_argument(
        "--check", action="store_true", help="verify bench/system_fingerprints.tsv matches the build"
    )
    args = parser.parse_args()

    table = build_table()
    if args.record:
        PROVENANCE_TSV.write_text(table, encoding="utf-8")
        print(f"Wrote {PROVENANCE_TSV.relative_to(ROOT)}")
        return 0
    if args.check:
        if not PROVENANCE_TSV.exists():
            sys.exit(f"missing {PROVENANCE_TSV}; run --record")
        got = PROVENANCE_TSV.read_text(encoding="utf-8")
        if got != table:
            sys.exit(
                f"{PROVENANCE_TSV.relative_to(ROOT)} does not match current build; "
                "re-run bench/record_provenance.py --record if intentional"
            )
        print("OK: system_fingerprints.tsv matches current build")
        return 0
    sys.stdout.write(table)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
