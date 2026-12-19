// The feature queries of the committed web/merkmal.js and web/merkmal.wasm
// against tests/golden/queries.tsv, the record the Python and R suites also
// replay: the three bindings return the same results from the same C calls.
//
// Needs only Node: the module is the deployed build, so no emcc.
//
// Usage: node tests/wasm/queries_test.cjs

"use strict";

const fs = require("node:fs");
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
  const lines = fs.readFileSync(path.join(root, "tests", "golden", "queries.tsv"), "utf8").split("\n");
  let failures = 0;
  let replayed = 0;
  for (const line of lines.slice(1)) {
    if (!line) continue;
    const [kind, system, input, argument, ...expected] = line.split("\t");
    if (!systems.includes(system)) continue;
    const graphemes = input.split(" ").join(",");
    let got;
    let r;
    if (kind === "matching") {
      r = call("merkmal_matching", ["string", "string", "number"], system, input, argument === "exact" ? 1 : 0);
      got = r.ok && [r.graphemes.join(" "), "", "", ""];
    } else if (kind === "ranked") {
      r = call("merkmal_bundle_matching", ["string", "string", "string"], system, input, argument.split(" ").join(","));
      got = r.ok && [r.graphemes.join(" "), "", "", ""];
    } else if (kind === "covering") {
      r = call("merkmal_bundle_covering", ["string", "string"], system, graphemes);
      got = r.ok && [r.text, "", "", ""];
    } else if (kind === "shared") {
      r = call("merkmal_shared_features", ["string", "string"], system, graphemes);
      got = r.ok && [r.shared.map(([k, v]) => k + "=" + v).join(";"), "", "", ""];
    } else {
      r = call("merkmal_minimal_matrix", ["string", "string"], system, graphemes);
      got = r.ok && [
        r.columns.join(" "),
        r.method,
        r.table.map((row) => row.join(",")).join(" "),
        r.indistinguishable.map((g) => g.join(" ")).join(";"),
      ];
    }
    if (!got || JSON.stringify(got) !== JSON.stringify(expected)) {
      failures++;
      if (failures <= 5) {
        console.error("FAIL: " + kind + " " + system + " " + input.slice(0, 80));
        console.error("  got      " + JSON.stringify(got || r).slice(0, 300));
        console.error("  expected " + JSON.stringify(expected).slice(0, 300));
      }
    }
    replayed++;
  }
  if (replayed < 70) {
    console.error("FAIL: only " + replayed + " rows replayed");
    failures++;
  }
  if (failures === 0) {
    console.log("queries: ok (" + replayed + " recorded rows)");
  }
  process.exit(failures === 0 ? 0 : 1);
}

main().catch((e) => {
  console.error(e);
  process.exit(1);
});
