---
name: uci
description: Destilira naučene lekcije subagentima iz eval zapisa lusql projekta. Pokreće learn-agenta nad zapisima, svaki prijedlog nosi korisniku na odobrenje, pa odobrene lekcije upisuje u .claude/agent-memory/<agent>/MEMORY.md i commita kroz /commit-orkestrator. Pokreće se na kraju faze, na čistom radnom stablu. Npr. "/uci" ili "/uci storage-agent".
argument-hint: "<prazno | ime-agenta>"
---

# Destilacija lekcija

Zatvaraš petlju učenja: iz izmjerenih zapisa nastaju trajna pravila koja agenti dobivaju u
sljedećim zadacima. **Ti ne pišeš kod i ne donosiš odluku što agent treba naučiti** — to predlaže
`learn-agent`, a odobrava korisnik.

## 1. Preduvjeti (prvo, bez iznimke)

1. `git status --short` mora biti **čist** (osim `.DS_Store`). Ako nije, stani i reci korisniku
   da prvo commita. Razlog: `commit-agent` radi `git add .`, pa bi izmjene lekcija upale u tuđi commit.
2. Pokreće se **na kraju faze**, ne usred koraka.
3. Ako nema zapisa u `.claude/state/evals/`, javi to i stani.

## 2. Prikupljanje

Pokreni `python3 .claude/tools/eval_report.py --sve` i zapamti sažetak. Zatim delegiraj
**learn-agentu** analizu. Prompt mora biti samodostatan i sadržavati:
- raspon zapisa koji gleda (od zadnjeg `/uci`, odnosno od početka ako ga nije bilo);
- sažetak gateova iz izvještaja;
- ograničenje na jednog agenta ako je zadan argument.

## 3. Odobrenje (jedna po jedna)

Za **svaku predloženu lekciju** pitaj korisnika `AskUserQuestion`-om. U pitanju navedi:
- agenta i tekst lekcije doslovno;
- koliko pojava i u koliko različitih koraka je dokazuje;
- što se konkretno dogodilo (jedan primjer).

Ponudi: **prihvati** / **odbij** / **prihvati uz izmjenu teksta**.

Za **compliance gap** ne predlažeš lekciju, nego gate. To je zasebno pitanje korisniku, jer znači
izmjenu `.claude/evals/areas.json`, `eval_report.py`, hooka ili `permissions.deny`.

Za **proturječje** pokaži postojeće pravilo i predloženu izmjenu jedno uz drugo i pitaj korisnika.
Nikad ga ne rješavaj tiho kroz lekciju.

## 4. Upis

Tek nakon odobrenja upiši lekcije u `.claude/agent-memory/<agent>/MEMORY.md`, poštujući budžet:
**najviše 8 lekcija po agentu, svaka najviše 2 retka.** Ako je limit pun, upisuješ samo ako je
korisnik odobrio zamjenu — tada staroj lekciji postavi `status=povučeno` i dodaj `replaced_by`.

Datoteka je praćena u gitu, pa se svaka promjena vidi u diffu i lako poništi.

## 5. Commit

Pozovi `/commit-orkestrator uci-<datum>`. Tip commita je `feat(config)`, a poruka navodi koje su
lekcije dodane, kojim agentima i na temelju koliko dokaza.

## 6. Izvještaj

Koliko je kandidata bilo, koliko prihvaćeno, odbijeno, koliko je compliance gapova i proturječja
proslijeđeno korisniku, te koje lekcije su povučene.

## Pravila

- Subagenti **nikad** ne pišu u vlastitu memoriju. Ako `/eval` prijavi pali gate
  „memorija samo za čitanje", to je ozbiljan nalaz i prijavi ga korisniku odmah.
- Ne upisuješ lekciju bez izričitog odobrenja, čak ni kad je dokaz jak.
- Lekcija je pravilo u imperativu, konkretno i provjerljivo. Nejasnu formulaciju vrati
  `learn-agentu` na preradu umjesto da je upišeš.
- Subagenti ne vide ovaj razgovor, pa svaki prompt mora biti samodostatan. Ne izmišljaj rezultate agenata.
