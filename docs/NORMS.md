# Norms and regulations

Reference for every norm behind a measurement profile in
[`catalog.json`](../src/assessment/profiles/catalog.json), plus norms that were
researched but are not (yet) in the catalog. Each section states the values, how
they map to the application, and the sources to re-check. Add a section here
before adding a catalog entry, so a norm never has to be researched twice.

**Rules for this file**

- Only primary sources (law text, official standard page) count as verified.
  Summaries, AI answers and trade articles are leads, not evidence.
- Record the exact provision (article / annex), the value and the retrieval date.
- A norm is *Verified* only when every value in its section was read in the
  primary text. Otherwise it stays under [Unverified leads](#unverified-leads).
- Duties that are not measurements (hearing protection, notices, records,
  quiet zones) belong in the profile's `instructions` and `legalStatus`, not in
  rules.

| Norm | Kind | Status |
|---|---|---|
| [Germany - DIN 15905-5:2022-07](#germany---din-15905-52022-07) | audience | In catalog |
| [Austria, Vienna - Veranstaltungsgesetz](#austria-vienna---wiener-veranstaltungsgesetz-2020) | audience | In catalog |
| [USA - NIOSH REL](#usa---niosh-rel-98-126) | occupational | In catalog |
| [USA - OSHA 29 CFR 1910.95](#usa---osha-29-cfr-191095) | occupational | In catalog |
| [EU - Directive 2003/10/EC](#eu---directive-200310ec) | occupational | In catalog |
| [Brazil - NR-15 Anexos 1 and 2](#brazil---nr-15-anexos-1-and-2) | occupational | Verified, needs a new dose |
| [Chile - DS 594/1999 arts. 70-82](#chile---ds-5941999-arts-70-82) | occupational | In catalog |
| [Argentina - Res. MTEySS 295/2003, Annex V](#argentina---resolucion-mteyss-2952003-annex-v) | occupational | In catalog |
| [Unverified leads](#unverified-leads) | mixed | Not usable yet |

## Germany - DIN 15905-5:2022-07

Audience sound-level monitoring at the loudest audience position.

- Assessment level: LAeq over 30 minutes **99 dB(A)** (warning from 95 dB(A)).
- Peak: LCpeak **135 dB(C)**, independent of duration.
- Duties: notices where 85 dB(A) is expected; hearing protection offered above
  95 dB(A); continuous measurement and logging with calibration before and
  after.
- Status: technical standard, made binding through permit conditions and
  duty of care, not a statute.
- Catalog: rules `clock30mA` 99 / `lcpeakInterpolatedEstimateDb` 135.

Sources: [DIN media](https://www.dinmedia.de/de/norm/din-15905-5/352773526),
[LevelCheck manual](https://download.levelcheck.de/LCPro-Anleitung.pdf).
The standard text is paywalled; values are cross-checked with the manual.

## Austria, Vienna - Wiener Veranstaltungsgesetz 2020

Vienna state law only, not an Austria-wide limit.

- LAeq over 30 minutes **100 dB(A)**; LCeq over 30 minutes **118 dB(C)**.
- Free hearing protection with at least 15 dB attenuation above 93 dB(A) or
  111 dB(C) (section 23); warn visitors before and during the event.
- Lower limits can be set for events mainly for children under 12.
- Catalog: `clock30mA` 100 (warning 93), `clock30mC` 118 (warning 111).

Source: [RIS, section 23](https://www.ris.bka.gv.at/GeltendeFassung.wxe?Abfrage=LrW&Gesetzesnummer=20000607),
consolidated text retrieved 2026-11-03.

## USA - NIOSH REL (98-126)

- 85 dB(A) 8-hour TWA, exchange rate 3 dB, A-weighted Slow, 80 dB(A) threshold.
- TWA = 10 log10(D/100) + 85. Exposure should never exceed 140 dB(A) (not
  evaluated automatically).
- Recommendation of a federal research agency, not a regulation.
- Catalog: `twaDb` 85, dose limit 100 %.

Source: [Criteria Document 98-126](https://www.cdc.gov/niosh/docs/98-126/pdfs/CriteriaDoc_98-126.pdf).

## USA - OSHA 29 CFR 1910.95

- PEL **90 dB(A)** 8-hour TWA, exchange rate 5 dB, integrates 90-140 dB(A).
- Hearing conservation action level 85 dB(A) TWA, integrates 80-130 dB(A).
- Table G-16 ends at 115 dB(A) Slow; higher levels exceed the PEL regardless of
  dose. Impulse noise should not exceed 140 dB peak (not evaluated).
- TWA = 16.61 log10(D/100) + 90.
- Catalog: `osha-pel`, `osha-pel-ceiling` (LAS max 115), `osha-action-level`.

Source: [eCFR 1910.95](https://www.ecfr.gov/current/title-29/subtitle-B/chapter-XVII/part-1910/subpart-G/section-1910.95).

## EU - Directive 2003/10/EC

| Value | Daily LEX,8h | Peak |
|---|---|---|
| Lower action value | 80 dB(A) | 112 Pa (134.96 dB(C)) |
| Upper action value | 85 dB(A) | 140 Pa (136.90 dB(C)) |
| Exposure limit value | 87 dB(A) | 200 Pa (140 dB(C)) |

- Exposure limit values apply with hearing-protector attenuation; the
  application cannot assess them without attenuation data. Action values are
  compared to unattenuated levels.
- Implemented nationally (Germany: LärmVibrationsArbSchV).
- Catalog: `lex8hDb` and `lcpeakInterpolatedEstimateDb` rules, no invented
  dose.

Source: [EUR-Lex](https://eur-lex.europa.eu/eli/dir/2003/10/oj), Article 3.

## Brazil - NR-15 Anexos 1 and 2

Verified in the primary PDFs on 2026-11-21. Insalubrity limits of the labour
ministry (Portaria MTb 3.214/1978); the values derive from the ACGIH TLV of
1976 adapted to the Brazilian working week.

**Anexo 1, continuous or intermittent noise**

- Measured near the worker's ear, A-weighted, Slow.
- **85 dB(A) for 8 h**; exchange rate **5 dB** (90 dB 4 h, 95 dB 2 h, 100 dB
  1 h, 105 dB 30 min, 110 dB 15 min, 115 dB 7 min). Table:
  T = 8 h / 2^((L - 85) / 5).
- An intermediate level uses the permitted time of the next higher listed level.
- Several periods combine as the sum of C/T (exposure time over permitted
  time); a sum above 1 exceeds the limit.
- Exposure above **115 dB(A)** without adequate protection is not permitted and
  is "grave and imminent risk".
- Levels below 85 dB(A) are not listed and add no dose.

**Anexo 2, impact noise** (peaks shorter than 1 s, more than 1 s apart)

- Limit **130 dB linear** with the impact-response circuit, or **120 dB(C)**
  with the Fast circuit if no impact meter is available.
- "Grave and imminent risk" above 140 dB linear (impact) or 130 dB(C) Fast.
- Peak, Fast-C or impact-response maxima are not quantities the application
  measures, so these limits are not evaluated.

Not in the catalog yet: the dose needs criterion 85 dB, 8 h, exchange rate
5 dB, threshold 85 dB, factor 16.61, which none of the three integrators of the
shared archive (NIOSH, OSHA PEL, OSHA HCA) provides. A fourth integrator changes
the archive interval format. Then `twaDb` plus a `slowMaximumADb` ceiling of
115 dB(A).

Sources: [Anexo 1](https://www.gov.br/trabalho-e-emprego/pt-br/acesso-a-informacao/participacao-social/conselhos-e-orgaos-colegiados/comissao-tripartite-partitaria-permanente/arquivos/normas-regulamentadoras/nr-15-anexo-01.pdf),
[Anexo 2](https://www.gov.br/trabalho-e-emprego/pt-br/acesso-a-informacao/participacao-social/conselhos-e-orgaos-colegiados/comissao-tripartite-partitaria-permanente/arquivos/normas-regulamentadoras/nr-15-anexo-02.pdf),
[NR-15 page](https://www.gov.br/trabalho-e-emprego/pt-br/acesso-a-informacao/participacao-social/conselhos-e-orgaos-colegiados/comissao-tripartite-partitaria-permanente/normas-regulamentadora/normas-regulamentadoras-vigentes/norma-regulamentadora-no-15-nr-15).

## Chile - DS 594/1999 arts. 70-82

Ministry of Health regulation on sanitary and environmental conditions in
workplaces. Promulgated 1999-09-15, published 2000-04-29, not repealed;
consolidated text version 2026-01-16, verified 2026-11-21 from the BCN XML.

**Steady or fluctuating noise (arts. 73-77)**

- Leq in dB(A) Slow at the worker's ear, measured with an integrating sound
  level meter or dosimeter (IEC 651, IEC 804, ANSI S1.4).
- **85 dB(A) for 8 h**; exchange rate **3 dB** (table: 80 dB 24 h, 85 dB 8 h,
  88 dB 4 h, 91 dB 2 h, 94 dB 1 h, 97 dB 30 min, 100 dB 15 min, 115 dB about
  29 s).
- Several periods are combined as a dose D for all periods at or above
  **80 dB(A)**; D must not exceed 1 (100 %).
- No unprotected exposure above **115 dB(A)** Slow (continuous equivalent),
  whatever the work.
- Values apply without personal hearing protection (art. 82 covers protected
  exposure).

**Impulsive noise (arts. 78-81)**

- Measured as dB(C) peak. 95 dB(C) peak for 8 h with the same 3 dB halving
  table up to 140 dB(C) peak for about 1 s.
- Never above **140 dB(C) peak** without hearing protection.
- The 8-hour peak table is a time-dependent peak dose that the application does
  not compute; only the 140 dB(C) ceiling is checkable.

Catalog `chile-ds594-1999`: `twaDb` with criterion 85 dB, 8 h, 3 dB, threshold
80 dB (the NIOSH integrator) and `lcpeakInterpolatedEstimateDb` 140 dB(C). The
art. 77 ceiling is not a rule: it is worded as a continuous equivalent level,
and a Slow-maximum rule would be stricter than the law.

Source: [BCN Ley Chile, DS 594](https://www.bcn.cl/leychile/navegar?idNorma=167766)
(machine-readable text: `https://www.leychile.cl/Consulta/obtxml?opt=7&idNorma=167766`).

## Argentina - Resolución MTEySS 295/2003, Annex V

Verified in the infoleg text on 2026-11-21. The resolution of the labour
ministry (Buenos Aires, 2003-11-10, signed C. A. Tomada) replaces Annex V
(Acústica) of Decreto 351/79 with the ACGIH-based text. It is a ministry
resolution, not an SRT resolution.

- Continuous or intermittent noise: sound level meter with A-weighting and
  Slow response, or a dosimeter.
- **85 dBA for 8 h** as the dose criterion with exchange rate **3 dB**. The
  limit is exceeded when the dose is above 100 %; with an integrating meter
  when the mean level exceeds the table values (Table 1).
- Several periods combine as the sum of C/T above 1; all exposures at or above
  **80 dBA** enter the calculation.
- Impulse or impact noise: measured between 80 and 140 dBA; no unprotected
  exposure above **140 dB C-weighted peak**. An unweighted peak below 140 dB may
  stand in when no C peak is measurable.
- No separate Slow-maximum ceiling is stated.

Catalog `argentina-res295-2003`: `twaDb` with criterion 85 dB, 8 h, 3 dB,
threshold 80 dB (the NIOSH integrator) and `lcpeakInterpolatedEstimateDb`
140 dB(C).

Source: [Infoleg, Res. 295/2003](https://servicios.infoleg.gob.ar/infolegInternet/anexos/90000-94999/90396/norma.htm)
(also [argentina.gob.ar](https://www.argentina.gob.ar/normativa/nacional/norma-90396)).

## Unverified leads

These came from an AI research answer. They are **not** evidence: no primary
text has been read, and several statements are internally inconsistent. Do not
enter them in the catalog before verifying them as described.

**Occupational**

- **Colombia**, Resolución 1792/1990: claim "85 dB(A) 8 h with 3 dB" but lists
  90 dB for 4 h and 95 dB for 2 h, which is a 5 dB rule. Resolve from the text;
  no primary source could be opened yet (Minsalud and mintrabajo URLs failed).

**Audience and venues** (need new engine features or different window types)

| Norm | Claim to verify | Representable today |
|---|---|---|
| WHO Global Standard for Safe Listening Venues and Events (2022) | LAeq 15 min 100 dB(A), peak lead values unclear | Needs sliding window in built-ins |
| Switzerland, NISSG ordinance | LAeq 1 h 100 dB(A), LAFmax 125, children 93, categories A-D | Needs sliding window and LAFmax |
| France, Décret 2017-1244 | LAeq 15 min 102 dB(A), LCeq 15 min 118 dB(C), children under 6 94/104 | Needs 15 min A and C windows |
| Belgium (Flanders), VLAREM II | LAeq 15 min 85/95, 100 dB LAeq 1 h or 102 dB 15 min | Needs sliding window; two window lengths |
| Netherlands, Convenant | 103 dB LAeq 15 min, children 91 / 96 | Window length unverified |
| UK, HSE Event Safety Guide (HSG195) | Event LAeq 107 dB(A), peak 140 dB(C) | Averaging time unverified |
| Italy, DPCM 16/04/1999 n. 215 | LAeq 95, LASmax 102 | Needs whole-recording audience metrics |
| Sweden, HSLF-FS 2014:15 | LAeq 100, LAFmax 115, children 90 | Averaging time unverified |
| Argentina, Ley 1540 (Buenos Aires) | Venue limits 95 / 100 / 110 dB(A) | Metric basis unclear |

Austria outside Vienna: the lead (93 / 100 / 130 dB) conflicts with the verified
Vienna law above and stays unused.

**Immission and neighbourhood norms** (NYC Noise Code, Chile DS 38/2011, Colombia
Resolución 627/2006, Brazil ABNT NBR 10151/10152) depend on zones, day and
night periods, rating corrections and the receiver position. The application has
no immission profile kind; they are out of scope.

**No numeric limits:** ANSI standards (rigging and crowd management) and the
Event Safety Alliance guide set no audience level; US city permits set limits
case by case.
