/* contract_test.c — contrats de méthode (CP-11) : préconditions,
 * postconditions, captures `old`, `result`, héritage, --contracts=off.
 *
 * Vérifie par valeurs (pattern « erreur si faux »), conformément à
 * docs/contracts.md :
 *  - précondition fausse -> SP_ERR_PRECONDITION, corps jamais exécuté
 *    (aucun effet de bord), position sur la clause ;
 *  - postcondition fausse -> SP_ERR_POSTCONDITION après calcul du
 *    résultat ; `result` = retour explicite ou implicite ;
 *  - `old(expr)` : capture avide une fois par occurrence, par frame
 *    (récursion), superficielle (référence) ;
 *  - une ERREUR dans une clause propage avec son propre code
 *    (division par zéro, overflow), jamais convertie en échec ;
 *  - héritage : `require` OR entre groupes parent -> enfant (l'enfant
 *    n'est pas évalué si le groupe parent est déjà vrai), `ensure`
 *    AND entre groupes ;
 *  - vérité Ruby (0 est vrai) ;
 *  --contracts=off : contrats désactivés, corps exécuté.
 */
#include <stdio.h>
#include <string.h>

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
        printf("ECHEC %s : refuse (code=%d ligne=%u) : %s\n", what,
               (int)diag.code, diag.line, diag.msg);
        sp_test_failures++;
    }
    sp_arena_destroy(&a);
}

/* Variante avec position attendue (0 = non vérifiée). */
static void expect_error_at(const char *what, const char *src,
                            SpErrorCode code, uint32_t line, uint32_t col)
{
    SpArena a;
    SpDiag diag = {0};

    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (run(&a, &diag, src)) {
        printf("ECHEC %s : accepte (attendait %d)\n", what, (int)code);
        sp_test_failures++;
    } else if (diag.code != code) {
        printf("ECHEC %s : code %d != %d : %s\n", what, (int)diag.code,
               (int)code, diag.msg);
        sp_test_failures++;
    } else if (line != 0 && (diag.line != line || diag.col != col)) {
        printf("ECHEC %s : position %u:%u != %u:%u\n", what, diag.line,
               diag.col, line, col);
        sp_test_failures++;
    }
    sp_arena_destroy(&a);
}

static void expect_error(const char *what, const char *src,
                         SpErrorCode code)
{
    expect_error_at(what, src, code, 0, 0);
}

/* ---------------------------------------------------------------- */

