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
