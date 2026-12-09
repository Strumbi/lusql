-- §13: upit nakon brisanja reda iz sredine vraća ispravne retke (stabilni RID-ovi).
CREATE TABLE t (id INTEGER, name TEXT);
INSERT INTO t VALUES (1, 'a'), (2, 'b'), (3, 'c'), (4, 'd'), (5, 'e');
CREATE INDEX idx_id ON t(id) USING HASH;
CREATE INDEX idx_id_bt ON t(id) USING BTREE;
DELETE FROM t WHERE id = 3;
SELECT * FROM t;
-- indeksirani i neindeksirani upiti vraćaju iste retke
SELECT * FROM t WHERE id = 4;
SELECT * FROM t WHERE id >= 4;
SELECT * FROM t WHERE name = 'd';
SELECT * FROM t WHERE id = 3;
-- još jedno brisanje iz sredine i izmjena iza rupe
DELETE FROM t WHERE id = 2;
UPDATE t SET name = 'E' WHERE id = 5;
UPDATE t SET id = 6 WHERE id = 4;
SELECT * FROM t;
SELECT * FROM t WHERE id = 6;
SELECT * FROM t WHERE id = 4;
SELECT * FROM t WHERE id >= 1;
-- novi red ne mijenja identitet starih
INSERT INTO t VALUES (7, 'g');
SELECT * FROM t;