static void test_preconditions(void)
{
    SpArena a;
    SpDiag diag = {0};

    /* précondition vraie : le corps s'exécute */
    expect_ok("pre vraie",
              "class A\n"
              "  def f(x)\n"
              "    require pos: x > 0\n"
              "    x * 2\n"
              "  end\n"
              "end\n"
              "a = A.new\n"
              "b = a.f(3)\n"
              "b == 6\n");
    /* précondition fausse -> SP_ERR_PRECONDITION, position clause */
    expect_error_at("pre fausse",
                    "class A\n"
                    "  def f(x)\n"
                    "    require pos: x > 0\n"
                    "    x\n"
                    "  end\n"
                    "end\n"
                    "A.new.f(-1)\n",
                    SP_ERR_PRECONDITION, 3, 5);
    /* sans label : position source = clause */
    expect_error_at("pre fausse sans label",
                    "class A\n"
                    "  def f(x)\n"
                    "    require x > 0\n"
                    "    x\n"
                    "  end\n"
                    "end\n"
                    "A.new.f(0)\n",
                    SP_ERR_PRECONDITION, 3, 5);
    /* AND interne : la deuxième clause fausse suffit */
    expect_error("pre AND interne",
                 "class A\n"
                 "  def f(x)\n"
                 "    require a: x > 0\n"
                 "    require b: x < 10\n"
                 "    x\n"
                 "  end\n"
                 "end\n"
                 "A.new.f(20)\n",
                 SP_ERR_PRECONDITION);
    /* OR interne d'un même groupe (||) : une branche suffit */
    expect_ok("pre OR ||",
              "class A\n"
              "  def f(x)\n"
              "    require r: x > 0 || x < -100\n"
              "    x\n"
              "  end\n"
              "end\n"
              "A.new.f(-200)\n");
    /* vérité Ruby : 0 est vrai */
    expect_ok("pre verite Ruby 0",
              "class A\n"
              "  def f(x)\n"
              "    require z: x\n"
              "    x\n"
              "  end\n"
              "end\n"
              "A.new.f(0)\n");
    /* une erreur dans la clause propage (jamais convertie) */
    expect_error_at("pre erreur propage",
                    "class A\n"
                    "  def f(x)\n"
                    "    require p: x > (1 / 0)\n"
                    "    x\n"
                    "  end\n"
                    "end\n"
                    "A.new.f(1)\n",
                    SP_ERR_DIVIDE_BY_ZERO, 3, 23);
    /* échec de précondition : aucun effet de bord du corps (le puts
     * n'a pas eu lieu -> le programme suivant réussit grâce à un
     * contrat qui observe l'état inchangé) */
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (run(&a, &diag,
            "class A\n"
            "  def f(x)\n"
            "    require p: false\n"
            "    puts(\"EFFET\")\n"
            "    1\n"
            "  end\n"
            "end\n"
            "A.new.f(1)\n")) {
        printf("ECHEC pre effet de bord : programme accepte\n");
        sp_test_failures++;
    } else if (diag.code != SP_ERR_PRECONDITION) {
        printf("ECHEC pre effet de bord : code %d\n", (int)diag.code);
        sp_test_failures++;
    }
    sp_arena_destroy(&a);
    /* l'échec de précondition d'un `initialize` (via new) est fatal
     * et l'objet n'est pas publié */
    expect_error("pre initialize via new",
                 "class A\n"
                 "  def initialize(x)\n"
                 "    require pos: x > 0\n"
                 "    @x = x\n"
                 "  end\n"
                 "end\n"
                 "A.new(-1)\n",
                 SP_ERR_PRECONDITION);
}

static void test_postconditions(void)
{
    /* postcondition vraie */
    expect_ok("post vraie",
              "class A\n"
              "  def f(x)\n"
              "    ensure pos: result > 0\n"
              "    x * 2\n"
              "  end\n"
              "end\n"
              "A.new.f(4)\n");
    /* fausse -> SP_ERR_POSTCONDITION après calcul du résultat */
    expect_error_at("post fausse",
                    "class A\n"
                    "  def f(x)\n"
                    "    ensure pos: result > 0\n"
                    "    x\n"
                    "  end\n"
                    "end\n"
                    "A.new.f(-5)\n",
                    SP_ERR_POSTCONDITION, 3, 5);
    /* result = retour EXPLICITE (return traverse le corps) */
    expect_ok("post result return explicite",
              "class A\n"
              "  def f(x)\n"
              "    ensure e: result == 1\n"
              "    return 1\n"
              "    2\n"
              "  end\n"
              "end\n"
              "A.new.f(0)\n");
    /* result = retour implicite (dernière instruction) */
    expect_ok("post result implicite",
              "class A\n"
              "  def f\n"
              "    ensure e: result == 9\n"
              "    x = 9\n"
              "  end\n"
              "end\n"
              "A.new.f\n");
    /* AND : première clause fausse arrête (les suivantes ne sont pas
     * évaluées : une erreur dans la suivante ne doit pas masquer) */
    expect_error("post AND court-circuit",
                 "class A\n"
                 "  def f\n"
                 "    ensure a: false\n"
                 "    ensure b: 1 / 0 == 1\n"
                 "    1\n"
                 "  end\n"
                 "end\n"
                 "A.new.f\n",
                 SP_ERR_POSTCONDITION);
    /* une erreur dans une postcondition propage avec son code */
    expect_error("post erreur propage",
                 "class A\n"
                 "  def f\n"
                 "    ensure e: result > (1 / 0)\n"
                 "    1\n"
                 "  end\n"
                 "end\n"
                 "A.new.f\n",
                 SP_ERR_DIVIDE_BY_ZERO);
    /* une erreur dans le corps : pas de postcondition évaluée */
    expect_error("post apres erreur corps",
                 "class A\n"
                 "  def f\n"
                 "    ensure e: false\n"
                 "    1 / 0\n"
                 "  end\n"
                 "end\n"
                 "A.new.f\n",
                 SP_ERR_DIVIDE_BY_ZERO);
    /* deux littéraux comparés entre eux : les SpString de contrat sont
     * stables (table préparée une fois), pas des structures de pile */
    expect_ok("pre litteraux compares",
              "class A\n"
              "  def f\n"
              "    require same: \"a\" == \"a\"\n"
              "    ensure e: old(\"abc\") == \"abc\"\n"
              "    1\n"
              "  end\n"
              "end\n"
              "A.new.f\n");
    /* String littérale dans un contrat : == par octets, sans allouer */
    expect_ok("post chaine litterale",
              "class A\n"
              "  def f(s)\n"
              "    ensure e: result == \"hi\"\n"
              "    s\n"
              "  end\n"
              "end\n"
              "A.new.f(\"hi\")\n");
}

