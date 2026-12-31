/* builtins_test.c — builtins puts/print (CP-08) et méthodes natives
 * String/Array (CP-10).
 *
 * Vérifie par valeurs (pattern « erreur si faux ») :
 *  - String : length/size (octets), + (nouvelle chaîne, opérandes
 *    inchangées), == via l'opérateur (égalité par octets), += ;
 *  - Array : length/size, push (retourne le récepteur, croissance),
 *    pop (nil si vide), [] lecture (hors plage -> nil, négatifs),
 *    []= écriture (0..len accepté, len ajoute en fin, négatif modifie,
 *    hors bornes -> SP_ERR_INDEX) ;
 *  - arité : refusée AVANT tout appel de la fonction C (pas d'effet
 *    de bord visible) ;
 *  - non supporté : String#[], Array#each, String#push,
 *    comparaison d'ordre sur String -> SP_ERR_UNSUPPORTED ;
 *  - récepteurs sans builtin : entier/nil -> SP_ERR_NAME.
 * La sortie programme (puts/print) est couverte par les golden.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <signal.h>
#include <errno.h>
#include <sys/wait.h>
#include <unistd.h>

#include "config.h"
#include "eval.h"
#include "parser.h"
#include "resolve.h"
#include "test.h"

int sp_test_failures = 0;

static bool run_l(SpArena *a, SpDiag *diag, const char *src,
                  const SpEvalLimits *limits)
{
    SpParser p;
    SpAst ast;
    SpNodeId prog = SP_NODE_INVALID;
    SpProgram rp;

    if (!sp_ast_init(&ast, a) ||
        !sp_parser_init(&p, src, strlen(src), a, diag, &ast)) {
        return false;
    }
    if (!sp_parser_run(&p, &prog)) {
        return false;
    }
    if (!sp_resolve(a, diag, &ast, prog, &rp)) {
        return false;
    }
    return sp_eval_program(a, diag, &ast, &rp, limits);
}

static bool run(SpArena *a, SpDiag *diag, const char *src)
{
    return run_l(a, diag, src, NULL);
}

static void expect_ok(const char *what, const char *src)
{
    SpArena a;
    SpDiag diag = {0};

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!run(&a, &diag, src)) {
        printf("ECHEC %s : %s\n", what,
               diag.has_error ? diag.msg : "(sans diagnostic)");
        sp_test_failures++;
    }
    sp_arena_destroy(&a);
}

static void expect_error(const char *what, const char *src,
                         SpErrorCode code)
{
    SpArena a;
    SpDiag diag = {0};

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (run(&a, &diag, src)) {
        printf("ECHEC %s : programme accepté\n", what);
        sp_test_failures++;
    } else {
        if (!diag.has_error) {
            printf("ECHEC %s : échec sans diagnostic\n", what);
            sp_test_failures++;
        }
        ASSERT_EQ(diag.code, code);
    }
    sp_arena_destroy(&a);
}

/* Si `expr` est fausse, le programme divise par zéro : réussir prouve
 * que l'expression vaut vrai. */
static void expect_true(const char *what, const char *setup,
                        const char *expr)
{
    char src[2048];

    snprintf(src, sizeof(src),
             "%sif (%s)\n"
             "else\n"
             "  z = 1 / 0\n"
             "end\n",
             setup != NULL ? setup : "", expr);
    expect_ok(what, src);
}

static void expect_true_arena(const char *what, const char *setup,
                              const char *expr, size_t bytes)
{
    char src[2048];
    SpArena a;
    SpDiag diag = {0};

    snprintf(src, sizeof(src),
             "%sif (%s)\n"
             "else\n"
             "  z = 1 / 0\n"
             "end\n",
             setup != NULL ? setup : "", expr);
    ASSERT_TRUE(sp_arena_init(&a, bytes));
    if (!run(&a, &diag, src)) {
        printf("ECHEC %s : %s\n", what,
               diag.has_error ? diag.msg : "(sans diagnostic)");
        sp_test_failures++;
    }
    sp_arena_destroy(&a);
}

/* ---------------------------------------------------------------- */
/* String                                                            */
/* ---------------------------------------------------------------- */

static void test_string_basics(void)
{
    expect_true("string length",
                "s = \"abc\"\n", "s.length == 3 && s.size == 3");
    expect_true("string vide", "", "\"\".length == 0");
    expect_true("string length appel parens", "s = \"abcd\"\n",
                "s.length() == 4");

    /* + : nouvelle chaîne, opérandes inchangées */
    expect_true("string plus nouvelle chaine",
                "a = \"ab\"\n"
                "b = \"cd\"\n"
                "c = a + b\n",
                "c == \"abcd\" && a == \"ab\" && b == \"cd\"");
    expect_true("string plus chaine vide",
                "a = \"x\"\n",
                "(a + \"\") == \"x\" && (\"\" + a) == \"x\"");
    expect_true("string opassign",
                "s = \"a\"\n", "(s += \"b\") == \"ab\"");
    expect_true("string opassign reassignee",
                "s = \"a\"\ns += \"b\"\ns = s + \"c\"\n",
                "s == \"abc\" && s.length == 3");

    /* == : égalité par octets via l'opérateur */
    expect_true("string egalite octets", "",
                "\"ab\" == \"ab\" && !(\"ab\" == \"ac\")");
    expect_true("string egalite longueur", "",
                "!(\"ab\" == \"abc\") && !(\"\" == nil)");
}

static void test_string_errors(void)
{
    expect_error("string plus non chaine", "\"a\" + 1", SP_ERR_TYPE);
    expect_error("string ordre", "\"a\" < \"b\"", SP_ERR_UNSUPPORTED);
    /* CP-76 : String#[] est supporté (caractère ou nil hors bornes) */
    expect_true("string index read", "", "\"ab\"[0] == \"a\" && \"ab\"[5] == nil");
    expect_error("string methode inconnue", "\"ab\".foo", SP_ERR_NAME);
    expect_error("string push", "\"ab\".push(1)", SP_ERR_NAME);
    expect_error("string length arite", "\"ab\".length(1)",
                 SP_ERR_ARITY);
    expect_error("int receiver", "5.length", SP_ERR_NAME);
    expect_error("nil receiver", "nil.length", SP_ERR_NAME);
}

