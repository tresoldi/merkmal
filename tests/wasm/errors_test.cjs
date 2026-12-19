// Error details of the committed web/merkmal.js and web/merkmal.wasm: a
// failure names what failed, in the words of the Python and R bindings (the
// grapheme and its argument, the unknown system or preset with the valid
// ones, the column or cell of bundle text), and bundle text tolerates
// blanks and refuses a column given twice.
//
// Needs only Node: the module is the deployed build, so no emcc.
//
// Usage: node tests/wasm/errors_test.cjs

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
  const s2 = ["string", "string"];
  const s3 = ["string", "string", "string"];
  const s4 = ["string", "string", "string", "string"];
  const s7 = ["string", "string", "string", "string", "string", "string", "string"];
  let failures = 0;
  let checks = 0;
  const expect = (result, error, detail, label) => {
    checks++;
    if (result.ok !== false || result.error !== error || result.detail !== detail) {
      failures++;
      console.error(`FAIL: ${label}: ${JSON.stringify(result)}`);
    }
  };

  expect(call("merkmal_segment_distance", s3, "descriptive", "p", "xx%"),
    "unknown grapheme", "unknown grapheme 'xx%' (second argument)", "distance, second");
  expect(call("merkmal_segment_compare", s7, "descriptive", "<?>", "p", "", "", "", ""),
    "source markup, not a sound", "source markup, not a sound: '<?>' (first argument)", "compare, first");
  const systems = call("merkmal_list_systems", []).systems.map((s) => s.name).join(", ");
  expect(call("merkmal_segment_distance", s3, "nope", "p", "b"),
    "unknown system", `unknown system 'nope'; valid systems: ${systems}`, "system");
  const presets = call("merkmal_weight_presets", []).presets.join(", ");
  expect(call("merkmal_segment_compare", s7, "descriptive", "p", "b", "nope", "", "", ""),
    "invalid argument", `unknown weight preset 'nope'; valid presets: ${presets}`, "preset");
  expect(call("merkmal_segment_compare", s7, "descriptive", "p", "b", "", "skip", "", ""),
    "invalid argument",
    "unknown missing-value policy 'skip'; valid policies: system, joint, half, full", "missing");
  expect(call("merkmal_bundle_compare", s4, "descriptive", "voice=+", "", "nope"),
    "invalid argument", `unknown weight preset 'nope'; valid presets: ${presets}`, "bundle preset");
  expect(call("merkmal_bundle_parse", s2, "descriptive", "voice=+;voice=-"),
    "parse error", "column 'voice' given twice", "twice");
  expect(call("merkmal_matching", ["string", "string", "number"], "descriptive", "voiced=+", 0),
    "feature label unknown to the geometry", "unknown column 'voiced'", "unknown column");
  expect(call("merkmal_bundle_parse", s2, "descriptive", "nasal=-"),
    "parse error",
    "cell nasal='-' does not parse; nasal is privative: its segments have it (+) or lack it (0), " +
      "and '-' is not one of its values",
    "privative");

  checks++;
  const spaced = call("merkmal_matching", ["string", "string", "number"], "descriptive", " vocoid = - ; voice=- ", 0);
  const plain = call("merkmal_matching", ["string", "string", "number"], "descriptive", "vocoid=-;voice=-", 0);
  if (!spaced.ok || JSON.stringify(spaced.graphemes) !== JSON.stringify(plain.graphemes)) {
    failures++;
    console.error(`FAIL: blanks: ${JSON.stringify(spaced).slice(0, 200)}`);
  }

  if (failures > 0) {
    console.error(`errors: ${failures} of ${checks} checks failed`);
    process.exit(1);
  }
  console.log(`errors: ok (${checks} checks)`);
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
