"""The `merkmal` command line."""

from __future__ import annotations

import merkmal
import pytest
from conftest import requires_full_data, requires_native
from merkmal.cli import main

pytestmark = requires_native


@requires_full_data
def test_cli_uses_native_wrapper(capsys: pytest.CaptureFixture[str]) -> None:
    assert main(["systems"]) == 0
    output = capsys.readouterr().out.splitlines()
    assert "descriptive" in output

    assert main(["--system", "phoible", "features", "bʰ"]) == 0
    output = capsys.readouterr().out.splitlines()
    assert "spreadGlottis=+" in output


@pytest.mark.parametrize(
    ("argv", "expected"),
    [
        (["features", "not-ipa"], "unknown grapheme"),
        (["--system", "nope", "features", "p"], "unknown system"),
        (["distance", "p", "xyz"], "unknown grapheme"),
        pytest.param(
            ["--system", "phoible", "features", "³³"], "unsupported", marks=requires_full_data
        ),
    ],
)
def test_cli_reports_user_mistakes_without_a_traceback(
    argv: list[str], expected: str, capsys: pytest.CaptureFixture[str]
) -> None:
    """A user's mistake is reported on stderr with exit status 1, no traceback.

    The wrapper raises KeyError, ValueError and NotImplementedError, none of
    which derives from merkmal.NativeError, so the handler has to catch each.
    """
    assert main(argv) == 1
    captured = capsys.readouterr()
    assert captured.out == ""
    assert captured.err.startswith("error: ")
    assert expected in captured.err
    # KeyError renders its argument with repr(), which would wrap the message,
    # quotes around the offending input included, in double quotes.
    assert '"' not in captured.err and not captured.err.startswith("error: '")


def test_cli_machine_modes_are_a_stable_contract(capsys: pytest.CaptureFixture[str]) -> None:
    """--json, --jsonl and --tsv are what scripts may rely on (python/README.md)."""
    import json

    # JSON: one object, naming the system actually used even when defaulted.
    assert main(["--json", "features", "p"]) == 0
    result = json.loads(capsys.readouterr().out)
    assert result["system"] == merkmal.DEFAULT_SYSTEM
    assert result["grapheme"] == "p"
    assert result["features"] == sorted(merkmal.get_features("p"))

    # The mode may also follow the subcommand.
    assert main(["features", "p", "--json"]) == 0
    assert json.loads(capsys.readouterr().out) == result

    # JSONL: one record per line.
    assert main(["segment", "tʃa", "--jsonl"]) == 0
    lines = capsys.readouterr().out.splitlines()
    assert [json.loads(line) for line in lines] == [
        {"index": i, "segment": s} for i, s in enumerate(merkmal.segment_ipa("tʃa"))
    ]

    # TSV: a header, then rows; distance carries coverage and comparability.
    assert main(["--tsv", "distance", "ai", "au"]) == 0
    header, row = capsys.readouterr().out.splitlines()
    assert header.split("\t") == ["system", "a", "b", "distance", "coverage", "comparability"]
    fields = row.split("\t")
    assert float(fields[3]) == merkmal.distance("ai", "au")
    assert 0.0 < float(fields[4]) <= 1.0 and fields[5] == "ok"

    # A tab or newline in a value is escaped, so it cannot add a column or row.
    assert main(["--tsv", "normalize", "a\tb\nc"]) == 0
    header, row = capsys.readouterr().out.splitlines()
    assert row.split("\t")[0] == "a\\tb\\nc"

    # A failure writes nothing to stdout, in every mode.
    for mode in ("--json", "--jsonl", "--tsv"):
        assert main([mode, "features", "not-ipa"]) == 1
        captured = capsys.readouterr()
        assert captured.out == ""
        assert captured.err.startswith("error: ")


def test_cli_diagnose_fingerprint_node_weights_and_stdin(
    capsys: pytest.CaptureFixture[str], monkeypatch: pytest.MonkeyPatch
) -> None:
    import io
    import json

    # --node-weights works before or after distance and is recorded when given.
    assert main(["--json", "distance", "a¹", "a⁵", "--node-weights", "ignore-tone"]) == 0
    weighted = json.loads(capsys.readouterr().out)
    assert weighted["node_weights"] == "ignore-tone"
    assert weighted["distance"] == 0.0
    with pytest.raises(SystemExit) as raised:
        main(["--node-weights", "flat", "features", "p"])
    assert raised.value.code == 2

    # diagnose handles valid and invalid graphemes without failing exit status.
    assert main(["--json", "diagnose", "pʰ", "pʰ̳zz"]) == 0
    diagnosed = json.loads(capsys.readouterr().out)
    assert [row["ok"] for row in diagnosed["diagnoses"]] == [True, False]
    assert diagnosed["diagnoses"][1]["valid_prefix"] == "pʰ"

    # diagnose and segment read from piped stdin when '-' or omitted.
    monkeypatch.setattr("sys.stdin", io.StringIO("p\n<?>"))
    assert main(["--jsonl", "diagnose"]) == 0
    rows = [json.loads(line) for line in capsys.readouterr().out.splitlines()]
    assert [row["status"] for row in rows] == ["ok", "source markup, not a sound"]

    monkeypatch.setattr("sys.stdin", io.StringIO("tʃa\n"))
    assert main(["--system", "descriptive", "--json", "segment", "-"]) == 0
    seg = json.loads(capsys.readouterr().out)
    assert seg["segments"] == ["tʃ", "a"]

    # fingerprint prints system or operation provenance.
    assert main(["--json", "--system", "descriptive", "fingerprint"]) == 0
    fp = json.loads(capsys.readouterr().out)
    assert fp["sha256"] == merkmal.system_fingerprint(system="descriptive")[1]
    assert main(["--json", "fingerprint", "-w", "flat"]) == 0
    op_fp = json.loads(capsys.readouterr().out)
    assert op_fp["node_weights"] == "flat"
    assert op_fp["sha256"] == merkmal.operation_fingerprint(node_weights="flat")[1]
    assert main(["fingerprint", "-w", "no-such-preset"]) == 1
    assert capsys.readouterr().out == ""

    # The modes are exclusive.
    with pytest.raises(SystemExit):
        main(["--json", "--tsv", "systems"])
    capsys.readouterr()


def test_cli_segment_and_normalize_honour_the_system_option(
    capsys: pytest.CaptureFixture[str],
) -> None:
    assert main(["segment", "tʃʰa"]) == 0
    assert capsys.readouterr().out.split() == ["t", "ʃʰ", "a"]
    assert main(["--system", "distinctive", "segment", "tʃʰa"]) == 0
    assert capsys.readouterr().out.split() == ["tʃʰ", "a"]
    with pytest.raises(SystemExit) as raised:
        main(["--system", "phoible", "normalize", "a"])
    assert raised.value.code == 2


def test_cli_version(capsys: pytest.CaptureFixture[str]) -> None:
    """--version names the package and the C library it runs, which agree."""
    with pytest.raises(SystemExit) as stop:
        main(["--version"])
    assert stop.value.code == 0
    out = capsys.readouterr().out.strip()
    assert out.startswith(f"merkmal {merkmal.__version__} ")
    assert f"C library {merkmal._native.LIBRARY_VERSION}" in out
    assert merkmal.__version__ == merkmal._native.LIBRARY_VERSION
