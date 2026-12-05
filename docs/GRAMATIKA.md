# SQL gramatika lusql-a

Opis SQL dialekta koji lusql engine podržava. Detaljan plan razvoja u `PLAN.md` (Faza 7).

---

## Uvod

_Popunjava se u fazi 7 (parser-subagent)._

---

## Leksička struktura

### Tokeni

_Popunjava se u fazi 6 (parser-subagent)._

### Rezervirane riječi

_Popunjava se u fazi 6 (parser-subagent)._

### Identifikatori

- Imena tablica, stupaca i indeksa uspoređuju se bez obzira na velika i mala slova: `Users`, `USERS` i `users` isto su ime.
- Pravilo je samo ASCII: slova A–Z izjednačuju se s a–z. Svi ostali bajtovi (uključujući UTF-8, npr. `Č` i `č`) uspoređuju se doslovno, pa `Č` i `č` nisu isto ime. Nema locale-a ni kolacije.
- Izvorni oblik imena predan Catalogu (`createTable`, `addColumn`, `createIndex`) se čuva i vraća pri ispisu (npr. `Catalog::listTables`).
- Plan: isto vrijedi za DDL naredbe (faza 7) i zaglavlja rezultata.
- Poruke o greškama navode ime onako kako ga je korisnik napisao u naredbi (npr. `no such table: USERS`).
- Imena tipova (`INTEGER`, `BIGINT`, `TEXT`, `VARCHAR`, `BOOLEAN`, `DOUBLE`) uspoređuju se po istom pravilu.
- Plan: ključne riječi (faza 6) koristit će isto pravilo.
- Implementacija: `src/common/ident.h` (`identKey`, `identEquals`).

---

## Gramatika (EBNF)

_Popunjava se u fazi 7 (parser-subagent)._

---

## Prioritet operatora

_Popunjava se u fazi 7 (parser-subagent)._

---

## Podržane naredbe

### DDL (Data Definition Language)

_Popunjava se u fazi 7 (parser-subagent)._

### DML (Data Manipulation Language)

_Popunjava se u fazi 7 (parser-subagent)._

### SELECT

_Popunjava se u fazi 7 (parser-subagent)._

---

## Izvan opsega

Sljedeće naredbe/konstrukcije nisu podržane:

- Subupiti
- `GROUP BY`, agregatne funkcije (`COUNT`, `SUM`…), `HAVING`
- `ORDER BY`, `LIMIT`, `DISTINCT`
- Outer joinovi (`LEFT`, `RIGHT`, `FULL`)
- `UNION`
- Transakcije
- Constraints (`PRIMARY KEY`, `UNIQUE`, `FOREIGN KEY`)
- View-ovi
- Aritmetika u izrazima

Parser ih odbija s jasnom greškom.

---

## Poruke o greškama

_Popunjava se u fazi 7 (parser-subagent)._

Vrste grešaka:

- Greške parsiranja — s pozicijom (redak/stupac)
- Nepoznata tablica — `no such table: x`
- Nepoznat stupac — `no such column: x`
- Dvosmislen stupac — `ambiguous column: x`
- Tablica već postoji
- Dupli stupac
- Nepoznat tip
- Greška tipa
- Krivi broj vrijednosti
- Nepodržana sintaksa
