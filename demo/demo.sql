-- =====================================================================
-- lusql — demo skripta (§16): prolazi kroz sve funkcionalnosti enginea.
--
-- Pokretanje (iz korijena repoa):   ./build/lusql demo/demo.sql
--
-- Kako čitati izlaz:
--  * Script mode izvršava naredbe redom i NASTAVLJA nakon greške. Greška
--    jedne naredbe ne prekida skriptu, a izlazni kod je 0.
--  * Naredbe označene "NAMJERNA GREŠKA" moraju završiti porukom "error: ...".
--    To nije kvar skripte, nego demonstracija §12.
--  * Meta-naredba .plan postoji SAMO u REPL-u (script mode je ne razumije:
--    javlja "parse error ... unexpected '.'"). Zato su svi .plan primjeri
--    u odjeljku 8 napisani kao komentari s doslovnim očekivanim izlazom.
--    Pokreni ih ručno u REPL-u:   ./build/lusql
-- =====================================================================


-- =====================================================================
-- 1. DDL: CREATE TABLE (fixture iz §14)
-- Očekivano: "OK" za svaku naredbu.
-- =====================================================================
CREATE TABLE users  (id INTEGER, name TEXT, age INTEGER, city_id INTEGER);
CREATE TABLE cities (id INTEGER, name TEXT);
CREATE TABLE orders (id INTEGER, user_id INTEGER, total INTEGER);


-- =====================================================================
-- 2. DML: INSERT
-- Višeredni INSERT: jedna naredba, više redaka. Očekivano: "4 rows affected" itd.
-- Napomena: users sadrži NULL (Ben nema age, Zoe nema city_id) i id = 1000
-- (vrijednost veća od 127 mora se ispravno naći).
-- =====================================================================
INSERT INTO users  VALUES (1,'Ada',30,10),(2,'Ben',NULL,10),(3,'Cy',40,20),(1000,'Zoe',30,NULL);
INSERT INTO cities VALUES (10,'Zagreb'),(20,'Split'),(30,'Rijeka');
INSERT INTO orders VALUES (1,1,50),(2,1,20),(3,3,99),(4,1000,5);

-- Jednoredni INSERT s popisom stupaca: izostavljeni stupci postaju NULL.
-- Očekivano: "1 row affected"; novi red (4, 'Di') ima age = NULL i city_id = NULL.
INSERT INTO users (id, name) VALUES (4, 'Di');

SELECT * FROM users;


-- =====================================================================
-- 3. SELECT: svi podržani oblici
-- Podržano: * ili popis stupaca (name ili t.name), WHERE (usporedbe,
-- AND, OR, NOT, zagrade, IS [NOT] NULL, [NOT] BETWEEN), tablični aliasi
-- (sa i bez AS), INNER JOIN. Izvan opsega (vidi odjeljak 9): ORDER BY,
-- LIMIT, DISTINCT, GROUP BY, agregati, IN, LIKE, aliasi stupaca.
-- =====================================================================

-- Svi stupci svih redaka. Očekivano: 5 redaka.
SELECT * FROM users;

-- Projekcija. Očekivano: Cy, 40 (jedini red s age > 30).
SELECT name, age FROM users WHERE age > 30;

-- Jednakost. Očekivano: Ada i Zoe.
SELECT name FROM users WHERE age = 30;

-- Prazan rezultat bez greške. Očekivano: zaglavlje i "(0 rows)".
SELECT * FROM users WHERE id = 999;

-- Vrijednost veća od 127 se nalazi. Očekivano: Zoe.
SELECT name FROM users WHERE id = 1000;

-- AND / OR / zagrade. Očekivano: Ada (age = 30 AND city_id = 10) i Cy (id = 3).
SELECT name FROM users WHERE (age = 30 AND city_id = 10) OR id = 3;

-- NOT. Očekivano: samo Cy (NOT age = 30 je UNKNOWN za NULL, pa Ben i Di otpadaju).
SELECT name FROM users WHERE NOT age = 30;

-- BETWEEN je uključiv na oba kraja. Očekivano: Ada i Zoe.
SELECT name FROM users WHERE age BETWEEN 30 AND 35;

-- NOT BETWEEN. Očekivano: Cy (NULL age otpada, jer je rezultat UNKNOWN).
SELECT name FROM users WHERE age NOT BETWEEN 30 AND 35;

-- Alias tablice (s AS i bez AS) i kvalificirani stupac.
SELECT u.name FROM users AS u WHERE u.id = 3;
SELECT x.name FROM users x WHERE x.id = 2;

-- Usporedba stupca sa stupcem istog retka. Očekivano: Ada (1 < 30) i Cy (3 < 40).
-- Zoe otpada (1000 < 30 je FALSE), a Ben i Di otpadaju (age je NULL, pa je rezultat UNKNOWN).
SELECT name FROM users WHERE id < age;


