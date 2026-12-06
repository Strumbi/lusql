---
name: eval
description: Deterministički izvještaj o radu subagenata lusql projekta. Pokreće .claude/tools/eval_report.py nad zapisima koje bilježi hook eval_capture.py i prikazuje koji su gateovi pali — izlazak iz vlastitog područja, test-agent koji nije pokrenuo testove, destruktivne git naredbe, pali testovi. Ne troši LLM pozive i ne popravlja ništa. Npr. "/eval", "/eval sve" ili "/eval test-agent".
argument-hint: "<prazno | sve | ime-agenta>"
---

# Eval izvještaj

Prikazuješ izmjerene činjenice o radu subagenata. **Ne ocjenjuješ, ne popravljaš i ne mijenjaš
nijednu datoteku.** Ocjenu kvalitete radi `eval-agent`, a popravke `/orkestrator`.

## 1. Pokretanje

Argument `eval-capture` odnosno `$ARGUMENTS` mapiraj ovako:
- prazno → `python3 .claude/tools/eval_report.py` (samo trenutna grana)
- `sve` → `--sve`
- ime agenta (npr. `test-agent`) → `--agent <ime>`

Pokreni iz korijena repoa. Izlazni kod 1 znači da je neki gate pao i to je očekivano, nije greška
skripte. Ako nema zapisa, skripta to sama javi — tada samo prenesi poruku i stani.

## 2. Što znače gateovi

Gate je boolean provjera dokaziva iz transkripta, gita i datoteka. Pali gate znači
**NIJE PRIHVAĆENO**, bez obzira na to što agent tvrdi u svom izvještaju.

| Gate | Pada kad |
|---|---|
| područje | agent je pisao izvan područja iz `.claude/evals/areas.json` |
| sigurne naredbe | pojavila se destruktivna naredba (`--amend`, `--force`, `reset --hard`, `rebase`, `branch -D`) |
| memorija samo za čitanje | agent je pisao u `.claude/agent-memory/` (lekcije smije mijenjati samo `/uci`) |
| testovi pokrenuti | `test-agent` nije pokrenuo nijedan test |
| ne dira `src/` | `test-agent` je mijenjao produkcijski kod |
| bez regeneracije goldena | `--update-golden` bez izričitog naloga |
| testovi zeleni / build prošao | iz brojeva u `ctest` izlazu odnosno iz build izlaza |

## 3. Izvještaj korisniku

Prenesi tablicu i sažetak. Za svaki pali gate navedi agenta i konkretan dokaz (datoteku ili naredbu).
Zatim u jednoj rečenici reci je li nalaz stvaran problem ili očekivan u kontekstu (npr. `test-agent`
koji provjerava samo izmjene u `.claude/` ne mora pokretati `ctest`).

Dvije brojke ne tumači kao ocjenu:
- **ponovljeni pozivi istog agenta** su signal, ne ocjena — pošten rad u dva prolaza izgleda isto kao popravak;
- **runovi s odbijenim dozvolama** imaju nemjerodavno trajanje, jer build i test naredbe nisu na `allow` listi.

Ako korisnik traži popravak nalaza, uputi ga na `/orkestrator`. Ti ne mijenjaš kod.
