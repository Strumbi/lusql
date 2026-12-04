# Golden testovi

Svaki `<ime>.sql` se izvrsi kao `lusql <ime>.sql` (script mode, faza 10), a izlaz (stdout+stderr) usporedi s checked-in `<ime>.out`.
Pokretanje: `cmake --build build --target golden`; `.out` datoteke se regeneriraju samo namjerno s `--target golden-update` (ili `run_golden.sh <lusql> <dir> --update-golden`), nakon rucnog pregleda promjene.
