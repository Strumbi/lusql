# lusql — funkcionalni zahtjevi

Popis svega što lusql engine mora sadržavati. Izvor: `lusql-architect.html`.

---

## 1. Arhitektura

- Sve napisano od nule: **bez vanjske baze, bez SQL biblioteke, bez generatora parsera** (ANTLR, Bison, Flex…).
- Bez third-party ovisnosti u jezgri enginea (test framework je dozvoljen samo za testove).
- Slojevi pipelinea: **Tokenizer → Parser (AST) → Analyzer/Binder → Planner → Executor**.
- **Catalog** — opisuje tablice (imena, stupci, tipovi, definicije indeksa), ne drži podatke.
- **StorageEngine** — apstraktno sučelje za retke; implementacije se mogu mijenjati bez diranja ostatka enginea.
  - `InMemoryStorage` — podaci u memoriji.
  - `PersistentStorage` — podaci na disku (vidi §9).
- Smjer ovisnosti je jednosmjeran: pipeline ovisi o Catalogu i Storageu, ne obrnuto.
- **Jedna ulazna točka**: `engine.execute(sql)` — koriste je REPL, script mode, testovi i UI.
- Executor radi po **Volcano / iterator modelu** (`open()` → `next()` → `close()`), redovi teku jedan po jedan, bez učitavanja svega u memoriju.
- AST čvorovi su nepromjenjivi (immutable).

---

## 2. Tipovi podataka

- `INTEGER` / `BIGINT` → 64-bitni cijeli broj
- `TEXT` / `VARCHAR` → string
- `BOOLEAN` → bool
- `DOUBLE` → opcionalno
- `NULL` dozvoljen u svakom stupcu.
- `INTEGER` i `BIGINT` se mogu uspoređivati međusobno.
- **Nema skrivene konverzije** string ↔ broj.
- Sve usporedbe vrijednosti idu kroz **jednu helper funkciju** koja vraća `TRUE / FALSE / UNKNOWN`.

### Logika s tri vrijednosti (NULL)

- Usporedba s `NULL` uvijek daje **UNKNOWN** (`NULL = NULL` je UNKNOWN, ne TRUE).
- `AND`: FALSE ako je bilo koja strana FALSE; TRUE samo ako su obje TRUE; inače UNKNOWN.
- `OR`: TRUE ako je bilo koja strana TRUE; FALSE samo ako su obje FALSE; inače UNKNOWN.
- `WHERE` i `JOIN ON` zadržavaju red **samo kad je uvjet točno TRUE**.

---

## 3. Tokenizer i parser

- Ručno pisani tokenizer i **recursive-descent** parser.
- Tokeni: ključne riječi, identifikatori, cjelobrojni / string / boolean literali, `NULL`, operatori (`= <> < <= > >=`), interpunkcija (`( ) , ; . *`).
- Svaki token nosi **poziciju u izvornom tekstu** (za poruke o greškama).
- Ključne riječi neovisne o velikim/malim slovima; imena identifikatora čuvaju izvorni oblik.
- Definirana i dokumentirana **lista rezerviranih riječi**.
- String literali u jednostrukim navodnicima, escape udvostručenim navodnikom: `'it''s'`.
- Izrazi se parsiraju **precedence climbingom** s ispravnim prioritetom:
  - usporedbe > `AND` > `OR`
  - `a OR b AND c` = `a OR (b AND c)`
  - zagrade za grupiranje.
- Parser provjerava **samo sintaksu** — postojanje tablica/stupaca provjerava analyzer.
- Sve izvan podržanog podskupa odbija se s jasnom greškom.

---

## 4. Podržani SQL

### DDL

```sql
CREATE TABLE t (a INTEGER, b TEXT, c BOOLEAN);
DROP TABLE t;
DROP TABLE IF EXISTS t;
ALTER TABLE t ADD COLUMN d INTEGER;
CREATE INDEX idx_t_a ON t(a) USING HASH;
CREATE INDEX idx_t_b ON t(b) USING BTREE;
```

