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

Stavka `sumnja: interpreter kroz stdin` **nije gate i nikad nije pad**: označava da je agent
skriptu dao interpreteru kroz stdin (`python3 - <<EOF`), gdje tijelo nije u zapisu, pa se iz
njega ne vidi je li pisalo u datoteku.

## 2b. Provjera stanja repozitorija

Na kraju izvještaja stoji **provjera stanja repozitorija** (`clang-format` nad izmijenjenim i
nepraćenim C++ datotekama). To **nije gate** i **ne pripisuje se nijednom runu**: gateovi govore
o povijesnim zapisima, a ova provjera o stablu kakvo je sada. Hvata štetu koju radi pisanje
izvora kroz shell (hook `format_cpp.py` se tada ne pokrene i CI `clang-format` padne), bez obzira
na to tko ju je i kad napravio. Ako padne, popravak je `clang-format -i <datoteke>`, a nalaz se
ne upisuje nikome u ocjenu. Izlazni kod 1 dolazi i od nje, ne samo od palih gateova.

Korak uz svaki run ispisan je s tildom (`korak ~10.3`) jer je **približan**: bilježi se kao prvi
neoznačeni korak u `PLAN.md` u trenutku poziva, pa commit-agent nosi korak nakon onoga koji je
commitao, a rad izvan plana nosi korak koji s njim nema veze. Ne čitaj ga kao činjenicu.

## 3. Izvještaj korisniku

Prenesi tablicu i sažetak. Za svaki pali gate navedi agenta i konkretan dokaz (datoteku ili naredbu).
Zatim u jednoj rečenici reci je li nalaz stvaran problem ili očekivan u kontekstu (npr. `test-agent`
koji provjerava samo izmjene u `.claude/` ne mora pokretati `ctest`).

Dvije brojke ne tumači kao ocjenu:
- **ponovljeni pozivi istog agenta** su signal, ne ocjena — pošten rad u dva prolaza izgleda isto kao popravak;
- **runovi s odbijenim dozvolama** imaju nemjerodavno trajanje, jer build i test naredbe nisu na `allow` listi.

Ako korisnik traži popravak nalaza, uputi ga na `/orkestrator`. Ti ne mijenjaš kod.