-- =====================================================================
-- 4. NULL logika (§2, §13): ishod NIJE intuitivan
-- =====================================================================

-- NULL = NULL je UNKNOWN, ne TRUE; WHERE propušta samo TRUE.
-- Očekivano: 0 redaka (iako postoje NULL age redovi).
SELECT name FROM users WHERE age = NULL;

-- Isto vrijedi za <>: age <> 30 NE vraća retke s NULL age.
-- Očekivano: samo Cy (Ben i Di imaju age NULL, pa otpadaju).
SELECT name FROM users WHERE age <> 30;

-- Ispravan način traženja NULL-a. Očekivano: Ben i Di.
SELECT name FROM users WHERE age IS NULL;

-- Očekivano: Ada, Cy, Zoe.
SELECT name FROM users WHERE age IS NOT NULL;

-- Komplementarnost: age = 30 OR age <> 30 NIJE svi redovi.
-- Očekivano: Ada, Cy, Zoe (Ben i Di otpadaju: UNKNOWN OR UNKNOWN = UNKNOWN).
SELECT name FROM users WHERE age = 30 OR age <> 30;

-- Trostruka logika: UNKNOWN OR TRUE = TRUE. Očekivano: Ada, Ben i Zoe
-- (Ben ima age NULL, ali id = 2 je TRUE pa red prolazi).
SELECT name FROM users WHERE age = 30 OR id = 2;

-- NULL u JOIN ON: Zoe i Di imaju city_id NULL pa se NE spajaju ni s jednim gradom
-- (NULL = c.id je UNKNOWN). Očekivano: Ada-Zagreb, Ben-Zagreb, Cy-Split (3 retka).
SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id;


-- =====================================================================
-- 5. JOIN s 3 tablice (fixture iz §14)
-- Očekivano: Ada-Zagreb-50, Ada-Zagreb-20, Cy-Split-99.
-- Zoe ima narudžbu (4,1000,5) ali city_id NULL, pa nema u rezultatu;
-- Ben nema narudžbi.
-- =====================================================================
SELECT u.name, c.name, o.total
FROM users u
JOIN cities c ON u.city_id = c.id
JOIN orders o ON o.user_id = u.id;

-- Isto s INNER JOIN i AS aliasima, uz dodatni WHERE. Očekivano: Ada-Zagreb-50 i Cy-Split-99.
SELECT u.name, c.name, o.total
FROM users AS u
INNER JOIN cities AS c ON u.city_id = c.id
INNER JOIN orders AS o ON o.user_id = u.id
WHERE o.total > 25;


-- =====================================================================
-- 6. UPDATE i DELETE
-- =====================================================================

-- UPDATE s pogođenim redom. Očekivano: "1 row affected".
UPDATE users SET age = 31 WHERE id = 4;
SELECT name, age FROM users WHERE id = 4;

-- UPDATE bez podudaranja: 0 redaka, bez greške. Očekivano: "0 rows affected".
UPDATE users SET age = 99 WHERE id = 12345;

-- UPDATE više stupaca. Očekivano: "1 row affected".
UPDATE users SET name = 'Dina', city_id = 30 WHERE id = 4;
SELECT * FROM users WHERE id = 4;

-- DELETE s pogođenim redom. Očekivano: "1 row affected".
DELETE FROM users WHERE id = 4;

-- DELETE bez podudaranja. Očekivano: "0 rows affected".
DELETE FROM users WHERE id = 12345;

-- Brisanje iz sredine tablice ne remeti ostale retke (stabilni RID-ovi).
-- Očekivano: nakon brisanja Ben-a ostaju Ada, Cy, Zoe.
DELETE FROM users WHERE id = 2;
SELECT id, name FROM users;

-- Vraćamo Bena za ostatak demoa (red je sad NA KRAJU tablice, što ne utječe na rezultate).
INSERT INTO users VALUES (2, 'Ben', NULL, 10);


-- =====================================================================
-- 7. ALTER TABLE ... ADD COLUMN: stari retci u novom stupcu daju NULL
-- Očekivano: svi postojeći retci imaju country = NULL; nakon UPDATE-a Zagreb ima 'HR', ostali ostaju NULL.
-- =====================================================================
ALTER TABLE cities ADD COLUMN country TEXT;
SELECT * FROM cities;

UPDATE cities SET country = 'HR' WHERE id = 10;
SELECT name, country FROM cities WHERE country IS NULL;
SELECT name, country FROM cities WHERE country = 'HR';


