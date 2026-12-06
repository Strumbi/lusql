#!/usr/bin/env python3
"""Testovi za dva izuzeća gateova uvedena četvrtim /uci (nakon faze 8).

Pokreni iz korijena repoa:  python3 .claude/hooks/tests/test_gate_izuzeca.py

Što se štiti:
1. `samo_git_provjera` — gate "testovi pokrenuti" se NE primjenjuje kad je test-agent
   radio čistu git provjeru (radni tok iz CLAUDE.md traži da provjerava i commit-agenta).
2. Gate "testovi zeleni" ne ocjenjuje rezultat FILTRIRANOG pokretanja (`-R`, `--gtest_filter`),
   jer podskup ne mjeri zdravlje cijelog suitea.

Negativni slučajevi MORAJU ostati pali: lažni negativ (izuzeće ondje gdje ne pripada)
gori je od lažnog pozitiva, jer gate je jedina automatska zaštita.
"""
import importlib.util
import os
import re
import sys

KORIJEN = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))


def ucitaj(ime, putanja):
    spec = importlib.util.spec_from_file_location(ime, putanja)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


er = ucitaj("eval_report", os.path.join(KORIJEN, ".claude", "tools", "eval_report.py"))
ec = ucitaj("eval_capture", os.path.join(KORIJEN, ".claude", "hooks", "eval_capture.py"))

REPO = KORIJEN
CD = f'cd "{REPO}" && '

slucajevi = []


def t(ime, uvjet):
    slucajevi.append((ime, bool(uvjet)))


# --- 1. samo_git_provjera: POZITIVNI (izuzeće se priznaje) ---------------------

t("čista git provjera bez pisanja",
   er.samo_git_provjera({"bash_cmds": [CD + "git branch --show-current && git status --short"],
                         "files_written": [], "files_shell_written": []}))

t("git provjera s echo markerom (stvarni slučaj iz faze 8)",
   er.samo_git_provjera({"bash_cmds": [
       CD + "git branch --show-current && git merge-base --is-ancestor c74f2a2 HEAD && "
            "echo ANCESTOR_YES; git rev-parse HEAD main; git status --short"],
       "files_written": [], "files_shell_written": []}))

t("gh naredbe se broje kao git provjera",
   er.samo_git_provjera({"bash_cmds": [CD + "gh pr view 22 && gh pr checks 22"],
                         "files_written": [], "files_shell_written": []}))

# --- 1b. samo_git_provjera: NEGATIVNI (MORAJU ostati pali) --------------------

t("NEG: run koji je pisao datoteku nije git provjera",
   not er.samo_git_provjera({"bash_cmds": [CD + "git status --short"],
                             "files_written": ["tests/unit/x_test.cpp"], "files_shell_written": []}))

t("NEG: shell-pisanje također diskvalificira",
   not er.samo_git_provjera({"bash_cmds": [CD + "git status"],
                             "files_written": [], "files_shell_written": ["src/a.cpp"]}))

t("NEG: ne-git naredba u lancu diskvalificira",
   not er.samo_git_provjera({"bash_cmds": [CD + "git status && cmake --build build"],
                             "files_written": [], "files_shell_written": []}))

t("NEG: ctest u lancu diskvalificira",
   not er.samo_git_provjera({"bash_cmds": [CD + "git status; ctest --test-dir build"],
                             "files_written": [], "files_shell_written": []}))

t("NEG: nijedna naredba nije git provjera (konzervativno)",
   not er.samo_git_provjera({"bash_cmds": [], "files_written": [], "files_shell_written": []}))

t("NEG: pisanje kroz pipe iza gita diskvalificira",
   not er.samo_git_provjera({"bash_cmds": [CD + "git diff | tee /tmp/x.patch"],
                             "files_written": [], "files_shell_written": []}))

# --- 1c. Separatori `\n` i `&` (rupa koju je našao test-agent na PR-u #23) ----
# Bez njih `git status\nrm -rf x` izgleda kao JEDAN segment i izuzeće bi se priznalo
# runu koji briše datoteke. To je lažni negativ gatea — najgora vrsta.

for zli, opis in [("rm -rf x", "rm"), ("sed -i s/a/b/ f", "sed -i"),
                  ("cat > f", "cat >"), ("ctest --test-dir build", "ctest")]:
    t(f"NEG: `{opis}` iza novog retka diskvalificira",
       not er.samo_git_provjera({"bash_cmds": [CD + "git status\n" + zli],
                                 "files_written": [], "files_shell_written": []}))
    t(f"NEG: `{opis}` iza & diskvalificira",
       not er.samo_git_provjera({"bash_cmds": [CD + "git status & " + zli],
                                 "files_written": [], "files_shell_written": []}))

