-- §13: obrisani red se ne vraća ni preko skeniranja ni preko indeksa (HASH i BTREE).
CREATE TABLE t (id INTEGER, k INTEGER, name TEXT);
INSERT INTO t VALUES (1, 10, 'a'), (2, 20, 'b'), (3, 30, 'c'), (4, 20, 'd');
CREATE INDEX idx_id ON t(id) USING HASH;
CREATE INDEX idx_k ON t(k) USING BTREE;
DELETE FROM t WHERE id = 2;
-- skeniranje (name nema indeks)
SELECT * FROM t WHERE name = 'b';
SELECT * FROM t;
-- HASH indeks
SELECT * FROM t WHERE id = 2;
-- BTREE indeks: jednakost i raspon; k = 20 mora ostati samo (4, 'd')
SELECT * FROM t WHERE k = 20;
SELECT * FROM t WHERE k >= 10;
-- brisanje svih redaka koji odgovaraju, pa ponovni upiti
DELETE FROM t WHERE k = 20;
SELECT * FROM t WHERE k = 20;
SELECT * FROM t WHERE id = 4;
SELECT * FROM t;
-- novi INSERT nakon brisanja ne oživljava stare retke
INSERT INTO t VALUES (2, 20, 'novi');
SELECT * FROM t WHERE id = 2;
SELECT * FROM t WHERE k = 20;
SELECT * FROM t;