/* ---------------------------------------------------------------- */
/* Array                                                             */
/* ---------------------------------------------------------------- */

static void test_array_basics(void)
{
    expect_true("array length", "a = [1, 2, 3]\n",
                "a.length == 3 && a.size == 3 && [].length == 0");

    /* push : retourne le récepteur, croissance correcte */
    expect_true("array push chaine",
                "a = [1]\nb = a.push(2).push(3)\n",
                "a.length == 3 && b.length == 3 && a[2] == 3");
    expect_true("array push vide", "a = []\na.push(7)\n",
                "a.length == 1 && a[0] == 7");
    /* push variadique (CRuby : push(*objects)) */
    expect_true("array push variadique",
                "a = []\n", "a.push(1, 2, 3).length == 3 && a[2] == 3");
    expect_true("array push variadique cumul",
                "a = [0]\n", "a.push(1, 2).push(3).length == 4");

    /* pop : dernier élément, nil si vide, taille décrémentée */
    expect_true("array pop",
                "a = [1, 2]\nx = a.pop\n",
                "x == 2 && a.length == 1 && a[0] == 1");
    expect_true("array pop jusqu'a vide",
                "a = [1]\na.pop\nv = a.pop\n",
                "v == nil && a.length == 0");
    expect_true("array pop vide direct", "a = []\n",
                "a.pop == nil && a.length == 0");

    /* lecture : hors plage -> nil, index négatifs */
    expect_true("array lecture hors plage", "a = [1]\n",
                "a[5] == nil && a[1] == nil");
    expect_true("array lecture negative", "a = [10, 20, 30]\n",
                "a[-1] == 30 && a[-3] == 10");

    /* écriture : 0..len accepté (len ajoute en fin), négatif modifie */
    expect_true("array ecriture append", "a = [1, 2]\n",
                "(a[2] = 3) == 3 && a.length == 3 && a[2] == 3");
    expect_true("array ecriture append length",
                "a = [1]\na[a.length] = 9\n",
                "a.length == 2 && a[1] == 9");
    expect_true("array ecriture negative", "a = [1, 2, 3]\n",
                "(a[-1] = 9) == 9 && a[2] == 9 && a.length == 3");
    expect_true("array ecriture append sur vide",
                "a = []\na[0] = 5\n", "a.length == 1 && a[0] == 5");
    expect_true("append ivar (E-027)",
                "class P\n"
                "  def initialize\n"
                "    @items = []\n"
                "  end\n"
                "  def push(v)\n"
                "    @items[@items.length] = v\n"
                "    self\n"
                "  end\n"
                "  def get(i)\n"
                "    @items[i]\n"
                "  end\n"
                "end\n"
                "p = P.new\n"
                "p.push(4).push(8)\n",
                "p.get(0) == 4 && p.get(1) == 8 && p.get(2) == nil");
}

static void test_array_errors(void)
{
    expect_error("array ecriture hors bornes", "a = [1]\na[2] = 5",
                 SP_ERR_INDEX);
    expect_error("array ecriture negative hors bornes",
                 "a = [1]\na[-2] = 5", SP_ERR_INDEX);
    expect_error("array index non entier", "a = [1]\na[\"x\"]",
                 SP_ERR_TYPE);
    expect_error("array push arite 0", "a = [1]\na.push", SP_ERR_ARITY);
    expect_error("array pop arite", "[1].pop(1)", SP_ERR_ARITY);
    expect_error("array length arite", "[1].length(1)", SP_ERR_ARITY);
    expect_error("array each", "[1].each", SP_ERR_UNSUPPORTED);
    expect_error("array methode inconnue", "[1].foo", SP_ERR_NAME);
    /* opérations arithmétiques sur tableaux/objets : refus explicite
     * (pas un « entier attendu » trompeur) */
    expect_error("array plus tableau", "[1] + [2]", SP_ERR_UNSUPPORTED);
    expect_error("array fois entier", "[1] * 2", SP_ERR_UNSUPPORTED);
    expect_error("objet plus objet",
                 "class A\n"
                 "end\n"
                 "A.new + A.new\n",
                 SP_ERR_UNSUPPORTED);
}

/* ---------------------------------------------------------------- */
/* Croissance, limites, OOM                                          */
/* ---------------------------------------------------------------- */

static void test_growth_and_oom(void)
{
    SpEvalLimits lim = {0};
    SpArena a;
    SpDiag diag = {0};

    /* croissance contrôlée : 10 000 push/pops corrects */
    expect_true("array croissance 10000",
                "a = []\ni = 0\n"
                "while i < 10000\n"
                "  a.push(i)\n"
                "  i += 1\n"
                "end\n"
                "ok = a.length == 10000 && a[0] == 0 && a[9999] == 9999\n"
                "i = 0\n"
                "while i < 5000\n"
                "  a.pop\n"
                "  i += 1\n"
                "end\n",
                "ok && a.length == 5000 && a[4999] == 4999");

    /* OOM injecté : l'arène doit laisser passer le parsing et la
     * boucle, puis échouer dans push (message runtime, pas parsing) */
    ASSERT_TRUE(sp_arena_init(&a, 1 << 15));
    lim.max_steps = SP_DEFAULT_MAX_STEPS;
    lim.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
    if (run_l(&a, &diag,
              "a = []\ni = 0\n"
              "while i < 100000\n"
              "  a.push(i)\n"
              "  i += 1\n"
              "end\n",
              &lim)) {
        printf("ECHEC oom push : programme accepte\n");
        sp_test_failures++;
    } else {
        if (diag.code != SP_ERR_OUT_OF_MEMORY &&
            diag.code != SP_ERR_LIMIT) {
            printf("ECHEC oom push : code inattendu %d msg=%s\n", (int)diag.code, diag.msg);
            sp_test_failures++;
        }
        /* l'échec doit venir de l'exécution (push), pas du parsing */
        if (strstr(diag.msg, "parsing") != NULL) {
            printf("ECHEC oom push : echec au parsing, pas dans push\n");
            sp_test_failures++;
        }
    }
    sp_arena_destroy(&a);
}

