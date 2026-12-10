#!/usr/bin/env python3
"""Testovi za `.claude/hooks/guard_shell_writes.py` — zabrana pisanja izvora kroz shell.

Pokretanje iz korijena repoa:
    python3 .claude/hooks/tests/test_guard_shell_writes.py

Hook se pokreće kao pravi proces, s payloadom na stdin, jer se mjeri upravo ono što
Claude Code gleda: IZLAZNI KOD. Obje strane su jednako važne, ali nisu jednako skupe:
  - propušteno pisanje kroz shell stoji jedan prljav CI (gate u `eval_report.py` ga
    svejedno vidi),
  - LAŽNO BLOKIRANJE zaustavlja agenta usred posla i stoji cijeli krug.
Zato je skupina „propušta" ovdje veća od skupine „blokira": ona čuva pravilo da hook
radije propusti nego da lažno blokira.
"""
import json
import os
import subprocess
import sys

KORIJEN = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
HOOK = os.path.join(KORIJEN, ".claude", "hooks", "guard_shell_writes.py")
FIXTURI = os.path.join(KORIJEN, ".claude", "hooks", "tests")
SCRATCH = "/private/tmp/claude-501/sesija/scratchpad"

slucajevi = []


def pokreni(payload, project=None):
    """(izlazni kod, stdout, stderr) hooka za zadani payload."""
    okolina = dict(os.environ, CLAUDE_PROJECT_DIR=project or KORIJEN)
    p = subprocess.run([sys.executable, HOOK], input=json.dumps(payload),
                       capture_output=True, text=True, timeout=20, env=okolina)
    return p.returncode, p.stdout, p.stderr


def t(ime, uvjet):
    slucajevi.append((ime, bool(uvjet)))


def iz_fixturea(ime):
    with open(os.path.join(FIXTURI, ime), encoding="utf-8") as f:
        return json.load(f)


def osnova(cmd, **kw):
    p = {"hook_event_name": "PreToolUse", "session_id": "FIXTURE-TEST",
         "cwd": KORIJEN, "tool_name": "Bash", "agent_id": "ag-1",
         "tool_input": {"command": cmd}}
    p.update(kw)
    return p


def blokira(opis, cmd, project=None, **kw):
    kod, out, err = pokreni(osnova(cmd, **kw), project)
    t(f"BLOK: {opis}", kod == 2)
    t(f"BLOK: {opis} — ništa na stdout", out == "")
    return err


def propusta(opis, cmd, project=None, **kw):
    kod, out, err = pokreni(osnova(cmd, **kw), project)
    t(f"PROP: {opis}", kod == 0 and out == "" and err == "")


# --- 1. Blokira autorsko pisanje izvora kroz shell ---------------------------
# Stvarni obrazac iz eval zapisa: `sed -i` i heredoc umjesto alata Write/Edit.

err = blokira("sed -i nad .cpp", "sed -i '' 's/a/b/' src/engine/analyzer.cpp")
t("poruka imenuje blokiranu datoteku", "src/engine/analyzer.cpp" in err)
t("poruka kaže što raditi umjesto toga", "Write" in err and "Edit" in err)
t("poruka objašnjava razlog (clang-format)", "clang-format" in err)

err = blokira("cat > nad .h kroz heredoc",
              "cat > src/common/value.h <<'EOF'\n#pragma once\nstruct V {};\nEOF")
t("heredoc: poruka imenuje .h datoteku", "src/common/value.h" in err)

blokira("dopisivanje `>>` u CMakeLists.txt",
        'echo "add_subdirectory(bench)" >> CMakeLists.txt')
blokira("prepisivanje `>` ugniježđenog CMakeLists.txt", "echo x > tests/CMakeLists.txt")
blokira("*.cmake", "echo 'set(X 1)' > cmake/warnings.cmake")
blokira("tee nad .hpp", "echo x | tee src/sql/ast.hpp")
blokira("sed --in-place nad .cc", "sed --in-place 's/a/b/' src/cli/main.cc")
blokira("perl -pi nad .hh", "perl -pi -e 's/a/b/' src/common/tri.hh")
# Apsolutna putanja se mjeri naspram korijena projekta. Korijen ovog repoa sadrži razmake,
# pa bi necitirana apsolutna putanja bila razlomljena (poznato ograničenje vađenja putanja);
# zato se ovaj slučaj vrti nad korijenom bez razmaka.
blokira("apsolutna putanja u projekt", "echo x > /repo/src/engine/planner.cpp",
        project="/repo")
propusta("apsolutna putanja u DRUGI projekt je izvan dosega",
         "echo x > /drugi/repo/src/engine/planner.cpp", project="/repo")
propusta("poznato ograničenje: citirana apsolutna putanja s razmakom se ne hvata "
         "(radije propusti)",
         f'echo x > "{os.path.join(KORIJEN, "src", "engine", "planner.cpp")}"')
blokira("`cd` u poddirektorij pomiče bazu u izvor",
        "cd src/storage && cat > pager.cpp <<EOF\nkod\nEOF")
blokira("pisanje u `sh -c` omotu", 'bash -c "echo x > src/a.cpp"')
blokira("vidljivo tijelo interpretera",
        "python3 -c \"open('src/engine/ddl.cpp','w').write('kod')\"")
blokira("tijelo heredoca predano interpreteru",
        "python3 - <<EOF\nopen('src/engine/ddl.cpp', 'w').write('kod')\nEOF")