static void test_old(void)
{
    /* old(@ivar) : valeur d'entrée conservée */
    expect_ok("old ivar scalaire",
              "class A\n"
              "  def initialize\n"
              "    @x = 10\n"
              "  end\n"
              "  def bump\n"
              "    ensure grow: result == old(@x) + 1\n"
              "    @x += 1\n"
              "    @x\n"
              "  end\n"
              "end\n"
              "A.new.bump\n");
    expect_error("old ivar echec",
                 "class A\n"
                 "  def initialize\n"
                 "    @x = 10\n"
                 "  end\n"
                 "  def bump\n"
                 "    ensure grow: result == old(@x) + 5\n"
                 "    @x += 1\n"
                 "    @x\n"
                 "  end\n"
                 "end\n"
                 "A.new.bump\n",
                 SP_ERR_POSTCONDITION);
    /* deux occurrences = deux captures indépendantes */
    expect_ok("old deux occurrences",
              "class A\n"
              "  def initialize\n"
              "    @x = 3\n"
              "  end\n"
              "  def f\n"
              "    ensure e: result == old(@x) * 2 + 1\n"
              "    @x = 7\n"
              "    @x\n"
              "  end\n"
              "end\n"
              "A.new.f\n");
    /* capture d'un scalaire dérivé : old(@a.length) garde l'historique */
    expect_ok("old length historique",
              "class A\n"
              "  def initialize\n"
              "    @a = [1, 2]\n"
              "  end\n"
              "  def f\n"
              "    ensure same: @a.length == old(@a.length) + 1\n"
              "    @a.push(3)\n"
              "    1\n"
              "  end\n"
              "end\n"
              "A.new.f\n");
    /* capture superficielle : old(@a) mémorise la référence, les
     * mutations internes sont visibles (docs/contracts.md §3) */
    expect_ok("old superficiel",
              "class A\n"
              "  def initialize\n"
              "    @a = [1]\n"
              "  end\n"
              "  def f\n"
              "    ensure shallow: old(@a).length == @a.length\n"
              "    @a.push(2)\n"
              "    1\n"
              "  end\n"
              "end\n"
              "A.new.f\n");
    /* une erreur de capture arrête tout : le corps ne s'exécute pas */
    expect_error("old erreur capture",
                 "class A\n"
                 "  def f\n"
                 "    ensure e: result == old(1 / 0)\n"
                 "    1\n"
                 "  end\n"
                 "end\n"
                 "A.new.f\n",
                 SP_ERR_DIVIDE_BY_ZERO);
    /* revue CP-11 : un littéral chaîne capturé doit survivre à
     * l'appel (copie dans l'arène) — auparavant stack-use-after-return */
    expect_ok("old chaine litterale",
              "class A\n"
              "  def f\n"
              "    ensure e: old(\"abc\") == \"abc\"\n"
              "    1\n"
              "  end\n"
              "end\n"
              "A.new.f\n");
    expect_ok("old chaine litterale length",
              "class A\n"
              "  def f\n"
              "    ensure e: old(\"abcd\").length == 4\n"
              "    1\n"
              "  end\n"
              "end\n"
              "A.new.f\n");
    /* captures par frame : la récursion possède son propre cache */
    expect_ok("old recursif par frame",
              "class A\n"
              "  def f(n)\n"
              "    require r: n >= 0\n"
              "    ensure e: result == old(n) * 2\n"
              "    if n == 0\n"
              "      return 0\n"
              "    end\n"
              "    f(n - 1) + 2\n"
              "  end\n"
              "end\n"
              "A.new.f(3)\n");
}

