# Pokrivenost zahtjeva

Pregled ispunjenosti zahtjeva iz `docs/lusql-zahtjevi.md` (§1–§16), korak 13.2 iz PLAN.md.

Pregled je nastao **čitanjem koda i testova, ne dokumentacije**, uz pokretanje postojećih binarki. Svaka tvrdnja zahtjeva
rastavljena je na provjerljive stavke, a uz svaku je naveden dokaz (datoteka, test ili golden). Stanje: 2026-12-12,
grana `faza-13-zavrsnica`, commit `5796a4f`.

Dokument je prvi put napisan u koraku 13.2 (na commitu `38c7345`), a osvježen je nakon ocjene, izvan koraka plana, jer su
koraci 13.4 (`321eb2d`) i 13.5 (`5796a4f`) u međuvremenu promijenili stanje dokumentacije. **Odražava stanje na commitu
`5796a4f`.**

## Legenda

| Oznaka | Značenje |
|---|---|
| ✅ | ispunjeno, uz dokaz u kodu ili testu |
| 🟡 | djelomično ispunjeno; ograničenje je opisano u retku i u odjeljku "Poznata ograničenja" |
| ❌ | nije ispunjeno |

## Sljedivost zahtjeva po fazama

Stupac "Faze" je tablica sljedivosti iz PLAN.md.

| Zahtjev | Faze | Ispunjeno / djelomično / neispunjeno |
|---|---|---|
| §1 Arhitektura, `execute()`, Volcano | 1, 4, 9, 10 | 8 / 1 / 0 (1.8) |
| §2 Tipovi, NULL, trostruka logika | 2 | 11 / 1 / 0 (2.4) |
| §3 Tokenizer i parser | 6, 7 | 10 / 0 / 0 |
| §4 Podržani SQL / izvan opsega | 7, 8, 9 | 22 / 1 / 0 (4.10) |
| §5 Analyzer / binder | 8 | 8 / 0 / 0 |
| §6 Planer i executor, `.plan` | 9, 10 | 13 / 0 / 0 |
| §7 Storage, RID, tombstone | 4 | 7 / 0 / 0 |
| §8 Indeksi + benchmark | 5, 9, 13 | 11 / 0 / 0 |
| §9 Trajna pohrana, buffer pool | 11 | 15 / 1 / 0 (9.16) |
| §10 REPL i script mode | 10 | 13 / 0 / 0 |
| §11 UI | 12 | 2 / 3 / 0 (11.2, 11.3, 11.4) |
| §12 Poruke o greškama | 2, 6, 7, 8 | 10 / 0 / 0 |
| §13 Rubni slučajevi | 4, 9, 10 (golden) | 8 / 0 / 0 |
| §14 Fixture | 10 (golden) | 12 / 0 / 0 |
| §15 Testiranje | sve faze, 11, 13 | 11 / 1 / 0 (15.12) |
| §16 Prateći dokumenti | 1, 7, 13 | 4 / 0 / 0 |

## Sažetak

**173 tvrdnje: 165 ispunjenih, 8 djelomičnih, 0 neispunjenih.**

Djelomične su 1.8, 2.4, 4.10, 9.16, 11.2, 11.3, 11.4 i 15.12. Stavka 16.4 (demo skripta) u trenutku analize bila je
ocijenjena kao djelomična jer demo nije bio commitan; korak 13.3 zatvoren je commitom `38c7345`, pa je sada ✅.

Nijedna tvrdnja nije potpuno neispunjena, ali to ne znači da nema rupa: vidi "Poznata ograničenja".

---

## §1 Arhitektura

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 1.1 | Bez vanjske baze, SQL biblioteke i generatora parsera | ✅ | Ručni `src/sql/tokenizer.cpp`, `src/sql/parser.cpp`; root `CMakeLists.txt` nema `find_package` ni `FetchContent` |
| 1.2 | Jezgra bez third-party ovisnosti, test framework samo u testovima | ✅ | `FetchContent(googletest)` samo u `tests/CMakeLists.txt`; ctest `public_api_deps`, `public_api_check` |
| 1.3 | Slojevi Tokenizer → Parser → Binder → Planner → Executor | ✅ | `src/engine/engine.cpp:Engine::execute`; ctestovi `sql_deps`, `analyzer_deps`, `planner_deps`, `executor_deps`, `engine_deps` (+`_selftest`) |
| 1.4 | Catalog opisuje sheme i indekse, ne drži podatke | ✅ | `src/catalog/catalog.h`; ctest `catalog_deps` |
| 1.5 | Apstraktni `StorageEngine` s dvije implementacije | ✅ | `src/storage/storage_engine.h`; `Storages/StorageContract.*/Memory` i `/Persistent` (po 51), `StorageIndexContract` (po 19) |
| 1.6 | Ovisnost jednosmjerna, storage ne ovisi o pipelineu | ✅ | ctest `storage_deps` |
| 1.7 | Jedna ulazna točka `execute()` | ✅ uz napomenu | `include/lusql/engine.h`; ctestovi `cli_deps`, `ui_deps`. Napomena: uz `execute` koriste se i `explain`, `tables`, `describe`, `storageStats`, `splitStatements` — sve metode iste fasade, a `explain` ide istim putem parse → bind → plan |
| 1.8 | Volcano, redovi teku jedan po jedan, bez učitavanja svega u memoriju | 🟡 | Operatori rade red po red (`src/executor/operator.h`, `scan.cpp`, `operators.cpp`; desna strana NestedLoopJoina se ponovno otvara). **Ali** `src/executor/select.cpp:runSelect` sve retke skuplja u `SelectResult.rows`; `include/lusql/result.h` to priznaje |
| 1.9 | AST nepromjenjiv | ✅ | `src/sql/ast.h` (svi članovi `const`, djeca `unique_ptr<const T>`, kopiranje obrisano); `AstApi.*` |