- `ALTER TABLE ADD COLUMN` **samo dodaje na kraj** (nikad ne umeće ni ne preslaguje stupce); postojeći redovi za novi stupac vraćaju `NULL`.
- DDL je atoman — naredba koja ne uspije ne mijenja ništa.

### DML

```sql
INSERT INTO t VALUES (1, 'a', TRUE);
INSERT INTO t VALUES (1, 'a', TRUE), (2, 'b', NULL);
INSERT INTO t (a, b) VALUES (3, 'c');          -- ostali stupci = NULL
UPDATE t SET a = 5 WHERE b = 'a';
UPDATE t SET a = 5, b = 'x' WHERE c = TRUE;
DELETE FROM t WHERE a = 1;
DELETE FROM t;                                  -- briše sve retke, tablica ostaje
```

- Vraća **točan broj promijenjenih redaka** (0 ako ništa ne odgovara).
- **Validate-then-apply**: cijela naredba se provjeri prije izvršavanja; naredba s greškom mijenja **nula redaka**.

### SELECT — jedna tablica

```sql
SELECT * FROM t;
SELECT b, a FROM t;
SELECT a FROM t WHERE a > 1 AND (b = 'x' OR c = TRUE);
SELECT * FROM t WHERE a IS NULL;
SELECT * FROM t WHERE a IS NOT NULL;
SELECT * FROM t WHERE a BETWEEN 1 AND 10;
```

- `SELECT *` → svi stupci redoslijedom deklaracije.
- Projekcija podskupa i promjena redoslijeda stupaca.
- `WHERE` s `= <> < <= > >=` na brojevima i tekstu, `AND`, `OR`, zagrade.
- `IS NULL`, `IS NOT NULL`, `BETWEEN … AND …`.
- Prazan rezultat → 0 redaka, bez greške.

### SELECT — JOIN

```sql
SELECT u.name, c.name
FROM users u
JOIN cities c ON u.city_id = c.id
WHERE u.age > 20;

SELECT u.name, c.name, o.total
FROM users u
JOIN cities c ON u.city_id = c.id
JOIN orders o ON o.user_id = u.id;
```

- `INNER JOIN … ON` s uvjetom jednakosti (`JOIN` = `INNER JOIN`).
- **N-way** join (tri i više tablica).
- Aliasi tablica (`users u`) i kvalificirani stupci (`u.name`).
- `WHERE` preko stupaca više tablica.
- NULL ključ se **nikad** ne spaja.
- Više podudaranja → više redaka u rezultatu.
- Rezultat ne ovisi o redoslijedu tablica u `FROM` / `JOIN`.

### Izvan opsega (parser ih odbija s jasnom greškom)

Subqueryji, `GROUP BY`, agregatne funkcije (`COUNT`, `SUM`…), `HAVING`, `ORDER BY`, `LIMIT`, `DISTINCT`, outer joinovi (`LEFT` / `RIGHT` / `FULL`), `UNION`, transakcije, constraints (`PRIMARY KEY`, `UNIQUE`, `FOREIGN KEY`), view-ovi, aritmetika u izrazima.

---

## 5. Analyzer / binder

- **Razrješavanje imena**: postoji li tablica, postoji li stupac.
- U joinu: nekvalificirani stupac koji postoji u više tablica → **greška "ambiguous column"** (ne smije se tiho vezati na prvu tablicu).
- **Provjera tipova** svakog izraza odozdo prema gore:
  - `WHERE age > 'hi'` → greška tipa
  - `SET age = 'x'` na INTEGER stupcu → greška tipa
  - `INSERT` s krivim tipom ili krivim brojem vrijednosti → greška
- Imena stupaca se prevode u **pozicije** `(tablica, stupac)` jednom, prije izvršavanja — executor radi indeksiranje, ne traženje po imenu.
- Vezanje se radi pri svakom izvršavanju (ili se keširani planovi poništavaju nakon DDL-a).
- Sve greške se otkrivaju **prije** nego executor dotakne ijedan red.

