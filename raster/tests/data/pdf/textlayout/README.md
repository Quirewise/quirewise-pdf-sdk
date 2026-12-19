# Text-layout fixtures

Self-authored minimal PDFs used by `pdf_raster_text_layout_test.c`. No
third-party fonts or copyrighted content are included; fonts are referenced
by standard-14 name or described by the small generated font programs in the
PDF test corpus.

| Fixture | Provenance | Purpose |
| --- | --- | --- |
| `std14-helvetica-16.pdf` | generated standard-14 fixture | 15 glyphs + 2 spaces at 16 pt; fallback substitution |
| `std14-times-12.pdf` | generated standard-14 fixture | 8 glyphs + 1 space at 12 pt |
| `std14-symbol.pdf`, `std14-symbol-unmapped.pdf` | generated standard-14 fixture | Symbol coverage and one op with drawn + unmapped + no-glyph glyphs |
| `cjk-simplified.pdf`, `cjk-gaps.pdf` | generated CJK fixture | CJK fallback coverage and missing-glyph gaps inside one op |
| `std14-form-mixed.pdf` | generated standard-14 fixture | Page text plus two Form XObjects with different fonts |
| `std14-watermark-rotated.pdf` | generated standard-14 fixture | Rotated text run in the page margin |
| `empty.pdf`, `invisible.pdf`, `missing_font.pdf`, `base14.pdf`, `form.pdf` | layout fixtures | Empty page, Tr 3 invisible text, missing font, base-14, Form text |
| `vertical_defaults.pdf`, `vertical_rotated.pdf`, `vertical_columns.pdf`, `vertical_state.pdf`, `vertical_tj_mixed.pdf` | vertical-writing fixtures | Vertical writing (/DW2, /W2, multi-column, text state, mixed horizontal/vertical) and a /Rotate 90 page with /UserUnit 2 |
| `actualtext.pdf`, `arabic_rtl.pdf`, `hebrew_digits.pdf`, `devanagari.pdf`, `ligature_latin.pdf` | complex-text fixtures | ActualText semantic-only cluster, RTL/Hebrew/Devanagari coverage gaps, ligature cluster |
