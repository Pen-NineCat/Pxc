<!-- SPDX-License-Identifier: Apache-2.0 -->
<!-- Copyright(c) 2026-Present Pen-NineCat(PenNineCat) -->
<!-- https://github.com/Pen-NineCat -->

# The Book Site

This directory is `Pxc` book-render tools. It is rendered with [mdBook](https://rust-lang.github.io/mdBook/) and
styled after the [Rust Reference](https://doc.rust-lang.org/reference/): a collapsible sidebar
(numbering is switched off here), rule identifiers in the left margin of the text column,
admonitions drawn as type-coloured rounded boxes, and tables drawn as three-line tables.

## Building

Requires **mdBook 0.5 or newer** (0.5 changed the preprocessor protocol) and Python 3:

```shell
# Live preview, rebuilds on save: http://localhost:3000
mdbook serve

# Build into book/ only (that directory is not committed)
mdbook build
```

Install mdBook once:

```shell
cargo install mdbook --locked
```

## Layout

```
BookRenderer/
├─ book.toml          # mdBook config: CSS, preprocessor, fold depth
├─ theme/
│  ├─ pxc.css         # the only stylesheet in the book
│  ├─ rule-fit.js     # swaps rule labels that do not fit for [*]
│  └─ cjk-search.js   # takes over the search index so Chinese is searchable
└─ tools/pxc_spec.py  # preprocessor: rule IDs / admonitions / rule refs / language switch

../Docs/Book/         # the book sources; book.toml's `src`
├─ SUMMARY.md         # table of contents: one tree per book, each with 中文 / English
└─ Reference/         # one book; further books are siblings of it
   ├─ zh/             # Chinese (source edition)
   └─ en/             # English (translation)
```

`book/` holds the build output and is excluded in `.gitignore`.

## Page format

Neither needs a notation of its own: the appearance lives in `theme/pxc.css`, and the prose is plain
Markdown.

**Fonts**: the prose uses the system UI stack (Segoe UI on Windows, SF on macOS) and code uses a
monospace stack (`SF Mono` → `JetBrains Mono` → `Fira Code` → `Consolas` → `Liberation Mono` …)
instead of mdBook's bundled Open Sans and Source Code Pro; both stacks live in §0 of
`theme/pxc.css`. The split is not cosmetic: in a proportional face `>` is centred on the cap height,
0.094 em above the `-` that sits on the x-height (1.5 px at 16 px), so `->` looks like it floats; a
monospace face puts both glyphs on one axis with a fixed advance, which is what `->`, `::` and
space-aligned comments are drawn for.

**Code**, inline and fenced, is set in the monospace face at **body size** — the size is not
reduced. A fenced block is separated from the prose by its light fill, while blocks and inline code
inside admonitions and tables get an outline instead of a fill (a translucent fill over a coloured
box looks dirty).

## Search

mdBook builds the search index at **build time**, and its tokenizer only knows whitespace and
punctuation: a whole run of Chinese becomes one token and is then dropped by the trimmer. Barely any
token in the index contains Chinese (when this was written: 30 sections, 695 tokens, of which 2
contain Chinese — the same leftover embedded in English text), so 「存储期」 finds nothing in
「元数据存储期」.

`theme/cjk-search.js` patches this in the browser. The searcher touches the index through one call,
`elasticlunr.Index.load(index).search(term, options)`, so the script swaps `Index.load` for its own
implementation and works from the raw text kept in the index (`documentStore.docs`: title / body /
breadcrumbs). **No mdBook change, no build artefact change, no build-time dependency.**

- Chinese is split into **adjacent two-character terms** (a one-character query stays one character);
  English is split into whole words. Every term has to appear in the same section for it to match
  (matching `[output.html.search] use-boolean-and = true`).
- Scores are weighted per field — title 4, breadcrumbs and body 1 — and results in the language of
  the current page are doubled. The two editions are paired, so without that doubling a Chinese page
  would show the English copy first for a query like `ReflectState`.
- The teaser is the 24 / 80 characters around the hit: the searcher's teaser counts **spaces**, and a
  Chinese section is a single "word", so an untrimmed body would print in full on every result line.

Known limits:

- No match highlighting inside the teaser (the body is escaped by the searcher before it is rendered,
  so an `<em>` cannot be injected); the `?highlight=` marking on the page itself is unaffected.
- No typo tolerance: it matches literally, unlike fzf's out-of-order matching.
- A `?search=` deep link has a millisecond-scale race on first load: that one run may still use
  mdBook's own index; a reload fixes it.
- To drop the behaviour, remove `cjk-search.js` from `additional-js`.

## Not implemented: grammar blocks and railroad diagrams

The Rust Reference renders a `grammar` fence as two things: a **grammar block** (literals in rounded
chips, non-terminals coloured) and **railroad diagrams** generated from the same BNF, toggled by the
"Show syntax diagrams" button. Neither is implemented here — Pxc has no formal grammar artefact yet,
so an ordinary code fence is enough:

````markdown
```ebnf
Expression -> ExpressionWithoutBlock | ExpressionWithBlock
```
````

Adding that appearance later means styling in `theme/pxc.css` plus a fence branch in
`tools/pxc_spec.py`; the prose would not change.

## Bilingual conventions

- Chinese is the source edition and English is the translation; chapter order, rule identifiers and
  admonition kinds must correspond one to one.
- A chapter path splits into **book / language / rest**: everything before the language directory is
  the book root. `Reference/zh/storage.md` is book `Reference`, language `zh`, rest `storage.md`.
- Pages are paired across the two language trees of the same book, by that rest
  (`Reference/zh/storage.md` ↔ `Reference/en/storage.md`); a successful pair shows the
  「中文 / English」 switch in the top-right corner of the page, so a new chapter needs a sibling file
  in both trees. Pairing never crosses books.
- Rule identifiers are unique **within a book**, not across the shelf: two books may each have a
  `storage.kinds`, and a rule reference always resolves inside the book that contains it.
- If one edition lacks a rule identifier that the other has, the preprocessor reports it in one
  summary line on stderr.

## License

- Site code and configuration (`book.toml`, `theme/`, `tools/`, this file): **Apache-2.0**, see
  `LICENSE.txt` at the repository root
- Specification text (Markdown under `src/`): **[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)**
- Third-party works and attribution: [THIRD-PARTY-NOTICES.md (English)](THIRD-PARTY-NOTICES.en.md)
  next to these sources, its [Chinese counterpart](THIRD-PARTY-NOTICES.md), or the copy at the
  repository root ([THIRD-PARTY-NOTICES.md](../../THIRD-PARTY-NOTICES.md)); the three must stay
  identical