---

## 6. Planer i executor

### Operatori

- `SeqScan` — čita sve retke tablice
- `IndexScan` — čita samo retke koje vrati indeks (jednakost ili raspon)
- `Filter` — propušta samo retke gdje je uvjet točno TRUE
- `Project` — odabire i preslaguje stupce
- `NestedLoopJoin` — za svaki lijevi red skenira desnu stranu

### Pravila

- Operatori moraju biti **ponovno otvorivi** (desna strana nested-loop joina skenira se iznova za svaki lijevi red).
- **Odabir pristupa**:
  - `=` na stupcu s indeksom → `IndexScan` (hash ili BTREE)
  - raspon na stupcu s BTREE indeksom → `IndexScan` (range)
  - raspon na stupcu samo s hash indeksom → `SeqScan + Filter`
  - stupac bez indeksa → `SeqScan + Filter`
- **Redoslijed joina**: jednostavna heuristika (manja / indeksirana tablica ide unutra); u joinu se indeks koristi na unutarnjoj strani.
- Bez cost-based optimizera.
- Plan se može ispisati kao stablo (`.plan`).

```
Project([name])
└─ NestedLoopJoin(on: u.id = o.user_id)
   ├─ IndexScan(users, idx_users_age, age > 30)
   └─ SeqScan(orders)
```

---

## 7. Storage

### Sučelje

```
insert(table, row)      -> RID
get(table, rid)         -> row
update(table, rid, row)
delete(table, rid)
scan(table)             -> iterator po (rid, row)
```

### InMemoryStorage

- Svaka tablica = niz redaka; red = niz vrijednosti po poziciji stupca.
- Mapiranje ime → pozicija živi u Catalogu, ne u retku.
- **RID je stabilan**: brisanje označava slot kao obrisan (**tombstone**), nikad ne pomiče retke.
- Scan preskače obrisane slotove.
- Stari redovi nakon `ALTER ADD COLUMN` vraćaju `NULL` za novi stupac.
- Storage je **jedino mjesto koje mijenja retke** i zato je odgovoran za ažuriranje svih indeksa.

---

## 8. Indeksi

- Zajedničko sučelje: `insert(key, rid)`, `delete(key, rid)`, `lookup(key)`, `range(lo, hi)`.
- **Dvije implementacije**:

| | Jednakost | Raspon | Poredak |
|---|---|---|---|
| **Hash** (hash mapa) | O(1) | ne podržava | ne |
| **BTREE / sortirani** (sortirana mapa ili pravi B+-tree) | O(log n) | O(log n + k) | da |

- Ključ → **lista RID-ova** (duplikati ključeva su normalni). Kod brisanja makni samo taj RID; ključ obriši tek kad mu je lista prazna.
- Dokumentirana odluka ulaze li NULL vrijednosti u indeks (dosljedno pri pisanju i čitanju).
- `CREATE INDEX` na tablici koja već ima podatke odmah gradi indeks iz postojećih redaka.
- `DROP TABLE` briše i indekse te tablice.
- **Sinkronizacija**: svaki `INSERT`, `UPDATE` i `DELETE` ažurira **svaki** indeks na toj tablici.
- Isti upit preko indeksa i preko punog skeniranja mora uvijek vratiti **identične** retke.
- Definicije indeksa čuvaju se u Catalogu.
- **Benchmark**: upit s indeksom vs. puno skeniranje, ≥ 10 000 redaka, sa zagrijavanjem, pokazuje mjerljivo ubrzanje.

---

## 9. Trajna pohrana (PersistentStorage)

- Implementira isto `StorageEngine` sučelje — ostatak enginea se ne mijenja.
- **Catalog na disku** (posebna mala datoteka ili rezervirana stranica 0):
  - zapisuje se prvi i ponovno nakon svake DDL naredbe (`CREATE` / `DROP` / `ALTER` / `CREATE INDEX`)
  - pri pokretanju se čita prvi