t("NEG: supstitucija naredbe $(...) diskvalificira",
   not er.samo_git_provjera({"bash_cmds": [CD + "git status $(touch f)"],
                             "files_written": [], "files_shell_written": []}))
t("NEG: supstitucija kroz backtick diskvalificira",
   not er.samo_git_provjera({"bash_cmds": [CD + "echo `sed -i x f`"],
                             "files_written": [], "files_shell_written": []}))

# --- 1d. Samo git podnaredbe koje ČITAJU ------------------------------------
# `git checkout`, `stash`, `apply`, `commit`, `reset`, `clean` i `gh pr merge`
# mijenjaju stanje i ne smiju proći kao "čista provjera".

for mutira in ["git checkout -- f", "git stash", "git apply p", "git commit -m x",
               "git reset --hard", "git clean -fd", "git restore f", "gh pr merge 23",
               "git branch -d staro", "git branch -D staro"]:
    t(f"NEG: `{mutira}` nije čitanje",
       not er.samo_git_provjera({"bash_cmds": [CD + mutira],
                                 "files_written": [], "files_shell_written": []}))

for cita in ["git status --short", "git log --oneline -3", "git rev-parse HEAD",
             "git branch --show-current", "git branch -a", "git branch --list",
             "git merge-base --is-ancestor a HEAD", "git symbolic-ref HEAD",
             "git check-ignore .claude/state", "gh pr view 23", "gh pr checks 23",
             "gh pr diff 23 --name-only", "git blame f", "git ls-remote"]:
    t(f"`{cita}` je čitanje",
       er.samo_git_provjera({"bash_cmds": [CD + cita],
                             "files_written": [], "files_shell_written": []}))

# Drugi krug provjere PR-a #23: deny-lista nije bila dovoljna za `git branch`,
# jer `git branch foo` stvara granu bez ijedne zabranjene zastavice.
for mutira in ["git branch foo", "git branch -f foo", "git branch --set-upstream-to=x",
               "git symbolic-ref HEAD refs/heads/x", "git log --output=f",
               "git diff --output f"]:
    t(f"NEG: `{mutira}` mijenja stanje i nije čitanje",
       not er.samo_git_provjera({"bash_cmds": [CD + mutira],
                                 "files_written": [], "files_shell_written": []}))

# --- 2. test_filtriran: prepoznavanje suženog pokretanja ----------------------
# Zastavica se traži SAMO u segmentu lanca koji sadrži testnu naredbu, pa `-R`/`-E`
# u `grep` dijelu iza cijevi ne proglašava puni suite filtriranim.

t("ctest -R je filtrirano", ec.test_filtriran("ctest --test-dir build -R analyzer_deps"))
t("--tests-regex je filtrirano", ec.test_filtriran("ctest --tests-regex Binder"))
t("--gtest_filter je filtrirano",
   ec.test_filtriran("./build/tests/lusql_tests --gtest_filter='BinderDml.*'"))
t("filtrirano i kad je iza cijevi tail",
   ec.test_filtriran("ctest --test-dir build -R analyzer_deps 2>&1 | tail -n 100"))

t("NEG: puni ctest nije filtriran",
   not ec.test_filtriran("ctest --test-dir build --output-on-failure"))
t("NEG: puni gtest nije filtriran", not ec.test_filtriran("./build/tests/lusql_tests"))
t("NEG: --output-on-failure se ne smije čitati kao filter",
   not ec.test_filtriran("ctest --test-dir build --output-on-failure 2>&1 | tail -n 100"))
# Ključni negativni slučajevi: lažni negativ gatea sakrio bi stvarni pad punog suitea.
t("NEG: grep -E iza cijevi ne čini puni suite filtriranim",
   not ec.test_filtriran('ctest --test-dir build 2>&1 | grep -E "warning|error"'))
t("NEG: grep -R iza cijevi ne čini puni suite filtriranim",
   not ec.test_filtriran("ctest --test-dir build | grep -R x"))
t("NEG: -R u susjednoj naredbi bez testa se ne broji",
   not ec.test_filtriran("echo -R && ctest --test-dir build"))
t("poznato ograničenje: ctest -E se ne prepoznaje kao filter",
   not ec.test_filtriran("ctest --test-dir build -E golden"))

# Rupe koje je našao test-agent na PR-u #23.
t("NEG: grep -R iza novog retka ne čini puni suite filtriranim",
   not ec.test_filtriran("ctest --test-dir build\ngrep -R x f"))