/* ---------------------------------------------------------------- */
/* puts / print restent intacts (CP-08, sortie couverte par golden)   */
/* ---------------------------------------------------------------- */

static void test_puts_print(void)
{
    SpArena a;
    SpDiag diag = {0};

    expect_ok("puts builtins", "puts(1)\nputs(\"x\")\nprint(2)\n");

    /* puts d'un tableau : refus positionné sur l'appel (CP-10) */
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (run(&a, &diag, "x = 1\nputs([1])\n")) {
        printf("ECHEC puts tableau : programme accepte\n");
        sp_test_failures++;
    } else {
        ASSERT_EQ(diag.code, SP_ERR_UNSUPPORTED);
        ASSERT_EQ(diag.line, 2);
        ASSERT_EQ(diag.col, 1);
    }
    sp_arena_destroy(&a);
    expect_ok("puts sans argument", "puts\n");
    expect_ok("puts methode utilisateur prime",
              "class A\n"
              "  def puts(x)\n"
              "    x * 2\n"
              "  end\n"
              "end\n"
              "A.new().puts(21) == 42\n");
}

static void test_to_i(void)
{
    expect_true("string to_i basics",
                "a = \"  +42x\"\nb = \"-7\"\nc = \"x\"\nd = \"\"\n",
                "a.to_i == 42 && b.to_i == -7 && c.to_i == 0 && d.to_i == 0");
    /* SpString bytes are not NUL-terminated: bytes of a following arena
     * string must not leak into to_i. */
    expect_true("string to_i length-bounded",
                "a = \"1\"\nb = \"99\"\nc = \"007tail\"\n",
                "a.to_i == 1 && b.to_i == 99 && c.to_i == 7");
    expect_true("string to_i saturation",
                "s = \"999999999999999999999999\"\n"
                "t = \"-999999999999999999999999\"\n",
                "s.to_i == 9223372036854775807 && "
                "t.to_i == 0 - 9223372036854775807 - 1");
    expect_error("to_i non chaine", "5.to_i", SP_ERR_NAME);
}

/* ---------------------------------------------------------------- */
/* base64 / URL (M1 Stück helpers)                                   */
/* ---------------------------------------------------------------- */

static void test_base64_url(void)
{
    expect_true("base64 padding 0",
                "s = base64_encode(\"hello\")\n", "s == \"aGVsbG8=\"");
    expect_true("base64 padding 1",
                "s = base64_encode(\"a\")\n", "s == \"YQ==\"");
    expect_true("base64 padding 2",
                "s = base64_encode(\"ab\")\n", "s == \"YWI=\"");
    expect_true("base64 vide", "s = base64_encode(\"\")\n", "s == \"\"");
    expect_true("base64 roundtrip octets nuls",
                "raw = \"a\\0b\\nc\"\n"
                "s = base64_encode(raw)\n"
                "d = base64_decode(s)\n", "d == raw");
    expect_true("base64_decode existant",
                "s = base64_decode(\"aGVsbG8=\")\n", "s == \"hello\"");

    expect_true("url_encode espaces et slash",
                "s = url_encode(\"hello world/x?y=1\")\n",
                "s == \"hello%20world%2Fx%3Fy%3D1\"");
    expect_true("url_encode unreserved",
                "s = url_encode(\"AZaz09-_.~\")\n",
                "s == \"AZaz09-_.~\"");
    expect_true("url_decode percent",
                "s = url_decode(\"a%20b%2fc\")\n", "s == \"a b/c\"");
    expect_true("url_decode plus",
                "s = url_decode(\"a+b\")\n", "s == \"a b\"");
    expect_true("url_decode percent invalide litteral",
                "s = url_decode(\"%zz%2\")\n", "s == \"%zz%2\"");
    expect_true("url roundtrip",
                "raw = \"a b/c?d=e&f=%\"\n"
                "s = url_decode(url_encode(raw))\n", "s == raw");

    expect_error("base64_encode type",
                 "x = base64_encode(1)\n", SP_ERR_TYPE);
    expect_error("base64_decode arite",
                 "x = base64_decode(\"a\", \"b\")\n", SP_ERR_ARITY);
    expect_error("url_encode type",
                 "x = url_encode(nil)\n", SP_ERR_TYPE);
    expect_error("url_decode arite",
                 "x = url_decode()\n", SP_ERR_ARITY);
}

/* ---------------------------------------------------------------- */
/* JSON (M1 Stück, D4)                                               */
/* ---------------------------------------------------------------- */