static void test_inheritance(void)
{
    /* require OR entre groupes : le groupe parent vrai suffit, les
     * clauses de l'enfant NE SONT PAS évaluées (sinon 1/0) */
    expect_ok("inherit pre OR parent suffit",
              "class P\n"
              "  def f(x)\n"
              "    require p: true\n"
              "    x\n"
              "  end\n"
              "end\n"
              "class C < P\n"
              "  def f(x)\n"
              "    require c: 1 / 0\n"
              "    x\n"
              "  end\n"
              "end\n"
              "C.new.f(5)\n");
    /* OR : groupe enfant vrai quand parent faux */
    expect_ok("inherit pre OR enfant",
              "class P\n"
              "  def f(x)\n"
              "    require p: x > 100\n"
              "    x\n"
              "  end\n"
              "end\n"
              "class C < P\n"
              "  def f(x)\n"
              "    require c: x < 0\n"
              "    x\n"
              "  end\n"
              "end\n"
              "c = C.new\n"
              "a = c.f(-5)\n"
              "b = c.f(200)\n"
              "true\n");
    /* OR : tous les groupes faux -> SP_ERR_PRECONDITION (label parent) */
    expect_error("inherit pre toutes fausses",
                 "class P\n"
                 "  def f(x)\n"
                 "    require p: x > 100\n"
                 "    x\n"
                 "  end\n"
                 "end\n"
                 "class C < P\n"
                 "  def f(x)\n"
                 "    require c: x < 0\n"
                 "    x\n"
                 "  end\n"
                 "end\n"
                 "C.new.f(50)\n",
                 SP_ERR_PRECONDITION);
    /* ensure AND : les deux groupes sont évalués (parent puis enfant) */
    expect_ok("inherit post AND ok",
              "class P\n"
              "  def f(x)\n"
              "    ensure p: result > 0\n"
              "    x\n"
              "  end\n"
              "end\n"
              "class C < P\n"
              "  def f(x)\n"
              "    ensure c: result < 10\n"
              "    x + 1\n"
              "  end\n"
              "end\n"
              "C.new.f(3)\n");
    /* AND : la clause enfant fausse échoue même si le parent passe */
    expect_error("inherit post AND enfant fausse",
                 "class P\n"
                 "  def f(x)\n"
                 "    ensure p: result > 0\n"
                 "    x\n"
                 "  end\n"
                 "end\n"
                 "class C < P\n"
                 "  def f(x)\n"
                 "    ensure c: result < 10\n"
                 "    x + 1\n"
                 "  end\n"
                 "end\n"
                 "C.new.f(20)\n",
                 SP_ERR_POSTCONDITION);
    /* AND : la clause parent fausse échoue d'abord */
    expect_error("inherit post AND parent faux",
                 "class P\n"
                 "  def f(x)\n"
                 "    ensure p: result > 100\n"
                 "    x\n"
                 "  end\n"
                 "end\n"
                 "class C < P\n"
                 "  def f(x)\n"
                 "    ensure c: result < 10\n"
                 "    x + 1\n"
                 "  end\n"
                 "end\n"
                 "C.new.f(3)\n",
                 SP_ERR_POSTCONDITION);
    /* old : captures agrégées parent puis enfant dans le même cache */
    expect_ok("inherit old agrege",
              "class P\n"
              "  def f(x)\n"
              "    ensure p: result == old(x) + 1\n"
              "    x\n"
              "  end\n"
              "end\n"
              "class C < P\n"
              "  def f(x)\n"
              "    ensure c: old(x) > 0\n"
              "    x + 1\n"
              "  end\n"
              "end\n"
              "C.new.f(4)\n");
    /* revue CP-11 : un groupe VIDE (redéfinition sans `require`) ne
     * doit pas court-circuiter l'OR -> les préconditions héritées
     * restent effectives */
    expect_error("inherit parent require + enfant sans require",
                 "class P\n"
                 "  def f(x)\n"
                 "    require p: x > 0\n"
                 "    x\n"
                 "  end\n"
                 "end\n"
                 "class C < P\n"
                 "  def f(x)\n"
                 "    x * 2\n"
                 "  end\n"
                 "end\n"
                 "C.new.f(-1)\n",
                 SP_ERR_PRECONDITION);
    expect_ok("inherit enfant sans require valide",
              "class P\n"
              "  def f(x)\n"
              "    require p: x > 0\n"
              "    x\n"
              "  end\n"
              "end\n"
              "class C < P\n"
              "  def f(x)\n"
              "    x * 2\n"
              "  end\n"
              "end\n"
              "C.new.f(5)\n");
    /* groupe vide intermédiaire : le require du grand-parent compte */
    expect_error("inherit grand-parent require",
                 "class G\n"
                 "  def f(x)\n"
                 "    require g: x > 0\n"
                 "    x\n"
                 "  end\n"
                 "end\n"
                 "class P < G\n"
                 "  def f(x)\n"
                 "    x\n"
                 "  end\n"
                 "end\n"
                 "class C < P\n"
                 "  def f(x)\n"
                 "    x * 3\n"
                 "  end\n"
                 "end\n"
                 "C.new.f(-1)\n",
                 SP_ERR_PRECONDITION);
    /* parent sans require : le groupe enfant est bien évalué */
    expect_error("inherit parent sans require",
                 "class P\n"
                 "  def f(x)\n"
                 "    x\n"
                 "  end\n"
                 "end\n"
                 "class C < P\n"
                 "  def f(x)\n"
                 "    require c: x > 0\n"
                 "    x\n"
                 "  end\n"
                 "end\n"
                 "C.new.f(-1)\n",
                 SP_ERR_PRECONDITION);
    /* contrats du parent s'appliquent à une classe sans redéfinition */
    expect_error("heritage sans redéfinition",
                 "class P\n"
                 "  def f(x)\n"
                 "    require p: x > 0\n"
                 "    x\n"
                 "  end\n"
                 "end\n"
                 "class C < P\n"
                 "end\n"
                 "C.new.f(-1)\n",
                 SP_ERR_PRECONDITION);
}

