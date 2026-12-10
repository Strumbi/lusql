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
import re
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
    # REGRESIJA (1. lažni pozitiv): token preusmjeravanja `2>` se bilježio kao meta, a
    # stvarna meta (`tests/unit/x.cpp`) se gubila.
    ("regresija: `2>&1` iza `sed -i` nije meta, a prava meta se hvata",
     f'cd "{REPO}" && sed -i.bak "s/a/b/" tests/unit/x.cpp 2>&1; ls',
     [f"{REPO}/tests/unit/x.cpp"], False),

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

    # --- 3. lažni pozitiv: `cp|mv|install` s VIŠE izvora -------------------------
    # Izmjereno na runu a1afb02a (segment 43): stari uzorak je čitao „izvor pa odredište",
    # uzeo DRUGI operand (`cmake`) i lažno srušio gate „područje". Odredište je zadnji.
    ("cp s više izvora: meta je zadnji operand, ne drugi",
     f'cd "{REPO}" && cp -R CMakeLists.txt cmake include src tests bench "$S/neg/"',
     [], False),
    ("cp s više izvora u razriješeno odredište",
     f'cd "{REPO}" && cp -R CMakeLists.txt cmake include src tests bench kopija/',
     [f"{REPO}/kopija"], False),
    ("cp s dva operanda i dalje radi",
     f'cd "{REPO}" && cp src/a.cpp src/b.cpp',
     [f"{REPO}/src/b.cpp"], False),
    ("mv s preusmjeravanjem iza mete",
     f'cd "{REPO}" && mv old.cpp new.cpp 2>&1 | tail -1',
     [f"{REPO}/new.cpp"], False),
    ("`-t DEST` okreće redoslijed: meta je uz zastavicu, ne zadnji operand",
     f'cd "{REPO}" && cp -t src/gen a.cpp b.cpp',
     [f"{REPO}/src/gen"], False),
    ("`--target-directory=DEST` jednako",
     f'cd "{REPO}" && install -m 644 --target-directory=include/lusql a.h b.h',
     [f"{REPO}/include/lusql"], False),
    ("ime datoteke s `-t` u sredini nije zastavica",
     f'cd "{REPO}" && cp src/a-t.cpp src/b.cpp',
     [f"{REPO}/src/b.cpp"], False),

    # --- 4. lažni pozitiv: razlomljena putanja s razmakom ------------------------
    # Izmjereno na runu aa0f1670 (segment 46): putanja repoa sadrži razmake, pa je stari
    # uzorak presjekao citirani argument i zabilježio fragment `semestar/AI`.
    ("citirani izvor s razmacima ne smije dati fragment",
     'cp "/Users/x/Algebra/kolegiji/5. semestar/AI agenti/Projekt/lusql/t.cpp" dst.cpp',
     ["dst.cpp"], False),
    ("citirani izvor s razmacima, meta u neproširenoj varijabli",
     'cp "/Users/x/5. semestar/AI agenti/lusql/t.cpp" $S/neg/t.cpp; cd $S/neg',
     [], False),
    ("citirani izvor s razmacima, meta je `.` (trenutni direktorij)",
     f'cd "{SCRATCH}" && cp "/Users/x/5. semestar/AI agenti/lusql/.clang-format" .',
     [], False),
]

# Druga linija obrane za razlomljene putanje, neovisna o uzorku za `cp`: meta koja počinje
# unutar navodnika, a uzorak uvodni navodnik nije pojeo, odbacuje se. Testira se izravno
# uzorkom koji uzima fiksni (drugi) operand — upravo onim oblikom koji je proizveo
# `semestar/AI` — da popravak ostane pokriven i ako se uzorak za `cp` jednom opet promijeni.
FIKSNI_DRUGI_OPERAND_RE = (
    re.compile(r"\bcp\s+(?:-\S+\s+)*\S+\s+(['\"]?)([^\s'\"|;&<>]+)\1"),
)
RAZLOMLJENA = 'cp "/Users/x/Algebra/kolegiji/5. semestar/AI agenti/lusql/t.cpp" dst.cpp'
# Isti uzorak nad CITIRANOM metom bez razmaka mora i dalje raditi — inače bi zaštita
# gutala i ispravne pogotke.
CITIRANA_META = 'cp izvor.cpp "dst.cpp"'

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

    dodatni = 1
    for opis, cmd, ocekivano in (
            ("zaštita od razlomljene putanje vrijedi i za uzorak s fiksnim operandom",
             RAZLOMLJENA, []),
            ("zaštita ne guta ispravno citiranu metu", CITIRANA_META, ["dst.cpp"])):
        dodatni += 1
        putanje, _ = ec.bash_targets(cmd, FIKSNI_DRUGI_OPERAND_RE)
        if putanje != ocekivano:
            pali += 1
            print(f"PALO: {opis}\n  naredba:   {cmd}\n"
                  f"  očekivano: {ocekivano}\n  dobiveno:  {putanje}")
        else:
            print(f"ok: {opis}")

    print(f"\n{len(SLUCAJEVI) + dodatni} testova, palih: {pali}")
    return 1 if pali else 0


if __name__ == "__main__":
    sys.exit(main())