static void test_json(void)
{
    expect_true("json parse objet + tableau",
                "r = json_parse(\"{\\\"a\\\": 1, \\\"b\\\": [true, "
                "false, null, \\\"x\\\"]}\")\n"
                "v = r[\"value\"]\n",
                "r[\"ok\"] == true && v[\"a\"] == 1 && "
                "v[\"b\"][0] == true && v[\"b\"][1] == false && "
                "v[\"b\"][2] == nil && v[\"b\"][3] == \"x\"");
    expect_true("json parse nombres",
                "r = json_parse(\"[-0, 1.5, 2e3, 9223372036854775807, "
                "-9223372036854775808]\")\n"
                "v = r[\"value\"]\n",
                "r[\"ok\"] == true && json_stringify(v) == "
                "\"[0,1.5,2e+03,9223372036854775807,"
                "-9223372036854775808]\"");
    expect_true("json parse chaine echappee",
                "r = json_parse(\"\\\"a\\\\nb\\\\u00e9\\\"\")\n",
                "r[\"ok\"] == true && "
                "r[\"value\"] == \"a\\nb\" + "
                "url_decode(\"%C3%A9\")");
    expect_true("json parse surrogate pair",
                "r = json_parse(\"\\\"\\\\ud83d\\\\ude00\\\"\")\n"
                "e = url_decode(\"%F0%9F%98%80\")\n",
                "r[\"ok\"] == true && r[\"value\"] == e");
    expect_true("json parse cle dupliquee refusee",
                "r = json_parse(\"{\\\"a\\\":1,\\\"a\\\":2}\")\n",
                "r[\"ok\"] == false && r[\"error\"] != nil");
    expect_true("json parse octets apres valeur refuses",
                "r = json_parse(\"1 2\")\n", "r[\"ok\"] == false");
    expect_true("json parse zero en tete refuse",
                "r = json_parse(\"01\")\n", "r[\"ok\"] == false");
    expect_true("json parse controle refuse",
                "r = json_parse(\"\\\"a\" + char_by_code(1) + \"b\\\"\")\n",
                "r[\"ok\"] == false");
    expect_true("json parse utf-8 invalide refuse",
                "bad = \"\\\"\" + base64_decode(\"/w==\") + \"\\\"\"\n"
                "r = json_parse(bad)\n", "r[\"ok\"] == false");
    expect_true("json parse surrogate isole refuse",
                "r = json_parse(\"\\\"\\\\ud800\\\"\")\n",
                "r[\"ok\"] == false");
    expect_true("json parse entier hors int64 refuse",
                "r = json_parse(\"9223372036854775808\")\n",
                "r[\"ok\"] == false");
    expect_true("json parse profondeur 64 ok / 65 refusee",
                "s = \"1\"\ni = 0\n"
                "while i < 64\n  s = \"[\" + s + \"]\"\n  i += 1\nend\n"
                "r = json_parse(s)\n"
                "s2 = \"[\" + s + \"]\"\n"
                "r2 = json_parse(s2)\n",
                "r[\"ok\"] == true && r2[\"ok\"] == false");
    expect_true_arena("json parse entree > 1 Mio refusee",
                      "s = \"1\"\ni = 0\n"
                      "while i < 21\n  s = s + s\n  i += 1\nend\n"
                      "r = json_parse(s)\n",
                      "r[\"ok\"] == false", (size_t)16 << 20);
    expect_true("json stringify ordre + echappement",
                "h = {}\nh[\"z\"] = 1\nh[\"a\"] = \"x\\ny\\\"\"\n",
                "json_stringify(h) == \"{\\\"z\\\":1,\\\"a\\\":"
                "\\\"x\\\\ny\\\\\\\"\\\"}\"");
    expect_true("json roundtrip objet",
                "src = \"{\\\"a\\\":[1,true,null],\\\"b\\\":1.5}\"\n"
                "r = json_parse(src)\n",
                "r[\"ok\"] == true && json_stringify(r[\"value\"]) == src");
    expect_true("json stringify types simples",
                "s = json_stringify(nil) + \",\" + json_stringify(true) + "
                "\",\" + json_stringify(3)\n",
                "s == \"null,true,3\"");
    expect_true("json stringify controle u00XX",
                "s = json_stringify(\"a\" + char_by_code(1) + \"b\")\n",
                "s == \"\\\"\" + \"a\" + \"\\\\\" + \"u0001b\" + "
                "\"\\\"\"");
    expect_error("json stringify chaine non UTF-8 refusee",
                 "x = json_stringify(base64_decode(\"/w==\"))\n",
                 SP_ERR_UNSUPPORTED);
    expect_error("json parse type",
                 "x = json_parse(1)\n", SP_ERR_TYPE);
}

/* ---------------------------------------------------------------- */
/* Helpers chaînes (M1 Stück, S1.5)                                  */
/* ---------------------------------------------------------------- */

static void test_str_helpers(void)
{
    expect_true("str_replace toutes occurrences",
                "s = str_replace(\"a-b-a\", \"a\", \"xy\")\n",
                "s == \"xy-b-xy\"");
    expect_true("str_replace old vide = copie inchangee",
                "s = str_replace(\"abc\", \"\", \"x\")\n", "s == \"abc\"");
    expect_true("str_replace old absent",
                "s = str_replace(\"abc\", \"z\", \"x\")\n", "s == \"abc\"");
    expect_true("str_replace remplacement vide",
                "s = str_replace(\"a-b\", \"-\", \"\")\n", "s == \"ab\"");
    expect_true("str_replace octet nul",
                "s = str_replace(\"a\\0b\", \"\\0\", \"-\")\n",
                "s == \"a-b\"");
    expect_true("str_index_of present / vide / absent",
                "a = str_index_of(\"hello\", \"ll\")\n"
                "b = str_index_of(\"hello\", \"\")\n"
                "c = str_index_of(\"hello\", \"z\")\n",
                "a == 2 && b == 0 && c == -1");
    expect_true("str_join tableau et vide",
                "a = str_join([\"a\", \"b\", \"c\"], \",\")\n"
                "b = str_join([], \",\")\n"
                "c = str_join([\"x\"], \",\")\n",
                "a == \"a,b,c\" && b == \"\" && c == \"x\"");
    expect_true("str_trim espaces ASCII",
                "s = str_trim(\"  \\t hi \\n \")\n", "s == \"hi\"");
    expect_true("str_trim vide / tout espaces",
                "a = str_trim(\"\")\n"
                "b = str_trim(\"  \\n\\t\")\n",
                "a == \"\" && b == \"\"");
    expect_true("str starts/ends with",
                "a = str_starts_with(\"hello\", \"he\")\n"
                "b = str_starts_with(\"hello\", \"\")\n"
                "c = str_starts_with(\"he\", \"hello\")\n"
                "d = str_ends_with(\"hello\", \"lo\")\n"
                "e = str_ends_with(\"hello\", \"\")\n"
                "f = str_ends_with(\"lo\", \"hello\")\n",
                "a == true && b == true && c == false && "
                "d == true && e == true && f == false");
    expect_error("str_join element non String",
                 "s = str_join([\"a\", 1], \",\")\n", SP_ERR_TYPE);
    expect_error("str_replace type",
                 "s = str_replace(1, \"a\", \"b\")\n", SP_ERR_TYPE);
    expect_error("str_starts_with type",
                 "s = str_starts_with(\"a\", 1)\n", SP_ERR_TYPE);
}

/* ---------------------------------------------------------------- */
/* Filesystem atomique (M1 Stück, D7/S1.4)                           */
/* ---------------------------------------------------------------- */