static void test_contracts_off(void)
{
    SpArena a;
    SpDiag diag = {0};
    SpEvalLimits lim = {0};

    memset(&lim, 0, sizeof(lim));
    lim.max_steps = SP_DEFAULT_MAX_STEPS;
    lim.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
    lim.contracts_disabled = true;
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!run_l(&a, &diag,
               "class A\n"
               "  def f(x)\n"
               "    require jamais: false\n"
               "    ensure p: false\n"
               "    42\n"
               "  end\n"
               "end\n"
               "A.new.f(1)\n",
               &lim)) {
        printf("ECHEC contracts off : refuse (code=%d) : %s\n",
               (int)diag.code, diag.msg);
        sp_test_failures++;
    }
    sp_arena_destroy(&a);
    /* --contracts=off n'affaiblit aucun contrôle mémoire : une erreur
     * runtime reste une erreur runtime */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (run_l(&a, &diag,
              "class A\n"
              "  def f(x)\n"
              "    require p: true\n"
              "    x + nil\n"
              "  end\n"
              "end\n"
              "A.new.f(1)\n",
              &lim)) {
        printf("ECHEC contracts off memoire : accepte\n");
        sp_test_failures++;
    } else if (diag.code != SP_ERR_TYPE) {
        printf("ECHEC contracts off memoire : code %d\n",
               (int)diag.code);
        sp_test_failures++;
    }
    sp_arena_destroy(&a);
    /* CP-12 : les invariants sont désactivés aussi (jamais seulement
     * les require/ensure) */
    memset(&diag, 0, sizeof(diag));
    ASSERT_TRUE(sp_arena_init(&a, 1 << 20));
    if (!run_l(&a, &diag,
               "class B\n"
               "  invariant jamais: @x != nil\n"
               "  def initialize\n"
               "    @x = 1\n"
               "  end\n"
               "  def go\n"
               "    @x = nil\n"
               "    1\n"
               "  end\n"
               "end\n"
               "B.new.go\n",
               &lim)) {
        printf("ECHEC contracts off invariant : refuse (code=%d) : %s\n",
               (int)diag.code, diag.msg);
        sp_test_failures++;
    }
    sp_arena_destroy(&a);
}

