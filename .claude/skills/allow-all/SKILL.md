---
name: allow-all
description: Privremeno isključuje pitanja za dopuštenje u lusql projektu, za trenutnu sesiju i na ograničeno vrijeme. Izmjene datoteka i obične bash naredbe prolaze bez potvrde, a opasne git naredbe i dalje pitaju. Ne mijenja blok permissions u settings.json. Npr. "/allow-all", "/allow-all 60", "/allow-all off" ili "/allow-all status".
argument-hint: "<prazno | minuta | off | status>"
---

# Privremeno automatsko odobravanje

Uključuješ i isključuješ prekidač `.claude/state/allow-all.json` (gitignoriran). Provodi ga hook
`.claude/hooks/allow_all.py`. **Skill sam ne odobrava ništa** — on samo postavlja prekidač.

Blok `permissions` u `settings.json` ostaje netaknut. Kad je prekidač isključen, ponašanje je
identično stanju prije njegova postojanja.

## Naredbe

Argument `$ARGUMENTS` mapiraj ovako:

| Argument | Naredba |
|---|---|
| prazno | `python3 .claude/hooks/allow_all.py --on` (120 min) |
| broj, npr. `60` | `python3 .claude/hooks/allow_all.py --on 60` (najviše 480) |
| `off` | `python3 .claude/hooks/allow_all.py --off` |
| `status` | `python3 .claude/hooks/allow_all.py --status` |

Pokreni iz korijena repoa i prenesi korisniku ispis naredbe.

## Što uključivanje mijenja

Prolaze bez pitanja: `Edit`, `Write`, `MultiEdit`, `NotebookEdit` i obične `Bash` naredbe.

**Ne prolaze nikad**, bez obzira na prekidač:
- push na `main`, `--force`, `--force-with-lease`, brisanje remote grane;
- `reset --hard`, `branch -D`, `stash drop`, `git clean -f`;
- `rm -rf` nad korijenom ili home direktorijem.

Testne naredbe (`ctest`, `lusql_tests`, golden) idu svojim putem kroz `truncate_tests.py`, koji im
skraćuje izlaz — prekidač ih ne dira.

## Granice

- **Vrijedi samo za jednu sesiju.** Prekidač se veže uz prvu sesiju koja ga upotrijebi, pa ga druga
  sesija ne naslijedi.
- **Istječe sam**, pa zaboravljen prekidač ne ostaje aktivan preko noći.
- **Ne utječe na pitanja iz radnog toka.** „Smijem li napraviti push?" iz `/orkestrator` je
  `AskUserQuestion`, a ne dozvola za alat, pa ostaje i dalje.

## Kad ga uključiti, a kad ne

Ima smisla za dugu, nadziranu sjednicu u kojoj ionako odobravaš svaku izmjenu — tipično
`/orkestrator faza <N>`, gdje subagenti pišu desetke datoteka.

Nema smisla ostaviti ga uključenog dok ne gledaš u ekran. Kad završiš, reci `/allow-all off`.
Ako korisnik uključi prekidač, podsjeti ga u jednoj rečenici da je aktivan i do kada.