## §2 Tipovi i trostruka logika

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 2.1 | INTEGER/BIGINT 64-bitni | ✅ | `include/lusql/type.h`; `Type.AliasesMapToCanonicalName`, `Tokenizer.IntegerMaxInt64Passes` |
| 2.2 | TEXT/VARCHAR | ✅ | `Type.ParsesTextCaseInsensitive` |
| 2.3 | BOOLEAN | ✅ | `Type.ParsesBooleanAndDouble`, `Compare.Boolean` |
| 2.4 | DOUBLE (opcionalno) | 🟡 | Tip postoji (`Compare.Double`, `Compare.DoubleNaN`), ali tokenizer odbija decimalne literale (`Tokenizer.DecimalLiteralIsUnsupportedNotParse`). `comparable()` traži iste tipove, pa `WHERE x > 0` nad DOUBLE daje "type mismatch: DOUBLE > INTEGER" (`BinderTypes.DoubleVsIntLimitation`). Kroz SQL se u DOUBLE može upisati samo cijeli broj |
| 2.5 | NULL dopušten u svakom stupcu | ✅ | `InMemoryStorageTest.NullAllowedInAnyColumn`, golden `edge_all_null_column` |
| 2.6 | INTEGER i BIGINT usporedivi | ✅ | Isti `Type::Integer` |
| 2.7 | Nema skrivene konverzije string ↔ broj | ✅ | `src/common/compare.cpp:comparable`; `Compare.IncompatibleTypesThrowInternal`, `BinderTypes.IntVsTextInWhere`, `BinderTypes.TextVsIntReversed` |
| 2.8 | Sve usporedbe kroz jednu funkciju | ✅ | `src/common/compare.cpp:compare`; samo tri pozivatelja: `executor/eval.cpp`, `index/value_key.cpp` (`keyEquals`/`keyLess`, dakle i poredak indeksa), `planner/planner.cpp` |
| 2.9 | `NULL = NULL` je UNKNOWN | ✅ | `Compare.NullEqualsNullIsUnknownForAllOps`, `ExecutorEval.NullEqualsNullIsUnknown`, `ExecutorFilter.NullEqualsNullRejectsEverything` |
| 2.10 | Tablica istine za AND | ✅ | `src/common/tri.h:triAnd`; `Tri.AndFullTable`, `ExecutorEval.AndFullTruthTable` |
| 2.11 | Tablica istine za OR | ✅ | `Tri.OrFullTable`, `ExecutorEval.OrFullTruthTable` |
| 2.12 | WHERE i JOIN ON propuštaju samo TRUE | ✅ | `operators.cpp:Filter::next`, `NestedLoopJoin::next`; `ExecutorFilter.UnknownAndFalseAreRejectedOnlyTrueRemains`, `JoinTest.UnknownConjunctDropsPair`, golden `edge_not_equal_excludes_null` |

## §3 Tokenizer i parser

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 3.1 | Ručni tokenizer i recursive-descent parser | ✅ | `src/sql/tokenizer.cpp`, `src/sql/parser.cpp` |
| 3.2 | Sve vrste tokena | ✅ | `Tokenizer.IntegerLiteral`, `StringLiteral`, `TrueAndFalseCarryBool`, `NullKeywordHasNullValue`, `ComparisonOperators`, `Punctuation` |
| 3.3 | Svaki token nosi poziciju | ✅ | `Tokenizer.TokenPositionsOnOneLine`, `PositionsMultilineWithTabAndCrLf` |
| 3.4 | Ključne riječi case-insensitive, identifikatori čuvaju oblik | ✅ | `Tokenizer.KeywordCaseInsensitiveKindPreservedText`, `Tokenizer.IdentifierKeepsOriginalCase` |
| 3.5 | Dokumentirana lista rezerviranih riječi | ✅ | `src/sql/keywords.cpp` ima 61 riječ (`Keywords.TableHas61Entries`); svih 61 je u `docs/GRAMATIKA.md` |
| 3.6 | Escape `'it''s'` | ✅ | `Tokenizer.EscapedQuoteInMiddle`, `Tokenizer.EscapedQuoteOnlyString` |
| 3.7 | Precedence climbing | ✅ | `ParserExpressions.PrecedenceAndAssociativity` |
| 3.8 | Zagrade | ✅ | `ParserDepth.Parentheses`, `ParserDepth.ParenthesesAroundOrChain` |
| 3.9 | Parser provjerava samo sintaksu | ✅ | `ParserSyntaxOnly.SemanticallyBadInputParses`; ctest `sql_deps` |
| 3.10 | Sve izvan podskupa daje jasnu grešku | ✅ | `ParserUnsupported.*` |

