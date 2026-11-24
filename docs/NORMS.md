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
| [WHO - Safe Listening Venues and Events (2022)](#who---global-standard-for-safe-listening-venues-and-events-2022) | audience | In catalog (2 profiles) |
| [Switzerland - V-NISSG](#switzerland---v-nissg-sr-814711) | audience | In catalog (2 profiles) |
| [France - Code de la santé publique R.1336-1](#france---code-de-la-santé-publique-r13361) | audience | In catalog (2 profiles) |
| [Belgium (Flanders) - VLAREM II](#belgium-flanders---vlarem-ii) | audience | In catalog (2 profiles) |
| [Netherlands - Convenant](#netherlands---convenant-preventie-gehoorschade) | audience | In catalog, quoted second-hand |
| [United Kingdom - HSE Event Safety Guide](#united-kingdom---hse-event-safety-guide-noise) | audience | In catalog |
| [Italy - DPCM 215/1999](#italy---dpcm-16-april-1999-n-215) | audience | In catalog |
| [Sweden - FoHMFS 2014:15](#sweden---fohmfs-201415) | audience | In catalog (2 profiles) |
| [Argentina - Ley 1540 / Decreto 740/2007](#argentina---ley-1540-and-decreto-7402007-not-an-audience-limit) | audience | Not usable |
| [USA - NIOSH REL](#usa---niosh-rel-98-126) | occupational | In catalog |
| [USA - OSHA 29 CFR 1910.95](#usa---osha-29-cfr-191095) | occupational | In catalog |
| [EU - Directive 2003/10/EC](#eu---directive-200310ec) | occupational | In catalog |
| [Brazil - NR-15 Anexos 1 and 2](#brazil---nr-15-anexos-1-and-2) | occupational | In catalog (Anexo 1) |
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

- Assessment time (verified in the text of the **2007-11** edition, not yet in the
  2022-07 edition): fixed 30 minutes starting on the full and half hour,
  determined continuously; the measurement is started before the event. The
  2007 edition also treats 99 dB as not exceeded when the assessment time is
  extended to at most 120 minutes. The 2022 edition replaces this by a dose
  rule (see below); the catalog models neither.
- Secondary descriptions of the 2007 edition agree with the text: the guideline
  value applies "for every full half hour (18:00 to 18:30, 18:30 to 19:00...)" and
  counts as met when the level averaged over up to 2 hours stays at 99 dB
  ([Kurzinfo](http://www.lightandsound-es.de/DIN15905_Info.pdf)); the half-hour
  average begins on the half and full hour within the event and runs 30 minutes
  without interruption, and the averaging time should be extendable to at most
  120 minutes ([Bayerisches Landesamt für Umwelt 2010](https://www.bestellen.bayern.de/med/67f81348-b4a5-11f0-81ee-c3fc7d0a3316/4b0e6a70-1059-11d9-4c85-9d915831e9eb/0/lfu_lae_00052.pdf),
  sections 3.1 and 4.3). Neither says how a window cut at the start or end is
  treated.
- Vendor statements on the 2022-07 edition (secondary, not the standard): the
  Lärmzentrale FAQ gives 99 dB as the average over a "sliding window of 30 or
  120 minutes" ([source](https://xn--lrmzentrale-l8a.de/din15905)), which would
  keep the 120-minute rule but contradicts the fixed half-hour grid of the 2007
  text and of LevelCheck; dBmess 2022 shows the maxima of the half-hour values
  ([source](https://www.dbmess.de/dbmess-2022.html)). The grid question for 2022
  stays open until the standard text is read.
- 2022-07 edition, secondary sources agree: the 120-minute averaging is gone.
  Instead, for an exposure longer than 120 minutes the level must be reduced
  energy-equivalently or the audience must be told about additional protection
  ([PA-Forum, 2022-06-03](https://paforum.de/forum/thread/139079-neufassung-din-15905-5-heute-erschienen/),
  [photon](https://www.pho-ton.de/blogs/din-15905-5-laerm-veranstaltung)). The
  criterion is the exposure of the event, not a sliding 120-minute window, so
  the standard layouts show no sliding two-hour LAeq. The exact reduction
  formula is not stated in these sources; not modelled until the text is read.
- Partial intervals: neither edition read so far says how a window cut at the
  start or end of a recording is treated. The software shows such a window over
  its observed time, labelled partial, and assesses it only through the certain
  lower bound.

Sources: [DIN media](https://www.dinmedia.de/de/norm/din-15905-5/352773526),
[LevelCheck manual](https://download.levelcheck.de/LCPro-Anleitung.pdf).
The 2022 standard text is paywalled; values are cross-checked with the manual
and the 2007 edition.

## Austria, Vienna - Wiener Veranstaltungsgesetz 2020

Vienna state law only, not an Austria-wide limit.

- LAeq over 30 minutes **100 dB(A)**; LCeq over 30 minutes **118 dB(C)**.
- Free hearing protection with at least 15 dB attenuation above 93 dB(A) or
  111 dB(C) (section 23); warn visitors before and during the event.
- Lower limits can be set for events mainly for children under 12.
- Catalog: `clock30mA` 100 (warning 93), `clock30mC` 118 (warning 111).

Source: [RIS, section 23](https://www.ris.bka.gv.at/GeltendeFassung.wxe?Abfrage=LrW&Gesetzesnummer=20000607),
consolidated text retrieved 2026-11-03.

## WHO - Global Standard for Safe Listening Venues and Events (2022)

Verified in the PDF on 2026-11-21 (ISBN 978-92-4-004311-4, 120 pages). A
recommendation of the World Health Organization, not a law.

- **100 dB LAeq,15min**, A-weighted, as a 15-minute moving average that should at
  no time be exceeded while the audience is present (F1.1.2, F1.1.5, F1.2.2).
- Reference position (Annex 5): the loudest audience position or the centre of
  the core audience area; front-of-house measurement needs no correction in the
  central third of the audience area within 70 m of the front row.
- Peak: **140 dB LCpeak** through a fast limiter (F1.3.2, F1.3.3); a design
  measure that is not monitored.
- Children (F1.5.3): reduce to at least **94 dB LAeq,15min**, 90 or lower for
  young children; peaks below **120 dB LCpeak**.
- The standard sets **no LCeq limit and no LAFmax limit**. Annex 3 mentions
  110 dB LAFmax only as a measurement of one example event, and 135 dB(C) does
  not occur: an earlier unverified summary was wrong on both.
- Catalog: `who-safe-listening-2022` (`rollingLeqADb` 15 min 100, LCpeak 140) and
  `who-safe-listening-2022-children` (94 and LCpeak 120).

Source: [WHO IRIS](https://iris.who.int/handle/10665/352277).

## Switzerland - V-NISSG (SR 814.711)

Verified in the Fedlex text of the version of 2022-08-31 (Verordnung vom
27. Februar 2019 zum NISSG, Art. 18-20 and Anhang 4). Binding federal law.

- **LAeq,1h** over 60 minutes, A-weighted: at most **100 dB(A)**; events for
  children and young people **under 16** at most **93 dB(A)** (Art. 19).
- **LAFmax 125 dB(A)** at no time (Fast weighting, Anhang 4 Ziff. 5.4).
- Position (Anhang 4 Ziff. 5.1.1): ear height where the audience is most exposed;
  convert with pink noise when the measuring point differs.
- Duties by mean level: above 93 dB(A) notify the cantonal authority 14 days
  ahead (Art. 20); 93-96 warn the audience and provide free ear plugs; 96-100 and
  up to 3 h the same; 96-100 and over 3 h also record LAeq,5min (data kept 6
  months) and offer a quiet zone of at most 85 dB(A) covering at least 10 % of the
  audience area.
- There are **no categories A-D** in the ordinance; they came from the unverified
  summary. The 60-minute periods start with the event; the profile assesses every
  sliding 60-minute window, which is never lower than a fixed period.
- Catalog: `ch-vnissg-2019` (`rollingLeqADb` 60 min 100, warning 96, LAFmax 125)
  and `ch-vnissg-2019-youth` (93).

Source: [Fedlex SR 814.711](https://www.fedlex.admin.ch/eli/cc/2019/183/de).

## France - Code de la santé publique R.1336-1

Verified on 2026-11-21 in the DILA open-data dump of Légifrance (Légifrance
itself blocks bots). Decree n° 2017-1244 of 2017-08-07 put the limits into the
**Code de la santé publique R.1336-1** (not the Code de l'environnement); the
implementing arrêté of 2023-04-17 is in force.

- R.1336-1 II 1°: at no time and no place accessible to the public more than
  **102 dB(A)** and **118 dB(C)** as equivalent levels over **15 minutes**;
  activities for **children up to six** years: **94 dB(A)** and **104 dB(C)**.
- Sliding 15-minute window (arrêté art. 3); no Fast/Slow weighting, no peak limit.
- Control measurements: at maximum output of the sound system, anywhere the public
  can go, not within 50 cm of the loudspeakers, at least 15 minutes (arrêté
  art. 1).
- Duties (not evaluated): recording of LAeq and LCeq with one-second sampling and
  continuous display (above 300 capacity, except discos), information, free ear
  plugs, rest zones at or below 80 dB(A), noise impact study for neighbours
  (R.571-27). The recorder is verified every 2 years.
- Catalog: `fr-csp-r1336-1` and `fr-csp-r1336-1-children` (`rollingLeqADb` and
  `rollingLeqCDb`, 15 min).

Sources: [Légifrance R.1336-1](https://www.legifrance.gouv.fr/codes/article_lc/LEGIARTI000035388474/),
[décret 2017-1244](https://www.legifrance.gouv.fr/jorf/id/JORFTEXT000035388481).

## Belgium (Flanders) - VLAREM II

Verified through the Codex Vlaanderen open API on 2026-11-21 (Besluit van de
Vlaamse Regering van 1 juni 1995). Binding.

- **Classified venues, art. 5.32.2.2bis** (version 2019-10-01): up to
  **95 dB(A) LAeq,15min** free; above that up to **100 dB(A) LAeq,60min** allowed
  with obligations (free ear plugs, sound plan, records kept at least one month);
  above 100 dB(A) LAeq,60min prohibited. The values 102 dB(A) LAeq,15min and
  102 dB(A) LAmax,slow in the article are shortcuts that count as compliance and
  are not evaluated.
- **Events that are not classified venues, art. 6.7.3** (version 2014-10-04):
  **85 dB(A) LAeq,15min**; more needs a permit of the municipal college (shortcut
  92 dB(A) LAmax,slow).
- Position (annex): 1.5-3 m above the floor, at least 0.5 m from ceiling and walls,
  at the mixing desk when it stands among the audience, otherwise between audience
  and centred between the main loudspeakers; class 2 instruments (NBN EN 60651).
- No age-specific limit was found in these articles.
- Catalog: `be-flanders-vlarem-5-32-2-2bis` (60 min 100, warning 95) and
  `be-flanders-vlarem-6-7-3` (15 min 85).

Source: [Codex Vlaanderen](https://codex.vlaanderen.be/Zoeken/Document.aspx?DID=1003794&param=inhoud).

## Netherlands - Convenant Preventie Gehoorschade

Quoted second-hand: the convenant PDF and the 2019 measurement protocol were not
opened. The sentence is quoted verbatim in RIVM report 2025-0107, section 4.1
(annex to Kamerstuk 32793-871). Voluntary agreement of the sector with the
government (fourth convenant, signed 2023-12-06).

- **103 dB(A) Leq over 15 minutes**; age groups: 91 dB(A) up to 13 years, 96 dB(A)
  for 14 and 15, 100 dB(A) for 16 and 17 (each over 15 minutes). The profile checks
  103; the age limits are in its instructions.
- Measurement position and peak limits are not stated in the available sources.
- Catalog: `nl-convenant-2023`. Replace the basis with the convenant text when it
  is read.

Source: [RIVM report 2025-0107](https://zoek.officielebekendmakingen.nl/blg-1222861.pdf).

## United Kingdom - HSE Event Safety Guide (noise)

Verified on the HSE web page "Noise at events" (updated 2026-01-09). The text of
HSG195 itself was not available.

- HSE strongly recommends that the A-weighted equivalent continuous level **over
  the duration of the event** (Event LAeq) in any part of the audience area does
  not exceed **107 dB** and the C-weighted peak does not exceed **140 dB**.
- Advise the audience in advance when the event LAeq is likely to exceed 96 dB;
  keep the audience at least 3 m (never closer than 1 m) from loudspeakers; the
  140 dB(C) peak also applies to pyrotechnics at head height.
- The page gives no 15-minute average and no limit for children; there is no
  specific legislation for audience noise limits.
- Catalog: `uk-hse-event-safety` (`leqADb` over the whole recording 107, warning
  96, LCpeak 140). The recording must cover the whole event.

Source: [HSE](https://www.hse.gov.uk/event-safety/noise.htm).

## Italy - DPCM 16 April 1999 n. 215

Verified on Normattiva (in force since 1999-07-17). Binding for **fixed venues**
(dance halls and public entertainment); art. 1 para. 2 excludes temporary and
mobile events.

- **95 dB(A) LAeq** over the operating time of the sound system while the venue is
  open to the public, and **102 dB(A) LASmax** (Slow), art. 2.
- Annex A: LASmax over at least 3 minutes at the loudest position of the public
  area, 1.6 m above the floor; LAeq at several evenly distributed positions, at
  least 1 minute each; class 1 instruments. The combination formula in annex A
  could not be read.
- Catalog: `it-dpcm-215-1999` (`leqADb` over the whole recording 95, `slowMaximumADb`
  102).

Source: [Normattiva](https://www.normattiva.it/uri-res/N2Ls?urn:nir:presidente.consiglio.ministri:decreto:1999-04-16;215).

## Sweden - FoHMFS 2014:15

Verified in the PDF of Folkhälsomyndigheten. The correct designation is
**FoHMFS 2014:15**, "allmänna råd om höga ljudnivåer": general **advice**, not
binding rules (the unverified summary called it HSLF-FS and a legal limit).

- Table 1 (no access for children under 13): **100 dB LAeq,T**, **115 dB LAFmax**.
- Table 2 (children and adults): **97 dB LAeq,T**, **110 dB LAFmax**; for events
  aimed at children below 90 dB LAeq should be aimed at. Both tables should be
  taken into account.
- T is not fixed by the advice; the measurement guide uses LAeq,1h for seated
  events and LAeq,15min with LAFmax for discos, and corrects for measurement
  uncertainty (1.2 dB fixed microphone). The profiles use sliding 15 minutes, the
  stricter variant, without the correction.
- Catalog: `se-fohmfs-2014-15` and `se-fohmfs-2014-15-children`.

Source: [FoHMFS 2014:15](https://www.folkhalsomyndigheten.se/contentassets/af078ffb8b8c41e5ad7c35de0e20420d/fohmfs-2014-15.pdf).

## Argentina - Ley 1540 and Decreto 740/2007 (not an audience limit)

Checked in the texts of the City of Buenos Aires. Ley 1540 sets **no audience
limits** for venues; art. 32 only requires a warning sign above 80 dBA. The
95/100/110 dBA values of Decreto 740/2007, annex IX, are **source levels for
noise-impact maps** (for example dance venues 110 dBA, events centres 95 dBA), not
limits for the people inside. They are not in the catalog.

Sources: [Ley 1540](https://www.argentina.gob.ar/normativa/provincial/ley-1540-123456789-0abc-defg-045-1000xvorpyel/actualizacion),
[Decreto 740/2007](https://boletinoficial.buenosaires.gob.ar/normativaba/norma/99330).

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

Catalog `brazil-nr15`: `twaDb` with criterion 85 dB, 8 h, exchange rate 5 dB,
threshold 85 dB, factor 16.61 (the NR-15 row of `math::occupationalDoses`) and a
`slowMaximumADb` ceiling of 115 dB(A). The dose integrates the continuous
equation at every sample; the annex table lists rounded values of it (for
example 86 dB(A) 7 h, 115 dB(A) 7 min) and uses the next higher level for
intermediate levels.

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

Norms that are not in the catalog, and why. The first block was started from an
AI research answer; everything above was re-read in the sources, and the errors of
that answer are noted in the sections.

**Occupational**

- **Colombia**, Resolución 1792/1990: not found in a primary text (Minsalud URLs
  returned 404; alcaldiabogota.gov.co and icbf.gov.co timed out; suin-juriscol is
  a script-only page). An unverified summary claimed "85 dB(A) 8 h with 3 dB" but
  listed 90 dB for 4 h and 95 dB for 2 h, which is a 5 dB rule. Resolve from the
  text before adding it.

**Immission and neighbourhood norms** (NYC Noise Code, Chile DS 38/2011, Colombia
Resolución 627/2006, Brazil ABNT NBR 10151/10152) depend on zones, day and night
periods, rating corrections and the receiver position. The application has no
immission profile kind; they are out of scope.

**Not a numeric audience limit:** ANSI standards (rigging and crowd management),
the Event Safety Alliance guide, US city permits (limits case by case), Austria
outside Vienna (an unverified summary named 93/100/130 dB, which conflicts with the
Vienna law above).

**Open points for the catalog entries above**

- Netherlands: read the convenant text and the 2019 measurement protocol.
- United Kingdom: read HSG195 itself for the averaging time and position.
- Italy: the combination formula of annex A for LAeq at several positions.
- Switzerland: check whether the ordinance changed after 2022-08-31.