static void test_fs_builtins(void)
{
    struct stat st;

    (void)system("rm -rf tmp/stuck_unit_fs && mkdir -p tmp/stuck_unit_fs");
    expect_true("fs mkdir / atomic_write / read / realpath",
                "root = \"tmp/stuck_unit_fs\"\n"
                "a = mkdir(root + \"/d\")\n"
                "b = mkdir(root + \"/d\", 448)\n"
                "n = atomic_write_file(root + \"/d/a.bin\", \"hi\\0lo\")\n"
                "p = realpath(root + \"/d/a.bin\")\n"
                "ok = read_file(root + \"/d/a.bin\") == \"hi\\0lo\"\n",
                "a == true && b == false && n == 5 && ok == true && "
                "str_ends_with(p, \"/tmp/stuck_unit_fs/d/a.bin\") == true");
    expect_true("fs rename / remove / optional",
                "root = \"tmp/stuck_unit_fs\"\n"
                "r1 = rename(root + \"/d/a.bin\", root + \"/d/b.bin\")\n"
                "oldk = path_kind(root + \"/d/a.bin\")\n"
                "ok = read_file(root + \"/d/b.bin\") == \"hi\\0lo\"\n"
                "miss = read_file_optional(root + \"/nope\") == nil\n"
                "nonempty = remove(root + \"/d\")\n"
                "rm1 = remove(root + \"/d/b.bin\")\n"
                "rm2 = remove(root + \"/d/b.bin\")\n"
                "rmd = remove(root + \"/d\")\n",
                "r1 == true && oldk == \"none\" && ok == true && "
                "miss == true && nonempty == false && rm1 == true && "
                "rm2 == false && rmd == true");
    expect_true("fs mode 0600 decimal 384",
                "root = \"tmp/stuck_unit_fs\"\n"
                "n = atomic_write_file(root + \"/secret\", \"s\", 384)\n",
                "n == 1");
    ASSERT_TRUE(stat("tmp/stuck_unit_fs/secret", &st) == 0);
    ASSERT_EQ((unsigned)(st.st_mode & 0777), (unsigned)0600);

    (void)system("ln -s secret tmp/stuck_unit_fs/link");
    expect_true("fs symlink: realpath resout, remove enleve le lien",
                "root = \"tmp/stuck_unit_fs\"\n"
                "a = realpath(root + \"/link\")\n"
                "b = realpath(root + \"/secret\")\n"
                "rm = remove(root + \"/link\")\n"
                "still = read_file_optional(root + \"/secret\") == \"s\"\n",
                "a == b && rm == true && still == true");
    (void)system("ln -s secret tmp/stuck_unit_fs/link");
    expect_error("fs atomic_write_file cible symlink",
                 "n = atomic_write_file(\"tmp/stuck_unit_fs/link\", \"x\")\n",
                 SP_ERR_IO);
    expect_error("fs rename cible symlink",
                 "r = rename(\"tmp/stuck_unit_fs/secret\", "
                 "\"tmp/stuck_unit_fs/link\")\n", SP_ERR_IO);
    (void)system("rm -rf tmp/stuck_unit_fs");
}

/* ---------------------------------------------------------------- */
/* http_read_request (M1 Stück, D3/S1.1)                             */
/* ---------------------------------------------------------------- */

static void run_http_case(const char *what, int max_head, int max_body,
                          int timeout_ms, int nchunks,
                          const char *const *chunks,
                          const size_t *lens, int sleep_us,
                          const char *expr)
{
    int sv[2];
    pid_t pid;
    int i;
    char setup[256];
    int status = 0;

    ASSERT_TRUE(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    pid = fork();
    ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        (void)close(sv[0]);
        for (i = 0; i < nchunks; i++) {
            ssize_t w = write(sv[1], chunks[i], lens[i]);
            size_t off = 0;

            while (w > 0 && (size_t)w < lens[i]) {
                off += (size_t)w;
                w = write(sv[1], chunks[i] + off, lens[i] - off);
            }
            if (i + 1 < nchunks && sleep_us > 0) {
                (void)usleep((useconds_t)sleep_us);
            }
        }
        if (sleep_us > 0 && nchunks == 1) {
            (void)usleep((useconds_t)sleep_us);
        }
        (void)close(sv[1]);
        _exit(0);
    }
    (void)close(sv[1]);
    snprintf(setup, sizeof(setup),
             "r = http_read_request(%d, %d, %d, %d)\n", sv[0], max_head,
             max_body, timeout_ms);
    expect_true(what, setup, expr);
    (void)close(sv[0]);
    (void)waitpid(pid, &status, 0);
}

#define HTTP_CASE(what, chunks, lens, expr) \
    run_http_case(what, 16384, 65536, 1000, \
                  (int)(sizeof(chunks) / sizeof((chunks)[0])), chunks, \
                  lens, 1000, expr)

