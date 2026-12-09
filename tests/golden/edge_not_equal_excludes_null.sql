-- §13: WHERE age <> 30 ne vraća redove gdje je age NULL (isto s indeksom i bez njega).
CREATE TABLE users (id INTEGER, name TEXT, age INTEGER);
INSERT INTO users VALUES (1, 'Ada', 30), (2, 'Ben', NULL), (3, 'Cy', 40), (4, 'Di', NULL), (5, 'Ed', 30);
SELECT name FROM users WHERE age <> 30;
SELECT name FROM users WHERE NOT age = 30;
SELECT name FROM users WHERE age <> 30 OR age IS NULL;
SELECT name FROM users WHERE age = 30 OR age <> 30;
-- NULL = NULL i NULL <> NULL su UNKNOWN
SELECT name FROM users WHERE age = NULL;
SELECT name FROM users WHERE age <> NULL;
CREATE INDEX idx_age ON users(age) USING BTREE;
SELECT name FROM users WHERE age <> 30;
SELECT name FROM users WHERE age >= 30;
