# Golden testovi

Svaki `<ime>.sql` se izvrši kao `lusql <ime>.sql` (script mode, faza 10), a izlaz (stdout+stderr) usporedi s checked-in `<ime>.out`.
Pokretanje: `cmake --build build --target golden`; `.out` datoteke se regeneriraju samo namjerno s `--target golden-update` (ili `run_golden.sh <lusql> <dir> --update-golden`), nakon ručnog pregleda promjene.

Ctest cilj `golden_persistent` (korak 11c.6) pokreće ISTE `.sql` skripte s ISTIM `.out` datotekama nad trajnom pohranom:
`lusql --db <svjež temp direktorij> --pool 16 <ime>.sql` (`run_golden.sh <lusql> <dir> --persistent`). Svaka razlika izlaza
u odnosu na in-memory je nalaz o razlici ponašanja storagea; `.out` se zbog toga nikad ne regenerira (opcija `--persistent`
ne podržava `--update-golden`).
