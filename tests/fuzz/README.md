# Fuzzing

Three harnesses, one per boundary that consumes caller-supplied text. Each
calls the core directly, so none of them needs a CLI, a file, or process state.

| harness | entry points |
|---|---|
| `fuzz_model_text` | `mki_parse_model_text_n` — the runtime-model parser |
| `fuzz_segment` | `mk_tokenize_ipa`, `mk_tokenize_ipa_merged`, `mk_normalize_grapheme`, `mk_split_tone` |
| `fuzz_resolve` | `mk_system_is_segment`, `mk_system_grapheme_features`, `mk_system_segment_distance`, `mk_system_tokenize_ipa`, `mk_segment_new`, `mk_segment_distance`, `mk_system_distance_matrix`, against every built-in system |

## Running

libFuzzer, so Clang:

```sh
CC=clang cmake -S . -B build/fuzz \
  -DCMAKE_BUILD_TYPE=Debug \
  -DMERKMAL_USE_UTF8PROC=OFF \
  -DMERKMAL_BUILD_TESTS=OFF \
  -DMERKMAL_BUILD_FUZZERS=ON
cmake --build build/fuzz

./build/fuzz/fuzz_segment tests/fuzz/corpus/segment -max_total_time=300
```

The harnesses are built with `-fsanitize=fuzzer,address,undefined`, so a
finding is reported rather than silently tolerated.

CI runs each for 60 seconds, which checks that the harnesses still build and
that the seed corpus survives. It is not a campaign; run those by hand.

Normalization is compiled in and is the same code in every build, so there is
no second Unicode profile to fuzz. When changing it, also run the `unicode`
ctest with `libutf8proc` installed: it compares every code point and 400,000
generated mark sequences against utf8proc.

## Corpus

The corpora started from real transcriptions (graphemes from the golden
fixtures, tie-barred affricates, clicks, tone-marked syllables, and two small
runtime models) and are kept minimal: only inputs that reach coverage no other
input does. Add a seed whenever a new construction becomes reachable, and
after a campaign merge its findings back with libFuzzer's `-merge=1`, which
keeps the corpus minimal:

```sh
mkdir merged
./build/fuzz/fuzz_segment -merge=1 merged tests/fuzz/corpus/segment new-findings/
rm -r tests/fuzz/corpus/segment && mv merged tests/fuzz/corpus/segment
```

`fuzz_model_text` takes the bytes as they are, with no terminator appended, so
the corpus can hold inputs containing embedded NUL — which the parser must
refuse rather than truncate at.

## Crashes

A crashing input belongs in `tests/c/test_malformed.c` as a case, so it is
replayed by `ctest` forever after rather than only by whoever runs the fuzzer.
That file copies each input into a heap buffer sized exactly to its bytes, so
a read past the terminator is a heap overflow AddressSanitizer can see; the
same bytes in a string literal would run into adjacent rodata and pass.
