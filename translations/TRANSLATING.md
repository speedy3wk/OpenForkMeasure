# Translating the report catalogs

`report_<language>.ts` (context `report`) and `profile_<language>.ts` (context
`profile`) hold the texts of the measurement report and of the built-in
assessment profiles. The source language is English. Fill in every
`<translation type="unfinished"></translation>`: write the text and remove the
`type` attribute. Languages: `nl` (Netherlands, Belgium-Flanders), `fr`
(France), `it` (Italy), `sv` (Sweden), `es` (Argentina, Chile), `pt` (Brazil).

## Rules

- **Domain.** The texts belong to sound level measurement, noise at work and
  event noise limits. Use the established technical language of acoustics.
- **Unchanged symbols and units.** Keep `Leq`, `LAeq`, `LCeq`, `LCpeak`,
  `LAFmax`, `TWA`, `dB`, `dB(A)`, `dB(C)`, `SPL`, `Fast`, `Slow`, `Hz`, `kHz`,
  `s`, `min`, `h` and all other symbols, subscripts, frequency weightings, time
  weightings and unit abbreviations exactly as in the source.
- **Norms and quantities.** Use the official legal or standard term of the
  target country (title of the law, regulation, directive or standard, name of
  the authority, name of the quantity such as exposure value or action level)
  as published in the official language version. Keep identifiers such as
  `29 CFR 1910.95`, `NIOSH 98-126` or `2003/10/EC` unchanged. If the country
  has no official term, translate literally and keep the original in brackets.
- **Address.** Use the formal address of the language (`u`, `vous`, `Lei`,
  `usted`, `o senhor`/`a senhora`; Swedish: impersonal or `ni`). Prefer the
  impersonal or imperative wording that is customary in technical documents.
- **Placeholders.** Keep `%1`…`%9` and `%n` exactly; each placeholder of the
  source appears in the translation, and the order may change.
- **HTML and markup.** Keep every HTML tag (`<b>`, `</b>`, `<br>`, …) and
  entity of the source, with the same attributes.
- **Whitespace.** Leading and trailing spaces and line breaks equal those of
  the source. The number of line breaks is the same.
- **Sentence by sentence.** One source message gives one translation; do not
  merge, split, shorten or extend messages and do not add explanations.
- **Punctuation and numbers.** Use the quotation marks, spacing before
  punctuation and decimal separator of the language. The program formats
  numbers itself; digits written in a text stay as they are.
- **Same term, same translation.** Translate a recurring term identically in
  both catalogs.
- **No commentary.** Output only the translation, no notes or alternatives.

## Check

```sh
python3 scripts/check-translation-catalog.py translations/report_fr.ts translations/profile_fr.ts
```

The script lists empty or unfinished translations and differences in
placeholders, HTML tags, whitespace and line breaks, and exits with a non-zero
status if it finds one. A language is built into the application when both of
its catalogs have no empty or unfinished message.