/* CP-12 : invariants de classe, frontière dynamique, constructeur. */
static void test_invariants(void)
{
    /* porte : invariant faux après initialize -> SP_ERR_INVARIANT,
     * objet jamais publié */
    expect_error("invariant faux apres initialize",
                 "class B\n"
                 "  invariant positive: @x > 0\n"
                 "  def initialize\n"
                 "    @x = 0 - 5\n"
                 "  end\n"
                 "end\n"
                 "B.new\n",
                 SP_ERR_INVARIANT);
    expect_ok("invariant vrai apres initialize",
              "class B\n"
              "  invariant positive: @x > 0\n"
              "  def initialize\n"
              "    @x = 3\n"
              "  end\n"
              "  def x\n"
              "    @x\n"
              "  end\n"
              "end\n"
              "puts(B.new.x)\n");
    /* frontière : appel externe sur objet invalide -> signalé */
    expect_error("invariant frontiere externe",
                 "class B\n"
                 "  invariant non_negative: @x >= 0\n"
                 "  def initialize\n"
                 "    @x = 0\n"
                 "  end\n"
                 "  def set(n)\n"
                 "    @x = n\n"
                 "  end\n"
                 "end\n"
                 "B.new.set(0 - 1)\n",
                 SP_ERR_INVARIANT);
    /* helper interne (bare et self.helper) : transitoire toléré */
    expect_ok("invariant helper interne bare",
              "class B\n"
              "  invariant non_negative: @x >= 0\n"
              "  def initialize\n"
              "    @x = 0\n"
              "  end\n"
              "  def go\n"
              "    @x = 0 - 1\n"
              "    fix\n"
              "    @x\n"
              "  end\n"
              "  def fix\n"
              "    @x = 5\n"
              "    1\n"
              "  end\n"
              "end\n"
              "puts(B.new.go)\n");
    expect_ok("invariant helper interne self.helper",
              "class B\n"
              "  invariant non_negative: @x >= 0\n"
              "  def initialize\n"
              "    @x = 0\n"
              "  end\n"
              "  def go\n"
              "    @x = 0 - 1\n"
              "    self.fix\n"
              "    @x\n"
              "  end\n"
              "  def fix\n"
              "    @x = 7\n"
              "    1\n"
              "  end\n"
              "end\n"
              "puts(B.new.go)\n");
    /* helper non restauré : la frontière de sortie signale */
    expect_error("invariant helper non restaure",
                 "class B\n"
                 "  invariant non_negative: @x >= 0\n"
                 "  def initialize\n"
                 "    @x = 0\n"
                 "  end\n"
                 "  def go\n"
                 "    @x = 0 - 1\n"
                 "    fix\n"
                 "  end\n"
                 "  def fix\n"
                 "    @x = 0 - 2\n"
                 "    1\n"
                 "  end\n"
                 "end\n"
                 "B.new.go\n",
                 SP_ERR_INVARIANT);
    /* appel depuis un autre objet = frontière */
    expect_error("invariant appel depuis autre objet",
                 "class A\n"
                 "  def poke(b)\n"
                 "    b.break_it\n"
                 "    1\n"
                 "  end\n"
                 "end\n"
                 "class B\n"
                 "  invariant non_negative: @x >= 0\n"
                 "  def initialize\n"
                 "    @x = 0\n"
                 "  end\n"
                 "  def break_it\n"
                 "    @x = 0 - 1\n"
                 "    1\n"
                 "  end\n"
                 "end\n"
                 "A.new.poke(B.new)\n",
                 SP_ERR_INVARIANT);
    /* héritage : invariant du parent s'applique à l'enfant */
    expect_error("invariant herite du parent",
                 "class P\n"
                 "  invariant non_negative: @v >= 0\n"
                 "  def initialize\n"
                 "    @v = 0\n"
                 "  end\n"
                 "  def set(n)\n"
                 "    @v = n\n"
                 "  end\n"
                 "end\n"
                 "class C < P\n"
                 "  def get\n"
                 "    @v\n"
                 "  end\n"
                 "end\n"
                 "C.new.set(0 - 2)\n",
                 SP_ERR_INVARIANT);
    /* héritage : composition AND parent + enfant */
    expect_error("invariant AND parent enfant",
                 "class P\n"
                 "  invariant lower: @v >= 0\n"
                 "  def initialize\n"
                 "    @v = 0\n"
                 "  end\n"
                 "end\n"
                 "class C < P\n"
                 "  invariant upper: @v < 10\n"
                 "  def bump(n)\n"
                 "    @v = @v + n\n"
                 "  end\n"
                 "end\n"
                 "C.new.bump(20)\n",
                 SP_ERR_INVARIANT);
    /* échec de précondition du constructeur : pas d'invariant avant,
     * le diagnostic reste SP_ERR_PRECONDITION */
    expect_error("constructeur pre echouee: pas d'invariant avant",
                 "class B\n"
                 "  invariant positive: @x > 0\n"
                 "  def initialize(n)\n"
                 "    require pos: n > 0\n"
                 "    @x = n\n"
                 "  end\n"
                 "end\n"
                 "B.new(0 - 1)\n",
                 SP_ERR_PRECONDITION);
    /* invariant restauré avant le retour de frontière : accepté */
    expect_ok("invariant restaure avant retour",
              "class B\n"
              "  invariant non_negative: @x >= 0\n"
              "  def initialize\n"
              "    @x = 0\n"
              "  end\n"
              "  def swap\n"
              "    t = @x\n"
              "    @x = 0 - 1\n"
              "    @x = t\n"
              "    1\n"
              "  end\n"
              "end\n"
              "B.new.swap\n");
    /* littéral chaîne dans un invariant (table stable CP-11) */
    expect_ok("invariant litteral chaine",
              "class B\n"
              "  invariant ok: @s == \"a\"\n"
              "  def initialize\n"
              "    @s = \"a\"\n"
              "  end\n"
              "end\n"
              "B.new\n");
    /* `return` explicite dans initialize : valeur ignorée par new,
     * invariant vérifié après le constructeur */
    expect_ok("return explicite dans initialize ignore",
              "class B\n"
              "  invariant positive: @x > 0\n"
              "  def initialize\n"
              "    @x = 4\n"
              "    return 99\n"
              "  end\n"
              "  def x\n"
              "    @x\n"
              "  end\n"
              "end\n"
              "puts(B.new.x)\n");
    expect_error("return explicite cassant invariant",
                 "class B\n"
                 "  invariant positive: @x > 0\n"
                 "  def initialize\n"
                 "    @x = 0 - 4\n"
                 "    return 99\n"
                 "  end\n"
                 "end\n"
                 "B.new\n",
                 SP_ERR_INVARIANT);
    /* récursion sur le même objet : jamais de vérification interne */
    expect_ok("invariant recursion meme objet",
              "class B\n"
              "  invariant non_negative: @x >= 0\n"
              "  def initialize\n"
              "    @x = 3\n"
              "  end\n"
              "  def f(n)\n"
              "    @x = 0 - 1\n"
              "    g(n)\n"
              "  end\n"
              "  def g(n)\n"
              "    @x = 3\n"
              "    n\n"
              "  end\n"
              "end\n"
              "B.new.f(1)\n");
}

int main(void)
{
    test_preconditions();
    test_postconditions();
    test_old();
    test_inheritance();
    test_contracts_off();
    test_invariants();
    if (sp_test_failures == 0) {
        printf("TOUT OK\n");
        return 0;
    }
    printf("%d ECHEC(S)\n", sp_test_failures);
    return 1;
}