static void test_http_read_request(void)
{
    {
        const char *chunks[] = {"GET /hello?x=1&y=2 HTTP/1.1\r\nHost: Ex.com"
                                "\r\nX-Dup: a\r\nx-dup: b\r\nCookie: a=1; b=2"
                                "\r\n\r\n"};
        size_t lens[] = {sizeof("GET /hello?x=1&y=2 HTTP/1.1\r\nHost: Ex.com"
                                "\r\nX-Dup: a\r\nx-dup: b\r\nCookie: a=1; b=2"
                                "\r\n\r\n") - 1};

        HTTP_CASE("http GET ok champs + en-tetes",
                  chunks, lens,
                  "r[\"ok\"] == true && r[\"method\"] == \"GET\" && "
                  "r[\"target\"] == \"/hello?x=1&y=2\" && "
                  "r[\"path\"] == \"/hello\" && r[\"query\"] == \"x=1&y=2\" && "
                  "r[\"version\"] == \"HTTP/1.1\" && "
                  "r[\"headers\"][\"host\"] == \"Ex.com\" && "
                  "r[\"headers\"][\"x-dup\"] == \"b\" && "
                  "r[\"headers\"][\"cookie\"] == \"a=1; b=2\" && "
                  "r[\"body\"] == \"\" && r[\"keep_alive\"] == true");
    }
    {
        const char *chunks[] = {"PO", "ST /x HTTP/1.1\r\nHo",
                                "st: y\r\nContent-Length: 5\r\n\r\nhe",
                                "llo"};
        size_t lens[] = {
            sizeof("PO") - 1,
            sizeof("ST /x HTTP/1.1\r\nHo") - 1,
            sizeof("st: y\r\nContent-Length: 5\r\n\r\nhe") - 1,
            sizeof("llo") - 1
        };

        run_http_case("http POST fragmente + corps binaire", 16384, 65536,
                      1000, 4, chunks, lens, 1000,
                      "r[\"ok\"] == true && r[\"method\"] == \"POST\" && "
                      "r[\"body\"] == \"hello\" && r[\"headers\"][\"host\"] == "
                      "\"y\"");
    }
    {
        const char *chunks[] = {"POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\nhe\0lo"};
        size_t lens[] = {sizeof("POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\nhe\0lo") - 1};

        run_http_case("http corps avec octet nul", 16384, 65536, 1000, 1,
                      chunks, lens, 0,
                      "r[\"ok\"] == true && r[\"body\"] == \"he\\0lo\"");
    }
    {
        const char *chunks[] = {"GET / HTTP/1.1\r\nConnection: close\r\n\r\n"};
        size_t lens[] = {sizeof("GET / HTTP/1.1\r\nConnection: close\r\n\r\n") - 1};

        HTTP_CASE("http keep-alive close",
                  chunks, lens, "r[\"ok\"] == true && r[\"keep_alive\"] == false");
    }
    {
        const char *chunks[] = {"GET / HTTP/1.0\r\nConnection: Keep-Alive\r\n\r\n"};
        size_t lens[] = {sizeof("GET / HTTP/1.0\r\nConnection: Keep-Alive\r\n\r\n") - 1};

        HTTP_CASE("http 1.0 keep-alive",
                  chunks, lens, "r[\"ok\"] == true && r[\"keep_alive\"] == true");
    }
    {
        const char *chunks[] = {"GET / HTTP/1.0\r\n\r\n"};
        size_t lens[] = {sizeof("GET / HTTP/1.0\r\n\r\n") - 1};

        HTTP_CASE("http 1.0 ferme par defaut",
                  chunks, lens, "r[\"ok\"] == true && r[\"keep_alive\"] == false");
    }
    {
        const char *chunks[] = {"GET / HTTP/1.1\r\nContent-Length: 3\r\nContent-Length: 4\r\n\r\n"};
        size_t lens[] = {sizeof("GET / HTTP/1.1\r\nContent-Length: 3\r\nContent-Length: 4\r\n\r\n") - 1};

        HTTP_CASE("http Content-Length conflictuel",
                  chunks, lens,
                  "r[\"ok\"] == false && r[\"error\"] == \"bad_request\" && "
                  "r[\"status\"] == 400");
    }
    {
        const char *chunks[] = {"GET / HTTP/1.1\r\nContent-Length: -1\r\n\r\n"};
        size_t lens[] = {sizeof("GET / HTTP/1.1\r\nContent-Length: -1\r\n\r\n") - 1};

        HTTP_CASE("http Content-Length negatif",
                  chunks, lens,
                  "r[\"ok\"] == false && r[\"status\"] == 400");
    }
    {
        const char *chunks[] = {"GET / HTTP/1.1\r\nContent-Length: 1x\r\n\r\n"};
        size_t lens[] = {sizeof("GET / HTTP/1.1\r\nContent-Length: 1x\r\n\r\n") - 1};

        HTTP_CASE("http Content-Length non numerique",
                  chunks, lens,
                  "r[\"ok\"] == false && r[\"status\"] == 400");
    }
    {
        const char *chunks[] = {"GET / HTTP/1.1\r\nContent-Length: 99999999999999999999999\r\n\r\n"};
        size_t lens[] = {sizeof("GET / HTTP/1.1\r\nContent-Length: 99999999999999999999999\r\n\r\n") - 1};

        HTTP_CASE("http Content-Length overflow",
                  chunks, lens,
                  "r[\"ok\"] == false && r[\"status\"] == 400");
    }
    {
        const char *chunks[] = {"GET / HTTP/1.1\r\nHost: x\r\n folded\r\n\r\n"};
        size_t lens[] = {sizeof("GET / HTTP/1.1\r\nHost: x\r\n folded\r\n\r\n") - 1};

        HTTP_CASE("http obs-fold refuse",
                  chunks, lens,
                  "r[\"ok\"] == false && r[\"status\"] == 400");
    }
    {
        const char *chunks[] = {"GET / HTTP/1.1\r\nBad Name: x\r\n\r\n"};
        size_t lens[] = {sizeof("GET / HTTP/1.1\r\nBad Name: x\r\n\r\n") - 1};

        HTTP_CASE("http nom d'en-tete invalide",
                  chunks, lens,
                  "r[\"ok\"] == false && r[\"status\"] == 400");
    }
    {
        const char *chunks[] = {"GET http://evil/ HTTP/1.1\r\n\r\n"};
        size_t lens[] = {sizeof("GET http://evil/ HTTP/1.1\r\n\r\n") - 1};

        HTTP_CASE("http absolute-form refuse",
                  chunks, lens,
                  "r[\"ok\"] == false && r[\"status\"] == 400");
    }
    {
        const char *chunks[] = {"POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n"};
        size_t lens[] = {sizeof("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n") - 1};

        HTTP_CASE("http chunked -> 501",
                  chunks, lens,
                  "r[\"ok\"] == false && r[\"error\"] == \"unsupported\" && "
                  "r[\"status\"] == 501");
    }
    {
        const char *chunks[] = {"POST / HTTP/1.1\r\nExpect: 100-continue\r\nContent-Length: 1\r\n\r\n"};
        size_t lens[] = {sizeof("POST / HTTP/1.1\r\nExpect: 100-continue\r\nContent-Length: 1\r\n\r\n") - 1};

        HTTP_CASE("http Expect -> 417",
                  chunks, lens,
                  "r[\"ok\"] == false && r[\"status\"] == 417");
    }
    {
        const char *chunks[] = {"GET / HTTP/1.1\r\nX-Long: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\r\n\r\n"};
        size_t lens[] = {sizeof("GET / HTTP/1.1\r\nX-Long: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\r\n\r\n") - 1};

        run_http_case("http en-tetes trop volumineux -> 431", 64, 65536, 1000,
                      1, chunks, lens, 0,
                      "r[\"ok\"] == false && r[\"error\"] == \"too_large\" && "
                      "r[\"status\"] == 431");
    }
    {
        const char *chunks[] = {"POST / HTTP/1.1\r\nContent-Length: 10\r\n\r\n"};
        size_t lens[] = {sizeof("POST / HTTP/1.1\r\nContent-Length: 10\r\n\r\n") - 1};

        run_http_case("http corps trop volumineux -> 413", 16384, 4, 1000,
                      1, chunks, lens, 0,
                      "r[\"ok\"] == false && r[\"error\"] == \"too_large\" && "
                      "r[\"status\"] == 413");
    }
    {
        const char *chunks[] = {"POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\nhe"};
        size_t lens[] = {sizeof("POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\nhe") - 1};

        run_http_case("http corps tronque EOF", 16384, 65536, 1000, 1,
                      chunks, lens, 0,
                      "r[\"ok\"] == false && r[\"error\"] == \"eof\" && "
                      "r[\"status\"] == 400");
    }
    {
        const char *chunks[] = {"GET / HTTP/1.1\r\nHost: x"};
        size_t lens[] = {sizeof("GET / HTTP/1.1\r\nHost: x") - 1};

        run_http_case("http timeout -> 408", 16384, 65536, 50, 1,
                      chunks, lens, 150000,
                      "r[\"ok\"] == false && r[\"error\"] == \"timeout\" && "
                      "r[\"status\"] == 408");
    }
    {
        run_http_case("http EOF avant requete", 16384, 65536, 1000, 0,
                      NULL, NULL, 0,
                      "r[\"ok\"] == false && r[\"error\"] == \"eof\" && "
                      "r[\"status\"] == 0");
    }
    expect_error("http_read_request type max_head",
                 "r = http_read_request(0, \"x\", 1, 1)\n", SP_ERR_TYPE);
}

