-- §13: upit nad praznom tablicom daje 0 redaka (sa zaglavljem), bez pada.
CREATE TABLE t (id INTEGER, name TEXT);
SELECT * FROM t;
SELECT name FROM t WHERE id = 1;
CREATE INDEX idx_t_id ON t(id) USING HASH;
SELECT * FROM t WHERE id = 1;
CREATE TABLE s (id INTEGER, v TEXT);
SELECT t.id, s.v FROM t JOIN s ON t.id = s.id;
UPDATE t SET name = 'x' WHERE id = 1;
DELETE FROM t WHERE id = 1;
DELETE FROM t;