- **Redovi na disku u stranicama** fiksne veličine, adresirani po page id-u, dekodirani prema učitanoj shemi.
- **Buffer pool**:
  - ograničen broj stranica u memoriji (konfigurabilno)
  - stranica koja nije u memoriji učitava se s diska tek kad zatreba
  - kad je pool pun, izbacuje se stranica po **LRU** pravilu
  - prljava stranica se zapisuje na disk prije izbacivanja
  - broj stranica u memoriji **nikad ne prelazi** ograničenje
  - izloženi brojači: hitovi, promašaji, izbacivanja
- Zapisivanje: write-through ili checkpoint — odabrano i dokumentirano; eksplicitni flush pri zatvaranju i nakon DDL-a.
- **Indeksi se ne spremaju** — pri učitavanju se ponovno grade iz redaka (oslanja se na stabilne RID-ove).
- Redoslijed pokretanja: **učitaj catalog → otvori stranice na zahtjev → izgradi indekse**.
- Podaci preživljavaju i čisto gašenje i **nasilni kill procesa**.
- Kill između zapisa redaka i zapisa cataloga ne smije ostaviti neusklađene podatke.
- Radi s podacima većima od dostupne memorije.

---

## 10. REPL (konzola)

- Pokretanje bez argumenata → interaktivni način s bannerom.
- Naredba završava s `;`; podržan unos kroz više redaka.
- Ispis rezultata:
  - `SELECT` → poravnata tekstualna tablica + broj redaka
  - `INSERT` / `UPDATE` / `DELETE` → broj promijenjenih redaka
  - DDL → `OK`
  - greška → `error: <poruka>`
- **Greška nikad ne ruši program** — ispiše poruku i vrati prompt.
- Meta-naredbe:
  - `.help` — popis naredbi
  - `.tables` — popis tablica
  - `.schema <tablica>` — stupci i tipovi (+ indeksi)
  - `.plan <sql>` — ispis plana izvršavanja
  - `.exit` — izlaz
- REPL ne sadrži logiku — samo čita tekst, zove `engine.execute()` i ispisuje rezultat.

### Script mode

- `lusql skripta.sql` → izvrši svaku naredbu iz datoteke i ispiše rezultat svake.
- Greške se ispisuju kao tekst u izlaz (ne prekidaju izvršavanje skripte).
- Isti `engine.execute()` kao interaktivni način — nema druge putanje izvršavanja.
- Izlaz je **deterministički** (isti redoslijed stupaca i redaka, isto formatiranje) da se može uspoređivati s golden datotekama.

---

## 11. Grafičko sučelje (UI)

- TUI, GUI ili web konzola — nešto iznad običnog REPL-a.
- Unos i izvršavanje upita, učitavanje `.sql` skripti.
- Prikaz rezultata kao tablice, prikaz grešaka kao poruka.
- Prikaz shema tablica i plana upita.
- Koristi isti `engine.execute()`; **nikakva logika enginea u UI sloju**.

---

## 12. Poruke o greškama

Svaka vrsta greške ima **zasebnu, jasnu poruku**:

- greška parsiranja — s pozicijom (redak / stupac), npr. `SELET * FROM t`
- nepoznata tablica — `no such table: x`
- nepoznat stupac — `no such column: x`
- dvosmislen stupac — `ambiguous column: x`
- tablica već postoji
- dupli stupac u `CREATE TABLE`
- nepoznat tip — npr. `CREATE TABLE t (a FOO)`
- greška tipa — npr. `INTEGER > TEXT`
- krivi broj vrijednosti u `INSERT`
- nepodržana sintaksa (izvan opsega)

---

## 13. Rubni slučajevi koji moraju raditi

