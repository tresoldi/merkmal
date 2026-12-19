// The distance matrices of the committed web/merkmal.js and web/merkmal.wasm,
// which score through mk_segment_distance_matrix, against the pairwise
// comparison of the same build: every cell is the pair's distance and
// coverage, an unreadable segment is null in its row and column, and a pair
// the system refuses to score (two tones of a valued system) is null.
//
// Needs only Node: the module is the deployed build, so no emcc.
//
// Usage: node tests/wasm/matrix_test.cjs

"use strict";

const path = require("node:path");

const root = path.join(__dirname, "..", "..");
const createMerkmal = require(path.join(root, "web", "merkmal.js"));

async function main() {
  const mk = await createMerkmal();
  const call = (name, types, ...args) => {
    const ptr = mk.ccall(name, "number", types, args);
    const json = mk.UTF8ToString(ptr);
    mk.ccall("merkmal_free", null, ["number"], [ptr]);
    return JSON.parse(json);
  };
  const systems = call("merkmal_list_systems", [], []).systems.map((s) => (typeof s === "string" ? s : s.name));
  const s7 = ["string", "string", "string", "string", "string", "string", "string"];
  let failures = 0;
  let cells = 0;
  const fail = (message) => {
    console.error(message);
    failures++;
  };

  const cases = [
    ["descriptive", ["p", "b", "ai", "tʃʰ", "@@@", "a³³"], "", "half", "", ""],
    ["distinctive", ["p", "b", "a", "ts"], "flat", "", "", ""],
    ["phoible", ["˥", "˩", "p", "a"], "", "", "skip", ""],
  ];
  for (const [system, segments, weights, missing, unknown, inapplicable] of cases) {
    if (!systems.includes(system)) continue;
    const m = call(
      "merkmal_distance_matrix_ex",
      ["string", "string", "string", "string", "string", "string"],
      system, segments.join(","), weights, missing, unknown, inapplicable,
    );
    if (!m.ok) {
      fail(`${system}: matrix failed: ${JSON.stringify(m)}`);
      continue;
    }
    for (let i = 0; i < segments.length; i++) {
      for (let j = 0; j < segments.length; j++) {
        const pair = call("merkmal_segment_compare", s7, system, segments[i], segments[j], weights, missing, unknown, inapplicable);
        const expected = pair.ok ? [pair.distance, pair.coverage] : [null, null];
        const got = [m.matrix[i][j], m.coverage[i][j]];
        cells++;
        if (got[0] !== expected[0] || got[1] !== expected[1]) {
          fail(`${system} ${segments[i]}/${segments[j]}: matrix ${got}, pair ${expected}`);
        }
      }
      const readable = call("merkmal_grapheme_features", ["string", "string"], system, segments[i]).ok;
      if (m.recognized[i] !== readable) {
        fail(`${system} ${segments[i]}: recognized ${m.recognized[i]}, features ok ${readable}`);
      }
    }
  }
  const simple = call("merkmal_distance_matrix", ["string", "string"], "descriptive", "p, b, t");
  const pb = call("merkmal_segment_distance", ["string", "string", "string"], "descriptive", "p", "b");
  if (!simple.ok || simple.matrix[0][1] !== pb.distance || simple.matrix[1][0] !== pb.distance) {
    fail(`simple matrix: ${JSON.stringify(simple)}`);
  }
  if (failures > 0) {
    console.error(`matrix: ${failures} failure(s) in ${cells} cells`);
    process.exit(1);
  }
  console.log(`matrix: ok (${cells} cells)`);
}

main().catch((error) => {
  console.error(error);
  process.exit(1);
});