kod, _, _ = pokreni(iz_fixturea("shell_subagent_sed_cpp.json"))
t("fixture shell_subagent_sed_cpp.json: blokiran", kod == 2)

# --- 2. Glavna nit NIJE blokirana --------------------------------------------
# Bez ovoga bi hook blokirao korisnika i orkestratora; `agent_type` postoji i na glavnoj
# niti sesije pokrenute s `--agent`, pa signal mora biti `agent_id`.

kod, out, err = pokreni(iz_fixturea("shell_main_sed_cpp.json"))
t("glavna nit piše izvor kroz shell bez smetnje", kod == 0)
t("glavna nit: ništa na stdout", out == "")
t("glavna nit: ništa na stderr", err == "")

kod, _, _ = pokreni({"hook_event_name": "PreToolUse", "cwd": KORIJEN, "tool_name": "Bash",
                     "agent_type": "engine-agent",
                     "tool_input": {"command": "sed -i '' 's/a/b/' src/a.cpp"}})
t("NEG: sam `agent_type` bez `agent_id` NE znači subagent", kod == 0)

# --- 3. LOG.md: izričit izuzetak za docs-agenta -------------------------------
# `.claude/agents/docs-agent.md` dopušta dopisivanje na kraj LOG.md kroz shell, jer `Edit`
# ondje traži jedinstven anchor u dnevniku od 1800+ redaka. Isto kodira DOCS_SHELL_OK.

kod, out, err = pokreni(iz_fixturea("shell_docs_log.json"))
t("fixture shell_docs_log.json: dopisivanje u LOG.md prolazi", kod == 0)
t("LOG.md: ništa na stderr", err == "")
propusta("`>> LOG.md` bez heredoca", 'echo "- korak 11.4" >> LOG.md')
propusta("tijelo heredoca koje spominje izvore nije naredba",
         "cat >> LOG.md <<'EOF'\nPromijenjen src/a.cpp; vidi `sed -i src/b.cpp`.\nEOF")

# --- 4. Sve ostalo prolazi ----------------------------------------------------
# Ovo je glavnina testa: hook radije propusti nego lažno blokira.

propusta("čitanje", "cat src/engine/analyzer.cpp")
propusta("grep", 'grep -rn "std::vector<Row> rows" src/ include/')
propusta("grep s `>` u uzorku", 'grep -n "a > b" src/a.cpp')
propusta("git status", "git status --short")
propusta("git checkout vraća izvor, ali ga ne sastavlja", "git checkout -- src/a.cpp")
propusta("git diff u datoteku koja nije izvor", "git diff > /tmp/d.patch")
propusta("build", "cmake --build build 2>&1 | tail -20")
propusta("test", "ctest --test-dir build --output-on-failure")
propusta("izlaz testa u datoteku unutar build/", "ctest --test-dir build > build/out.txt")
propusta("generirani izvor pod build/", "echo x > build/gen/version.cpp")
propusta("pisanje u scratchpad", f"cat > {SCRATCH}/proba.cpp <<EOF\nint main(){{}}\nEOF")
propusta("pisanje u /tmp", "echo x > /tmp/t.cpp")
propusta("`cd` u scratchpad pa pisanje", f"cd {SCRATCH} && echo x > proba.cpp")
propusta("`cd` u neproširenu varijablu — putanja se ne razrješava, pa se ne blokira",
         'S="$SCRATCH"; cd "$S" && cat > proba.cpp <<EOF\nkod\nEOF')
propusta("datoteka koja nije izvor", "echo x > docs/biljeske.md")
propusta("preusmjeravanje na /dev/null", "ctest --test-dir build > /dev/null 2>&1")
propusta("mv ne sastavlja sadržaj (preimenovanje nema zamjenu među alatima)",
         "mv src/a.cpp src/b.cpp")
propusta("cp ne sastavlja sadržaj", "cp src/a.cpp src/b.cpp")
propusta("rm ne mijenja sadržaj", "rm -f src/a.cpp")
propusta("mkdir", "mkdir -p src/novi")
propusta("clang-format -i je formatiranje, ne pisanje", "clang-format -i src/a.cpp")
propusta("touch mijenja samo mtime", "touch src/a.cpp && cmake --build build")

kod, _, _ = pokreni(osnova("echo x > src/a.cpp", tool_name="Write"))
t("drugi alat se ne dira", kod == 0)
kod, _, _ = pokreni(osnova("echo x > src/a.cpp", hook_event_name="PostToolUse"))
t("drugi događaj se ne dira", kod == 0)
kod, _, _ = pokreni(osnova("", tool_input={}))
t("poziv bez naredbe prolazi", kod == 0)

# --- 5. Hook se nikad ne ruši --------------------------------------------------

okolina = dict(os.environ, CLAUDE_PROJECT_DIR=KORIJEN)
for ulaz, opis in (("{nije json,,", "neispravan JSON"), ("", "prazan ulaz"),
                   ("[]", "JSON koji nije objekt")):
    p = subprocess.run([sys.executable, HOOK], input=ulaz, capture_output=True,
                       text=True, timeout=20, env=okolina)
    t(f"{opis} ne ruši hook (izlaz 0, prazan stdout)",
      p.returncode == 0 and p.stdout == "")

kod, _, _ = pokreni(osnova("echo x > src/a.cpp", tool_input={"command": ["nije", "niz"]}))
t("naredba krivog tipa ne ruši hook", kod == 0)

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
