-- Fixture iz §14 i svi upiti iz tablice (osim .plan redaka, koji su meta-naredbe: cli_repl_test).
CREATE TABLE users  (id INTEGER, name TEXT, age INTEGER, city_id INTEGER);
CREATE TABLE cities (id INTEGER, name TEXT);
CREATE TABLE orders (id INTEGER, user_id INTEGER, total INTEGER);

INSERT INTO users  VALUES (1,'Ada',30,10),(2,'Ben',NULL,10),(3,'Cy',40,20),(1000,'Zoe',30,NULL);
INSERT INTO cities VALUES (10,'Zagreb'),(20,'Split'),(30,'Rijeka');
INSERT INTO orders VALUES (1,1,50),(2,1,20),(3,3,99),(4,1000,5);

-- age > 30 -> Cy, 40
SELECT name, age FROM users WHERE age > 30;
-- age = 30 -> Ada, Zoe
SELECT name FROM users WHERE age = 30;
-- age <> 30 -> samo Cy (Ben s NULL ne ulazi)
SELECT name FROM users WHERE age <> 30;
-- age IS NULL -> Ben
SELECT name FROM users WHERE age IS NULL;
-- nema podudaranja -> 0 redaka
SELECT * FROM users WHERE id = 999;
-- join 2 tablice -> Ada-Zagreb, Ben-Zagreb, Cy-Split
SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id;
-- join 3 tablice -> Ada-Zagreb-50, Ada-Zagreb-20, Cy-Split-99
SELECT u.name, c.name, o.total FROM users u JOIN cities c ON u.city_id = c.id JOIN orders o ON o.user_id = u.id;
-- dvosmislen stupac name -> greska
SELECT name FROM users JOIN cities ON users.city_id = cities.id;
-- BTREE indeks na age, age >= 30 -> Ada, Cy, Zoe
CREATE INDEX idx_users_age ON users(age) USING BTREE;
SELECT * FROM users WHERE age >= 30;
-- greska tipa, 0 promijenjenih redaka
UPDATE users SET age = 'x' WHERE id = 1;
SELECT id, age FROM users WHERE id = 1;