## §4 Podržani SQL

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 4.1 | CREATE TABLE | ✅ | `Ddl.CreateTableAddsToCatalogAndStorage` |
| 4.2 | DROP TABLE [IF EXISTS] | ✅ | `Ddl.DropTableRemovesFromCatalogAndStorageWithIndexes`, `Ddl.DropTableIfExistsOnMissingTableCallsNoStorage` |
| 4.3 | ADD COLUMN na kraj, stari redovi NULL | ✅ | `Ddl.AlterAddColumnExtendsCatalogAndStorage`, `EngineBasic.AlterAddColumnGivesNullForOldRows` |
| 4.4 | CREATE INDEX … USING HASH/BTREE | ✅ | `Ddl.CreateIndexBuildsFromExistingDataAndPlannerUsesIt` |
| 4.5 | DDL atoman | ✅ | `Atomicity.FailedDdlTouchesNeitherStorageNorCatalog`, `Ddl.*StorageFailureLeaves*` |
| 4.6 | INSERT jednoredni/višeredni/s listom stupaca | ✅ | `Dml.InsertMultipleRowsReturnsCount`, `Dml.InsertWithColumnListFillsOthersWithNull`, `BinderDml.InsertUnlistedColumnsBecomeNullLiterals` |
| 4.7 | UPDATE s više SET-ova i WHERE | ✅ | `Dml.SetEvaluatesRightSidesAgainstOldRowSwap`, `BinderDml.UpdateBindsAssignmentsToPositions` |
| 4.8 | DELETE sa i bez WHERE | ✅ | `Dml.DeleteWithoutWhereKeepsTableAndAcceptsInsert` |
| 4.9 | Točan broj promijenjenih redaka | ✅ | `EngineBasic.UpdateAndDeleteReturnExactCounts`, `EngineBasic.NoMatchGivesAffectedZero`, golden `edge_no_match_update_delete` |
| 4.10 | Validate-then-apply, neuspjela naredba mijenja 0 redaka | 🟡 | `src/executor/dml.cpp` (collect pa apply); kompenzacija za INSERT i UPDATE (`Compensation.*`, golden `edge_failed_statement_changes_nothing`). **Rupa:** DELETE nad `InMemoryStorage` koji pukne usred apply faze ostavlja obrisane retke obrisanima — priznato u `src/executor/dml.h` i `include/lusql/engine.h`. Izazivo samo internal greškom ili `bad_alloc`. Kod `PersistentStorage` stanje vraća journal. Test za tu rupu ne postoji |
| 4.11 | SELECT * redoslijedom deklaracije | ✅ | `BinderSelect.StarExpandsDeclarationOrder`, `EngineBasic.SelectStarUsesSchemaNames` |
| 4.12 | Podskup i preslagivanje stupaca | ✅ | `BinderSelect.ProjectionReorder`, `SelectFixture.ProjectReordersAndRepeats` |
| 4.13 | WHERE operatori, AND/OR, zagrade, brojevi i tekst | ✅ | `ExecutorEval.CompareOnColumnsGivesTrueAndFalse`, `Compare.TextLexicographic` |
| 4.14 | IS [NOT] NULL, BETWEEN | ✅ | `ExecutorEval.IsNullNeverUnknown`, `ExecutorEval.BetweenBasic` |
| 4.15 | Prazan rezultat bez greške | ✅ | `SelectFixture.EmptyTableAndConstantFalse`, golden `edge_empty_table` |
| 4.16 | JOIN = INNER JOIN … ON | ✅ | `ParserStatements.JoinsFromSection4`; binder prihvaća i uvjete koji nisu jednakost (`BinderSelect.OnAcceptsNonEquality`) — nadskup zahtjeva |
| 4.17 | N-way join | ✅ | `SelectFixture.ThreeTableJoin`, `JoinTest.ThreeWayJoinUsesCorrectPositions`, golden `fixture` |
| 4.18 | Aliasi i kvalificirani stupci | ✅ | `BinderSelect.QualifiedResolvesAmbiguity`, `BinderSelect.SelfJoinAliasesOk` |
| 4.19 | WHERE preko više tablica | ✅ | `PlannerTest.WhereConjunctsAreAssignedToTheLowestJoinWithAllSlotsPlaced` |
| 4.20 | NULL ključ se nikad ne spaja | ✅ | `JoinTest.NullKeyOnLeftRightOrBothNeverJoins`, `SelectFixture.NullJoinKeysNeverMatch`, `IndexEquivalence.NullKeysNeverJoinThroughIndexParam` |
| 4.21 | Više podudaranja daje više redaka | ✅ | `JoinTest.EqualityWithDuplicatesOnBothSidesGivesAllPairsInOuterThenInnerOrder`, golden `fixture` |
| 4.22 | Rezultat ne ovisi o redoslijedu u FROM/JOIN | ✅ | `IndexEquivalence.JoinResultDoesNotDependOnFromOrder…`, `…TwoTableFromOrderSwapGivesSameMultiset…`. Jednakost je kao multiskup; redoslijed redaka smije se razlikovati |
| 4.23 | Sve izvan opsega odbijeno jasnom greškom | ✅ | `keywords.cpp` (GROUP, HAVING, ORDER, LIMIT, DISTINCT, LEFT/RIGHT/FULL, UNION, BEGIN/COMMIT/ROLLBACK, PRIMARY/UNIQUE/FOREIGN, VIEW); `parser.cpp` (subqueries, aggregate functions, arithmetic) |

## §5 Analyzer / binder

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 5.1 | Razrješava tablicu i stupac | ✅ | `BinderSelect.NoSuchTable`, `BinderSelect.NoSuchColumn` |
| 5.2 | "ambiguous column", bez tihog vezanja na prvu tablicu | ✅ | `BinderSelect.AmbiguousFixture`, `BinderSelect.AmbiguousInWhere`, `SelectFixture.AmbiguousColumnIsRejectedByBinderBeforeAnyRowIsRead` |
| 5.3 | `WHERE age > 'hi'` greška tipa | ✅ | `BinderTypes.IntVsTextInWhere` |
| 5.4 | `SET age = 'x'` greška tipa | ✅ | `BinderDml.UpdateTypeMismatchFixture`, golden `fixture` |
| 5.5 | INSERT krivi tip ili broj vrijednosti | ✅ | `BinderDml.InsertTypeMismatch`, `BinderDml.InsertValueCountErrors` |
| 5.6 | Imena → pozicije `(slot, stupac)` | ✅ | `src/analyzer/bound.h` (`BoundColumn{tableSlot, columnIndex}`); `executor/eval.cpp:columnValue` radi samo po poziciji |
| 5.7 | Vezanje pri svakom izvršavanju | ✅ | `EngineNoCache.*`, `BinderRebind.*`, `PipelineE2e.SameSqlText*` |
| 5.8 | Greške prije nego executor dotakne red | ✅ | `EngineNoStorageAccess.EverySemanticErrorLeavesAllCountersAtZero`, `EngineStatementBoundary.SemanticErrorNeverTouchesStorage`, `PipelineE2e.FailedStatementReadsAndChangesNothing` |