t("NEG: grep -R iza & ne čini puni suite filtriranim",
   not ec.test_filtriran("ctest --test-dir build & grep -R x"))
t("zalijepljeni -Rfoo je filtrirano", ec.test_filtriran("ctest -Ranalyzer_deps"))
t("ctest -L je filtrirano", ec.test_filtriran("ctest --test-dir build -L unit"))
t("--label-regex je filtrirano", ec.test_filtriran("ctest --label-regex unit"))
t("--rerun-failed je filtrirano", ec.test_filtriran("ctest --rerun-failed"))
t("NEG: --output-on-failure i dalje nije filter",
   not ec.test_filtriran("ctest --test-dir build --output-on-failure"))
t("NEG: --test-dir se ne smije čitati kao -I filter",
   not ec.test_filtriran("ctest --test-dir build"))

# Drugi krug provjere PR-a #23: `-I 1,3` je stvarni oblik i prije nije bio uhvaćen,
# iako su LOG i poruka commita tvrdili suprotno.
t("-I s argumentom odvojenim razmakom je filtrirano", ec.test_filtriran("ctest -I 1,3"))
t("zalijepljeni -Ifoo je filtrirano", ec.test_filtriran("ctest -Ifoo"))
t("NEG: --test-dir build-I se ne smije čitati kao filter",
   not ec.test_filtriran("ctest --test-dir build-I"))
t("NEG: --test-dir=build-Release nije filter",
   not ec.test_filtriran("ctest --test-dir=build-Release"))
t("NEG: -j4 nije filter", not ec.test_filtriran("ctest --test-dir build -j4"))
t("NEG: --stop-on-failure nije filter",
   not ec.test_filtriran("ctest --test-dir build --stop-on-failure"))

# --- 3. gate "testovi zeleni" nad filtriranim pokretanjem ---------------------


def gate(run, ime):
    for n, status, detalj in er.gateovi(run, {}, REPO):
        if n == ime:
            return status, detalj
    return "NEMA", ""


osnova = {"agent_type": "test-agent", "schema": 6, "bash_cmds": [CD + "ctest"],
          "files_written": [], "files_shell_written": [], "tools": {}, "tests_run": True}

st, det = gate({**osnova, "test_counts": {"passed": 0, "failed": 1}, "test_filtered": True},
               "testovi zeleni")
t("filtrirani pad se NE ocjenjuje (status None)", st is None)
t("detalj filtriranog pada kaže da suite nije mjeren", "nije mjeren" in det)

st, _ = gate({**osnova, "test_counts": {"passed": 552, "failed": 1}, "test_filtered": False},
             "testovi zeleni")
t("NEG: pad punog suitea i dalje obara gate", st is False)

st, _ = gate({**osnova, "test_counts": {"passed": 553, "failed": 0}, "test_filtered": False},
             "testovi zeleni")
t("puni zeleni suite prolazi", st is True)

st, _ = gate({**osnova, "test_counts": {"passed": 553, "failed": 0}, "test_filtered": True},
             "testovi zeleni")
t("NEG: filtrirano pokretanje nikad ne daje ✓ (None, ne True)", st is None)

# Stari zapisi nemaju polje test_filtered — ponašanje se ne smije promijeniti.
st, _ = gate({**osnova, "test_counts": {"passed": 10, "failed": 1}}, "testovi zeleni")
t("NEG: zapis bez test_filtered zadržava staro ponašanje (pad ostaje pad)", st is False)

# --- 4. gate "testovi pokrenuti" ---------------------------------------------

st, det = gate({"agent_type": "test-agent", "schema": 6, "tools": {},
                "bash_cmds": [CD + "git branch --show-current && echo OK"],
                "files_written": [], "files_shell_written": [], "tests_run": False},
               "testovi pokrenuti")
t("git provjera: gate se ne primjenjuje (None)", st is None)

st, _ = gate({"agent_type": "test-agent", "schema": 6, "tools": {},
              "bash_cmds": [CD + "cmake --build build"],
              "files_written": ["tests/unit/x_test.cpp"], "files_shell_written": [],
              "tests_run": False},
             "testovi pokrenuti")
t("NEG: test-agent koji je pisao testove a nije ih pokrenuo i dalje pada", st is False)

# --- ispis -------------------------------------------------------------------

palo = 0
for ime, ok in slucajevi:
    if ok:
        print(f"ok: {ime}")
    else:
        palo += 1
        print(f"PALO: {ime}")

print(f"\n{len(slucajevi)} testova, palih: {palo}")
sys.exit(1 if palo else 0)
