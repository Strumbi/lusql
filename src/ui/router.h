#pragma once

// Router web konzole (korak 12.2). Nema socketa; samo preslikava zahtjev u odgovor.
// Rute: GET / i /index.html, GET /tables, GET /schema?t=, GET /stats, POST /execute, POST /plan.
// Redoslijed provjera: Host guard (400/403), path (404), metoda (405 + Allow), CSRF za POST (403).
// Tijela POST zahtjeva su sirovi SQL tekst. SQL greška je 200 + type:error, ne HTTP greška.

#include "lusql/engine.h"
#include "ui/http.h"

namespace lusql::ui {

// Nikad ne baca (catch-all daje 500).
HttpResponse handle(Engine& engine, const HttpRequest& req);

} // namespace lusql::ui