## §6 Planer i executor

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 6.1 | SeqScan | ✅ | `executor/scan.cpp:SeqScan`; `ExecutorSeqScan.*` |
| 6.2 | IndexScan (jednakost i raspon) | ✅ | `executor/scan.cpp:IndexScan`; `Kinds/IdxScan.*` |
| 6.3 | Filter propušta samo TRUE | ✅ | vidi 2.12 |
| 6.4 | Project | ✅ | `ExecutorProject.*` |
| 6.5 | NestedLoopJoin | ✅ | `JoinTest.*` (32 × 2 storagea) |
| 6.6 | Operatori ponovno otvorivi | ✅ | `ExecutorSeqScan.ReopenAfterCloseRestarts`, `JoinTest.RightReopenedOncePerLeftRowWithMatches`, `SelectFixture.BuiltTreeCanBeOpenedDrainedAndClosedTwiceWithSameResult` |
| 6.7 | `=` na indeksiranom stupcu daje IndexScan | ✅ | `EngineExplain.IndexScanExactlyAsInSection14` |
| 6.8 | Raspon nad BTREE daje IndexScan | ✅ | `PrinterTest.RangeScanLinesFromKeyRangeWhenConsumedEmpty` |
| 6.9 | Raspon nad HASH-om daje SeqScan + Filter | ✅ | `IndexEquivalence.RangeOnHashOnlyColumnIsSeqAndExecutesWithoutThrowing` |
| 6.10 | Stupac bez indeksa daje SeqScan + Filter | ✅ | `EngineExplain.SeqScanWithFilterExactlyAsInSection14` |
| 6.11 | Heuristika redoslijeda joina, indeks na unutarnjoj strani | ✅ | `JoinOrderTest.*` (13), `JoinIndexIntegration.*` |
| 6.12 | Bez cost-based optimizera | ✅ | `planner.cpp` odlučuje po pravilima i `rowCount` |
| 6.13 | `.plan` kao stablo u formatu §6 | ✅ | `PrinterTest.Section6ExampleEndToEndFromSqlMatchesRequirementsDocument`, `CliRepl.PlanUsesIndexScanOnHashIndex_Section14` |

## §7 Storage

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 7.1 | Sučelje insert/get/update/delete/scan | ✅ | `storage_engine.h` (delete se zove `remove`) |
| 7.2 | Tablica je niz redaka, red niz vrijednosti po poziciji | ✅ | `in_memory_storage.cpp`; `InMemoryStorageTest.InsertGetRoundTrip` |
| 7.3 | Mapiranje ime → pozicija je u Catalogu | ✅ | `Catalog::columnIndex`; storage zna samo `TableId` i tipove |
| 7.4 | Stabilan RID i tombstone | ✅ | `InMemoryStorageTest.RidStableAfterMiddleDelete`, `InMemoryStorageTest.NoSlotReuseAfterDelete` |
| 7.5 | Scan preskače obrisane retke | ✅ | `InMemoryStorageTest.ScanSkipsTombstones`, `ExecutorSeqScan.TombstoneInMiddleIsSkipped` |
| 7.6 | ADD COLUMN: stari redovi NULL | ✅ | `InMemoryStorageTest.AddColumnOldRowsReadAsNull`, `JoinTest.ShortRowAfterAddColumnGivesNullInRightPart`, `EnginePersistentOpen.AddColumnSurvivesReopenOldRowsReadAsNull` |
| 7.7 | Storage jedini mijenja retke i ažurira sve indekse | ✅ | `Index&` se izvan storagea izlaže samo kao `const`; `StorageIndexContract.RemoveRemovesFromAllIndexes`, `IndexRidStability.InsertUpdateDeleteTouchEveryIndex` |

