#pragma once

// Router web konzole (korak 12.1: samo kostur). Nema socketa; samo preslikava zahtjev u odgovor.
// U ovom koraku postoji samo GET / (privremeni HTML), sve ostalo je 404 JSON. Engine se prima
// već sada da se potpis ne mijenja u koraku 12.2 (punih šest ruta).

#include "lusql/engine.h"
#include "ui/http.h"

namespace lusql::ui {

// Nikad ne baca (catch-all daje 500).
HttpResponse handle(Engine& engine, const HttpRequest& req);

} // namespace lusql::ui
