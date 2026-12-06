#pragma once

// Dijeljenje skripte na naredbe (korak 7.7, §10).
//
// parseScript ne tokenizira i ne parsira: dijeli ulaz na razini znakova, pa leksička ili
// sintaktička greška u jednoj naredbi ne može oboriti ostale. Svaki tekst se zatim zasebno
// predaje parseru (parseStatement(text, start)), koji grešku prijavljuje na apsolutnoj
// poziciji u skripti.
//
// Pravila dijeljenja:
// - granica je ';' izvan string literala i izvan '--' komentara;
// - string je u jednostrukim navodnicima, a '' je escape; nezatvoren string guta ostatak ulaza;
// - '--' komentar ide do kraja retka; ';' i apostrof u njemu nemaju značenje;
// - blok komentari nisu podržani, pa '/*' nema posebno značenje (odbija ga tokenizer);
// - prazne naredbe (samo razmaci, komentari ili ';') se odbacuju.

#include <string>
#include <string_view>
#include <vector>

#include "lusql/error.h"

namespace lusql {

struct ScriptStatement {
    // Tekst naredbe: od prvog značajnog bajta (nakon razmaka i '--' komentara) do
    // završnog ';' ili kraja ulaza. ';' nije uključen, a razmaci na kraju su odrezani.
    // Komentari unutar i na kraju naredbe ostaju dio teksta. Vlastita kopija, pa ne ovisi
    // o životnom vijeku ulaza.
    std::string text;
    // Pozicija prvog bajta teksta u izvornom ulazu.
    SourcePos start;
    // true ako je naredba završila s ';', false za zadnju naredbu bez ';'.
    bool terminated = false;
};

// Dijeli sql na naredbe. origin je pozicija prvog bajta sql-a u izvornom tekstu.
// Nikad ne baca iznimku zbog sadržaja ulaza (greške nastaju tek u parseStatement).
std::vector<ScriptStatement> parseScript(std::string_view sql, SourcePos origin = {});

} // namespace lusql