## §8 Indeksi i benchmark

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 8.1 | Sučelje insert/delete/lookup/range | ✅ | `src/index/index.h` |
| 8.2 | Hash O(1), bez raspona | ✅ | `hash_index.h`; `HashIndex.DoesNotSupportRange` |
| 8.3 | BTREE (sortirana mapa) | ✅ | `btree_index.h` (`std::map` + `KeyLess` kroz `compare`); `BTreeRange.*`. Pravi B+-tree nije napravljen; zahtjev dopušta oboje |
| 8.4 | Ključ → lista RID-ova, brisanje miče samo taj RID | ✅ | `value_key.h:insertRid/eraseRid`; `IndexCommon.*`, `IndexRidStability.UpdateOfOneRowAmongDuplicatesLeavesOthers` |
| 8.5 | Dokumentirana odluka o NULL-u u indeksu | ✅ | NULL i NaN ne ulaze u indeks (`index.h`, `value_key.h`); `IS NULL` ide preko SeqScan. `StorageIndexContract.UpdateToNullAndFromNull`, `Ddl.CreateIndexOverNullsSkipsThem`. Odluka je dokumentirana u `docs/ARHITEKTURA.md`, Dio A, odjeljak A.3 (od koraka 13.4), uz PLAN.md §0 i komentare koda |
| 8.6 | CREATE INDEX nad postojećim podacima | ✅ | `IndexScanBackfill.IndexCreatedAfterInsertsReturnsSameRowsAsScan`, `StorageIndexContract.CreateOnPopulatedSkipsTombstones` |
| 8.7 | DROP TABLE briše indekse | ✅ | `CatalogStorageIndex.DropTableRemovesIndexesInCatalogAndStorage` |
| 8.8 | Svaki DML ažurira svaki indeks | ✅ | `StorageIndexContract.LookupEqualsScanAfterEveryMutation`, `IndexProperty.Seed*` |
| 8.9 | Indeks i puni scan daju identične retke | ✅ | `IndexEquivalence.SingleTableSameRowsInSameOrderAsScanInEveryState`, `EngineBasic.IndexAndScanAgreeAfterEveryMutation`, `Dml.IndexAndScanAgreeAfterEveryMutation` |
| 8.10 | Definicije indeksa u Catalogu | ✅ | `CatalogStorageIndex.EveryCatalogDefHasStorageIndexAndKindMatches` |
| 8.11 | Benchmark ≥ 10k redaka sa zagrijavanjem | ✅ | `bench/bench_main.cpp`, ctest `bench_smoke`. Mjereno (Release): HASH eq 209×–1309×, BTREE uski raspon 36×–38×, raspon nad ~50 % redaka 1.7×–1.9×. Mjeri se samo nad `InMemoryStorage` |

## §9 Trajna pohrana

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 9.1 | Isto `StorageEngine` sučelje | ✅ | Parametrizirani `Storages/*/Persistent` (212 stavki); ctest `golden_persistent` (iste `.out`, pool 16) |
| 9.2 | Catalog se piše prvi i nakon svakog DDL-a | ✅ | `EnginePersistentOpen.NewDatabaseWritesCatalogAndReopensEmpty`, `EngineDdlPersistTest.CatalogOnDiskEqualsMemoryAfterEverySuccessfulDdl`, `EngineDdlPersistTest.DmlDoesNotRewriteCatalog` |
| 9.3 | Catalog se pri pokretanju čita prvi | ✅ | `persistent_storage.cpp:open` (tmp cleanup → `catalog.bin` → journal) |
| 9.4 | Stranice fiksne veličine, adresa po page id-u | ✅ | `page_format.*` (4096 B), `row_codec.*`; `SlottedPage.*`, `RowCodec.*` |
| 9.5 | Ograničen i konfigurabilan pool | ✅ | `PersistentOptions.poolPages`, `--pool`; `BufferPoolCapacity.*` |
| 9.6 | Stranica se učitava tek kad zatreba | ✅ | `BufferPoolTest.FirstFetchIsMissSecondIsHit`, `BufferPoolPagerTest.MorePagesThanPoolHoldsSurviveEvictionAndRefetch` |
| 9.7 | LRU izbacivanje | ✅ | `buffer_pool.cpp`; `BufferPoolTest.EvictsLeastRecentlyUsedUnpinnedPage`, `BufferPoolTest.UnpinOrderDefinesLruOrderNotFetchOrder` |
| 9.8 | Prljava stranica se zapiše prije izbacivanja | ✅ | `BufferPoolTest.DirtyVictimIsWrittenExactlyOnceBeforeEviction` |
| 9.9 | Broj stranica nikad ne prelazi limit | ✅ | `BufferPoolProperty.ResidentNeverExceedsCapacityOverRandomOperations`, `BigData.FiftyTimesLargerThanPoolGivesCorrectResultsAndNeverExceedsLimit` |
| 9.10 | Brojači hitova, promašaja, izbacivanja | ✅ | `BufferPoolTest.HitsPlusMissesEqualsSuccessfulFetches`; `.stats`: `CliRepl.StatsWithPoolPrintsFourLines`, `EngineStorageStats.*` |
| 9.11 | Write-through, flush pri zatvaranju i nakon DDL-a | ✅ uz napomenu | `commitStatement` radi flush, fsync i brisanje journala na kraju svake naredbe. Destruktor namjerno ne flusha (`~PersistentStorage() = default`), jer nakon commita nema prljavih stranica; `assert dirty == 0` vrijedi samo u Debugu |
| 9.12 | Indeksi se ne spremaju nego grade pri učitavanju | ✅ | `EnginePersistentOpen.TablesRowsAndIndexesSurviveReopen`, `CrashDdl.CreateIndexCrashAfterRenameIsRebuiltOnReopenAndMatchesScan` |
| 9.13 | Redoslijed: catalog → stranice na zahtjev → indeksi | ✅ | `Engine::persistent`, `persistent_storage.cpp:open`; `CrashEngine.RecoveryHappensInsideEnginePersistentWithoutSeparateStep` |
| 9.14 | Podaci preživljavaju čisto gašenje i kill | ✅ uz napomenu | `CrashEngine.CleanShutdownRestartKeepsSchemaAndData`, `CrashInsertPoint.BigInsertIsAllOrNothing/*`. **Napomena:** "kill" je `raise(SIGKILL)` u samom procesu na determinističkim točkama (`src/storage/fault.cpp`; dijete kroz `posix_spawn`), a ne vanjski kill u nasumičnom trenutku. Gubitak napajanja nije pokriven |
| 9.15 | Kill između zapisa redaka i cataloga daje konzistentno stanje | ✅ | Točke `after_rows`, `catalog_tmp_written`, `catalog_renamed`; `CrashDdl.*` (11), `CrashNewTable.*`, `AtomicTest.CrashBeforeRenameKeepsOldCatalogAndTmpHoldsNew` |
| 9.16 | Radi s podacima većima od dostupne memorije | 🟡 | Stranice da: scan drži samo trenutnu stranicu, `BigData.*` koristi pool 16 i 50× više podataka. **Ali** SELECT materijalizira cijeli rezultat (vidi 1.8), indeksi su u RAM-u (O(n)), faza collect u DML-u je O(n) |

