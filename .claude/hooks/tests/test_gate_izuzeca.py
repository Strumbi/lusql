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
import shutil
import subprocess
import sys
import tempfile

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

# --- 1a2. Tri lažna pozitiva izmjerena na 186 zapisa (popravak 1) -------------
# 1) globalne git opcije (`git -C <put>`) + putanja projekta s razmacima,
# 2) `git grep` je čitanje, a nije bio u _GIT_READ,
# 3) `_SEGMENT_SPLIT_RE` reže po `|`, pa je rep lanca (`| tail -n 1`) obarao izuzeće.

for cita in ['git -C "/put s razmacima/Projekt" show --stat HEAD',
             'git -C "/put s razmacima/Projekt" branch --show-current',
             'git --no-pager log -1 --pretty=%H',
             'git --git-dir=/x/.git status --short',
             'git grep -n -e "- \\[ \\]" HEAD -- PLAN.md',
             'git ls-files -- PLAN.md',
             'git log -1 --pretty=%B | tail -n 1',
             'git show --stat HEAD | cat',
             'git log --oneline | head -3 | wc -l',
             'git log | grep foo',
             'git log --format=%H | cut -c1-8 | tr -d "\\n"',
             'git status --short | grep -v DS_Store']:
    t(f"`{cita}` je čitanje",
       er.samo_git_provjera({"bash_cmds": [cita],
                             "files_written": [], "files_shell_written": []}))

# Filtri su dopušteni SAMO dok ne pišu. Ovo su tvrde iznimke iz popravka.
for pise in ['git log -1 --pretty=%B | sed -i s/a/b/ f.txt',
             'git log | tee f.txt',
             'git log > out.txt',
             'git log >> out.txt',
             'git show HEAD 2> err.txt',
             'git log --oneline | sort -o sortirano.txt',
             'git log | awk \'BEGIN{system("rm x")}\'',
             'git log | awk -i inplace \'{print}\' f.txt',
             'git -C "/put s razmacima" log > out.txt']:
    t(f"NEG: `{pise}` piše i ne smije proći",
       not er.samo_git_provjera({"bash_cmds": [pise],
                                 "files_written": [], "files_shell_written": []}))

# Globalna opcija ne smije postati propusnica za podnaredbu koja mijenja stanje.
for mutira in ['git -C "/put s razmacima" commit -m x',
               'git -C /x push',
               'git --no-pager checkout .',
               'git -c user.name=x commit -m y']:
    t(f"NEG: `{mutira}` nije čitanje ni uz globalnu opciju",
       not er.samo_git_provjera({"bash_cmds": [mutira],
                                 "files_written": [], "files_shell_written": []}))

# Regresija iz prvog kruga popravka: `sed`, `awk`, `sort` i `uniq` bili su nakratko u
# allowlisti filtara, a `_SEGMENT_PISE_RE` hvata samo uske oblike. Sve naredbe ispod
# PIŠU u datoteku, a hook ih kroz files_shell_written ne vidi (BASH_WRITE_RES za sed
# traži `\s-i\b`), pa bi run dobio izuzeće od gatea "testovi pokrenuti" iako je mijenjao
# datoteke. Zato te četiri naredbe NISU filtri — allowlista drži samo one bez ikakve
# zastavice za pisanje u datoteku.
for pise in ['git log | sed -ni s/a/b/p f.txt',
             'git log | sed -Ei s/a/b/ f.txt',
             'git log | sed -i.bak s/a/b/ f.txt',
             "git log | sed 's/a/b/w out'",
             'git log | sort -ofile',
             'git log | sort -ro file',
             'git log | awk \'{print > "f"}\'',
             'git log | uniq - out.txt']:
    t(f"NEG: `{pise}` piše u datoteku i ne smije proći",
       not er.samo_git_provjera({"bash_cmds": [pise],
                                 "files_written": [], "files_shell_written": []}))

t("NEG: neispravan navodnik je konzervativno odbijen",
   not er.samo_git_provjera({"bash_cmds": ['git status "nezatvoren'],
                             "files_written": [], "files_shell_written": []}))
t("NEG: nepoznata zastavica prije podnaredbe je konzervativno odbijena",
   not er._git_cita("git --izmisljeno status"))