- Upit nad praznom tablicom → 0 redaka, bez pada.
- Stupac koji je u svim redovima NULL.
- Vrijednosti veće od 127 (npr. `id = 1000`) se ispravno uspoređuju i nalaze.
- `WHERE age <> 30` **ne vraća** redove gdje je `age` NULL.
- `UPDATE` / `DELETE` bez podudaranja → 0 redaka.
- Obrisani red se ne vraća ni preko skeniranja ni preko indeksa.
- Naredba koja pukne na pola ne ostavlja tablicu djelomično promijenjenu.
- Upit nakon brisanja reda iz sredine tablice vraća ispravne retke (stabilni RID-ovi).

---

## 14. Testni podaci (fixture)

Na ovim podacima engine mora davati točno navedene rezultate:

```sql
CREATE TABLE users  (id INTEGER, name TEXT, age INTEGER, city_id INTEGER);
CREATE TABLE cities (id INTEGER, name TEXT);
CREATE TABLE orders (id INTEGER, user_id INTEGER, total INTEGER);

INSERT INTO users  VALUES (1,'Ada',30,10),(2,'Ben',NULL,10),(3,'Cy',40,20),(1000,'Zoe',30,NULL);
INSERT INTO cities VALUES (10,'Zagreb'),(20,'Split'),(30,'Rijeka');
INSERT INTO orders VALUES (1,1,50),(2,1,20),(3,3,99),(4,1000,5);
```

| Upit | Očekivano |
|---|---|
| `SELECT name, age FROM users WHERE age > 30` | Cy, 40 |
| `SELECT name FROM users WHERE age = 30` | Ada, Zoe |
| `SELECT name FROM users WHERE age <> 30` | Cy |
| `SELECT name FROM users WHERE age IS NULL` | Ben |
| `SELECT * FROM users WHERE id = 999` | 0 redaka |
| `SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id` | Ada–Zagreb, Ben–Zagreb, Cy–Split |
| … `JOIN orders o ON o.user_id = u.id` (3 tablice) | Ada–Zagreb–50, Ada–Zagreb–20, Cy–Split–99 |
| `SELECT name FROM users JOIN cities ON …` | greška: ambiguous column |
| `SELECT * FROM users WHERE age >= 30` (BTREE indeks na `age`) | Ada, Cy, Zoe |
| `.plan SELECT * FROM users WHERE id = 1000` (HASH indeks na `id`) | `IndexScan(users, idx_users_id, id = 1000)` |
| `.plan SELECT * FROM users WHERE name = 'Ada'` | `SeqScan(users) + Filter` |
| `UPDATE users SET age = 'x' WHERE id = 1` | greška tipa, 0 promijenjenih redaka |

---

## 15. Testiranje

- Unit testovi za svaki modul (Catalog i Storage testirani preko API-ja, prije nego parser postoji).
- **Golden SQL skripte**: `.sql` → izlaz uspoređen s checked-in `.out` datotekom, pokreće se u sklopu standardnog test runa.
- Testovi za NULL logiku (filteri i joinovi).
- Test sinkronizacije indeksa: nakon svake mutacije isti upit preko indeksa i preko skeniranja daje iste retke.
- Test stabilnosti RID-ova nakon brisanja iz sredine.
- Test naredbe koja pukne na kasnijem redu (nula promjena).
- Benchmark indeksa.
- Trajna pohrana:
  - kill + ponovno pokretanje → shema i podaci netaknuti
  - kill između zapisa redaka i cataloga → konzistentno stanje
  - indeksirani upit nakon ponovnog pokretanja → ispravni rezultati
  - mali pool (16–64 stranice) + 10–50× više podataka → rezultati ispravni, pool nikad ne prelazi limit
  - rad s ograničenom memorijom na podacima većima od nje → bez pada zbog memorije

---

## 16. Prateći dokumenti

- Opis SQL gramatike (podržani podskup + eksplicitni popis onoga što je izvan opsega).
- Obrazloženje izbora jezika.
- `PLAN.md` i `LOG.md`.
- Demo skripta koja pokazuje sve funkcionalnosti.