## §10 REPL i script mode

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 10.1 | Banner i interaktivni način | ✅ | `CliRepl.BannerAlwaysPrintedAndMentionsHelpAndExit` |
| 10.2 | Naredba završava `;`, višelinijski unos | ✅ | `CliRepl.MultiLineStatementIsJoinedUntilSemicolon`, `CliRepl.SeveralStatementsOnOneLine` |
| 10.3 | SELECT: poravnata tablica i broj redaka | ✅ | `CliFormat.IntegerRightTextLeftAligned`, `CliFormat.SingularRowCount` |
| 10.4 | DML: broj promijenjenih redaka | ✅ | `CliFormat.AffectedSingularPluralZero` |
| 10.5 | DDL: `OK` | ✅ | `CliFormat.DdlIsOk` |
| 10.6 | Greška: `error: <poruka>` | ✅ | `CliFormat.ErrorHasPrefixAndNewline` |
| 10.7 | Greška nikad ne ruši program | ✅ | `Engine::execute` hvata sve; `CliRepl.ErrorDoesNotStopTheLoop`, `EngineErrors.NextStatementWorksAndCatalogUnchangedAfterEveryError` |
| 10.8 | Meta-naredbe | ✅ | `CliRepl.HelpListsAllMetaCommands`, `TablesListsOnePerLineSorted`, `SchemaShowsColumnsAndIndexes`, `PlanUses*_Section14`, `ExitStopsImmediatelyAndIgnoresTheRest`; postoji i `.stats` |
| 10.9 | REPL nema logike | ✅ | ctest `cli_deps` |
| 10.10 | Script mode izvršava i ispisuje svaku naredbu | ✅ | `CliScript.ExecutesEveryStatementAndPrintsResults`, ctest `golden` |
| 10.11 | Greške ne prekidaju skriptu | ✅ | `CliScript.ErrorsDoNotStopTheScriptAndAreCounted`, ctest `cli_exit_codes` |
| 10.12 | Isti `execute()` kao interaktivni način | ✅ | `CliScript.SameOutputAsReplForTheSameStatements` |
| 10.13 | Deterministički izlaz | ✅ | `CliScript.IsDeterministic`, golden |

## §11 UI

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 11.1 | Web konzola | ✅ | `src/ui/server.cpp`, `http.cpp`, `router.cpp`, `index.html`; ctest `ui_serve` (stvarni proces) |
| 11.2 | Unos, izvršavanje, učitavanje `.sql` | 🟡 | Server testiran (`UiRouter.*`, `ui_serve`); klijent `FileReader` u `index.html`. **JS nikad nije izvršen u pregledniku**; `UiIndexHtml.*` su statičke provjere teksta |
| 11.3 | Rezultat kao tablica, greške kao poruke | 🟡 | JSON serijalizacija testirana (`UiSerialize.*`), prikaz samo statički |
| 11.4 | Prikaz sheme i plana | 🟡 | `GET /tables`, `/schema`, `POST /plan` testirani; prikaz u pregledniku nije |
| 11.5 | Isti `execute()`, bez logike enginea u UI-ju | ✅ | ctest `ui_deps` |

## §12 Poruke o greškama

Sve provjereno golden testom `errors_all_kinds.out` i testovima `EngineErrors.*`.

| # | Vrsta | Status | Poruka |
|---|---|---|---|
| 12.1 | Parsiranje s retkom i stupcem | ✅ | `parse error at line 8, column 1: unexpected identifier 'SELET'` |
| 12.2 | Nepoznata tablica | ✅ | `no such table: x` |
| 12.3 | Nepoznat stupac | ✅ | `no such column: z` |
| 12.4 | Dvosmislen stupac | ✅ | `ambiguous column: a` |
| 12.5 | Tablica već postoji | ✅ | `table already exists: t` |
| 12.6 | Dupli stupac | ✅ | `duplicate column: a` |
| 12.7 | Nepoznat tip | ✅ | `unknown type: FOO` |
| 12.8 | Greška tipa | ✅ | `type mismatch: INTEGER > TEXT` |
| 12.9 | Krivi broj vrijednosti | ✅ | `wrong number of values: expected 2, got 1` |
| 12.10 | Nepodržana sintaksa | ✅ | `unsupported at line 32, column 8: aggregate functions` |

## §13 Rubni slučajevi

| # | Slučaj | Status | Dokaz |
|---|---|---|---|
| 13.1 | Prazna tablica | ✅ | golden `edge_empty_table`, `ExecutorSeqScan.EmptyTableYieldsNothing` |
| 13.2 | Stupac sav NULL | ✅ | golden `edge_all_null_column` |
| 13.3 | Vrijednosti > 127 | ✅ | golden `edge_large_values`, `Compare.Integer1000Vs127`, `EngineBasic.Value1000FoundByScanAndByIndex` |
| 13.4 | `<> 30` ne vraća NULL | ✅ | golden `edge_not_equal_excludes_null`, `SelectFixture.AgeNotEquals30DoesNotReturnNullAge` |
| 13.5 | UPDATE/DELETE bez podudaranja | ✅ | golden `edge_no_match_update_delete`, `Dml.NoMatchReturnsZeroWithoutCallingMutators` |
| 13.6 | Obrisani red se ne vraća ni scanom ni indeksom | ✅ | golden `edge_deleted_row_gone`, `IndexEquivalence.DeletedRowIsNeverReturnedByScanNorByIndex` |
| 13.7 | Naredba koja pukne ne mijenja tablicu | ✅ | golden `edge_failed_statement_changes_nothing`, `Compensation.*`. Iznimka: InMemory DELETE (vidi 4.10) |
| 13.8 | Brisanje iz sredine, stabilni RID-ovi | ✅ | golden `edge_delete_middle_stable_rid`, `EngineBasic.QueriesAfterDeleteFromMiddleStayCorrect` |

