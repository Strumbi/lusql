#!/usr/bin/env python3
"""Testovi za bash_targets() iz eval_capture.py — prepoznavanje pisanja kroz shell.

Pokretanje iz korijena repoa:
    python3 .claude/hooks/tests/test_bash_targets.py

Gate "područje" je jedina automatska zaštita od pisanja izvan područja agenta, pa su
negativni slučajevi (ne smije se zabilježiti) i pozitivni (mora se zabilježiti) jednako
važni: lažni pozitiv troši vrijeme na istragu, a lažni negativ propušta stvarni prekršaj.

Negativni slučajevi su stvarne naredbe izmjerene u fazi 7 (vidi LOG.md).
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import eval_capture as ec  # noqa: E402

REPO = "/repo"
SCRATCH = "/private/tmp/scratch"

# (opis, naredba, očekivane putanje, očekivano nepouzdano)
SLUCAJEVI = [
    # --- negativni: NE smije se zabilježiti kao pisanje u repo ---
    ("`>` unutar navodnicima omeđenog grep uzorka",
     f'cd "{REPO}" && grep -n "std::vector<Assignment> as" -A2 src/sql/ast.h',
     [], False),
    ("drugi `cd` u neproširenu varijablu — relativne putanje iza njega se ne broje",
     f'cd "{REPO}" && cmake --build build 2>&1 | head; S="{SCRATCH}"; '
     'cd "$S" && ./p < in.txt > out3.txt; diff out2.txt out3.txt',
     [], True),
    ("preusmjeravanje na /dev/null nije pisanje",
     f'cd "{REPO}" && ctest --test-dir build > /dev/null 2>&1',
     [], False),
    ("neproširena varijabla u samoj putanji",
     f'cd "{REPO}" && echo x > $OUT/index',
     [], False),

    # --- pozitivni: MORA se zabilježiti ---
    ("relativni `cd` pomiče bazu",
     'cd tests && cat > unit/x.cpp <<EOF\nsadržaj\nEOF',
     ["tests/unit/x.cpp"], False),
    ("pisanje bez ijednog `cd`",
     "echo x > src/a.cpp",
     ["src/a.cpp"], False),
    ("sed -i nad izvorom",
     f'cd "{REPO}" && sed -i "" "s/a/b/" src/b.cpp',
     [f"{REPO}/src/b.cpp"], False),
    ("`sh -c` ne smije postati slijepa točka",
     'bash -c "echo x > src/a.cpp"',
     ["src/a.cpp"], False),
    ("cilj u navodnicima se i dalje hvata (`>` je IZVAN para)",
     f'cd "{REPO}" && cat > "docs/dokument.md"',
     [f"{REPO}/docs/dokument.md"], False),
    # POZNATO OGRANIČENJE, ne regresija: klasa [^\s...]+ u prvom regexu stane na razmaku,
    # pa se navodnicima omeđena putanja S RAZMAKOM nikad nije hvatala. Test to drži
    # zabilježenim umjesto da ostane nepoznato. Širenje regexa nije u opsegu ovog /uci.
    ("poznato ograničenje: putanja s razmakom u navodnicima se ne hvata",
     f'cd "{REPO}" && cat > "docs/moj dokument.md"',
     [], False),
    ("povratak u repo nakon scratchpada ponovno omogućuje mjerenje",
     f'cd "{SCRATCH}" && ./p > out.txt; cd "{REPO}" && echo x > src/c.cpp',
     [f"{SCRATCH}/out.txt", f"{REPO}/src/c.cpp"], False),
]

# `touch` mijenja samo mtime; mora ostati izvan pisanja, a unutar mtime putanja.
MTIME_CMD = f'cd "{REPO}" && touch src/sql/tokenizer.cpp && cmake --build build'


def main():
    pali = 0
    for opis, cmd, ocekivano, ocek_nepouzdano in SLUCAJEVI:
        putanje, nepouzdano = ec.bash_write_targets(cmd)
        if putanje != ocekivano or nepouzdano != ocek_nepouzdano:
            pali += 1
            print(f"PALO: {opis}\n  naredba:   {cmd}\n"
                  f"  očekivano: {ocekivano} nepouzdano={ocek_nepouzdano}\n"
                  f"  dobiveno:  {putanje} nepouzdano={nepouzdano}")
        else:
            print(f"ok: {opis}")

    putanje, _ = ec.bash_write_targets(MTIME_CMD)
    mtime, _ = ec.bash_mtime_targets(MTIME_CMD)
    if putanje != [] or mtime != [f"{REPO}/src/sql/tokenizer.cpp"]:
        pali += 1
        print(f"PALO: touch se ne smije brojati kao pisanje\n"
              f"  pisanje={putanje} mtime={mtime}")
    else:
        print("ok: touch se bilježi kao mtime, ne kao pisanje")

    print(f"\n{len(SLUCAJEVI) + 1} testova, palih: {pali}")
    return 1 if pali else 0


if __name__ == "__main__":
    sys.exit(main())
