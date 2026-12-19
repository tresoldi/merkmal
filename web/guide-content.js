const GUIDE_STEPS = [
  {
    "title": "What merkmal provides",
    "content": "<p>merkmal maps IPA graphemes to phonological feature representations across seven built-in systems and computes segment distances, feature queries, reconstruction bounds, and inventory-relative natural classes. Everything runs locally in WebAssembly from the same C99 library used by the Python and R packages.</p><p>The top bar sets the active <strong>System</strong>, <strong>Weight preset</strong>, and <strong>Missing / Unknown / Inapplicable</strong> policies, and shows the live <strong>SHA-256 semantic fingerprint</strong> so you can record exact provenance for any result.</p>"
  },
  {
    "title": "Features, vectors, and reading traces",
    "content": "<p>The <strong>Features &amp; Reading</strong> tab resolves a grapheme and shows three things: its feature labels, its <strong>reading trace</strong> (<code>path</code>, normalized <code>read_as</code>, and every <code>encoding</code>, <code>alias</code>, <code>policy</code>, or <code>projection</code> step), and its fixed-width numeric vector (<code>+1</code> present, <code>−1</code> absent, <code>0</code> inapplicable, <code>?</code> unknown, <code>(0, 1]</code> ordered scales).</p><p>Toggle <em>Non-zero vector entries only</em> to keep the vector table compact, or inspect all columns. Refused tokens report the status, longest valid prefix, and offending character.</p>",
    "example": { "tab": "features", "inputs": { "feat-grapheme": "ʧ" } }
  },
  {
    "title": "Transparent comparison & cross-theory checks",
    "content": "<p>The <strong>Compare</strong> tab calls <code>mk_system_segment_compare</code> to show the distance alongside its exact <code>numerator / denominator</code>, dimension counts (<code>declared</code>, <code>either</code>, <code>both</code>, <code>compared</code>), <code>joint_specification</code>, and <code>coverage</code>.</p><p><strong>Coverage</strong> is always <code>dimensions_compared / dimensions_declared</code> in every system: in categorical systems an ordinary pair compares only the dimensions relevant to its major class (e.g. <code>7/65 = 10.8%</code> for <code>p</code> vs. <code>b</code> in <code>descriptive</code>), whereas valued systems skip dimensions unset on either side under the default policy.</p><p>Enable <em>Compare across all systems</em> and optionally enter a third segment <code>C</code> to test whether an ordering claim <code>d(A, B) &lt; d(A, C)</code> holds across all seven feature theories.</p>",
    "example": { "tab": "distance", "inputs": { "dist-a": "p", "dist-b": "b", "dist-c": "t" } }
  },
  {
    "title": "Tokenizer & wordlist audit",
    "content": "<p>The <strong>Tokenizer &amp; Audit</strong> tab accepts either a single IPA transcription or a multi-line wordlist. Click any token to inspect its features and reading trace, convert ASCII Chao digits (<code>0–5 → ⁰–⁵</code>), or send all recognized unique segments directly to the <strong>Matrix</strong> or <strong>Natural Classes</strong> tab.</p>",
    "example": { "tab": "tokenizer", "inputs": { "tok-input": "tʰoŋ⁵⁵\npʰaːtʃi\nkʷa <?>" } }
  },
  {
    "title": "Pairwise distance & coverage matrices",
    "content": "<p>The <strong>Matrix</strong> tab computes pairwise distances and coverages for up to 100 segments under the active system, weight preset, and missingness policies, with one-click <strong>TSV</strong> and <strong>CSV</strong> export for R, Python, or spreadsheets.</p>",
    "example": { "tab": "matrix", "inputs": { "mat-input": "p b m t d n k g ŋ" } }
  },
  {
    "title": "Feature queries & segment manipulation",
    "content": "<p>The <strong>Queries &amp; Edits</strong> tab implements inventory queries and symbolic segment operations: find all segments matching a feature specification (<code>matching</code>), edit cells on a segment (e.g. <code>/p/</code> with <code>voice=+</code> → <code>/b/</code>), and compute <code>shared_features</code> and a minimal distinguishing matrix (<code>minimal_matrix</code>: proven smallest for up to 40 segments, greedy beyond) for any set of segments. These are the C library's own functions, as in Python and R; an edited segment lists its compatible segments nearest the segment it was edited from.</p>",
    "example": { "tab": "queries", "inputs": { "q-bundle": "vocoid=-;voice=-;continuant=+", "q-edit-base": "p", "q-edit-cells": "voice=+", "q-set": "p b m" } }
  },
  {
    "title": "Partly known segments & reconstructions",
    "content": "<p>The <strong>Uncertain</strong> tab supports both ways of representing incomplete phonological knowledge: <strong>Abstract segments</strong> (feature bundles with <code>?</code>, <code>*</code>, alternatives <code>a|b</code>, or ranges <code>lo..hi</code>, bounded by exact Dinkelbach <code>[minimum, maximum]</code> intervals) and <strong>Candidate sets</strong> (explicit finite lists such as Bantu <code>/*N-/ = {m, n, ŋ}</code> or PIE <code>{d, tʼ}</code>).</p>",
    "example": { "tab": "uncertain", "inputs": { "unc-base-a": "ħ", "unc-spec-a": "voice=?;guttural_place=?", "unc-target": "a", "cand-a": "m n ŋ", "cand-b": "p" } }
  },
  {
    "title": "Inventory-relative natural classes",
    "content": "<p>The <strong>Natural Classes</strong> tab builds the formal-concept lattice of a finite inventory and computes Frisch, Pierrehumbert, and Broe (2004) natural-class similarity. Try switching between the 3-vowel <code>{i, u, a}</code> and 4-vowel <code>{i, u, a, e}</code> presets to see how adding <code>/e/</code> changes the similarity of <code>/i/</code> and <code>/u/</code>.</p>",
    "example": { "tab": "natural", "inputs": { "nc-input": "i u a e" } }
  }
];