## §14 Fixture

| # | Upit | Status | Dokaz |
|---|---|---|---|
| 14.1–14.8 | Osam SELECT redaka, uključujući ambiguous | ✅ | golden `fixture.out`, `Section14/Fixture14.GivesExactResult`, `SelectFixture.*` |
| 14.9 | `age >= 30` uz BTREE | ✅ | golden `fixture.out` (Ada, Cy, Zoe), `SelectFixture.GreaterOrEqual30WithBTreeIndexPresentNamesAreAdaCyZoe` |
| 14.10 | `.plan` uz HASH na id | ✅ | `EngineExplain.IndexScanExactlyAsInSection14`, `CliRepl.PlanUsesIndexScanOnHashIndex_Section14`; od 13.3 i `demo/demo-plan.txt` (golden `demo_golden_repl`) |
| 14.11 | `.plan` nad name | ✅ | `EngineExplain.SeqScanWithFilterExactlyAsInSection14`, `CliRepl.PlanUsesSeqScanWithoutIndex_Section14` |
| 14.12 | `SET age = 'x'` greška i 0 promjena | ✅ | golden `fixture.out`, `EngineBasic.UpdateTypeMismatchChangesNothing` |

## §15 Testiranje

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 15.1 | Unit testovi za svaki modul; Catalog i Storage prije parsera | ✅ | `catalog_test.cpp` i `in_memory_storage_test.cpp` dodani 2026-12-05, `parser.cpp` 2026-12-06; ti testovi ne uključuju parser |
| 15.2 | Golden u standardnom test runu | ✅ | ctestovi `golden`, `golden_persistent`, a od 13.3 i `demo_golden_script`, `demo_golden_repl`. Golden test nad demom je **snapshot**: hvata nenamjernu promjenu izlaza, ali sam po sebi ne dokazuje ispravnost. Ispravnost izlaza provjerena je usporedbom s tablicom iz §14 zahtjeva, a dokazano je i da test može pasti |
| 15.3 | NULL logika u filterima i joinovima | ✅ | `ExecutorFilter.*`, `JoinTest.NullKey*`, `ExecutorEval.*` |
| 15.4 | Sinkronizacija indeksa nakon svake mutacije | ✅ | `StorageIndexContract.LookupEqualsScanAfterEveryMutation`, `IndexProperty.Seed1/42/1337`, `EngineBasic.IndexAndScanAgreeAfterEveryMutation` |
| 15.5 | Stabilnost RID-ova | ✅ | `InMemoryStorageTest.RidStableAfterMiddleDelete`, `IndexRidStability.MiddleDeleteKeepsRidsAndIndexesAgreeWithScan`, `CrashTest.DeleteFromTheMiddleKeepsOtherRidsAndIsAllOrNothing` |
| 15.6 | Naredba koja pukne na kasnijem redu | ✅ | `Compensation.InsertFailureOnThirdOfFourRollsBackEverything`, `Compensation.UpdateFailureOnKthRestoresAllOldRows`, `EngineStatementBoundary.FailureInMiddleOfMultiRowDmlRollsBackOnce` |
| 15.7 | Benchmark indeksa | ✅ | `lusql_bench`; ctestovi `bench_smoke`, `bench_badargs`, `bench_badargs_exit` |
| 15.8 | Kill i restart | ✅ | `CrashEngine.CleanShutdownRestartKeepsSchemaAndData`, `CrashEngine.DatabaseIsUsableAndDurableAfterRecovery`, `CrashEngineInsertPoint.BigInsertIsAllOrNothingAfterEngineRestart` |
| 15.9 | Kill između redaka i cataloga | ✅ | `CrashDdl.*`, `CrashInsertPoint.*/after_rows` |
| 15.10 | Indeksirani upit nakon restarta | ✅ | `EnginePersistentOpen.TablesRowsAndIndexesSurviveReopen`, `…MutationsAfterReopenKeepIndexesInSync…`, `CrashDdl.CreateIndexCrashAfterRenameIsRebuiltOnReopenAndMatchesScan` |
| 15.11 | Mali pool (16–64) uz 10–50× više podataka | ✅ | `BigData.FiftyTimesLargerThanPoolGivesCorrectResultsAndNeverExceedsLimit` (pool 16, 20 000 redaka, `maxResident ≤ 16`), `EnginePersistentOpen.SmallPoolWithDataMuchLargerThanPoolAfterReopen`, `golden_persistent` |
| 15.12 | Rad s ograničenom memorijom nad većim podacima | 🟡 | ctest `ulimit_pool` (`tests/persistence/ulimit_test.sh`). (a) Lokalno se **preskače** (izlaz 77 na macOS-u i u Debugu/ASan-u). (b) **U CI-ju je prošao**: run 48894683868 (main, 2026-12-11), `linux-gcc (Release)` i `linux-clang (Release)`, "Passed 0.27 s". (c) Granica je 128 MiB, a podaci oko 4 MB, pa test ne dokazuje "podatke veće od memorije", nego da memorija ne raste nekontrolirano — skripta to sama priznaje u zaglavlju |