-- =====================================================================
-- 8. Indeksi
-- CREATE INDEX ... USING HASH | BTREE. Indeks ne mijenja rezultat upita,
-- samo plan (vidi .plan primjere dolje). Upit preko indeksa i preko punog
-- skeniranja mora vratiti iste retke.
--
-- .plan je REPL meta-naredba i script mode je ne izvršava. Izvršna demonstracija
-- je u datoteci demo/demo-plan.txt, koja se pokreće ovako (iz korijena repoa):
--
--     ./build/lusql < demo/demo-plan.txt
--
-- Dolje su doslovni izlazi planova iz te datoteke (uključujući self-join i
-- join s 3 tablice, čiji je plan samo u demo-plan.txt).
--
--   Bez indeksa:
--     .plan SELECT * FROM users WHERE name = 'Ada';
--       -> SeqScan(users) + Filter
--     .plan SELECT * FROM users WHERE id = 1000;
--       -> SeqScan(users) + Filter           (prije CREATE INDEX)
--
--   Nakon CREATE INDEX idx_users_id ON users(id) USING HASH:
--     .plan SELECT * FROM users WHERE id = 1000;
--       -> IndexScan(users, idx_users_id, id = 1000)
--     .plan SELECT * FROM users WHERE name = 'Ada';
--       -> SeqScan(users) + Filter           (nema indeksa na name)
--
--   Nakon CREATE INDEX idx_users_age ON users(age) USING BTREE:
--     .plan SELECT * FROM users WHERE age >= 30;
--       -> IndexScan(users, idx_users_age, age >= 30)
--
--   Join koristi indeks na unutarnjoj strani:
--     .plan SELECT u.name FROM users u JOIN users v ON u.id = v.id;
--       -> Project([u.name])
--          └─ NestedLoopJoin(on: u.id = v.id)
--             ├─ SeqScan(users)
--             └─ IndexScan(users, idx_users_id, id = u.id)
-- =====================================================================

-- Upit PRIJE indeksa (puni scan). Očekivano: Zoe.
SELECT * FROM users WHERE id = 1000;

CREATE INDEX idx_users_id  ON users(id)  USING HASH;
CREATE INDEX idx_users_age ON users(age) USING BTREE;

-- Isti upit NAKON indeksa (HASH, jednakost). Očekivano: isti red, Zoe.
SELECT * FROM users WHERE id = 1000;

-- BTREE, raspon. Očekivano: Ada, Cy, Zoe. NULL se ne upisuje u indeks, ali Ben ionako ne zadovoljava age >= 30.
SELECT * FROM users WHERE age >= 30;

-- Indeks ostaje točan nakon mutacija: obrisani red se ne vraća, ažurirani se nalazi pod novom vrijednošću.
-- Očekivano nakon UPDATE-a i DELETE-a: Ada (31) i Zoe (30); upit za id = 3 daje 0 redaka (Cy je obrisan).
UPDATE users SET age = 31 WHERE id = 1;
DELETE FROM users WHERE id = 3;
SELECT name, age FROM users WHERE age >= 30;
SELECT name FROM users WHERE id = 3;

-- Vraćamo Cy-ja za ostatak demoa.
INSERT INTO users VALUES (3, 'Cy', 40, 20);


-- =====================================================================
-- 9. Izvan opsega: ove konstrukcije engine prepoznaje i odbija
-- NAMJERNE GREŠKE vrste "unsupported" (s pozicijom).
-- Očekivano: "error: unsupported at line L, column C: <konstrukcija>".
-- =====================================================================

-- NAMJERNA GREŠKA: ORDER BY nije podržan.
SELECT * FROM users ORDER BY age;

-- NAMJERNA GREŠKA: LIMIT nije podržan.
SELECT * FROM users LIMIT 2;

-- NAMJERNA GREŠKA: DISTINCT nije podržan.
SELECT DISTINCT name FROM users;

-- NAMJERNA GREŠKA: GROUP BY nije podržan.
SELECT age FROM users GROUP BY age;

-- NAMJERNA GREŠKA: IN nije podržan.
SELECT * FROM users WHERE id IN (1, 2);

-- NAMJERNA GREŠKA: LIKE nije podržan.
SELECT * FROM users WHERE name LIKE 'A%';

-- NAMJERNA GREŠKA: agregatne funkcije nisu podržane (§4).
-- Očekivano: "error: unsupported at line L, column 8: aggregate functions".
SELECT COUNT(*) FROM users;

-- NAMJERNA GREŠKA: aritmetika nije podržana.
SELECT * FROM users WHERE age + 1 = 31;

-- NAMJERNA GREŠKA: != nije podržan (koristi se <>).
SELECT * FROM users WHERE age != 30;

-- NAMJERNA GREŠKA: LEFT JOIN (vanjski spojevi) nije podržan.
SELECT * FROM users u LEFT JOIN cities c ON u.city_id = c.id;