t("NEG: ne-filtar iza cijevi i dalje diskvalificira",
   not er.samo_git_provjera({"bash_cmds": ["git log | xargs rm"],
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

# --- 5. gate "područje": svjež build direktorij nije izlazak iz područja ------
# CLAUDE.md: "ostali build direktoriji idu pod build/ (gitignore)". `build/verify` je
# propisan način provjere i ne ulazi u commit. src/ i tests/ ostaju pod gateom.

podrucja = {"test-agent": ["tests/", "bench/"]}


def gate2(run, ime):
    for n, status, detalj in er.gateovi(run, podrucja, REPO):
        if n == ime:
            return status, detalj
    return "NEMA", ""


pod_osnova = {"agent_type": "test-agent", "schema": 6, "tools": {}, "bash_cmds": [],
              "files_shell_written": [], "tests_run": True}

st, _ = gate2({**pod_osnova, "files_written": [f"{REPO}/build/verify"]}, "područje")
t("build/verify nije izlazak iz područja", st is True)
st, _ = gate2({**pod_osnova, "files_written": [f"{REPO}/build/main-check/CMakeCache.txt"]},
              "područje")
t("build/main-check/… nije izlazak iz područja", st is True)
st, _ = gate2({**pod_osnova, "files_written": [f"{REPO}/src/planner/plan.cpp"]}, "područje")
t("NEG: src/ i dalje obara područje", st is False)
st, _ = gate2({**pod_osnova, "files_written": [f"{REPO}/PLAN.md"]}, "područje")
t("NEG: PLAN.md i dalje obara područje", st is False)
st, _ = gate2({**pod_osnova, "files_written": [f"{REPO}/buildozer.cfg"]}, "područje")
t("NEG: `buildozer.cfg` nije build/ direktorij", st is False)

# --- 6. test_filtered mora preživjeti spoji() --------------------------------
# Hook ga bilježi od v6, ali whitelist u spoji() ga nije prenosio, pa je gate
# "testovi zeleni" brojeve filtriranog pokretanja uzimao kao puni suite.

runovi, _ = er.spoji([
    {"event": "agent_start", "agent_id": "a1", "agent_type": "test-agent", "ts": "t0"},
    {"event": "agent_stop", "agent_id": "a1", "agent_type": "test-agent", "ts": "t1", "v": 6,
     "tests_run": True, "test_counts": {"passed": 22, "failed": 1}, "test_filtered": True},
])
t("spoji() prenosi test_filtered=True", runovi[0].get("test_filtered") is True)

runovi, _ = er.spoji([
    {"event": "agent_stop", "agent_id": "a2", "agent_type": "test-agent", "ts": "t1", "v": 6,
     "tests_run": True, "test_counts": {"passed": 851, "failed": 1}, "test_filtered": False},
])
t("spoji() prenosi i test_filtered=False (pad punog suitea ostaje pad)",
   runovi[0].get("test_filtered") is False)

# --- 7. token preusmjeravanja nije meta pisanja (popravak 2) ------------------
# `sed -i.bak '…' tests/unit/x.cpp 2>&1; ls` davao je metu `2>` (prvi mogući završetak
# bio je `&` iz `2>&1`), pa je gate padao na datoteci `2>`, a stvarnu metu promašio.

mete, _ = ec.bash_write_targets(
    "cd /repo && sed -i.bak 's/#include <cmath>/#include <cmath>\\n#include <functional>/' "
    "tests/unit/x_test.cpp 2>&1; ls tests/unit/*.bak")
t("token `2>` nije zabilježen kao meta pisanja",
   not any(">" in p or "<" in p for p in mete))
t("stvarna meta `sed -i` je i dalje zabilježena", "/repo/tests/unit/x_test.cpp" in mete)

t("obično preusmjeravanje se i dalje bilježi",
   ec.bash_write_targets("cd /repo && ./alat > out.txt")[0] == ["/repo/out.txt"])
t("dopisivanje se i dalje bilježi",
   ec.bash_write_targets("cd /repo && ./alat >> log.txt")[0] == ["/repo/log.txt"])
# Poznato ograničenje (zatečeno, nije uvedeno popravkom): lookbehind `(?<![0-9<>&])`
# isključuje `2>` i `&>`, pa meta preusmjeravanja stderr-a nije mjerena. Prošireno
# bilježenje bi dalo lažne padove na log datotekama u korijenu repoa.
t("poznato ograničenje: meta `2>` se ne bilježi",
   ec.bash_write_targets("cd /repo && ./alat 2> greske.txt")[0] == [])

# --- 8. POPRAVAK 2b: šire prepoznavanje pisanja kroz shell -------------------
# Tri agenta u tri koraka pisala su izvore kroz shell. Oblici koji su se VIDJELI u
# naredbi, a hook ih nije hvatao: `sed --in-place`, `perl -i`, `python3 -c` s open(…,'w').

t("sed --in-place (dugi oblik) se bilježi",
   ec.bash_write_targets('cd /repo && sed --in-place "s/a/b/" tests/unit/x.h')[0]
   == ["/repo/tests/unit/x.h"])
t("sed -i (kratki oblik) i dalje radi",
   ec.bash_write_targets('cd /repo && sed -i "" "s/a/b/" tests/unit/pipeline_test_util.h')[0]
   == ["/repo/tests/unit/pipeline_test_util.h"])
t("perl -pi -e se bilježi, a zastavica nije meta",
   ec.bash_write_targets("cd /repo && perl -pi -e 's/a/b/' src/engine/ddl.cpp")[0]
   == ["/repo/src/engine/ddl.cpp"])
t("perl -i.bak se bilježi",
   ec.bash_write_targets("cd /repo && perl -i.bak -pe 's/a/b/' src/a.cpp")[0]
   == ["/repo/src/a.cpp"])
t("NEG: perl bez -i nije pisanje",
   ec.bash_write_targets("cd /repo && perl -ne 'print' src/a.cpp")[0] == [])
t("NEG: perl -pi bez datoteke ne bilježi izraz kao datoteku",
   ec.bash_write_targets("cd /repo && perl -pi -e 's/a/b/'")[0] == [])

t("python3 -c s open(…,'w') se bilježi",
   ec.interpreter_write_targets(
       "cd /repo && python3 -c \"open('src/engine/ddl.cpp','w').write(x)\"")[0]
   == ["/repo/src/engine/ddl.cpp"])
t("open(…, 'a') se bilježi",
   ec.interpreter_write_targets(
       'cd /repo && python3 -c "open(\'LOG.md\', \'a\').write(x)"')[0] == ["/repo/LOG.md"])
t("Path(...).write_text se bilježi",
   ec.interpreter_write_targets(
       "cd /repo && python3 -c \"Path('src/a.cpp').write_text(s)\"")[0] == ["/repo/src/a.cpp"])
t("NEG: open za čitanje nije pisanje",
   ec.interpreter_write_targets("cd /repo && python3 -c \"print(open('src/a.cpp').read())\"")[0]
   == [])
t("NEG: bez interpretera se uzorak ne primjenjuje (grep nad kodom)",
   ec.interpreter_write_targets("cd /repo && grep -n \"open('x.cpp','w')\" skripta.py")[0] == [])

# Sumnja, ne činjenica: tijelo heredoca nije u zapisu, pa se ne zna piše li.
t("`python3 - <<EOF` je sumnja na interpreterski upis",
   ec.interpreter_stdin(ec.compact_cmd("cd /repo && python3 - <<'EOF'\nkod\nEOF")))
t("`python3 -` iza cijevi je sumnja",
   ec.interpreter_stdin("cat skripta.py | python3 -"))
t("`python3 <<EOF` bez crtice je sumnja",
   ec.interpreter_stdin(ec.compact_cmd("python3 <<EOF\nkod\nEOF")))
t("NEG: `python3 -c` nije sumnja (tijelo je vidljivo)",
   not ec.interpreter_stdin("python3 -c \"print(1)\""))
t("NEG: `python3 -m pip install x` nije sumnja",
   not ec.interpreter_stdin("python3 -m pip install x"))
t("NEG: `python3 skripta.py` nije sumnja",
   not ec.interpreter_stdin("python3 .claude/hooks/tests/test_gate_izuzeca.py"))
t("NEG: spomen u navodnicima nije sumnja",
   not ec.interpreter_stdin('grep -n "python3 -" docs/AGENTI.md'))

# Sumnja se prikazuje kao neocjenjivo (None), nikad kao pad — pošten `python3 - <<EOF`
# koji samo računa ne smije oboriti nijedan gate.
g_sve = er.gateovi({**osnova, "shell_interpreter_suspect": ["python3 - <<EOF …EOF"]},
                   {"test-agent": ["tests/"]}, REPO)
t("sumnja na interpreter je zasebna stavka",
   any(n == "sumnja: interpreter kroz stdin" for n, _, _ in g_sve))
t("sumnja na interpreter nikad nije pad",
   all(s is not False for n, s, _ in g_sve if n == "sumnja: interpreter kroz stdin"))
t("NEG: bez sumnje nema stavke",
   not any(n == "sumnja: interpreter kroz stdin"
           for n, _, _ in er.gateovi(osnova, {"test-agent": ["tests/"]}, REPO)))

# --- 8b. Isto, ali kroz cijeli scan_transcript (dokaz da je ožičeno) ---------
# Regexi mogu biti točni, a polje svejedno ne stići do zapisa — točno to se dogodilo s
# `test_filtered` u prethodnom krugu. Zato jedan test ide kroz pravi transkript.

skan = ec.scan_transcript(os.path.join(KORIJEN, ".claude", "hooks", "tests",
                                       "transcript-v7.jsonl"))
t("scan: mjerodavan je puni ctest, ne kasniji filtrirani podskup",
   skan["test_counts"] == {"passed": 1121, "failed": 0} and skan["test_filtered"] is False)
t("scan: `sed --in-place` je zabilježen kao pisanje kroz shell",
   "/repo/tests/unit/pipeline_test_util.h" in skan["files_shell_written"])
t("scan: `python3 -c` s open(…,'w') je zabilježen kao pisanje kroz shell",
   "/repo/src/cli/repl.cpp" in skan["files_shell_written"])
t("scan: pisanje kroz shell je i u files_written",
   "/repo/src/cli/repl.cpp" in skan["files_written"])
t("scan: `python3 - <<EOF` je zabilježen kao sumnja",
   len(skan["shell_interpreter_suspect"]) == 1
   and skan["shell_interpreter_suspect"][0].startswith("python3 -"))
t("scan: sumnja ne ulazi u popis napisanih datoteka",
   not any("python3" in p for p in skan["files_written"]))

# --- 9. POPRAVAK 3.4: mjerodavno je najveće NEFILTRIRANO pokretanje ----------
# Zapis 205 (korak 10.3) nosio je „54 prošlo, 2 palo" iako je agent u istom runu pokrenuo
# puni ctest s 1121 prolazom — gate je uzimao ZADNJE pokretanje.

brojevi, filt = ec.mjerodavni_ishod([(False, {"passed": 1121, "failed": 0}),
                                     (True, {"passed": 54, "failed": 2})])
t("puni suite pobjeđuje kasnije filtrirano pokretanje",
   brojevi == {"passed": 1121, "failed": 0} and filt is False)

brojevi, filt = ec.mjerodavni_ishod([(False, {"passed": 50, "failed": 0}),
                                     (False, {"passed": 1121, "failed": 0})])
t("među nefiltriranima pobjeđuje veće", brojevi["passed"] == 1121)

brojevi, filt = ec.mjerodavni_ishod([(False, {"passed": 1120, "failed": 1}),
                                     (False, {"passed": 1121, "failed": 0})])
t("NEG: pad u punom suiteu ne prekriva kasnije zeleno pokretanje istog opsega",
   brojevi == {"passed": 1120, "failed": 1} and filt is False)

brojevi, filt = ec.mjerodavni_ishod([(True, {"passed": 10, "failed": 0}),
                                     (True, {"passed": 54, "failed": 2})])
t("bez nefiltriranog pokretanja ostaje zadnje filtrirano",
   brojevi == {"passed": 54, "failed": 2} and filt is True)

t("bez ijednog ishoda nema brojeva", ec.mjerodavni_ishod([]) == (None, None))

st, det = gate({**osnova, "test_counts": {"passed": 54, "failed": 2}, "test_filtered": True},
               "testovi zeleni")
t("poruka filtriranog pokretanja ne optužuje agenta da nije pokrenuo suite",
   st is None and "zdravlje punog suitea nije mjereno u ovom zapisu" in det)

# --- 10. POPRAVAK 3.1: prefiks područja mora poštovati granicu direktorija ----
# `rel()` vraća `src/cli` bez kose crte kad je zabilježena putanja sam direktorij, a
# područje je `src/cli/`, pa je ui-agentu u koraku 10.3 lažno prijavljen izlazak.

podrucja_ui = {"ui-agent": ["src/cli/", "src/ui/", "CMakeLists.txt"]}


def gate_ui(run, ime):
    for n, status, detalj in er.gateovi(run, podrucja_ui, REPO):
        if n == ime:
            return status, detalj
    return "NEMA", ""


ui_osnova = {"agent_type": "ui-agent", "schema": 6, "tools": {}, "bash_cmds": [],
             "files_shell_written": [], "tests_run": True}

st, det = gate_ui({**ui_osnova, "files_written": [f"{REPO}/src/cli"]}, "područje")
t("goli direktorij `src/cli` je unutar područja `src/cli/`", st is True)
st, _ = gate_ui({**ui_osnova, "files_written": [f"{REPO}/src/cli/repl.cpp"]}, "područje")
t("datoteka u `src/cli/` je unutar područja", st is True)
st, _ = gate_ui({**ui_osnova, "files_written": [f"{REPO}/CMakeLists.txt"]}, "područje")
t("točno ime datoteke je unutar područja", st is True)

# Gate NE smije oslabiti: stvarni prekršaji i dalje padaju.
for lose in ["src/engine/ddl.cpp", "build.py", "rebuild/x.cpp", "src/clipboard.cpp",
             "CMakeLists.txt.bak", "tests/unit/x.cpp", "LOG.md",
             ".claude/agent-memory/ui-agent/MEMORY.md"]:
    st, _ = gate_ui({**ui_osnova, "files_written": [f"{REPO}/{lose}"]}, "područje")
    t(f"NEG: `{lose}` i dalje obara područje", st is False)

t("u_podrucju: prazno područje ne propušta ništa", not er.u_podrucju("src/a.cpp", []))
t("u_podrucju: None područje ne puca", not er.u_podrucju("src/a.cpp", None))

# --- 11. POPRAVAK 3.2: token preusmjeravanja u ZATEČENIM zapisima -------------
# Hook ga više ne bilježi, ali zapis 164 (korak 9b.2) ga sadrži, a izvještaj ga je
# ponovno računao kao datoteku izvan područja.

st, det = gate_ui({**ui_osnova, "files_written": [f"{REPO}/2>", f"{REPO}/src/cli/repl.cpp"]},
                  "područje")
t("stari token `2>` se više ne broji kao putanja", st is True and "2>" not in det)
st, _ = gate_ui({**ui_osnova, "files_written": [f"{REPO}/&>", f"{REPO}/x<y"]}, "područje")
t("svi tokeni s `<`/`>` se odbacuju", st is True)
st, _ = gate_ui({**ui_osnova, "files_written": [f"{REPO}/2>", f"{REPO}/src/engine/ddl.cpp"]},
                "područje")
t("NEG: stvarni prekršaj uz token i dalje pada", st is False)

t("rel_putanje odbacuje tokene preusmjeravanja",
   er.rel_putanje([f"{REPO}/2>", f"{REPO}/src/a.cpp", "/izvan/repoa/x.cpp", None], REPO)
   == ["src/a.cpp"])

# --- 12. POPRAVAK 3.3: agent bez definiranog područja je NEOCJENJIV ----------
# `general-purpose` nema ulogu pa nema ni granice; izmišljati ih znači zamijeniti
# mjerenje nagađanjem. Status None („nije mjereno"), nikad False.

st, det = gate_ui({**ui_osnova, "agent_type": "general-purpose",
                   "files_written": [f"{REPO}/.claude/tools/eval_report.py"]}, "područje")
t("nepoznat agent daje None, ne pad", st is None and "nepoznat agent" in det)
st, _ = gate_ui({**ui_osnova, "agent_type": "", "files_written": [f"{REPO}/src/a.cpp"]},
                "područje")
t("agent bez imena također daje None", st is None)

# --- 13. POPRAVAK 2a: provjera stanja repozitorija (nije per-run gate) -------
# Hvata ŠTETU (neformatirana datoteka u stablu) bez obzira na to kako je nastala, i
# namjerno se NE pripisuje nijednom runu — zapisi su povijest, a clang-format je sadašnjost.

status, lose, razlog = er.provjeri_format(REPO)
t("provjera formata vraća True/False/None, nikad iznimku",
   status in (True, False, None) and isinstance(lose, list) and isinstance(razlog, str))
t("provjera formata ne pripisuje nalaz runu (nije među gateovima)",
   not any("clang-format" in n for n, _, _ in er.gateovi(osnova, {}, REPO)))

status2, lose2, razlog2 = er.provjeri_format("/nepostojeci/repo")
t("nedostupan git daje None (nije mjereno), ne pad", status2 is not False)


def probni_repo():
    """Minimalan git repo s jednom neformatiranom i jednom urednom datotekom.

    Dokaz da provjera hvata ŠTETU: datoteka je ovdje napisana „kroz shell" (običan upis
    bez clang-formata), točno kao u koracima 9c.1, 10.1 i 10.3."""
    d = tempfile.mkdtemp(prefix="lusql-fmt-")
    shutil.copy(os.path.join(KORIJEN, ".clang-format"), os.path.join(d, ".clang-format"))
    with open(os.path.join(d, "lose.cpp"), "w", encoding="utf-8") as f:
        f.write("int   f( int a ,int b ){return a+b ;}\n")
    # Uredna inačica se dobije od samog clang-formata, a ne ručnim pogađanjem stila:
    # stil projekta (.clang-format) ne dopušta tijelo funkcije u istom retku.
    uredno = subprocess.run(["clang-format", "--assume-filename=dobro.cpp"], cwd=d,
                            input="int   f( int a ,int b ){return a+b ;}\n",
                            capture_output=True, text=True, timeout=30).stdout
    with open(os.path.join(d, "dobro.cpp"), "w", encoding="utf-8") as f:
        f.write(uredno)
    with open(os.path.join(d, "nije_cpp.txt"), "w", encoding="utf-8") as f:
        f.write("int   f( ){ }\n")
    subprocess.run(["git", "init", "-q"], cwd=d, capture_output=True, timeout=20)
    return d


if shutil.which("clang-format") and shutil.which("git") and \
        os.path.isfile(os.path.join(KORIJEN, ".clang-format")):
    probni = probni_repo()
    try:
        status3, lose3, _ = er.provjeri_format(probni)
        t("neformatirana nepraćena datoteka se prijavljuje",
           status3 is False and lose3 == ["lose.cpp"])
        t("NEG: uredna datoteka se ne prijavljuje", "dobro.cpp" not in lose3)
        t("NEG: datoteka koja nije C++ se ne provjerava", "nije_cpp.txt" not in lose3)
        subprocess.run(["clang-format", "-i", "lose.cpp"], cwd=probni,
                       capture_output=True, timeout=30)
        status4, lose4, _ = er.provjeri_format(probni)
        t("nakon clang-format -i provjera je zelena", status4 is True and lose4 == [])
    finally:
        shutil.rmtree(probni, ignore_errors=True)
else:
    t("provjera formata: clang-format/git/.clang-format nisu dostupni — preskočeno", True)

# --- 14. POPRAVAK 4.1: fantomske mete pisanja u ZATEČENIM zapisima -----------
# Hook više ne bilježi ni razlomljene putanje ni izvore `cp`-a, ali zapisi iz koraka
# 11b.4 i 11c.2 ih sadrže, a izvještaj ih čita iznova. Druga brava: meta koju same
# naredbe runa opovrgavaju ne broji se. Rezana ili neraščlanjiva naredba NE dokazuje
# ništa, pa se iz nje meta ne odbacuje.

CP_IZVOR = ('cd "/put s razmacima/lusql" && rm -rf $S/neg && mkdir -p $S/neg && '
            "cp -R CMakeLists.txt cmake include src tests bench $S/neg/ 2>/dev/null")
CP_RAZLOMLJENA = ('S=/scratch; cp "/put s razmacima/5. semestar/AI agenti/x.cpp" '
                  "$S/neg/tests/unit/x.cpp; cd $S/neg && cmake --build b")

t("izvor `cp`-a nije meta pisanja (`cmake` iz koraka 11b.4)",
   er.fantomske_mete(["cmake"], [CP_IZVOR]) == {"cmake"})
t("fragment razlomljene putanje nije meta (`semestar/AI` iz koraka 11c.2)",
   er.fantomske_mete(["semestar/AI"], [CP_RAZLOMLJENA]) == {"semestar/AI"})
t("odredište `cp`-a ostaje meta",
   er.fantomske_mete(["$S/neg/tests/unit/x.cpp"], [CP_RAZLOMLJENA]) == set())

# Prave mete MORAJU preživjeti — inače gate tiho propušta pisanje izvan područja.
for cmd, meta in [('cd "/put s razmacima" && ./alat > out.txt', "out.txt"),
                  ('cd "/put s razmacima" && cat > docs/x.md <<EOF …EOF', "docs/x.md"),
                  ('sed -i "" "s/a/b/" src/b.cpp', "src/b.cpp"),
                  ("cp a.cpp dst/x.cpp", "dst/x.cpp"),
                  ("tee tests/unit/x.cpp", "tests/unit/x.cpp"),
                  ("python3 -c \"open('src/engine/ddl.cpp','w').write(x)\"",
                   "src/engine/ddl.cpp")]:
    t(f"NEG: `{meta}` je stvarna meta i ne smije se odbaciti",
       er.fantomske_mete([meta], [cmd]) == set())

t("NEG: meta koja se u naredbama ne spominje ostaje (naredba je rezana)",
   er.fantomske_mete(["src/a.cpp"], ["git status --short"]) == set())
t("NEG: bez naredbi se ništa ne odbacuje",
   er.fantomske_mete(["src/a.cpp"], []) == set())
t("NEG: meta iz neraščlanjivog repa ostaje",
   er.fantomske_mete(["src/a.cpp"], ["echo 'nezatvoreno src/a.cpp"]) == set())

st, _ = gate2({**pod_osnova, "files_written": [f"{REPO}/cmake"],
               "files_shell_written": [f"{REPO}/cmake"], "bash_cmds": [CP_IZVOR]}, "područje")
t("gate 'područje' ne pada na izvoru `cp`-a", st is True)
st, _ = gate2({**pod_osnova, "files_written": [f"{REPO}/cmake"],
               "files_shell_written": [f"{REPO}/cmake"],
               "bash_cmds": [CD + "echo x > cmake"]}, "područje")
t("NEG: stvarno pisanje u `cmake` i dalje obara područje", st is False)
t("NEG: meta koju je napisao alat (Write/Edit) se ne odbacuje",
   gate2({**pod_osnova, "files_written": [f"{REPO}/src/a.cpp"], "files_shell_written": [],
          "bash_cmds": [CD + "clang-format --dry-run src/a.cpp"]}, "područje")[0] is False)

# --- 15. POPRAVAK 4.2: provjera CI-ja je čitanje -----------------------------
# Gate "testovi pokrenuti" padao je na runovima koji su bili čista provjera commita ili
# PR-a (koraci 9a.3 i 12.1), gdje nema što pokrenuti: `gh run watch`, test-izrazi s
# `$(git …)`, `2>&1` i filtri `awk`/`cat -et` obarali su izuzeće.


def provjera(cmd):
    return er.samo_git_provjera({"bash_cmds": [cmd], "files_written": [],
                                 "files_shell_written": []})


for cita in ['timeout 560 gh run watch 4850 --interval 60 >/dev/null 2>&1; '
             'gh run view 4850 --json status,conclusion',
             'gh pr checks 30 2>&1 | head -20',
             'gh run list --branch faza-11 --limit 5 2>&1',
             'gh api repos/Strumbi/lusql/actions/jobs/149/logs 2>&1 | grep -a passed | head',
             'timeout 500 gh event listen --resource https://x/pull/30 --timeout 8m | tail -3',
             'for i in 1 2 3; do s=$(gh run view 4850 --json status --jq .status); '
             '[ "$s" = completed ] && break; sleep 60; done; gh run view 4850 --json status',
             '[ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] && echo SYNCED',
             'test "$(git branch --show-current)" = main',
             'echo "branch: $(git branch --show-current)"; git status --short',
             'git show --stat HEAD | cat -et',
             'git log -1 --pretty=%B | cat -A',
             "git log -1 --pretty=%B | sed '/^$/d' | tail -n 1",
             '[ "$(git log -1 --pretty=%B | sed \'/^$/d\' | tail -n 1)" = '
             '"Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>" ] && echo EXACT',
             "git status --short; awk '/Faza 9/{f=1} /Faza 10/{f=0} f' PLAN.md "
             "| grep -nE '^(###|- \\[)' | cut -c1-90",
             'git log -1 --format=%H; git status -sb | head -3']:
    t(f"`{cita[:52]}…` je čitanje", provjera(CD + cita))

# Proširenje NE smije propustiti ništa što mijenja stanje.
for mutira in ['gh run rerun 4850', 'gh run cancel 4850', 'gh pr merge 30',
               'gh pr create --fill', 'gh pr comment 30 --body x', 'gh pr edit 30',
               'gh api repos/x/y/issues -X POST -f title=x',
               'gh api repos/x/y/issues --method POST',
               'gh run watch 4850 > out.txt',
               'gh run watch 4850 &> out.txt',
               'gh run watch 4850 >& out.txt',
               'git status 2>> greske.log',
               'echo "$(git status)" > out.txt',
               'for i in 1 2; do rm -rf x; done',
               '[ "$(touch f)" = x ]',
               'git status; gh run view 4850 --json status | sed -i x f',
               'git log | sed -n "w out"',
               '[ -f x ] && ctest --test-dir build',
               'git status; cmake -S . -B build']:
    t(f"NEG: `{mutira[:50]}` nije čista provjera", not provjera(CD + mutira))

t("NEG: bez ijedne git/gh naredbe to nije git provjera",
   not provjera(CD + "cat LOG.md | head -20"))

# `case` je jedina ključna riječ kojoj tijelo ostaje u istom segmentu (`_segmenti` reže
# po `;`, a grana završava s `;;`), pa se ne smije tretirati kao prazan segment.
for pise in ["case x in x) touch f;; esac",
             "case $x in a) rm -rf d;; b) echo ok;; esac",
             "case x in x) sed -i s/a/b/ f;; esac"]:
    t(f"NEG: `git status; {pise}` ne smije proći kao provjera",
       not provjera(CD + "git status; " + pise))

for cita in ["for i in 1 2; do echo $i; done",
             "if git diff --quiet; then echo clean; fi",
             "while true; do sleep 1; done",
             "for i in 1 2 3; do s=$(gh run view 1 --json status --jq .status); "
             '[ "$s" = completed ] && break; sleep 60; done']:
    t(f"`git status; {cita[:38]}…` i dalje prolazi", provjera(CD + "git status; " + cita))
t("NEG: `for … do touch f; done` i dalje pada",
   not provjera(CD + "git status; for i in 1 2; do touch f; done"))

# Rupa iz prvog kruga ovog popravka (našao test-agent): pražnjenje dvostrukih navodnika
# (uvedeno zbog `"Co-Authored-By: … <noreply@anthropic.com>"`) sakrilo je `>`, `|` i
# `system(` unutar awk skripte, pa je awk koji PIŠE prolazio kao čista git provjera.
# Skripta se u dvostruke navodnike stavlja jednako kao i u jednostruke, pa se naredbama
# koje argument tumače kao program navodnici ne prazne.
for pise in ['awk "{print > \\"f\\"}" x',
             'awk "BEGIN{system(\\"touch f\\")}"',
             'awk "{print | \\"tee f\\"}" x',
             "awk '{print > \"f\"}' x",
             "awk 'BEGIN{system(\"touch f\")}'",
             'awk "{print}" f > out',
             'awk -i inplace "{print}" f',
             'sed "w out" f',
             'sed "s/a/b/w out" f',
             'sed -e "s/a/b/w out" f',
             "sed 's/a/b/w out' f",
             'sed -i "" "s/a/b/" f',
             'sed --in-place "s/a/b/" f']:
    t(f"NEG: `git status; {pise}` piše i ne smije proći",
       not provjera(CD + "git status; " + pise))

# Druga rupa istog kruga: `_sed_cita` je gledao samo `-i…` i slovo `w`, a GNU sed ima i
# naredbu `e` (`sed "1e touch f"`) i zastavicu `s///e` — obje pokreću ljusku. Na macOS-u
# (BSD sed) se ne vide, na CI-ju (GNU sed) rade. Zato je provjera prešla na WHITELIST
# oblika skripte. Isto vrijedi za awk, koji ljusku pokreće i cijevi (`print | "naredba"`),
# što `_SEGMENT_PISE_RE` ne vidi.
for pise in ['sed "s/a/b/e" x', 'sed "1e touch f" x', "sed '1e touch f' x",
             "sed 's/a/b/e' x", 'sed -e "s/a/b/e" x', 'sed -f prog.sed f',
             "sed 's/a/b/' -i f", 'sed "r /etc/passwd" f', 'sed "W out" f',
             'awk \'{print | "touch f"}\' x', 'awk \'{print "x" | "sh"}\' x',
             'awk \'BEGIN{"id" | getline v}\'', 'awk -f prog.awk x',
             'gh api repos/x -XPOST -ftitle=z', 'gh api repos/x --input b.json',
             'gh api repos/x -X DELETE', 'gh run download 123']:
    t(f"NEG: `git status; {pise}` izvršava ili piše i ne smije proći",
       not provjera(CD + "git status; " + pise))

# Zatečeni oblici (prolazili su i na HEAD-u, nisu uvedeni ovim krugom): čitajuća git
# podnaredba koja kroz konfiguraciju ili zastavicu pokrene proizvoljnu naredbu.
for pise in ["git -c core.pager='touch f' log", "git -ccore.pager=touch log",
             "git -c alias.x='!touch f' log", "git grep -Oless foo",
             "git ls-remote --upload-pack=touch .", "git --exec-path=/tmp/zlo status"]:
    t(f"NEG: `{pise}` pokreće naredbu i nije čitanje", not provjera(CD + pise))

# Pošteni filtri moraju i dalje prolaziti — inače popravak ubija izuzeće koje štiti.
for cita in ["awk '/Faza 9/{f=1} /Faza 10/{f=0} f' PLAN.md",
             'awk "{print \\$1}" PLAN.md | head -3',
             "awk -F: '{print \\$1}' PLAN.md",
             "sed -n '1,60p' PLAN.md",
             "sed -n 148,156p docs/AGENTI.md",
             "sed '/^$/d' PLAN.md | tail -n 1",
             "sed 's/e/x/' PLAN.md",
             "sed '/test/d' PLAN.md",
             "sed 's/a/b/g;s/c/d/' PLAN.md",
             "sed -e 's/a/b/' PLAN.md",
             "git -c color.ui=false log --oneline -3",
             "gh api repos/Strumbi/lusql/actions/jobs/149/logs | head"]:
    t(f"`git status; {cita[:40]}…` je čitanje", provjera(CD + "git status; " + cita))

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