/* ---------------------------------------------------------------- */
/* http_request (M1 Stück, S1.6)                                     */
/* ---------------------------------------------------------------- */

static void run_http_client_case(const char *what, const char *method,
                                 const char *path,
                                 const char *nina_headers,
                                 const char *nina_body,
                                 const char *body_raw,
                                 const char *req_headers,
                                 int timeout_ms, int delay_us,
                                 int nres, const char *const *res_chunks,
                                 const size_t *res_lens, const char *expr)
{
    int ls;
    struct sockaddr_in addr;
    socklen_t alen = (socklen_t)sizeof(addr);
    int port;
    pid_t pid;
    char expected[4096];
    int elen;
    char setup[1024];
    int status = 0;

    ls = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_TRUE(ls >= 0);
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    ASSERT_EQ(bind(ls, (struct sockaddr *)&addr, sizeof(addr)), 0);
    ASSERT_EQ(getsockname(ls, (struct sockaddr *)&addr, &alen), 0);
    port = (int)ntohs(addr.sin_port);
    ASSERT_EQ(listen(ls, 1), 0);
    elen = snprintf(expected, sizeof(expected),
                    "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n%s"
                    "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
                    method, path, port, req_headers, strlen(body_raw),
                    body_raw);
    ASSERT_TRUE(elen > 0 && (size_t)elen < sizeof(expected));
    pid = fork();
    ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        int cfd;
        char rbuf[4096];
        size_t rlen = 0;
        int match = 1;
        int i;
        struct timeval tv;

        (void)signal(SIGPIPE, SIG_IGN);
        cfd = accept(ls, NULL, NULL);
        if (cfd < 0) {
            _exit(3);
        }
        (void)close(ls);
        tv.tv_sec = 2;
        tv.tv_usec = 0;
        (void)setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        while (rlen < sizeof(rbuf) - 1) {
            ssize_t n = recv(cfd, rbuf + rlen, sizeof(rbuf) - 1 - rlen, 0);

            if (n <= 0) {
                break;
            }
            rlen += (size_t)n;
            if (rlen >= (size_t)elen) {
                break;
            }
        }
        if (rlen != (size_t)elen || memcmp(rbuf, expected, (size_t)elen) != 0) {
            match = 0;
        }
        if (delay_us > 0) {
            (void)usleep((useconds_t)delay_us);
        }
        for (i = 0; i < nres; i++) {
            ssize_t w = write(cfd, res_chunks[i], res_lens[i]);

            (void)w;
            if (i + 1 < nres) {
                (void)usleep(1000);
            }
        }
        (void)close(cfd);
        _exit(match ? 0 : 2);
    }
    (void)close(ls);
    snprintf(setup, sizeof(setup),
             "r = http_request(\"%s\", \"http://127.0.0.1:%d%s\", %s, %s, "
             "%d)\n", method, port, path, nina_headers, nina_body,
             timeout_ms);
    expect_true(what, setup, expr);
    (void)waitpid(pid, &status, 0);
    ASSERT_TRUE(WIFEXITED(status));
    ASSERT_EQ(WEXITSTATUS(status), 0);
}