-- =====================================================================
-- 10. Greške svake vrste (§12)
-- Sve su NAMJERNE. Svaka naredba mora ispisati "error: ..." i ne smije
-- ništa promijeniti (DML je validate-then-apply).
-- =====================================================================

-- NAMJERNA GREŠKA (parse): tipfeler u ključnoj riječi, s retkom i stupcem.
SELET * FROM users;

-- NAMJERNA GREŠKA (unknown_table): "no such table: ghosts".
SELECT * FROM ghosts;

-- NAMJERNA GREŠKA (unknown_column): "no such column: nope".
SELECT nope FROM users;

-- NAMJERNA GREŠKA (unknown_column, kvalificirano): "no such column: u.foo".
SELECT u.foo FROM users u;

-- NAMJERNA GREŠKA (ambiguous_column): "name" postoji i u users i u cities.
SELECT name FROM users JOIN cities ON users.city_id = cities.id;

-- NAMJERNA GREŠKA (duplicate_alias): isti kvalifikator dvaput u FROM/JOIN.
SELECT * FROM users u JOIN cities u ON u.id = u.id;

-- NAMJERNA GREŠKA (table_exists): users već postoji.
CREATE TABLE users (id INTEGER);

-- NAMJERNA GREŠKA (duplicate_column): stupac a dvaput.
CREATE TABLE dup (a INTEGER, a TEXT);

-- NAMJERNA GREŠKA (unknown_type): tip FOO ne postoji (parser ga prihvaća, analyzer odbija).
CREATE TABLE bad (a FOO);

-- NAMJERNA GREŠKA (index_exists): idx_users_id je već stvoren u odjeljku 8.
CREATE INDEX idx_users_id ON users(id) USING HASH;

-- NAMJERNA GREŠKA (type_mismatch): INTEGER > TEXT.
SELECT * FROM users WHERE age > 'x';

-- NAMJERNA GREŠKA (type_mismatch): UPDATE s tekstom u INTEGER stupac (§14).
-- Poanta: 0 promijenjenih redaka, age za id = 1 ostaje 31 (provjerava SELECT ispod).
UPDATE users SET age = 'x' WHERE id = 1;
SELECT name, age FROM users WHERE id = 1;

-- NAMJERNA GREŠKA (value_count): tablica users ima 4 stupca, a zadano je 2 vrijednosti.
INSERT INTO users VALUES (5, 'Eli');

-- NAMJERNA GREŠKA (type_mismatch): ponovno, u INSERT-u (tekst u INTEGER stupac).
INSERT INTO users VALUES ('pet', 'Eli', 20, 10);

-- NAMJERNA GREŠKA (unsupported): ograničenja u CREATE TABLE nisu podržana.
CREATE TABLE pk (id INTEGER PRIMARY KEY);

-- Neuspjele naredbe nisu ništa promijenile: tablica ima i dalje isti sadržaj: Ada, Zoe, Ben, Cy. Ben i Cy su ponovno umetnuti na kraj, a retci
-- se ne preslaguju (stabilni RID-ovi), pa je to redoslijed skeniranja.
SELECT * FROM users;


-- =====================================================================
-- 11. DROP TABLE
-- =====================================================================

-- Očekivano: OK; zatim je tablica nepoznata.
DROP TABLE orders;

-- NAMJERNA GREŠKA (unknown_table): orders je obrisana.
SELECT * FROM orders;

-- NAMJERNA GREŠKA (unknown_table): DROP nepostojeće tablice bez IF EXISTS.
DROP TABLE orders;

-- IF EXISTS: nepostojeća tablica nije greška. Očekivano: OK.
DROP TABLE IF EXISTS orders;

-- Prazna tablica i stupac koji je u svim redovima NULL (§13).
-- Očekivano: 0 redaka; zatim 2 retka (a = 1, 2) s b NULL; WHERE b = 1 daje 0 redaka.
CREATE TABLE empty_t (a INTEGER, b INTEGER);
SELECT * FROM empty_t;
INSERT INTO empty_t VALUES (1, NULL), (2, NULL);
SELECT a FROM empty_t WHERE b IS NULL;
SELECT a FROM empty_t WHERE b = 1;
DROP TABLE empty_t;


-- =====================================================================
-- 12. Posljednja NAMJERNA GREŠKA (parse): nezatvoren string
-- Ovo je namjerno ZADNJA naredba: nezatvoren navodnik "guta" ostatak
-- ulaza, pa bi sve iza njega bilo izgubljeno.
-- Očekivano: "error: parse error at line L, column C: unterminated string literal"
-- (pozicija pokazuje otvarajući navodnik).
-- =====================================================================
SELECT * FROM users WHERE name = 'Ada;