## §16 Prateći dokumenti

| # | Tvrdnja | Status | Dokaz |
|---|---|---|---|
| 16.1 | Gramatika (podskup i izvan opsega) | ✅ | `docs/GRAMATIKA.md` |
| 16.2 | Obrazloženje izbora jezika | ✅ | `docs/JEZIK.md` |
| 16.3 | PLAN.md i LOG.md | ✅ | postoje |
| 16.4 | Demo skripta | ✅ | U trenutku analize demo je bio necommitan (tada 🟡); korak 13.3 zatvoren je commitom `38c7345`. `demo/demo.sql` (370 redaka), `demo/demo-plan.txt` (98), `tests/golden_demo/`, ctestovi `demo_golden_script` i `demo_golden_repl` |

---

## Poznata ograničenja

Osam djelomičnih tvrdnji, poredano po ozbiljnosti.

1. **SELECT materijalizira cijeli rezultat (1.8, 9.16, 15.12).** Operatori rade red po red, ali `runSelect` sve retke
   skuplja u `SelectResult.rows`, pa rezultat upita mora stati u memoriju. Uz to su indeksi u RAM-u, a faza collect u
   DML-u je O(n). Zato zahtjev "radi s podacima većima od memorije" vrijedi za pohranu (stranice, buffer pool), ali ne
   za cijeli upit. Odluka korisnika: ostaje kao svjesno ograničenje, bez promjene javnog API-ja; upisano je u
   `docs/ARHITEKTURA.md`, Dio B, odjeljak 5 „Poznata ograničenja" (korak 13.4).
2. **Web UI nikad nije pokrenut u pregledniku (11.2, 11.3, 11.4).** Server je testiran (`UiRouter.*`, `ui_serve`, serijalizacija),
   ali JavaScript u `index.html` nije izvršen ni u jednom pregledniku; testovi klijenta su statičke provjere teksta.
3. **InMemory DELETE nema kompenzaciju u apply fazi (4.10).** Ako DELETE nad `InMemoryStorage` pukne usred primjene,
   već obrisani retci ostaju obrisani. Moguće samo uz internal grešku ili `bad_alloc`; `PersistentStorage` se vraća
   journalom. Ograničenje je priznato u `src/executor/dml.h` i `include/lusql/engine.h`, test ne postoji.
4. **DOUBLE je napola podržan (2.4).** Tip postoji, ali nema decimalnih literala, a usporedba s INTEGER daje
   "type mismatch". Zahtjev DOUBLE označava kao opcionalan.
5. **`ulimit_pool` ne dokazuje "podatke veće od memorije" (15.12).** Test prolazi u CI-ju (Linux, Release), ali lokalno se
   preskače. Granica je 128 MiB uz oko 4 MB podataka, pa dokazuje samo da memorija ne raste nekontrolirano.
6. **Kill-testovi koriste `raise(SIGKILL)` na determinističkim točkama (9.14),** ne vanjski kill u nasumičnom trenutku;
   gubitak napajanja nije pokriven. (Stavka je ✅ uz napomenu, ne 🟡, ali je ograničenje vrijedno spomena.)

Redni brojevi 1–5 pokrivaju svih osam djelomičnih tvrdnji (1.8, 9.16 i 15.12 pod 1 i 5; 11.2–11.4 pod 2; 4.10 pod 3; 2.4 pod 4).

## Usklađivanje dokumentacije s kodom (korak 13.4)

U koraku 13.2 popisana su mjesta gdje se dokumentacija nije slagala s kodom. Korak 13.4 (`321eb2d`) ih je ispravio:

| # | Nesklad | Stanje |
|---|---|---|
| 1 | `ARHITEKTURA.md` tvrdila da se datoteka `lock` ne koristi | ispravljeno: opisan `flock` u `persistent_storage.cpp:open` |
| 2 | `ARHITEKTURA.md` §4.7 tvrdila da Engine ima samo `inMemory()` | ispravljeno: opisan i `Engine::persistent` |
| 3 | `README.md` s oznakama "Planirano, faza", "Placeholder", "Zasad samo version.cpp" | ispravljeno: README prepisan, oznake uklonjene |
| 4 | `ARHITEKTURA.md` opisivala samo trajnu pohranu | ispravljeno: novi Dio A opisuje slojeve pipelinea i invarijante |
| 5 | Odluka "NULL ne ulazi u indeks" samo u PLAN.md i kodu | ispravljeno: `ARHITEKTURA.md`, Dio A, A.3 (vidi 8.5) |
| 6 | `result.h` upućivao na "fazu 11/13" | ispravljeno: komentar kaže da je ograničenje svjesno prihvaćeno |
| 7 | Materijalizacija SELECT-a nije bila u dokumentaciji | ispravljeno: `ARHITEKTURA.md`, Dio B, odjeljak 5 |
| 8 | PLAN.md 11c spominje `fork()` + `kill -9`, kod koristi `posix_spawn` i `raise(SIGKILL)` | **otvoreno, sitno:** PLAN.md ne mijenja docs-agent; `ARHITEKTURA.md` je ispravljena |

Komentar u `tests/unit/persistent_storage_test.cpp` koji je tvrdio da je test isključen zbog buga ispravljen je u
koraku 13.4; `RollbackOfCreateTableThenDropTableLeavesNoTable` je aktivan.

Ispravljeno u koraku 13.2: tvrdnja u `LOG.md` (zaključci faza 11 i 12) da `ulimit_pool` nije izvršen ni na jednoj
stvarnoj konfiguraciji bila je netočna; vidi 15.12.