static void test_http_request(void)
{
    {
        const char *res[] = {"HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 5\r\n\r\nhello"};
        size_t lens[] = {sizeof("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 5\r\n\r\nhello") - 1};

        run_http_client_case("http_request GET 200",
                             "GET", "/path?a=1", "{}", "\"\"", "",
                             "", 1000, 0, 1, res, lens,
                             "r[\"ok\"] == true && r[\"status\"] == 200 && "
                             "r[\"headers\"][\"content-type\"] == "
                             "\"text/plain\" && "
                             "r[\"headers\"][\"content-length\"] == \"5\" && "
                             "r[\"body\"] == \"hello\"");
    }
    {
        const char *res[] = {"HTTP/1.1 201 Created\r\nContent-Length: 2\r\n\r\nok"};
        size_t lens[] = {sizeof("HTTP/1.1 201 Created\r\nContent-Length: 2\r\n\r\nok") - 1};

        run_http_client_case("http_request POST en-tetes + corps",
                             "POST", "/p", "{\"X-Custom\" => \"v\"}",
                             "\"abc\"", "abc", "X-Custom: v\r\n", 1000, 0,
                             1, res, lens,
                             "r[\"ok\"] == true && r[\"status\"] == 201 && "
                             "r[\"body\"] == \"ok\"");
    }
    {
        const char *res[] = {"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6;e=1\r\n world\r\n0\r\nX-T: y\r\n\r\n"};
        size_t lens[] = {sizeof("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6;e=1\r\n world\r\n0\r\nX-T: y\r\n\r\n") - 1};

        run_http_client_case("http_request chunked",
                             "GET", "/c", "nil", "\"\"", "", "", 1000, 0,
                             1, res, lens,
                             "r[\"ok\"] == true && r[\"body\"] == "
                             "\"hello world\"");
    }
    {
        const char *res[] = {
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
            "5\r\nhello\r\n6;e=1\r\n",
            " world\r\n0\r\nX-T: y\r\n\r\n"
        };
        size_t lens[] = {
            sizeof("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                   "5\r\nhello\r\n6;e=1\r\n") - 1,
            sizeof(" world\r\n0\r\nX-T: y\r\n\r\n") - 1
        };

        run_http_client_case("http_request chunked fragmente",
                             "GET", "/c2", "nil", "\"\"", "", "", 1000, 0,
                             2, res, lens,
                             "r[\"ok\"] == true && r[\"body\"] == "
                             "\"hello world\"");
    }
    {
        const char *res[] = {"HTTP/1.1 204 No Content\r\nContent-Length: 10\r\n\r\n"};
        size_t lens[] = {sizeof("HTTP/1.1 204 No Content\r\nContent-Length: 10\r\n\r\n") - 1};

        run_http_client_case("http_request 204 sans corps",
                             "GET", "/empty", "{}", "\"\"", "", "", 1000,
                             0, 1, res, lens,
                             "r[\"ok\"] == true && r[\"status\"] == 204 && "
                             "r[\"body\"] == \"\"");
    }
    {
        const char *res[] = {"HTTP/1.1 404 Not Found\r\nContent-Length: 4\r\n\r\nnope"};
        size_t lens[] = {sizeof("HTTP/1.1 404 Not Found\r\nContent-Length: 4\r\n\r\nnope") - 1};

        run_http_client_case("http_request 404 reste ok",
                             "GET", "/nope", "{}", "\"\"", "", "", 1000,
                             0, 1, res, lens,
                             "r[\"ok\"] == true && r[\"status\"] == 404 && "
                             "r[\"body\"] == \"nope\"");
    }
    {
        const char *res[] = {"HTTP/1.1 200 OK\r\n\r\nclosebody"};
        size_t lens[] = {sizeof("HTTP/1.1 200 OK\r\n\r\nclosebody") - 1};

        run_http_client_case("http_request corps jusqu'a EOF",
                             "GET", "/eof", "{}", "\"\"", "", "", 1000, 0,
                             1, res, lens,
                             "r[\"ok\"] == true && r[\"body\"] == "
                             "\"closebody\"");
    }
    {
        const char *res[] = {"HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\ntrunc"};
        size_t lens[] = {sizeof("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\ntrunc") - 1};

        run_http_client_case("http_request corps tronque",
                             "GET", "/bad", "{}", "\"\"", "", "", 1000, 0,
                             1, res, lens,
                             "r[\"ok\"] == false && r[\"error\"] == "
                             "\"bad_response\" && r[\"status\"] == 200");
    }
    {
        const char *res[] = {"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n"};
        size_t lens[] = {sizeof("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n") - 1};

        run_http_client_case("http_request chunk invalide",
                             "GET", "/badchunk", "{}", "\"\"", "", "", 1000,
                             0, 1, res, lens,
                             "r[\"ok\"] == false && r[\"error\"] == "
                             "\"bad_response\"");
    }
    {
        const char *res[] = {"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok"};
        size_t lens[] = {sizeof("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok") - 1};

        run_http_client_case("http_request timeout",
                             "GET", "/slow", "{}", "\"\"", "", "", 50,
                             150000, 1, res, lens,
                             "r[\"ok\"] == false && r[\"error\"] == "
                             "\"timeout\"");
    }
    expect_true("http_request bad_url / refused / type",
                "a = http_request(\"GET\", \"ftp://x/y\", {}, \"\", 100)\n"
                "b = http_request(\"GET\", \"http://127.0.0.1:1/\", {}, "
                "\"\", 2000)\n"
                "c = http_request(\"BAD METHOD\", \"http://127.0.0.1/\", {}, "
                "\"\", 100)\n"
                "d = http_request(\"GET\", \"http://127.0.0.1/\", "
                "{\"Host\" => \"x\"}, \"\", 100)\n",
                "a[\"ok\"] == false && a[\"error\"] == \"bad_url\" && "
                "b[\"ok\"] == false && b[\"error\"] == \"connect\" && "
                "c[\"ok\"] == false && c[\"error\"] == \"bad_method\" && "
                "d[\"ok\"] == false && d[\"error\"] == \"bad_header\"");
    expect_error("http_request type method",
                 "r = http_request(1, \"http://x/\", {}, \"\", 1)\n",
                 SP_ERR_TYPE);
    expect_error("http_request type headers",
                 "r = http_request(\"GET\", \"http://x/\", [], \"\", 1)\n",
                 SP_ERR_TYPE);
}

int main(void)
{
    SP_TEST_BEGIN_RUN("builtins_test");
    test_string_basics();
    test_string_errors();
    test_to_i();
    test_array_basics();
    test_array_errors();
    test_growth_and_oom();
    test_puts_print();
    test_base64_url();
    test_json();
    test_str_helpers();
    test_fs_builtins();
    test_http_read_request();
    test_http_request();
    SP_TEST_END_RUN();
}
