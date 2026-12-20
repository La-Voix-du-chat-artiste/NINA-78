/* eval.c — évaluateur arbre-descendant (CP-08, CP-09).
 *
 * Parcours récursif de l'AST résolu : la profondeur est déjà garantie
 * <= SP_MAX_SYNTAX_DEPTH par le resolver (LIM-029) ; un garde-fou
 * propre (E-025) borne la récursion d'évaluation indépendamment.
 */
#include "eval.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "actor.h"
#include "aot.h"
#include "builtins.h"
#include "checked.h"
#include "decimal.h"
#include "graph.h"
#include "hash.h"
#include "config.h"
#include "contract.h"
#include "env.h"
#include "lexer.h"
#include "object.h"
#include "parser.h"
#include "property.h"
#include "vector.h"
#include "bytes.h"
#include "resolve.h"

/* ---------------------------------------------------------------- */
/* État                                                              */
/* ---------------------------------------------------------------- */

typedef struct SpEval {
    SpArena *arena;
    SpDiag *diag;
    SpAst *ast;
    SpProgram *prog;
    SpEvalLimits limits;
    size_t steps;        /* pas d'évaluation consommés */
    size_t depth;        /* récursion d'évaluation (E-025) */
    size_t call_depth;   /* frames actifs (CP-09 : max_call_depth) */
    SpFrame *frame;      /* frame courant (racine en CP-08, méthodes
                          * en CP-09) */
    SpObject *principal; /* self du programme */
    SpClass **klasses;   /* classes runtime, indexées comme prog->classes
                          * (CP-09) ; NULL si aucune classe */
    SpString *contract_lits; /* littéraux chaîne de contrat (CP-11),
                              * préparés une fois ; NULL si aucun */
    size_t contract_lit_count;
    SpActorSystem *actors;   /* CP-20 : superviseur (NULL = main seul) */
    SpActor *current_actor;  /* CP-20 : acteur en cours (NULL = main) */
} SpEval;

/* CP-20 : contexte acteur attaché (mono-thread coopératif). */
static SpActorSystem *g_actor_sys = NULL;
static SpActor *g_current_actor = NULL;

void sp_eval_attach_actors(SpActorSystem *sys, SpActor *current)
{
    g_actor_sys = sys;
    g_current_actor = current;
}

/* CP-74 (require) : contexte programme/klasses du runtime courant, pose
 * par sp_eval_program / sp_bc_run_ex pour le builtin require. */
static SpProgram *g_prog = NULL;
static SpClass ***g_klasses_ptr = NULL;

void sp_eval_set_prog_context(SpProgram *prog, SpClass ***klasses_ptr)
{
    g_prog = prog;
    g_klasses_ptr = klasses_ptr;
}

SpProgram *sp_eval_prog_context(void)
{
    return g_prog;
}

SpClass ***sp_eval_klasses_context(void)
{
    return g_klasses_ptr;
}

static void fail_at(SpEval *ev, SpErrorCode code, uint32_t line,
                    uint32_t col, const char *fmt, ...)
    __attribute__((format(printf, 5, 6)));

static void fail_at(SpEval *ev, SpErrorCode code, uint32_t line,
                    uint32_t col, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    sp_diag_set_v(ev->diag, code, line, col, fmt, ap);
    va_end(ap);
}

/* Diagnostic positionné sur un noeud (première erreur gagne). */
static void fail_node(SpEval *ev, SpErrorCode code, const SpAstNode *n,
                      const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

static void fail_node(SpEval *ev, SpErrorCode code, const SpAstNode *n,
                      const char *fmt, ...)
{
    va_list ap;
    uint32_t line = n != NULL ? n->line : 0;
    uint32_t col = n != NULL ? n->col : 0;

    va_start(ap, fmt);
    sp_diag_set_v(ev->diag, code, line, col, fmt, ap);
    va_end(ap);
}

static SpAstNode *node_at(SpEval *ev, SpNodeId id)
{
    SpAstNode *n = sp_ast_get(ev->ast, id);

    if (n == NULL) {
        fail_at(ev, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
    }
    return n;
}

/* Frère suivant contrôlé (INVALID et diagnostic si table incohérente). */
static SpNodeId next_sib(SpEval *ev, SpNodeId c)
{
    SpAstNode *cn = sp_ast_get(ev->ast, c);

    if (cn == NULL) {
        fail_at(ev, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
        return SP_NODE_INVALID;
    }
    return cn->next_sibling;
}

/* Un pas d'évaluation ; false si la limite de pas est atteinte. */
static bool step(SpEval *ev, const SpAstNode *n)
{
    if (ev->limits.max_steps > 0 && ev->steps >= ev->limits.max_steps) {
        fail_node(ev, SP_ERR_LIMIT, n,
                  "limite de pas d'evaluation atteinte (%zu)",
                  ev->limits.max_steps);
        return false;
    }
    ev->steps++;
    return true;
}

/* Garde-fou de récursion (E-025) ; le resolver garantit déjà un AST
 * de profondeur <= SP_MAX_SYNTAX_DEPTH, ceci est une défense en
 * profondeur indépendante.
 *
 * Marge : l'évaluation ajoute ses propres trames à celles de l'AST
 * (instruction englobante, affectation : +2 mesurés, cf. test de
 * frontière). La borne est donc posée légèrement AU-DESSUS de la borne
 * statique pour ne jamais refuser un programme accepté au resolver ;
 * elle reste un plafond dur de la récursion C. */
#define SP_EVAL_DEPTH_MAX (SP_MAX_SYNTAX_DEPTH + 8)

static bool enter(SpEval *ev, const SpAstNode *n)
{
    if (ev->depth >= SP_EVAL_DEPTH_MAX) {
        fail_node(ev, SP_ERR_LIMIT, n,
                  "profondeur d'evaluation depassee (limite %zu)",
                  SP_EVAL_DEPTH_MAX);
        return false;
    }
    ev->depth++;
    return true;
}

static void leave(SpEval *ev)
{
    ev->depth--;
}

/* ---------------------------------------------------------------- */
/* Helpers de valeurs                                                */
/* ---------------------------------------------------------------- */

static bool value_as_int(SpEval *ev, const SpAstNode *n, SpValue v,
                         int64_t *out)
{
    if (!sp_value_as_int(v, out)) {
        fail_node(ev, SP_ERR_TYPE, n,
                  "entier attendu pour cette operation");
        return false;
    }
    return true;
}

/* Arithmétique binaire contrôlée ; statut -> diagnostic. */
static bool apply_arith(SpEval *ev, const SpAstNode *n, uint32_t op,
                        int64_t a, int64_t b, SpValue *out)
{
    SpArithStatus st;
    int64_t r = 0;

    switch (op) {
    case SP_TOK_PLUS:
    case SP_TOK_PLUS_ASSIGN: /* += : même arithmétique que + */
        st = sp_checked_add_i64(a, b, &r);
        break;
    case SP_TOK_MINUS:
    case SP_TOK_MINUS_ASSIGN: /* -= : même arithmétique que - */
        st = sp_checked_sub_i64(a, b, &r);
        break;
    case SP_TOK_STAR:
        st = sp_checked_mul_i64(a, b, &r);
        break;
    case SP_TOK_SLASH:
        st = sp_checked_div_i64(a, b, &r);
        break;
    case SP_TOK_PERCENT:
        st = sp_checked_mod_i64(a, b, &r);
        break;
    default:
        fail_node(ev, SP_ERR_INTERNAL, n, "operateur arithmetique inconnu");
        return false;
    }
    if (st == SP_ARITH_DIV_ZERO) {
        fail_node(ev, SP_ERR_DIVIDE_BY_ZERO, n,
                  "division ou modulo par zero");
        return false;
    }
    if (st != SP_ARITH_OK) {
        fail_node(ev, SP_ERR_INTEGER_OVERFLOW, n,
                  "debordement arithmetique (int64)");
        return false;
    }
    *out = sp_value_int(r);
    return true;
}

/* CP-60 — conversion d'un opérande numérique en double (float, int
 * ou décimal promu). */
static bool value_as_double(const SpAstNode *n, SpValue v, double *out)
{
    if (v.tag == SP_VAL_FLOAT) {
        *out = v.as.floating;
        return true;
    }
    if (v.tag == SP_VAL_INT) {
        *out = (double)v.as.integer;
        return true;
    }
    if (v.tag == SP_VAL_DECIMAL) {
        *out = (double)v.as.decimal / (double)SP_DEC_SCALE;
        return true;
    }
    (void)n;
    return false;
}

/* CP-60 — arithmétique float IEEE 754 : si un opérande est float,
 * l'autre est promu en double. Division par zéro -> inf/nan (jamais
 * d'erreur) ; modulo via fmod. */
static bool apply_arith_float(SpEval *ev, const SpAstNode *n, uint32_t op,
                              SpValue lhs, SpValue rhs, SpValue *out)
{
    double a, b, r = 0.0;

    if (!value_as_double(n, lhs, &a) || !value_as_double(n, rhs, &b)) {
        fail_node(ev, SP_ERR_UNSUPPORTED, n,
                  "operande non numerique pour un float (MVP)");
        return false;
    }
    switch (op) {
    case SP_TOK_PLUS:
    case SP_TOK_PLUS_ASSIGN:
        r = a + b;
        break;
    case SP_TOK_MINUS:
    case SP_TOK_MINUS_ASSIGN:
        r = a - b;
        break;
    case SP_TOK_STAR:
        r = a * b;
        break;
    case SP_TOK_SLASH:
        r = a / b;
        break;
    case SP_TOK_PERCENT:
        r = fmod(a, b);
        break;
    default:
        fail_node(ev, SP_ERR_INTERNAL, n, "operateur binaire inconnu");
        return false;
    }
    *out = sp_value_float(r);
    return true;
}

/* CP-48 — arithmétique décimale fixe (COBOL) : opérandes promus en
 * mantissa à l'échelle SP_DEC_SCALE. */
static bool apply_arith_dec(SpEval *ev, const SpAstNode *n, uint32_t op,
                            SpValue lhs, SpValue rhs, SpValue *out)
{
    int64_t a, b, r = 0;
    SpDecStatus st;

    if (lhs.tag == SP_VAL_DECIMAL) {
        a = lhs.as.decimal;
    } else if (lhs.tag == SP_VAL_INT) {
        if (sp_dec_from_int(lhs.as.integer, &a) != SP_DEC_OK) {
            fail_node(ev, SP_ERR_INTEGER_OVERFLOW, n,
                      "debordement arithmetique (promotion decimal)");
            return false;
        }
    } else {
        fail_node(ev, SP_ERR_UNSUPPORTED, n,
                  "operande non numerique pour un decimal (MVP)");
        return false;
    }
    if (rhs.tag == SP_VAL_DECIMAL) {
        b = rhs.as.decimal;
    } else if (rhs.tag == SP_VAL_INT) {
        if (sp_dec_from_int(rhs.as.integer, &b) != SP_DEC_OK) {
            fail_node(ev, SP_ERR_INTEGER_OVERFLOW, n,
                      "debordement arithmetique (promotion decimal)");
            return false;
        }
    } else {
        fail_node(ev, SP_ERR_UNSUPPORTED, n,
                  "operande non numerique pour un decimal (MVP)");
        return false;
    }
    switch (op) {
    case SP_TOK_PLUS:
    case SP_TOK_PLUS_ASSIGN:
        st = sp_dec_add(a, b, &r);
        break;
    case SP_TOK_MINUS:
    case SP_TOK_MINUS_ASSIGN:
        st = sp_dec_sub(a, b, &r);
        break;
    case SP_TOK_STAR:
        st = sp_dec_mul(a, b, &r);
        break;
    case SP_TOK_SLASH:
        st = sp_dec_div(a, b, &r);
        break;
    case SP_TOK_PERCENT:
        st = sp_dec_mod(a, b, &r);
        break;
    default:
        fail_node(ev, SP_ERR_INTERNAL, n, "operateur arithmetique inconnu");
        return false;
    }
    if (st == SP_DEC_DIV_ZERO) {
        fail_node(ev, SP_ERR_DIVIDE_BY_ZERO, n,
                  "division ou modulo par zero");
        return false;
    }
    if (st != SP_DEC_OK) {
        fail_node(ev, SP_ERR_INTEGER_OVERFLOW, n,
                  "debordement arithmetique (decimal)");
        return false;
    }
    *out = sp_value_decimal(r);
    return true;
}

/* Échec d'internage à l'évaluation : plafond de noms -> SP_ERR_LIMIT,
 * sinon arène saturée -> SP_ERR_OUT_OF_MEMORY. */
static void fail_intern(SpEval *ev, const SpAstNode *n)
{
    if (ev->prog->names.count >= SP_MAX_INTERNED_NAMES) {
        fail_node(ev, SP_ERR_LIMIT, n,
                  "limite de noms internes atteinte (max %zu)",
                  SP_MAX_INTERNED_NAMES);
    } else {
        fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                  "budget d'arene epuise (internage)");
    }
}

/* Symbole interné d'un nom d'appel ; false si diagnostic posé. Le nom
 * est déjà interné par le resolver (méthodes), l'appel est donc un
 * lookup en pratique ; seule une table saturée peut échouer. */
/* CP-51 : arène d'internage des noms — le pool partagé du programme
 * quand l'AST/programme est partagé entre acteurs (sinon l'arène locale),
 * car la table `names` est dans le programme partagé : les octets des
 * noms doivent vivre au moins aussi longtemps que lui. */
static SpArena *intern_arena(SpEval *ev)
{
    return ev->prog->lit_arena_ready ? ev->prog->lit_arena : ev->arena;
}

static bool intern_call_name(SpEval *ev, const SpAstNode *n,
                             uint32_t *sym)
{
    if (!sp_intern(&ev->prog->names, intern_arena(ev), n->text, n->text_len,
                   sym)) {
        fail_intern(ev, n);
        return false;
    }
    return true;
}

/* Index de classe runtime d'un objet ; -1 si classe hors programme
 * (objet principal : aucune méthode utilisateur par construction). */
static int32_t class_index_of(SpEval *ev, const SpClass *k)
{
    size_t i;

    if (ev->klasses == NULL) {
        return -1;
    }
    for (i = 0; i < ev->prog->class_count; i++) {
        if (ev->klasses[i] == k) {
            return (int32_t)i;
        }
    }
    return -1;
}

/* Nom lisible d'un symbole (jamais NULL : "?" en dernier recours). */
static const char *sym_name(SpEval *ev, uint32_t sym)
{
    const char *b = NULL;

    if (!sp_intern_name(&ev->prog->names, sym, &b, NULL) || b == NULL) {
        return "?";
    }
    return b;
}

/* Mapping d'échec de croissance : limite de longueur vs arène. */
static void fail_growth(SpEval *ev, const SpAstNode *n, size_t len,
                        size_t max_len)
{
    if (len >= max_len) {
        fail_node(ev, SP_ERR_LIMIT, n,
                  "limite de taille atteinte (max %zu)", max_len);
    } else {
        fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                  "budget d'arene epuise");
    }
}

/* Concaténation String#+ / += (CP-10) : nouvelle chaîne, opérandes
 * inchangées ; les deux opérandes doivent être des chaînes. */
static bool eval_str_concat(SpEval *ev, const SpAstNode *n, SpValue lhs,
                            SpValue rhs, SpValue *out)
{
    SpString *a = NULL;
    SpString *b = NULL;
    SpString *s = NULL;

    if (!sp_value_as_string(lhs, &a) || !sp_value_as_string(rhs, &b)) {
        fail_node(ev, SP_ERR_TYPE, n,
                  "chaine attendue pour la concatenation (String#+)");
        return false;
    }
    if (!sp_string_from_bytes(ev->arena, a->bytes, a->len, &s)) {
        if (a->len > SP_MAX_STRING_BYTES) {
            fail_node(ev, SP_ERR_LIMIT, n,
                      "chaine trop grande (max %zu octets)",
                      SP_MAX_STRING_BYTES);
        } else {
            fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                      "budget d'arene epuise (chaine)");
        }
        return false;
    }
    if (!sp_string_append(ev->arena, s, b->bytes, b->len)) {
        if (a->len + b->len > SP_MAX_STRING_BYTES) {
            fail_node(ev, SP_ERR_LIMIT, n,
                      "chaine trop grande (max %zu octets)",
                      SP_MAX_STRING_BYTES);
        } else {
            fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                      "budget d'arene epuise (chaine)");
        }
        return false;
    }
    *out = sp_value_string(s);
    return true;
}

/* ---------------------------------------------------------------- */
/* Expressions                                                       */
/* ---------------------------------------------------------------- */

static bool eval_expr(SpEval *ev, SpNodeId e, SpValue *out);

/* Évalue une liste d'arguments (enfants à partir de l'index from) dans
 * l'ordre source ; args alloué dans l'arène. */
static bool eval_args(SpEval *ev, const SpAstNode *n, size_t from,
                      size_t count, SpValue **args_out)
{
    SpValue *args = NULL;
    size_t i;

    if (count > 0) {
        args = sp_arena_alloc_array(ev->arena, count, sizeof(SpValue));
        if (args == NULL) {
            fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                      "budget d'arene epuise (arguments)");
            return false;
        }
    }
    for (i = 0; i < count; i++) {
        SpNodeId c = sp_ast_child(ev->ast, n, from + i);

        if (c == SP_NODE_INVALID) {
            fail_node(ev, SP_ERR_INTERNAL, n, "argument absent");
            return false;
        }
        if (!eval_expr(ev, c, &args[i])) {
            return false;
        }
    }
    *args_out = args;
    return true;
}

/* self courant (objet du frame). */
static SpValue current_self(SpEval *ev)
{
    return sp_value_object(ev->frame->self);
}

/* Lecture d'ivar : absente -> nil (jamais d'échec côté lecteur). */
static bool eval_ivar_get(SpEval *ev, const SpAstNode *n, SpValue *out)
{
    SpObject *o = ev->frame->self;

    if (n->op != (uint32_t)SP_RSLT_IVAR) {
        fail_node(ev, SP_ERR_INTERNAL, n, "ivar non resolue (resolver)");
        return false;
    }
    if (!sp_object_get_ivar(o, (uint32_t)n->ival, out)) {
        fail_node(ev, SP_ERR_INTERNAL, n, "lecture d'ivar impossible");
        return false;
    }
    return true;
}

/* Écriture d'ivar ; distingue limite d'ivars et arène saturée. */
static bool eval_ivar_set(SpEval *ev, const SpAstNode *n, SpValue v)
{
    SpObject *o = ev->frame->self;

    if (n->op != (uint32_t)SP_RSLT_IVAR) {
        fail_node(ev, SP_ERR_INTERNAL, n, "ivar non resolue (resolver)");
        return false;
    }
    if (!sp_object_set_ivar(ev->arena, o, (uint32_t)n->ival, v)) {
        if (o->ivar_count >= SP_MAX_IVARS) {
            fail_node(ev, SP_ERR_LIMIT, n,
                      "trop d'ivars (max %zu)", SP_MAX_IVARS);
        } else {
            fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                      "budget d'arene epuise (ivar)");
        }
        return false;
    }
    return true;
}

/* Indexation en lecture : Array -> élément ou nil (hors bornes) ;
 * String -> non supporté (MVP, SP_ERR_UNSUPPORTED) ; autre ->
 * SP_ERR_TYPE. */
static bool eval_index_read(SpEval *ev, const SpAstNode *n,
                            SpValue recv, SpValue idx, SpValue *out)
{
    SpArray *arr;
    int64_t i;

    if (sp_value_as_array(recv, &arr)) {
        if (!value_as_int(ev, n, idx, &i)) {
            return false;
        }
        if (sp_array_get(arr, i, out) == SP_INDEX_OUT_OF_BOUNDS) {
            *out = sp_value_nil(); /* lecture hors plage -> nil */
        }
        return true;
    }
    /* CP-49 : h["cle"] -> valeur ou nil si absente */
    {
        SpHash *h;

        if (sp_value_as_hash(recv, &h)) {
            SpString *ks;

            if (!sp_value_as_string(idx, &ks)) {
                fail_node(ev, SP_ERR_TYPE, n,
                          "cle de hash : String attendue (MVP)");
                return false;
            }
            if (!sp_hash_get(h, ks, out)) {
                *out = sp_value_nil();
            }
            return true;
        }
    }
    /* CP-64 : p["cle"] -> valeur ou nil si absente */
    {
        SpProperty *p;

        if (sp_value_as_property(recv, &p)) {
            SpString *ks;

            if (!sp_value_as_string(idx, &ks)) {
                fail_node(ev, SP_ERR_TYPE, n,
                          "cle de Property : String attendue");
                return false;
            }
            if (!sp_hash_get(p->data, ks, out)) {
                *out = sp_value_nil();
            }
            return true;
        }
    }
    if (recv.tag == SP_VAL_VECTOR) { /* CP-78 : v[i] -> Float ou nil */
        SpVector *vec;
        int64_t vi;
        double dv;

        if (!sp_value_as_vector(recv, &vec) ||
            !value_as_int(ev, n, idx, &vi)) {
            return false;
        }
        if (sp_vector_get(vec, vi, &dv) == SP_INDEX_OUT_OF_BOUNDS) {
            *out = sp_value_nil();
        } else {
            *out = sp_value_float(dv);
        }
        return true;
    }
    if (recv.tag == SP_VAL_BYTES) {
        SpBytes *bytes = NULL;
        int64_t bi = 0;
        uint8_t byte = 0;

        if (!sp_value_as_bytes(recv, &bytes) || bytes == NULL ||
            !value_as_int(ev, n, idx, &bi)) {
            return false;
        }
        if (sp_bytes_get(bytes, bi, &byte) == SP_INDEX_OUT_OF_BOUNDS) {
            *out = sp_value_nil();
        } else {
            *out = sp_value_int((int64_t)byte);
        }
        return true;
    }
    if (recv.tag == SP_VAL_STRING) {
        /* CP-76 : String#[] -> caractère (1 octet) ou nil hors bornes */
        SpBuiltinStatus st;
        bool ok = false;

        st = sp_builtin_dispatch(ev->arena, ev->diag, "[]", 2, true, recv,
                                 &idx, 1, n->line, n->col, out, &ok,
                                 ev->actors, ev->current_actor, ev->ast,
                                 SP_NODE_INVALID);
        if (st == SP_BUILTIN_NONE) {
            fail_node(ev, SP_ERR_UNSUPPORTED, n,
                      "String#[] non supporte (MVP)");
            return false;
        }
        return st == SP_BUILTIN_DONE && ok;
    }
    fail_node(ev, SP_ERR_TYPE, n, "tableau attendu pour l'indexation");
    return false;
}

/* Écriture par index (Array#[]=) ; hors bornes -> SP_ERR_INDEX,
 * aucune écriture partielle (grammar.md §3). */
static bool eval_index_write(SpEval *ev, const SpAstNode *n,
                             SpValue recv, SpValue idx, SpValue v)
{
    SpArray *arr;
    int64_t i;

    /* CP-49 : h["cle"] = v -> insertion ou écrasement */
    {
        SpHash *h;

        if (sp_value_as_hash(recv, &h)) {
            SpString *ks;

            if (!sp_value_as_string(idx, &ks)) {
                fail_node(ev, SP_ERR_TYPE, n,
                          "cle de hash : String attendue (MVP)");
                return false;
            }
            if (!sp_hash_set(ev->arena, h, ks, v)) {
                fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                          "budget d'arene epuise (hash)");
                return false;
            }
            return true;
        }
    }
    /* CP-64 : p["cle"] = v -> insertion/écrasement + save automatique
     * (mode PStore hors transaction). */
    {
        SpProperty *p;

        if (sp_value_as_property(recv, &p)) {
            SpString *ks;
            SpPropStatus ps;

            if (!sp_value_as_string(idx, &ks)) {
                fail_node(ev, SP_ERR_TYPE, n,
                          "cle de Property : String attendue");
                return false;
            }
            if (!sp_hash_set(ev->arena, p->data, ks, v)) {
                fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                          "budget d'arene epuise (Property)");
                return false;
            }
            if (p->in_tx) {
                return true; /* transaction : save unique au commit */
            }
            ps = sp_property_save(ev->arena, p);
            if (ps != SP_PROP_OK) {
                fail_node(ev, ps == SP_PROP_IO ? SP_ERR_IO
                              : ps == SP_PROP_UNSUPPORTED ? SP_ERR_UNSUPPORTED
                              : ps == SP_PROP_LIMIT ? SP_ERR_LIMIT
                                                    : SP_ERR_OUT_OF_MEMORY,
                          n, "Property: echec du save automatique");
                return false;
            }
            return true;
        }
    }
    if (recv.tag == SP_VAL_VECTOR) { /* CP-78 : v[i] = x, taille fixe */
        SpVector *vec;
        int64_t vi;
        double dv;

        if (!sp_value_as_vector(recv, &vec) ||
            !value_as_int(ev, n, idx, &vi)) {
            return false;
        }
        if (v.tag == SP_VAL_FLOAT) {
            dv = v.as.floating;
        } else if (v.tag == SP_VAL_INT) {
            dv = (double)v.as.integer;
        } else if (v.tag == SP_VAL_DECIMAL) { /* CP-48 : littéraux 1.5 */
            dv = (double)v.as.decimal / (double)SP_DEC_SCALE;
        } else {
            fail_node(ev, SP_ERR_TYPE, n,
                      "Vector#[]= attend un Float, Decimal ou Integer");
            return false;
        }
        if (sp_vector_set(vec, vi, dv) != SP_INDEX_OK) {
            fail_node(ev, SP_ERR_INDEX, n,
                      "index hors bornes en ecriture (Vector taille %zu)",
                      vec->len);
            return false;
        }
        return true;
    }
    if (recv.tag == SP_VAL_BYTES) {
        SpBytes *bytes = NULL;
        int64_t bi = 0;
        int64_t byte = 0;

        if (!sp_value_as_bytes(recv, &bytes) || bytes == NULL ||
            !value_as_int(ev, n, idx, &bi) ||
            !value_as_int(ev, n, v, &byte)) {
            return false;
        }
        if (byte < 0 || byte > 255) {
            fail_node(ev, SP_ERR_TYPE, n,
                      "Bytes#[]= attend un entier entre 0 et 255");
            return false;
        }
        if (sp_bytes_set(bytes, bi, (uint8_t)byte) != SP_INDEX_OK) {
            fail_node(ev, SP_ERR_INDEX, n,
                      "index hors bornes en ecriture (Bytes taille %zu)",
                      sp_bytes_length(bytes));
            return false;
        }
        return true;
    }
    if (!sp_value_as_array(recv, &arr)) {
        if (recv.tag == SP_VAL_STRING) {
            fail_node(ev, SP_ERR_UNSUPPORTED, n,
                      "String#[]= non supporte (MVP)");
        } else {
            fail_node(ev, SP_ERR_TYPE, n,
                      "tableau ou hash attendu pour l'affectation indexee");
        }
        return false;
    }
    if (!value_as_int(ev, n, idx, &i)) {
        return false;
    }
    {
        SpIndexStatus st = SP_INDEX_OK;

        /* CP-10 : index 0..len accepté (len ajoute en fin), index
         * négatif valide modifie, tout autre index -> SP_ERR_INDEX */
        if (!sp_array_set_extend(ev->arena, arr, i, v, &st)) {
            fail_growth(ev, n, sp_array_length(arr), SP_MAX_ARRAY_LEN);
            return false;
        }
        if (st == SP_INDEX_OUT_OF_BOUNDS) {
            fail_node(ev, SP_ERR_INDEX, n,
                      "index hors bornes en ecriture (longueur %zu)",
                      sp_array_length(arr));
            return false;
        }
    }
    return true;
}

/* CP-49 — littéral hash : paires évaluées dans l'ordre source, clés
 * String exigées. */
static bool eval_hash_lit(SpEval *ev, const SpAstNode *n, SpValue *out)
{
    SpHash *h = sp_hash_new(ev->arena);
    SpNodeId c;

    if (h == NULL) {
        fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                  "budget d'arene epuise (hash)");
        return false;
    }
    for (c = n->first_child; c != SP_NODE_INVALID; c = next_sib(ev, c)) {
        SpNodeId k = c;
        SpNodeId v = next_sib(ev, c);
        SpValue kv = sp_value_nil(), vv = sp_value_nil();
        SpString *ks;

        if (v == SP_NODE_INVALID) {
            fail_node(ev, SP_ERR_INTERNAL, n, "paire de hash incomplete");
            return false;
        }
        if (!eval_expr(ev, k, &kv) || !eval_expr(ev, v, &vv)) {
            return false;
        }
        if (!sp_value_as_string(kv, &ks)) {
            fail_node(ev, SP_ERR_TYPE, n,
                      "cle de hash : String attendue (MVP)");
            return false;
        }
        if (!sp_hash_set(ev->arena, h, ks, vv)) {
            fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                      "budget d'arene epuise (hash)");
            return false;
        }
        c = v; /* saute la valeur */
    }
    *out = sp_value_hash(h);
    return true;
}

/* Littéral tableau : éléments évalués dans l'ordre source. */
static bool eval_array_lit(SpEval *ev, const SpAstNode *n, SpValue *out)
{
    SpArray *arr = sp_array_new(ev->arena);
    SpNodeId c;

    if (arr == NULL) {
        fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                  "budget d'arene epuise (tableau)");
        return false;
    }
    for (c = n->first_child; c != SP_NODE_INVALID;
         c = next_sib(ev, c)) {
        SpAstNode *cn = node_at(ev, c);
        SpValue v = sp_value_nil();

        if (cn == NULL) {
            return false;
        }
        if (!eval_expr(ev, c, &v)) {
            return false;
        }
        if (!sp_array_push(ev->arena, arr, v)) {
            fail_growth(ev, cn, sp_array_length(arr), SP_MAX_ARRAY_LEN);
            return false;
        }
    }
    *out = sp_value_array(arr);
    return true;
}

/* ---------------------------------------------------------------- */
/* Méthodes, objets, classes (CP-09)                                 */
/* ---------------------------------------------------------------- */

static bool eval_block(SpEval *ev, SpNodeId block, SpFlowKind *flow,
                       SpValue *value);
static uint32_t initialize_sym(SpEval *ev, bool *ok);
static bool eval_stmt(SpEval *ev, SpNodeId s, SpFlowKind *flow,
                      SpValue *value);

/* Appel d'une méthode utilisateur : frame dédié (paramètres puis
 * locales), self = récepteur, retour = valeur du bloc (implicite) ou
 * valeur du `return` (explicite ; traverse les boucles du corps).
 * La valeur de `initialize` reste ignorée par l'appelant (`new`).
 * Contrats (CP-11/CP-12) : préconditions avant le corps,
 * postconditions après ; invariants de classe vérifiés uniquement à
 * une FRONTIÈRE dynamique (aucune frame active avec le même self),
 * avant la précondition et après la postcondition ; un échec de
 * précondition saute la vérification de sortie. `in_ctor` : appel
 * depuis `new` — pas de vérification d'invariant (l'objet est en
 * construction) ; `eval_class_new` la fait après la postcondition. */
static bool call_method(SpEval *ev, const SpMethodInfo *mi,
                        SpObject *self, SpValue *args, size_t argc,
                        SpValue *out, const SpAstNode *call_node,
                        bool in_ctor)
{
    /* diagnostic : position de l'appel (utile), repli sur la définition
     * pour les appels internes sans noeud (new / initialize) */
    const SpAstNode *at = call_node != NULL ? call_node : NULL;
    const SpAstNode *def = sp_ast_get((SpAst *)mi->ast, mi->node); /* CP-74 */
    SpFrame *saved = ev->frame;
    SpAst *saved_ast = ev->ast; /* CP-74 : restauré en sortie normale */
    size_t saved_depth = ev->call_depth;
    SpFrame *frame = NULL;
    SpNodeId c;
    size_t param_i = 0;
    SpFlowKind flow = SP_FLOW_VALUE;
    SpValue value = sp_value_nil();
    bool ok;
    bool boundary = true; /* frontière dynamique (CP-12), cf. plus bas */

    if (def == NULL || def->kind != SP_NODE_METHOD_DEF) {
        fail_at(ev, SP_ERR_INTERNAL, 0, 0,
                "definition de methode illisible (resolver)");
        return false;
    }
    /* CP-74 : la méthode peut venir d'un fichier require — on évalue son
     * corps dans SON AST (ev->ast restauré en sortie normale ; en cas
     * d'erreur le diag bloque toute exécution suivante de toute façon). */
    ev->ast = (SpAst *)mi->ast;
    if (argc != mi->param_count) {
        fail_at(ev, SP_ERR_ARITY, at != NULL ? at->line : def->line,
                at != NULL ? at->col : def->col,
                "mauvaise arite pour '%s' : %zu argument(s) attendu(s), "
                "%zu fourni(s)", sym_name(ev, mi->name), mi->param_count,
                argc);
        return false;
    }
    /* Profondeur : l'appel consomme un niveau des deux compteurs.
     *  - max_call_depth (option CLI) borne les frames simultanes ;
     *  - le garde E-025 borne la recursion C totale (expressions +
     *    appels) : chaque niveau d'appel empile une demi-douzaine de
     *    frames C, la borne combinee garantit la pile. */
    if (ev->call_depth >= ev->limits.max_call_depth) {
        fail_at(ev, SP_ERR_LIMIT, at != NULL ? at->line : def->line,
                at != NULL ? at->col : def->col,
                "profondeur d'appel depassee (limite %zu)",
                ev->limits.max_call_depth);
        return false;
    }
    if (ev->depth >= SP_EVAL_DEPTH_MAX) {
        fail_at(ev, SP_ERR_LIMIT, at != NULL ? at->line : def->line,
                at != NULL ? at->col : def->col,
                "profondeur d'evaluation depassee (limite %zu)",
                SP_EVAL_DEPTH_MAX);
        return false;
    }
    if (!sp_frame_new(ev->arena, saved, self,
                      mi->param_count + mi->local_count, &frame)) {
        fail_at(ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                "budget d'arene epuise (frame de methode)");
        return false;
    }
    /* liaison positionnelle des paramètres */
    for (c = def->first_child; c != SP_NODE_INVALID && param_i < argc;
         c = next_sib(ev, c)) {
        const SpAstNode *cn = sp_ast_get(ev->ast, c);

        if (cn == NULL) {
            fail_at(ev, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
            return false;
        }
        if (cn->kind == SP_NODE_PARAM) {
            if (!sp_frame_set(frame, param_i, args[param_i])) {
                fail_at(ev, SP_ERR_INTERNAL, 0, 0,
                        "slot de parametre invalide");
                return false;
            }
            param_i++;
        }
    }
    if (param_i != argc || argc != mi->param_count) {
        /* défense : le resolver garantit param_count PARAM enfants */
        fail_at(ev, SP_ERR_INTERNAL, 0, 0,
                "liaison de parametres incoherente");
        return false;
    }

    ev->frame = frame;
    ev->call_depth = saved_depth + 1;
    ev->depth++;
    /* CP-11 : contrats de méthode. Préconditions effectives (groupes
     * parent -> enfant, OR entre groupes, AND interne) puis captures
     * `old()` avides. Une précondition fausse (ou une erreur de
     * capture) empêche TOUT effet de bord du corps : on sort avant la
     * boucle d'instructions. Les postconditions s'évaluent après le
     * corps, sur le résultat normalisé. */
    {
        SpContractCtx cx;
        int32_t ci = class_index_of(ev, self->klass);

        if (ci < 0) {
            fail_at(ev, SP_ERR_INTERNAL, 0, 0,
                    "classe du recepteur introuvable");
            ev->depth--;
            ev->frame = saved;
            ev->call_depth = saved_depth;
            return false;
        }
        memset(&cx, 0, sizeof(cx));
        cx.arena = ev->arena;
        cx.diag = ev->diag;
        cx.ast = ev->ast;
        cx.prog = ev->prog;
        cx.self = self;
        cx.real_class = ci;
        cx.method_sym = mi->name;
        cx.frame = frame;
        cx.call_line = at != NULL ? at->line : def->line;
        cx.call_col = at != NULL ? at->col : def->col;
        cx.lit_strings = ev->contract_lits;
        cx.lit_count = ev->contract_lit_count;
        /* frontière dynamique (CP-12) : l'invariant ne s'applique que
         * si AUCUNE frame active (déjà empilés avant cet appel) ne
         * sert le même objet ; un appel interne (bare, self.helper,
         * récursion) reste transitoirement libre de violer
         * l'invariant. Calculé une fois : les frames actifs au retour
         * sont exactement ceux d'ici. */
        {
            const SpFrame *af;

            for (af = saved; af != NULL; af = af->caller) {
                if (af->self == self) {
                    boundary = false;
                    break;
                }
            }
        }
        if (!ev->limits.contracts_disabled && !in_ctor) {
            if (boundary && !sp_contract_check_invariant(&cx)) {
                ev->depth--;
                ev->frame = saved;
                ev->call_depth = saved_depth;
                return false; /* objet invalide à l'entrée */
            }
        }
        if (!ev->limits.contracts_disabled) {
            if (!sp_contract_check_pre(&cx)) {
                ev->depth--;
                ev->frame = saved;
                ev->call_depth = saved_depth;
                return false; /* corps jamais exécuté */
            }
            if (!sp_contract_capture_old(&cx)) {
                ev->depth--;
                ev->frame = saved;
                ev->call_depth = saved_depth;
                return false; /* captures : le corps ne s'exécute pas */
            }
        }
        /* corps : les instructions sont des enfants directs (PARAM et
         * clauses de contrat exclus) ; la valeur implicite est celle de
         * la dernière instruction évaluée, ou nil pour un corps vide. */
        ok = true;
        for (c = def->first_child; c != SP_NODE_INVALID;
             c = next_sib(ev, c)) {
            const SpAstNode *cn = sp_ast_get(ev->ast, c);

            if (cn == NULL) {
                fail_at(ev, SP_ERR_INTERNAL, 0, 0,
                        "table AST incoherente");
                ok = false;
                break;
            }
            if (cn->kind == SP_NODE_PARAM ||
                cn->kind == SP_NODE_CONTRACT) {
                continue; /* déjà liés / contrats (CP-11) */
            }
            if (!eval_stmt(ev, c, &flow, &value)) {
                ok = false;
                break;
            }
            if (flow != SP_FLOW_VALUE) {
                break; /* return (ou break/next consommé plus bas) */
            }
        }
        ev->depth--;
        ev->frame = saved;
        ev->call_depth = saved_depth;
        if (!ok) {
            return false;
        }
        if (flow == SP_FLOW_BREAK || flow == SP_FLOW_NEXT) {
            /* le resolver n'admet break/next que dans un while du corps :
             * ils sont consommés par la boucle, jamais visibles ici */
            fail_at(ev, SP_ERR_INTERNAL, 0, 0,
                    "flux de controle hors boucle (resolver)");
            return false;
        }
        /* postconditions : `result` = valeur de retour normalisée
         * (explicite ou implicite) ; un échec est fatal après calcul. */
        if (!ev->limits.contracts_disabled) {
            cx.result = value;
            if (!sp_contract_check_post(&cx)) {
                return false;
            }
            if (!in_ctor && boundary) {
                /* frontière de sortie : invariant restauré avant le
                 * retour (un échec de précondition a déjà sorti plus
                 * haut : pas de vérification de sortie alors) */
                if (!sp_contract_check_invariant(&cx)) {
                    return false;
                }
            }
        }
    }
    ev->ast = saved_ast; /* CP-74 */
    *out = value; /* SP_FLOW_RETURN ou fin de corps (valeur implicite) */
    return true;
}

/* CP-25 — `b.call(args)` : exécution locale et synchrone d'un bloc
 * dans la VM courante. Frame dédié (paramètres 0..p-1 puis locales du
 * bloc), self repris du frame appelant ; le corps est résolu en portée
 * pure (CP-24), donc toutes ses références tiennent dans ce frame.
 * Arité exacte (SP_ERR_ARITY sinon) ; return/break/next sont refusés
 * au resolveur dans un bloc, donc flow == SP_FLOW_VALUE en sortie. */
static bool eval_block_call(SpEval *ev, const SpAstNode *n, SpBlock *blk,
                            SpValue *args, size_t argc, SpValue *out)
{
    const SpAstNode *bn = sp_ast_get(ev->ast, blk->node);
    size_t param_count;
    size_t local_count;
    SpFrame *saved = ev->frame;
    size_t saved_depth = ev->call_depth;
    SpFrame *frame = NULL;
    SpNodeId body;
    SpFlowKind flow = SP_FLOW_VALUE;
    SpValue value = sp_value_nil();
    size_t i;
    bool ok;

    if (bn == NULL || bn->kind != SP_NODE_BLOCK_LIT) {
        fail_node(ev, SP_ERR_INTERNAL, n, "valeur bloc illisible");
        return false;
    }
    param_count = bn->op;
    local_count = (size_t)bn->ival;
    if (argc != param_count) {
        fail_node(ev, SP_ERR_ARITY, n,
                  "mauvaise arite pour 'call' du bloc : %zu argument(s) "
                  "attendu(s), %zu fourni(s)", param_count, argc);
        return false;
    }
    if (ev->call_depth >= ev->limits.max_call_depth) {
        fail_node(ev, SP_ERR_LIMIT, n,
                  "profondeur d'appel depassee (limite %zu)",
                  ev->limits.max_call_depth);
        return false;
    }
    if (ev->depth >= SP_EVAL_DEPTH_MAX) {
        fail_node(ev, SP_ERR_LIMIT, n,
                  "profondeur d'evaluation depassee (limite %zu)",
                  SP_EVAL_DEPTH_MAX);
        return false;
    }
    if (!sp_frame_new(ev->arena, saved, saved->self,
                      param_count + local_count, &frame)) {
        fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                  "budget d'arene epuise (frame de bloc)");
        return false;
    }
    for (i = 0; i < param_count; i++) {
        if (!sp_frame_set(frame, i, args[i])) {
            fail_node(ev, SP_ERR_INTERNAL, n, "slot de parametre invalide");
            return false;
        }
    }
    ev->frame = frame;
    ev->call_depth = saved_depth + 1;
    ev->depth++;
    body = bn->last_child; /* le parser pose le BLOCK corps en dernier */
    ok = body != SP_NODE_INVALID &&
         eval_block(ev, body, &flow, &value);
    ev->depth--;
    ev->frame = saved;
    ev->call_depth = saved_depth;
    if (!ok) {
        return false;
    }
    if (flow != SP_FLOW_VALUE) {
        /* le resolver refuse return/break/next dans un bloc (CP-24) */
        fail_node(ev, SP_ERR_INTERNAL, n,
                  "flux de controle hors bloc (resolver)");
        return false;
    }
    *out = value; /* valeur implicite du corps */
    return true;
}

/* Dispatch dynamique : méthode utilisateur de la classe réelle
 * d'abord (chaîne parent -> racine), puis builtins (sans récepteur
 * uniquement), sinon SP_ERR_NAME. `initialize` n'est jamais appelable
 * explicitement (CP-09 point 6 ; `new` le traite à part). */
static bool dispatch_object(SpEval *ev, const SpAstNode *n,
                            SpObject *self, uint32_t sym,
                            SpValue *args, size_t argc, SpValue *out)
{
    int32_t ci = class_index_of(ev, self->klass);
    int32_t mi_idx;
    bool intern_ok;
    uint32_t init_sym;

    if (ci < 0) {
        /* objet principal (aucune méthode) : le resolver n'aurait pas
         * marqué l'appel -> défense */
        fail_node(ev, SP_ERR_NAME, n,
                  "methode '%s' inconnue pour cet objet",
                  sym_name(ev, sym));
        return false;
    }
    init_sym = initialize_sym(ev, &intern_ok);
    if (!intern_ok) {
        return false;
    }
    if (sym == init_sym) {
        fail_node(ev, SP_ERR_NAME, n,
                  "initialize ne peut pas etre appele explicitement");
        return false;
    }
    mi_idx = sp_resolve_find_method(ev->prog, ci, sym, NULL);
    if (mi_idx < 0) {
        fail_node(ev, SP_ERR_NAME, n,
                  "methode '%s' inconnue pour un objet de classe %s",
                  sym_name(ev, sym), sym_name(ev, self->klass->name));
        return false;
    }
    /* CP-79 : méthode AOT C enregistrée -> appel direct, sans interpréter */
    {
        SpAotFn aot = sp_aot_find(sym_name(ev, self->klass->name),
                                   sym_name(ev, sym));

        if (aot != NULL && ev->limits.contracts_disabled &&
            !sp_aot_call_requires_fallback(sp_value_object(self), args,
                                           argc)) {
            *out = aot(ev->arena, sp_value_object(self), args, argc);
            return true;
        }
    }
    return call_method(ev, &ev->prog->methods[(size_t)mi_idx], self,
                       args, argc, out, n, false);
}

/* `initialize` interné une fois (identifiant stable) ; le symbole est
 * comparé sans nouvel internage grâce à ce cache par évaluation. */
static uint32_t initialize_sym(SpEval *ev, bool *ok)
{
    uint32_t sym = 0;

    *ok = true;
    if (!sp_intern(&ev->prog->names, intern_arena(ev), "initialize", 10,
                   &sym)) {
        fail_at(ev, ev->prog->names.count >= SP_MAX_INTERNED_NAMES
                        ? SP_ERR_LIMIT
                        : SP_ERR_OUT_OF_MEMORY,
                0, 0, "internage de 'initialize' impossible");
        *ok = false;
    }
    return sym;
}

/* Class#new : allocation de l'objet, `initialize` (s'il existe) avec
 * les arguments, valeur de retour ignorée. En cas d'échec (arité,
 * erreur dans le constructeur), l'objet n'est jamais publié : aucune
 * référence partielle ne sort de `new` (CP-09 point 7). */
static bool eval_class_new(SpEval *ev, const SpAstNode *n,
                           int32_t klass_idx, SpNodeId args_from,
                           size_t argc, SpValue *out)
{
    SpObject *obj = NULL;
    SpValue *args = NULL;
    uint32_t sym = 0;
    int32_t mi_idx;
    bool intern_ok;

    if (klass_idx < 0 || (size_t)klass_idx >= ev->prog->class_count) {
        fail_node(ev, SP_ERR_INTERNAL, n, "index de classe invalide");
        return false;
    }
    if (!eval_args(ev, n, args_from, argc, &args)) {
        return false; /* l'objet n'existe pas encore : rien publié */
    }
    obj = sp_object_new(ev->arena, ev->klasses[klass_idx]);
    if (obj == NULL) {
        fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                  "budget d'arene epuise (objet)");
        return false;
    }
    sym = initialize_sym(ev, &intern_ok);
    if (!intern_ok) {
        return false;
    }
    mi_idx = sp_resolve_find_method(ev->prog, klass_idx, sym, NULL);
    if (mi_idx >= 0) {
        SpValue init_result = sp_value_nil();

        /* valeur d'initialize ignorée ; arité et erreurs contrôlées */
        if (!call_method(ev, &ev->prog->methods[(size_t)mi_idx], obj,
                         args, argc, &init_result, n, true)) {
            return false; /* objet jamais publié */
        }
    } else if (argc != 0) {
        fail_node(ev, SP_ERR_ARITY, n,
                  "mauvaise arite pour 'new' : 0 argument attendu "
                  "(pas d'initialize), %zu fourni(s)", argc);
        return false;
    }
    /* CP-12 : invariant vérifié APRÈS le constructeur (postconditions
     * d'initialize déjà évaluées dans call_method) ; jamais avant
     * (l'objet est en construction). Un échec : objet jamais publié. */
    if (!ev->limits.contracts_disabled) {
        SpContractCtx cx;
        bool intern_ok2;
        uint32_t init_sym2 = initialize_sym(ev, &intern_ok2);

        if (!intern_ok2) {
            return false;
        }
        memset(&cx, 0, sizeof(cx));
        cx.arena = ev->arena;
        cx.diag = ev->diag;
        cx.ast = ev->ast;
        cx.prog = ev->prog;
        cx.self = obj;
        cx.real_class = klass_idx;
        cx.method_sym = init_sym2;
        cx.frame = NULL; /* invariant : aucun paramètre (resolver) */
        cx.call_line = n->line;
        cx.call_col = n->col;
        cx.lit_strings = ev->contract_lits;
        cx.lit_count = ev->contract_lit_count;
        if (!sp_contract_check_invariant(&cx)) {
            return false;
        }
    }
    *out = sp_value_object(obj);
    return true;
}

/* Appel avec récepteur : `Classe.new(args)` ou `obj.methode(args)`.
 * Récepteur Class -> uniquement `new` ; récepteur String/Array ->
 * méthodes natives (table unique builtins.c, CP-10) ; récepteur
 * objet -> dispatch dynamique ;
 * autre type -> SP_ERR_NAME (aucune méthode sur nil/bool/entier). */
static bool eval_method_call(SpEval *ev, const SpAstNode *n, SpValue *out)
{
    SpNodeId recv_id = sp_ast_child(ev->ast, n, 0);
    const SpAstNode *recv;
    size_t argc;
    uint32_t sym = 0;

    if (recv_id == SP_NODE_INVALID || n->text == NULL) {
        fail_node(ev, SP_ERR_INTERNAL, n, "appel de methode illisible");
        return false;
    }
    recv = sp_ast_get(ev->ast, recv_id);
    if (recv == NULL) {
        fail_node(ev, SP_ERR_INTERNAL, n, "table AST incoherente");
        return false;
    }
    argc = 0;
    {
        SpNodeId c;

        for (c = next_sib(ev, recv_id); c != SP_NODE_INVALID;
             c = next_sib(ev, c)) {
            argc++;
        }
    }
    if (!intern_call_name(ev, n, &sym)) {
        return false;
    }
    if (recv->kind == SP_NODE_CLASS_REF) {
        /* CP-63 : sentinelle -3 = pseudo-classe "MasgPack" : pack /
         * unpack sont des builtins sans récepteur. */
        if (recv->ival == -3) {
            SpValue *args = NULL;
            SpBuiltinStatus st;
            bool ok = false;

            if (argc > 0 && !eval_args(ev, n, 1, argc, &args)) {
                return false;
            }
            st = sp_builtin_dispatch(ev->arena, ev->diag, n->text,
                                     n->text_len, false, sp_value_nil(),
                                     args, argc, n->line, n->col, out,
                                     &ok, ev->actors, ev->current_actor,
                                     ev->ast, n->block);
            if (st == SP_BUILTIN_NONE) {
                fail_node(ev, SP_ERR_NAME, n,
                          "methode 'MasgPack.%.*s' inconnue (pack/unpack "
                          "seuls)",
                          n->text != NULL ? (int)n->text_len : 0,
                          n->text != NULL ? n->text : "");
                return false;
            }
            return st == SP_BUILTIN_ARITY ? false : ok;
        }
        /* CP-64 : sentinelle -4 = pseudo-classe "Property" :
         * Property.new(path) charge (ou crée) le store. */
        if (recv->ival == -4) {
            if (n->text_len == 3 && memcmp(n->text, "new", 3) == 0) {
                SpValue *args = NULL;
                SpString *path = NULL;
                SpProperty *p = NULL;
                SpPropStatus st;

                if (argc > 0 && !eval_args(ev, n, 1, argc, &args)) {
                    return false;
                }
                if (argc != 1 ||
                    !sp_value_as_string(args[0], &path) || path == NULL) {
                    fail_node(ev, SP_ERR_TYPE, n,
                              "Property.new attend une chaine (chemin)");
                    return false;
                }
                st = sp_property_load(ev->arena, path, &p);
                if (st != SP_PROP_OK) {
                    fail_node(ev, st == SP_PROP_IO ? SP_ERR_IO
                              : st == SP_PROP_UNSUPPORTED ? SP_ERR_UNSUPPORTED
                              : st == SP_PROP_LIMIT ? SP_ERR_LIMIT
                                                    : SP_ERR_OUT_OF_MEMORY,
                              n,
                              st == SP_PROP_IO
                                  ? "Property.new: fichier corrompu ou "
                                    "inouvrable"
                              : st == SP_PROP_UNSUPPORTED
                                  ? "Property.new: valeur non serialisable "
                                    "dans le fichier"
                              : st == SP_PROP_LIMIT
                                  ? "Property.new: profondeur ou taille max"
                                  : "budget d'arene epuise (Property.new)");
                    return false;
                }
                *out = sp_value_property(p);
                return true;
            }
            if (n->text_len == 6 && memcmp(n->text, "update", 6) == 0) {
                /* CP-64 : Property.update(path) { |file| ... } ->
                 * builtin "update" avec le bloc attaché (acteur dédié,
                 * arène libérée après le save). */
                SpValue *args = NULL;
                SpBuiltinStatus st;
                bool ok = false;

                if (argc > 0 && !eval_args(ev, n, 1, argc, &args)) {
                    return false;
                }
                st = sp_builtin_dispatch(ev->arena, ev->diag, n->text,
                                         n->text_len, false, sp_value_nil(),
                                         args, argc, n->line, n->col, out,
                                         &ok, ev->actors, ev->current_actor,
                                         ev->ast, n->block);
                if (st == SP_BUILTIN_NONE) {
                    fail_node(ev, SP_ERR_NAME, n,
                              "methode 'Property.%.*s' inconnue",
                              n->text != NULL ? (int)n->text_len : 0,
                              n->text != NULL ? n->text : "");
                    return false;
                }
                return st == SP_BUILTIN_ARITY ? false : ok;
            }
            fail_node(ev, SP_ERR_NAME, n,
                      "methode de classe 'Property.%.*s' inconnue (new/"
                      "update seuls)",
                      n->text != NULL ? (int)n->text_len : 0,
                      n->text != NULL ? n->text : "");
            return false;
        }
        /* CP-78 : sentinelle -5 = pseudo-classe "Vector" :
         * Vector.new(n) -> builtin "Vector" sans récepteur. */
        if (recv->ival == -5) {
            SpValue *args = NULL;
            SpBuiltinStatus st;
            bool ok = false;

            if (argc > 0 && !eval_args(ev, n, 1, argc, &args)) {
                return false;
            }
            st = sp_builtin_dispatch(ev->arena, ev->diag, "Vector", 6,
                                     false, sp_value_nil(), args, argc,
                                     n->line, n->col, out, &ok, ev->actors,
                                     ev->current_actor, ev->ast, n->block);
            if (st == SP_BUILTIN_NONE) {
                fail_node(ev, SP_ERR_NAME, n,
                          "methode 'Vector.%.*s' inconnue (new seul)",
                          n->text != NULL ? (int)n->text_len : 0,
                          n->text != NULL ? n->text : "");
                return false;
            }
            return st == SP_BUILTIN_ARITY ? false : ok;
        }
        /* Native Bytes pseudo-class: Bytes.new(length). */
        if (recv->ival == -6) {
            SpValue *args = NULL;
            SpBuiltinStatus st;
            bool ok = false;

            if (n->text_len != 3 || memcmp(n->text, "new", 3) != 0) {
                fail_node(ev, SP_ERR_NAME, n,
                          "methode de classe 'Bytes' inconnue (new seul)");
                return false;
            }
            if (argc > 0 && !eval_args(ev, n, 1, argc, &args)) {
                return false;
            }
            st = sp_builtin_dispatch(ev->arena, ev->diag, "Bytes", 5,
                                     false, sp_value_nil(), args, argc,
                                     n->line, n->col, out, &ok, ev->actors,
                                     ev->current_actor, ev->ast, n->block);
            if (st == SP_BUILTIN_NONE) {
                fail_node(ev, SP_ERR_NAME, n,
                          "methode 'Bytes.new' inconnue");
                return false;
            }
            return st == SP_BUILTIN_ARITY ? false : ok;
        }
        /* CP-62 : sentinelle -2 = pseudo-classe "Graph" (natif C). */
        if (recv->ival == -2) {
            if (n->text_len == 3 && memcmp(n->text, "new", 3) == 0) {
                SpGraph *g = sp_graph_new(ev->arena);

                if (g == NULL) {
                    fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                              "budget d'arene epuise (Graph.new)");
                    return false;
                }
                *out = sp_value_graph(g);
                return true;
            }
            if ((n->text_len == 4 && memcmp(n->text, "load", 4) == 0) ||
                (n->text_len == 4 && memcmp(n->text, "open", 4) == 0)) {
                /* CP-66 : Graph.open(path) en plus de Graph.load(path) */
                SpValue *args = NULL;
                SpBuiltinStatus st;
                bool ok = false;

                if (argc > 0 && !eval_args(ev, n, 1, argc, &args)) {
                    return false;
                }
                st = sp_builtin_dispatch(ev->arena, ev->diag, n->text,
                                         n->text_len, false, sp_value_nil(),
                                         args, argc, n->line, n->col, out,
                                         &ok, ev->actors, ev->current_actor,
                                         ev->ast, n->block);
                if (st == SP_BUILTIN_NONE) {
                    fail_node(ev, SP_ERR_NAME, n,
                              "methode 'Graph.%.*s' inconnue",
                              n->text != NULL ? (int)n->text_len : 0,
                              n->text != NULL ? n->text : "");
                    return false;
                }
                return st == SP_BUILTIN_ARITY ? false : ok;
            }
            fail_node(ev, SP_ERR_NAME, n,
                      "methode de classe 'Graph.%.*s' inconnue (new/load/"
                      "open seuls)",
                      n->text != NULL ? (int)n->text_len : 0,
                      n->text != NULL ? n->text : "");
            return false;
        }
        if (n->text_len == 3 && memcmp(n->text, "new", 3) == 0) {
            /* le resolver a marque CLASS_REF (SP_RSLT_CLASS, ival =
             * index de classe) ; défense sinon */
            if (recv->op != (uint32_t)SP_RSLT_CLASS) {
                fail_node(ev, SP_ERR_INTERNAL, n,
                          "classe non resolue (resolver)");
                return false;
            }
            return eval_class_new(ev, n, (int32_t)recv->ival, 1, argc,
                                  out);
        }
        fail_node(ev, SP_ERR_NAME, n,
                  "methode de classe '%.*s' inconnue (seule new est "
                  "supportee)",
                  n->text != NULL ? (int)n->text_len : 0,
                  n->text != NULL ? n->text : "");
        return false;
    }
    {
        SpValue recv_val = sp_value_nil();
        SpObject *obj = NULL;
        SpArray *arr = NULL;
        SpString *str = NULL;

        if (!eval_expr(ev, recv_id, &recv_val)) {
            return false;
        }
        {
            SpBlock *blk = NULL;

            /* CP-25 : récepteur bloc -> seul `call` est supporté. */
            if (sp_value_as_block(recv_val, &blk)) {
                SpValue *args = NULL;

                if (n->block != SP_NODE_INVALID) {
                    fail_node(ev, SP_ERR_UNSUPPORTED, n,
                              "bloc attache interdit sur Block#call");
                    return false;
                }
                if (n->text_len != 4 || memcmp(n->text, "call", 4) != 0) {
                    fail_node(ev, SP_ERR_NAME, n,
                              "methode '%s' inconnue pour un bloc "
                              "(seul call est supporte)",
                              sym_name(ev, sym));
                    return false;
                }
                if (argc > 0 && !eval_args(ev, n, 1, argc, &args)) {
                    return false;
                }
                return eval_block_call(ev, n, blk, args, argc, out);
            }
        }
        if (n->block != SP_NODE_INVALID) {
            /* CP-26 : un bloc attaché n'est consommé que par
             * Array#each (acteur-par-élément). */
            bool is_each = (recv_val.tag == SP_VAL_ARRAY ||
                            recv_val.tag == SP_VAL_HASH) &&
                           n->text_len == 4 &&
                           memcmp(n->text, "each", 4) == 0;
            /* CP-64 : Property#transaction accepte aussi un bloc. */
            bool is_tx = recv_val.tag == SP_VAL_PROPERTY &&
                         n->text_len == 11 &&
                         memcmp(n->text, "transaction", 11) == 0;

            if (!is_each && !is_tx) {
                fail_node(ev, SP_ERR_UNSUPPORTED, n,
                          "bloc attache supporte uniquement sur "
                          "Array#each ou Property#transaction");
                return false;
            }
        }
        if (sp_value_as_object(recv_val, &obj)) {
            SpValue *args = NULL;

            if (argc > 0 && !eval_args(ev, n, 1, argc, &args)) {
                return false;
            }
            return dispatch_object(ev, n, obj, sym, args, argc, out);
        }
        if (sp_value_as_array(recv_val, &arr) ||
            sp_value_as_string(recv_val, &str) ||
            recv_val.tag == SP_VAL_HASH ||
            recv_val.tag == SP_VAL_GRAPH || /* CP-62 */
            recv_val.tag == SP_VAL_PROPERTY || /* CP-64 */
            recv_val.tag == SP_VAL_VECTOR || /* CP-78 */
            recv_val.tag == SP_VAL_BYTES) {
            /* méthodes natives String/Array (CP-10) : table unique,
             * arité vérifiée avant tout appel de fn */
            SpValue *args = NULL;
            SpBuiltinStatus st;
            bool ok = false;

            /* CP-64 : Property#transaction { |t| ... } — bloc exécuté
             * avec le store en argument, puis save si le bloc réussit
             * (abort PStore = exception -> pas de save). */
            if (recv_val.tag == SP_VAL_PROPERTY &&
                n->text_len == 11 && memcmp(n->text, "transaction", 11) == 0) {
                SpProperty *p = NULL;
                SpBlock blk;
                SpValue tx_args[1];
                SpPropStatus ps;

                if (!sp_value_as_property(recv_val, &p) || p == NULL) {
                    fail_node(ev, SP_ERR_INTERNAL, n,
                              "recepteur Property illisible");
                    return false;
                }
                if (n->block == SP_NODE_INVALID) {
                    fail_node(ev, SP_ERR_UNSUPPORTED, n,
                              "Property#transaction exige un bloc : "
                              "p.transaction { |t| ... }");
                    return false;
                }
                blk.node = n->block;
                tx_args[0] = recv_val;
                p->in_tx = true; /* []= en mémoire seule pendant le bloc */
                if (!eval_block_call(ev, n, &blk, tx_args, 1, out)) {
                    p->in_tx = false;
                    return false; /* abort : le fichier n'est pas touche */
                }
                p->in_tx = false;
                ps = sp_property_save(ev->arena, p);
                if (ps != SP_PROP_OK) {
                    fail_node(ev, ps == SP_PROP_IO ? SP_ERR_IO
                                  : ps == SP_PROP_UNSUPPORTED
                                      ? SP_ERR_UNSUPPORTED
                                  : ps == SP_PROP_LIMIT ? SP_ERR_LIMIT
                                                        : SP_ERR_OUT_OF_MEMORY,
                              n, "Property#transaction: echec du save");
                    return false;
                }
                return true;
            }
            if (argc > 0 && !eval_args(ev, n, 1, argc, &args)) {
                return false;
            }
            st = sp_builtin_dispatch(ev->arena, ev->diag, n->text,
                                     n->text_len, true, recv_val, args,
                                     argc, n->line, n->col, out, &ok,
                                     ev->actors, ev->current_actor,
                                     ev->ast, n->block);
            if (st == SP_BUILTIN_NONE) {
                fail_node(ev, SP_ERR_NAME, n,
                          "methode '%s' inconnue pour ce type",
                          sym_name(ev, sym));
                return false;
            }
            return st == SP_BUILTIN_ARITY ? false : ok;
        }
        fail_node(ev, SP_ERR_NAME, n, "methode '%s' inconnue pour ce "
                                      "type", sym_name(ev, sym));
        return false;
    }
}

/* Appel sans récepteur : builtin (CP-08) ou méthode utilisateur
 * (jamais atteignable avant CP-09 : aucun frame de méthode). */
static bool eval_call(SpEval *ev, const SpAstNode *n, SpValue *out)
{
    const char *name = n->text;
    size_t name_len = n->text_len;
    size_t argc = 0;
    SpNodeId c;
    SpValue *args = NULL;

    if (name == NULL) {
        fail_node(ev, SP_ERR_INTERNAL, n, "appel sans nom");
        return false;
    }
    if (n->block != SP_NODE_INVALID) {
        /* CP-26 : pas de bloc attaché sur un appel sans récepteur. */
        fail_node(ev, SP_ERR_UNSUPPORTED, n,
                  "bloc attache non supporte pour un appel sans "
                  "recepteur (Array#each uniquement)");
        return false;
    }
    for (c = n->first_child; c != SP_NODE_INVALID;
         c = next_sib(ev, c)) {
        argc++;
    }
    if (!eval_args(ev, n, 0, argc, &args)) {
        return false;
    }
    {
        /* méthode utilisateur sur le self courant d'abord (une méthode
         * utilisateur prime sur un builtin homonyme, cf. resolver) ;
         * au premier niveau, le self principal n'a aucune méthode. */
        uint32_t sym = 0;
        SpObject *self = ev->frame->self;
        int32_t ci = class_index_of(ev, self->klass);
        int32_t mi_idx;
        bool intern_ok;
        uint32_t init_sym;

        if (!intern_call_name(ev, n, &sym)) {
            return false;
        }
        init_sym = initialize_sym(ev, &intern_ok);
        if (!intern_ok) {
            return false;
        }
        if (sym == init_sym) {
            fail_node(ev, SP_ERR_NAME, n,
                      "initialize ne peut pas etre appele explicitement");
            return false;
        }
        mi_idx = ci >= 0
                     ? sp_resolve_find_method(ev->prog, ci, sym, NULL)
                     : -1;
        if (mi_idx >= 0) {
            return call_method(ev, &ev->prog->methods[(size_t)mi_idx],
                               self, args, argc, out, n, false);
        }
    }
    {
        /* builtins sans récepteur (puts, print) : table unique CP-10,
         * arité vérifiée avant tout appel de fn */
        SpBuiltinStatus st;
        bool ok = false;

        st = sp_builtin_dispatch(ev->arena, ev->diag, name, name_len,
                                 false, sp_value_nil(), args, argc,
                                 n->line, n->col, out, &ok,
                                 ev->actors, ev->current_actor,
                                 ev->ast, n->block);
        if (st == SP_BUILTIN_DONE) {
            return ok;
        }
        if (st == SP_BUILTIN_ARITY) {
            return false;
        }
    }
    /* le resolver ne laisse passer que méthodes connues ou builtins :
     * atteindre ici serait un bug */
    fail_node(ev, SP_ERR_NAME, n, "methode '%.*s' inconnue",
              n->text != NULL ? (int)n->text_len : 0,
              n->text != NULL ? n->text : "");
    return false;
}

static bool eval_binary(SpEval *ev, const SpAstNode *n, SpValue *out)
{
    SpNodeId lhs_id = sp_ast_child(ev->ast, n, 0);
    SpNodeId rhs_id = sp_ast_child(ev->ast, n, 1);
    SpValue lhs = sp_value_nil(), rhs = sp_value_nil();
    int64_t a, b;
    bool eq;

    if (lhs_id == SP_NODE_INVALID || rhs_id == SP_NODE_INVALID) {
        fail_node(ev, SP_ERR_INTERNAL, n, "operande binaire absent");
        return false;
    }
    /* && et || : court-circuit, valeur = opérande (Ruby) */
    if (n->op == (uint32_t)SP_TOK_AND_AND) {
        if (!eval_expr(ev, lhs_id, &lhs)) {
            return false;
        }
        if (!sp_value_truthy(lhs)) {
            *out = lhs;
            return true;
        }
        return eval_expr(ev, rhs_id, out);
    }
    if (n->op == (uint32_t)SP_TOK_OR_OR) {
        if (!eval_expr(ev, lhs_id, &lhs)) {
            return false;
        }
        if (sp_value_truthy(lhs)) {
            *out = lhs;
            return true;
        }
        return eval_expr(ev, rhs_id, out);
    }
    if (!eval_expr(ev, lhs_id, &lhs) || !eval_expr(ev, rhs_id, &rhs)) {
        return false;
    }
    switch (n->op) {
    case SP_TOK_EQ:
        eq = sp_value_equal(lhs, rhs);
        *out = sp_value_bool(eq);
        return true;
    case SP_TOK_NEQ:
        eq = sp_value_equal(lhs, rhs);
        *out = sp_value_bool(!eq);
        return true;
    case SP_TOK_LT:
    case SP_TOK_LE:
    case SP_TOK_GT:
    case SP_TOK_GE: {
        /* CP-48 : comparaison d'ordre étendue aux décimaux (mantissa
         * à échelle fixe, int promu). String et autres types
         * référentiels -> SP_ERR_UNSUPPORTED (divergence MVP
         * documentée, CP-10 point 7) */
        int cmp;

        if (lhs.tag == SP_VAL_FLOAT || rhs.tag == SP_VAL_FLOAT) {
            double lm, rm;

            if (!value_as_double(n, lhs, &lm) ||
                !value_as_double(n, rhs, &rm)) {
                goto unsupported_cmp;
            }
            cmp = lm < rm ? -1 : (lm > rm ? 1 : 0);
        } else if (lhs.tag == SP_VAL_DECIMAL || rhs.tag == SP_VAL_DECIMAL) {
            __int128 lm, rm;

            if (lhs.tag == SP_VAL_DECIMAL) {
                lm = (__int128)lhs.as.decimal;
            } else if (lhs.tag == SP_VAL_INT) {
                lm = (__int128)lhs.as.integer * SP_DEC_SCALE;
            } else {
                goto unsupported_cmp;
            }
            if (rhs.tag == SP_VAL_DECIMAL) {
                rm = (__int128)rhs.as.decimal;
            } else if (rhs.tag == SP_VAL_INT) {
                rm = (__int128)rhs.as.integer * SP_DEC_SCALE;
            } else {
                goto unsupported_cmp;
            }
            cmp = lm < rm ? -1 : (lm > rm ? 1 : 0);
        } else if (lhs.tag == SP_VAL_INT && rhs.tag == SP_VAL_INT) {
            a = lhs.as.integer;
            b = rhs.as.integer;
            cmp = a < b ? -1 : (a > b ? 1 : 0);
        } else {
            goto unsupported_cmp;
        }
        switch (n->op) {
        case SP_TOK_LT:
            *out = sp_value_bool(cmp < 0);
            break;
        case SP_TOK_LE:
            *out = sp_value_bool(cmp <= 0);
            break;
        case SP_TOK_GT:
            *out = sp_value_bool(cmp > 0);
            break;
        default:
            *out = sp_value_bool(cmp >= 0);
            break;
        }
        return true;
    unsupported_cmp:
        fail_node(ev, SP_ERR_UNSUPPORTED, n,
                  "comparaison d'ordre supportee pour les nombres "
                  "uniquement (MVP)");
        return false;
    }
    case SP_TOK_PLUS:
    case SP_TOK_MINUS:
    case SP_TOK_STAR:
    case SP_TOK_SLASH:
    case SP_TOK_PERCENT: {
        /* String#+ (CP-10) : concaténation dans une nouvelle chaîne */
        if (n->op == (uint32_t)SP_TOK_PLUS &&
            (lhs.tag == SP_VAL_STRING || rhs.tag == SP_VAL_STRING)) {
            return eval_str_concat(ev, n, lhs, rhs, out);
        }
        /* tableaux/objets/classes : opérations arithmétiques hors MVP
         * (addition/multiplication de tableaux, opérateurs d'objet) ->
         * refus explicite, pas un « entier attendu » trompeur */
        if (lhs.tag == SP_VAL_ARRAY || rhs.tag == SP_VAL_ARRAY ||
            lhs.tag == SP_VAL_HASH || rhs.tag == SP_VAL_HASH ||
            lhs.tag == SP_VAL_OBJECT || rhs.tag == SP_VAL_OBJECT ||
            lhs.tag == SP_VAL_CLASS || rhs.tag == SP_VAL_CLASS) {
            fail_node(ev, SP_ERR_UNSUPPORTED, n,
                      "operation arithmetique non supportee pour ce "
                      "type (MVP)");
            return false;
        }
        /* CP-60 : si l'un des opérandes est float, arithmétique IEEE
         * binary64 (l'autre promu en double). */
        if (lhs.tag == SP_VAL_FLOAT || rhs.tag == SP_VAL_FLOAT) {
            return apply_arith_float(ev, n, n->op, lhs, rhs, out);
        }
        /* CP-48 : si l'un des opérandes est décimal, arithmétique fixe
         * (mantissa à échelle SP_DEC_SCALE, int promu). */
        if (lhs.tag == SP_VAL_DECIMAL || rhs.tag == SP_VAL_DECIMAL) {
            return apply_arith_dec(ev, n, n->op, lhs, rhs, out);
        }
        if (!value_as_int(ev, n, lhs, &a) ||
            !value_as_int(ev, n, rhs, &b)) {
            return false;
        }
        return apply_arith(ev, n, n->op, a, b, out);
    }
    default:
        fail_node(ev, SP_ERR_INTERNAL, n, "operateur binaire inconnu");
        return false;
    }
}

static bool eval_assign(SpEval *ev, const SpAstNode *n, bool is_op,
                        SpValue *out)
{
    SpNodeId target_id = sp_ast_child(ev->ast, n, 0);
    SpNodeId value_id = sp_ast_child(ev->ast, n, 1);
    SpAstNode *target;
    SpValue value = sp_value_nil();
    uint32_t op = is_op ? n->op : (uint32_t)SP_TOK_ASSIGN;

    if (target_id == SP_NODE_INVALID || value_id == SP_NODE_INVALID) {
        fail_node(ev, SP_ERR_INTERNAL, n, "affectation incomplete");
        return false;
    }
    target = node_at(ev, target_id);
    if (target == NULL) {
        return false;
    }

    /* Cible élément de tableau : ordre grammar.md §3 */
    if (target->kind == SP_NODE_INDEX) {
        SpNodeId recv_id = sp_ast_child(ev->ast, target, 0);
        SpNodeId idx_id = sp_ast_child(ev->ast, target, 1);
        SpValue recv = sp_value_nil(), idx = sp_value_nil();

        if (recv_id == SP_NODE_INVALID || idx_id == SP_NODE_INVALID) {
            fail_node(ev, SP_ERR_INTERNAL, n, "cible index incomplete");
            return false;
        }
        if (!eval_expr(ev, recv_id, &recv) ||
            !eval_expr(ev, idx_id, &idx)) {
            return false;
        }
        if (!is_op) {
            /* = : récepteur, index, valeur, bornes, écriture */
            if (!eval_expr(ev, value_id, &value)) {
                return false;
            }
            if (!eval_index_write(ev, n, recv, idx, value)) {
                return false;
            }
            *out = value;
            return true;
        }
        /* += / -= : lire l'ancien élément puis évaluer la valeur */
        {
            SpValue old_elem = sp_value_nil(), result = sp_value_nil();
            int64_t a, b;

            if (!eval_index_read(ev, n, recv, idx, &old_elem)) {
                return false;
            }
            if (!eval_expr(ev, value_id, &value)) {
                return false;
            }
            if (old_elem.tag == SP_VAL_DECIMAL ||
                value.tag == SP_VAL_DECIMAL) { /* CP-48 */
                if (!apply_arith_dec(ev, n, op, old_elem, value, &result)) {
                    return false;
                }
            } else {
                if (!value_as_int(ev, n, old_elem, &a) ||
                    !value_as_int(ev, n, value, &b)) {
                    return false;
                }
                if (!apply_arith(ev, n, op, a, b, &result)) {
                    return false;
                }
            }
            if (!eval_index_write(ev, n, recv, idx, result)) {
                return false;
            }
            *out = result;
            return true;
        }
    }

    /* Cible ivar : @x = v / @x += v */
    if (target->kind == SP_NODE_IVAR_REF) {
        if (!is_op) {
            if (!eval_expr(ev, value_id, &value)) {
                return false;
            }
            if (!eval_ivar_set(ev, target, value)) {
                return false;
            }
            *out = value;
            return true;
        }
        {
            SpValue old_val = sp_value_nil(), result = sp_value_nil();
            int64_t a, b;

            if (!eval_ivar_get(ev, target, &old_val) ||
                !eval_expr(ev, value_id, &value)) {
                return false;
            }
            if ((op == (uint32_t)SP_TOK_PLUS ||
                 op == (uint32_t)SP_TOK_PLUS_ASSIGN) &&
                (old_val.tag == SP_VAL_STRING ||
                 value.tag == SP_VAL_STRING)) {
                if (!eval_str_concat(ev, n, old_val, value, &result)) {
                    return false;
                }
            } else if (old_val.tag == SP_VAL_DECIMAL ||
                       value.tag == SP_VAL_DECIMAL) { /* CP-48 */
                if (!apply_arith_dec(ev, n, op, old_val, value, &result)) {
                    return false;
                }
            } else {
                if (!value_as_int(ev, n, old_val, &a) ||
                    !value_as_int(ev, n, value, &b)) {
                    return false;
                }
                if (!apply_arith(ev, n, op, a, b, &result)) {
                    return false;
                }
            }
            if (!eval_ivar_set(ev, target, result)) {
                return false;
            }
            *out = result;
            return true;
        }
    }

    /* Cible slot (paramètre ou locale) : seule forme restante (les
     * autres formes sont refusées au parser). Un paramètre est une
     * locale comme une autre en Ruby : `x = x + 1` réaffecte son slot
     * (le resolver décale les locales après les paramètres, aucun
     * chevauchement possible). */
    if (target->kind == SP_NODE_NAME &&
        (target->op == (uint32_t)SP_RSLT_LOCAL ||
         target->op == (uint32_t)SP_RSLT_PARAM)) {
        size_t slot = (size_t)target->ival;

        if (!is_op) {
            if (!eval_expr(ev, value_id, &value)) {
                return false;
            }
            if (!sp_frame_set(ev->frame, slot, value)) {
                fail_node(ev, SP_ERR_INTERNAL, n, "slot de locale invalide");
                return false;
            }
            *out = value;
            return true;
        }
        {
            SpValue old_val = sp_value_nil(), result = sp_value_nil();
            int64_t a, b;

            if (!sp_frame_get(ev->frame, slot, &old_val)) {
                fail_node(ev, SP_ERR_INTERNAL, n, "slot de locale invalide");
                return false;
            }
            if (!eval_expr(ev, value_id, &value)) {
                return false;
            }
            if ((op == (uint32_t)SP_TOK_PLUS ||
                 op == (uint32_t)SP_TOK_PLUS_ASSIGN) &&
                (old_val.tag == SP_VAL_STRING ||
                 value.tag == SP_VAL_STRING)) {
                if (!eval_str_concat(ev, n, old_val, value, &result)) {
                    return false;
                }
            } else if (old_val.tag == SP_VAL_DECIMAL ||
                       value.tag == SP_VAL_DECIMAL) { /* CP-48 */
                if (!apply_arith_dec(ev, n, op, old_val, value, &result)) {
                    return false;
                }
            } else {
                if (!value_as_int(ev, n, old_val, &a) ||
                    !value_as_int(ev, n, value, &b)) {
                    return false;
                }
                if (!apply_arith(ev, n, op, a, b, &result)) {
                    return false;
                }
            }
            if (!sp_frame_set(ev->frame, slot, result)) {
                fail_node(ev, SP_ERR_INTERNAL, n, "slot de locale invalide");
                return false;
            }
            *out = result;
            return true;
        }
    }

    fail_node(ev, SP_ERR_INTERNAL, n, "cible d'affectation inattendue");
    return false;
}

static bool eval_expr(SpEval *ev, SpNodeId e, SpValue *out)
{
    SpAstNode *n;

    n = node_at(ev, e);
    if (n == NULL) {
        return false;
    }
    if (!step(ev, n)) {
        return false;
    }
    if (!enter(ev, n)) {
        return false;
    }
    switch (n->kind) {
    case SP_NODE_INT_LIT:
        if (n->flags & SP_NODEFLAG_PEND) {
            fail_node(ev, SP_ERR_INTEGER_OVERFLOW, n,
                      "magnitude 2^63 sans moins unaire (interne)");
            break;
        }
        *out = sp_value_int(n->ival);
        break;
    case SP_NODE_DEC_LIT: /* CP-48 : mantissa à l'échelle SP_DEC_SCALE */
        *out = sp_value_decimal(n->ival);
        break;
    case SP_NODE_FLOAT_LIT: /* CP-60 : IEEE 754 binary64 */
        *out = sp_value_float(n->fval);
        break;
    case SP_NODE_STR_LIT:
        {
            SpString *s = NULL;
            /* CP-51 : littérale dans le pool partagé read-only du
             * programme (une seule copie pour toutes les VMs). */
            SpArena *pool = ev->prog->lit_arena_ready ? ev->prog->lit_arena
                                                      : ev->arena;

            if (!sp_string_from_bytes(pool, n->text, n->text_len,
                                      &s)) {
                if (pool != ev->arena &&
                    !sp_string_from_bytes(ev->arena, n->text, n->text_len,
                                          &s)) {
                    /* repli sur l'arène locale si le pool partagé est plein */
                    if (n->text_len > SP_MAX_STRING_BYTES) {
                        fail_node(ev, SP_ERR_LIMIT, n,
                                  "chaine trop grande (max %zu octets)",
                                  SP_MAX_STRING_BYTES);
                    } else {
                        fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                                  "budget d'arene epuise (chaine)");
                    }
                    break;
                }
            }
            if (s == NULL) {
                if (n->text_len > SP_MAX_STRING_BYTES) {
                    fail_node(ev, SP_ERR_LIMIT, n,
                              "chaine trop grande (max %zu octets)",
                              SP_MAX_STRING_BYTES);
                } else {
                    fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                              "budget d'arene epuise (chaine)");
                }
                break;
            }
            *out = sp_value_string(s);
        }
        break;
    case SP_NODE_NIL_LIT:
        *out = sp_value_nil();
        break;
    case SP_NODE_TRUE_LIT:
        *out = sp_value_bool(true);
        break;
    case SP_NODE_FALSE_LIT:
        *out = sp_value_bool(false);
        break;
    case SP_NODE_SELF:
        *out = current_self(ev);
        break;
    case SP_NODE_NAME:
        switch (n->op) {
        case SP_RSLT_PARAM:
        case SP_RSLT_LOCAL:
            if (!sp_frame_get(ev->frame, (size_t)n->ival, out)) {
                fail_node(ev, SP_ERR_INTERNAL, n, "slot invalide");
                break;
            }
            break;
        case SP_RSLT_CALL:
            /* appel zéro argument sans récepteur */
            if (!eval_call(ev, n, out)) {
                break;
            }
            break;
        default:
            fail_node(ev, SP_ERR_INTERNAL, n,
                      "nom non resolu (resolver) ou hors contexte");
            break;
        }
        break;
    case SP_NODE_IVAR_REF:
        if (!eval_ivar_get(ev, n, out)) {
            break;
        }
        break;
    case SP_NODE_ARRAY_LIT:
        if (!eval_array_lit(ev, n, out)) {
            break;
        }
        break;
    case SP_NODE_HASH_LIT: /* CP-49 */
        if (!eval_hash_lit(ev, n, out)) {
            break;
        }
        break;
    case SP_NODE_INDEX:
        {
            SpNodeId recv_id = sp_ast_child(ev->ast, n, 0);
            SpNodeId idx_id = sp_ast_child(ev->ast, n, 1);
            SpValue recv = sp_value_nil(), idx = sp_value_nil();

            if (recv_id == SP_NODE_INVALID || idx_id == SP_NODE_INVALID) {
                fail_node(ev, SP_ERR_INTERNAL, n, "index incomplet");
                break;
            }
            if (!eval_expr(ev, recv_id, &recv) ||
                !eval_expr(ev, idx_id, &idx)) {
                break;
            }
            if (!eval_index_read(ev, n, recv, idx, out)) {
                break;
            }
        }
        break;
    case SP_NODE_CALL:
        if (!eval_call(ev, n, out)) {
            break;
        }
        break;
    case SP_NODE_METHOD_CALL:
        if (!eval_method_call(ev, n, out)) {
            break;
        }
        break;
    case SP_NODE_BLOCK_LIT: {
        /* CP-25 : littéral de bloc -> valeur de première classe. Le
         * SpBlock ne contient que l'id du noeud (stable entre arènes :
         * même source re-parsée), jamais de pointeur d'AST. */
        SpBlock *b = sp_arena_alloc(ev->arena, sizeof(SpBlock));

        if (b == NULL) {
            fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                      "budget d'arene epuise (valeur bloc)");
            break;
        }
        b->node = e;
        *out = sp_value_block(b);
        break;
    }
    case SP_NODE_CLASS_REF:
        /* une classe n'est pas une valeur : seulement Classe.new */
        fail_node(ev, SP_ERR_UNSUPPORTED, n,
                  "valeur de classe non supportee (utilisez Classe.new)");
        break;
    case SP_NODE_UNARY:
        {
            SpNodeId operand_id = sp_ast_child(ev->ast, n, 0);
            SpValue v = sp_value_nil();

            if (operand_id == SP_NODE_INVALID) {
                fail_node(ev, SP_ERR_INTERNAL, n, "operande unaire absent");
                break;
            }
            if (!eval_expr(ev, operand_id, &v)) {
                break;
            }
            if (n->op == (uint32_t)SP_TOK_BANG) {
                *out = sp_value_bool(!sp_value_truthy(v));
                break;
            }
            if (n->op == (uint32_t)SP_TOK_MINUS) {
                int64_t a, r = 0;

                if (v.tag == SP_VAL_FLOAT) { /* CP-60 */
                *out = sp_value_float(-v.as.floating);
                break;
            }
            if (v.tag == SP_VAL_DECIMAL) { /* CP-48 */
                    if (sp_dec_neg(v.as.decimal, &r) != SP_DEC_OK) {
                        fail_node(ev, SP_ERR_INTEGER_OVERFLOW, n,
                                  "debordement arithmetique (decimal)");
                        break;
                    }
                    *out = sp_value_decimal(r);
                    break;
                }
                if (!value_as_int(ev, n, v, &a)) {
                    break;
                }
                if (sp_checked_neg_i64(a, &r) != SP_ARITH_OK) {
                    fail_node(ev, SP_ERR_INTEGER_OVERFLOW, n,
                              "debordement arithmetique (int64)");
                    break;
                }
                *out = sp_value_int(r);
                break;
            }
            fail_node(ev, SP_ERR_INTERNAL, n, "operateur unaire inconnu");
        }
        break;
    case SP_NODE_BINARY:
        if (!eval_binary(ev, n, out)) {
            break;
        }
        break;
    case SP_NODE_ASSIGN:
        if (!eval_assign(ev, n, false, out)) {
            break;
        }
        break;
    case SP_NODE_OP_ASSIGN:
        if (!eval_assign(ev, n, true, out)) {
            break;
        }
        break;
    /* jamais évalués comme expressions (réservés aux contrats) */
    case SP_NODE_RESULT:
    case SP_NODE_OLD:
        fail_node(ev, SP_ERR_INTERNAL, n,
                  "reference de contrat hors contrat");
        break;
    default:
        fail_node(ev, SP_ERR_INTERNAL, n,
                  "noeud inattendu en position d'expression");
        break;
    }
    leave(ev);
    return !ev->diag->has_error;
}

/* ---------------------------------------------------------------- */
/* Instructions                                                      */
/* ---------------------------------------------------------------- */

static bool eval_stmt(SpEval *ev, SpNodeId s, SpFlowKind *flow,
                      SpValue *value);

/* Corps de bloc : la première sortie anticipée (return/break/next)
 * traverse les instructions restantes sans les exécuter. */
static bool eval_block(SpEval *ev, SpNodeId block, SpFlowKind *flow,
                       SpValue *value)
{
    SpAstNode *bn = node_at(ev, block);
    SpNodeId c;

    if (bn == NULL) {
        return false;
    }
    if (!step(ev, bn)) {
        return false;
    }
    *flow = SP_FLOW_VALUE;
    *value = sp_value_nil();
    for (c = bn->first_child; c != SP_NODE_INVALID;
         c = next_sib(ev, c)) {
        if (!eval_stmt(ev, c, flow, value)) {
            return false;
        }
        if (*flow != SP_FLOW_VALUE) {
            return true; /* sortie anticipée : reste non exécuté */
        }
    }
    return true;
}

static bool eval_stmt(SpEval *ev, SpNodeId s, SpFlowKind *flow,
                      SpValue *value)
{
    SpAstNode *n;

    n = node_at(ev, s);
    if (n == NULL) {
        return false;
    }
    if (!step(ev, n) || !enter(ev, n)) {
        return false;
    }
    *flow = SP_FLOW_VALUE;
    *value = sp_value_nil();
    switch (n->kind) {
    case SP_NODE_BLOCK:
        if (!eval_block(ev, s, flow, value)) {
            break;
        }
        break;
    case SP_NODE_IF:
        {
            SpNodeId cond_id = sp_ast_child(ev->ast, n, 0);
            SpNodeId then_id = sp_ast_child(ev->ast, n, 1);
            SpNodeId else_id = sp_ast_child(ev->ast, n, 2);
            SpValue cond = sp_value_nil();

            if (cond_id == SP_NODE_INVALID || then_id == SP_NODE_INVALID) {
                fail_node(ev, SP_ERR_INTERNAL, n, "if incomplet");
                break;
            }
            if (!eval_expr(ev, cond_id, &cond)) {
                break;
            }
            if (sp_value_truthy(cond)) {
                if (!eval_block(ev, then_id, flow, value)) {
                    break;
                }
            } else if (else_id != SP_NODE_INVALID) {
                SpAstNode *en = node_at(ev, else_id);

                if (en == NULL) {
                    break;
                }
                /* elsif : sous-if imbriqué ; else : bloc */
                if (en->kind == SP_NODE_IF) {
                    if (!eval_stmt(ev, else_id, flow, value)) {
                        break;
                    }
                } else if (!eval_block(ev, else_id, flow, value)) {
                    break;
                }
            }
        }
        break;
    case SP_NODE_WHILE:
        {
            SpNodeId cond_id = sp_ast_child(ev->ast, n, 0);
            SpNodeId body_id = sp_ast_child(ev->ast, n, 1);
            bool ok = true;

            if (cond_id == SP_NODE_INVALID || body_id == SP_NODE_INVALID) {
                fail_node(ev, SP_ERR_INTERNAL, n, "while incomplet");
                break;
            }
            for (;;) {
                SpValue cond = sp_value_nil();
                SpFlowKind body_flow = SP_FLOW_VALUE;
                SpValue body_value = sp_value_nil();

                if (!eval_expr(ev, cond_id, &cond)) {
                    ok = false;
                    break;
                }
                if (!sp_value_truthy(cond)) {
                    break; /* valeur : nil */
                }
                if (!eval_block(ev, body_id, &body_flow, &body_value)) {
                    ok = false;
                    break;
                }
                if (body_flow == SP_FLOW_BREAK) {
                    break; /* valeur : nil */
                }
                if (body_flow == SP_FLOW_RETURN) {
                    /* return traverse la boucle */
                    *flow = SP_FLOW_RETURN;
                    *value = body_value;
                    break;
                }
                /* SP_FLOW_NEXT : itération suivante */
            }
            if (!ok) {
                break;
            }
        }
        break;
    case SP_NODE_RETURN:
        {
            SpNodeId v_id = sp_ast_child(ev->ast, n, 0);

            if (v_id != SP_NODE_INVALID && !eval_expr(ev, v_id, value)) {
                break;
            }
            *flow = SP_FLOW_RETURN;
        }
        break;
    case SP_NODE_BREAK:
        *flow = SP_FLOW_BREAK;
        break;
    case SP_NODE_NEXT:
        *flow = SP_FLOW_NEXT;
        break;
    case SP_NODE_EXPR_STMT:
        {
            SpNodeId e = sp_ast_child(ev->ast, n, 0);

            if (e == SP_NODE_INVALID) {
                fail_node(ev, SP_ERR_INTERNAL, n, "instruction vide");
                break;
            }
            if (!eval_expr(ev, e, value)) {
                break;
            }
        }
        break;
    case SP_NODE_CONTRACT:
        {
            /* CP-74 : `require "path"` au niveau programme. Les autres
             * clauses de contrat hors méthode restent refusées. */
            SpAstNode *cn = n;
            SpNodeId e = cn != NULL ? sp_ast_child(ev->ast, cn, 0)
                                   : SP_NODE_INVALID;
            SpAstNode *en = e != SP_NODE_INVALID
                            ? sp_ast_get(ev->ast, e) : NULL;

            if (cn != NULL && cn->op == (uint32_t)SP_TOK_KW_REQUIRE &&
                en != NULL && en->kind == SP_NODE_STR_LIT) {
                char *pbuf = sp_arena_alloc(ev->arena, en->text_len + 1);

                if (pbuf == NULL) {
                    fail_node(ev, SP_ERR_OUT_OF_MEMORY, n,
                              "budget d'arene epuise (require)");
                    break;
                }
                memcpy(pbuf, en->text, en->text_len);
                pbuf[en->text_len] = '\0';
                if (!sp_eval_require(ev->arena, ev->diag, ev->prog,
                                     &ev->klasses, pbuf, en->text_len)) {
                    break;
                }
                *value = sp_value_bool(true);
            } else {
                fail_node(ev, SP_ERR_UNSUPPORTED, n,
                          "clause de contrat hors corps de methode");
            }
        }
        break;
    default:
        fail_node(ev, SP_ERR_INTERNAL, n,
                  "noeud inattendu en position d'instruction");
        break;
    }
    leave(ev);
    return !ev->diag->has_error;
}

/* ---------------------------------------------------------------- */
/* Entrée                                                            */
/* ---------------------------------------------------------------- */

static bool make_principal(SpEval *ev);

/* CP-74 (require) : lit un fichier dans l'arène (NULL si absent/OOM). */
static char *require_read_all(SpArena *a, const char *path, size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    long n;

    if (f == NULL) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) {
        (void)fclose(f);
        return NULL;
    }
    buf = sp_arena_alloc(a, (size_t)n + 1);
    if (buf == NULL) {
        (void)fclose(f);
        return NULL;
    }
    if (n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n) {
        (void)fclose(f);
        return NULL;
    }
    (void)fclose(f);
    *out_len = (size_t)n;
    return buf;
}

/* CP-74 : retrouve une entrée du registry require. */
static SpRequiredFile *require_find(SpProgram *prog, const char *path,
                                  size_t len)
{
    size_t i;

    for (i = 0; i < prog->required_count; i++) {
        SpRequiredFile *r = &prog->required[i];

        if (r->path != NULL && r->path->len == len &&
            memcmp(r->path->bytes, path, len) == 0) {
            return r;
        }
    }
    return NULL;
}

/* CP-74 : enregistre une entrée require-once. */
static bool require_register(SpArena *arena, SpDiag *diag, SpProgram *prog,
                             const char *path, size_t len, SpAst *ast2,
                             SpNodeId prog2)
{
    SpRequiredFile *nr;
    size_t ncap, i;

    if (prog->required_count >= prog->required_cap) {
        ncap = prog->required_cap == 0 ? 8 : prog->required_cap * 2;
        nr = sp_arena_alloc_array(arena, ncap, sizeof(SpRequiredFile));
        if (nr == NULL) {
            sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "require: reg");
            return false;
        }
        for (i = 0; i < prog->required_count; i++) {
            nr[i] = prog->required[i];
        }
        prog->required = nr;
        prog->required_cap = ncap;
    }
    nr = &prog->required[prog->required_count];
    if (!sp_string_from_bytes(arena, path, len, &nr->path)) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "require: path");
        return false;
    }
    nr->ast = ast2;
    nr->prog = prog2;
    prog->required_count++;
    return true;
}

/* CP-74 : exécute le niveau supérieur d'un fichier déjà résolu, dans un
 * eval frais qui partage prog et le tableau de classes courant. */
static bool require_exec_top(SpArena *arena, SpDiag *diag, SpProgram *prog,
                             SpClass **klasses, SpAst *ast2, SpNodeId prog2)
{
    SpEval ev;
    SpFrame *root = NULL;
    SpNodeId c;
    const SpAstNode *pn;

    memset(&ev, 0, sizeof(ev));
    ev.arena = arena;
    ev.diag = diag;
    ev.ast = ast2;
    ev.prog = prog;
    ev.actors = g_actor_sys;
    ev.current_actor = g_current_actor;
    ev.limits.max_steps = SP_DEFAULT_MAX_STEPS;
    ev.limits.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
    ev.klasses = klasses;
    if (!make_principal(&ev)) {
        return false;
    }
    if (!sp_frame_new(arena, NULL, ev.principal, prog->top_local_count,
                      &root)) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "require: frame");
        return false;
    }
    ev.frame = root;
    ev.call_depth = 1;
    pn = sp_ast_get(ast2, prog2);
    if (pn == NULL) {
        sp_diag_set(diag, SP_ERR_INTERNAL, 0, 0, "require: prog");
        return false;
    }
    for (c = pn->first_child; c != SP_NODE_INVALID; c = next_sib(&ev, c)) {
        SpAstNode *cn = sp_ast_get(ast2, c);
        SpFlowKind flow = SP_FLOW_VALUE;
        SpValue value = sp_value_nil();

        if (cn == NULL) {
            sp_diag_set(diag, SP_ERR_INTERNAL, 0, 0, "require: ast");
            return false;
        }
        if (cn->kind == SP_NODE_CLASS_DEF || cn->kind == SP_NODE_METHOD_DEF) {
            continue; /* enregistré au resolver ; rien à exécuter */
        }
        if (!eval_stmt(&ev, c, &flow, &value)) {
            return false;
        }
    }
    return !diag->has_error;
}

/* CP-74 : phase chargement — lit, parse, résout en append dans prog,
 * enregistre (require-once) et propage les require imbriqués. Appelé au
 * chargement pour les require de premier niveau (avant le resolve du
 * programme principal, pour que leurs classes soient visibles). */
bool sp_require_resolve(SpArena *arena, SpDiag *diag, SpProgram *prog,
                        const char *path, size_t len)
{
    char *buf;
    size_t blen = 0;
    SpAst *ast2;
    SpParser parser;
    SpNodeId prog2;
    const SpAstNode *pn;
    SpNodeId c;

    if (arena == NULL || diag == NULL || prog == NULL || path == NULL) {
        return false;
    }
    if (require_find(prog, path, len) != NULL) {
        return true; /* require-once */
    }
    buf = require_read_all(arena, path, &blen);
    if (buf == NULL) {
        sp_diag_set(diag, SP_ERR_IO, 0, 0,
                    "require: fichier introuvable ou illisible");
        return false;
    }
    ast2 = sp_arena_alloc(arena, sizeof(SpAst));
    if (ast2 == NULL || !sp_ast_init(ast2, arena)) {
        sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0, "require: ast");
        return false;
    }
    if (!sp_parser_init(&parser, blen > 0 ? buf : "", blen, arena, diag,
                        ast2) ||
        !sp_parser_run(&parser, &prog2)) {
        return false;
    }
    /* require imbriqués d'abord (leurs classes doivent être visibles) */
    pn = sp_ast_get(ast2, prog2);
    if (pn == NULL) {
        sp_diag_set(diag, SP_ERR_INTERNAL, 0, 0, "require: prog");
        return false;
    }
    for (c = pn->first_child; c != SP_NODE_INVALID;
         c = sp_ast_get(ast2, c)->next_sibling) {
        const SpAstNode *cn = sp_ast_get(ast2, c);

        if (cn != NULL && cn->kind == SP_NODE_CONTRACT &&
            cn->op == (uint32_t)SP_TOK_KW_REQUIRE) {
            SpNodeId e = sp_ast_child(ast2, cn, 0);
            const SpAstNode *en = e != SP_NODE_INVALID
                                  ? sp_ast_get(ast2, e) : NULL;

            if (en != NULL && en->kind == SP_NODE_STR_LIT) {
                char *pbuf = sp_arena_alloc(arena, en->text_len + 1);

                if (pbuf == NULL ||
                    !sp_require_resolve(arena, diag, prog, pbuf,
                                        en->text_len)) {
                    return false;
                }
            }
        }
    }
    if (!sp_resolve_into(arena, diag, ast2, prog2, prog)) {
        return false;
    }
    return require_register(arena, diag, prog, path, len, ast2, prog2);
}

/* CP-74 : scan des `require "..."` de premier niveau d'un programme et
 * chargement (résolution) de chacun, AVANT le resolve du programme
 * principal pour que leurs classes soient visibles. */
bool sp_require_scan_toplevel(SpArena *arena, SpDiag *diag, SpAst *ast,
                             SpNodeId program, SpProgram *prog)
{
    const SpAstNode *pn = sp_ast_get(ast, program);
    SpNodeId c;

    if (pn == NULL) {
        return false;
    }
    for (c = pn->first_child; c != SP_NODE_INVALID;
         c = sp_ast_get(ast, c)->next_sibling) {
        const SpAstNode *cn = sp_ast_get(ast, c);

        if (cn != NULL && cn->kind == SP_NODE_CONTRACT &&
            cn->op == (uint32_t)SP_TOK_KW_REQUIRE) {
            SpNodeId e = sp_ast_child(ast, cn, 0);
            const SpAstNode *en = e != SP_NODE_INVALID
                                  ? sp_ast_get(ast, e) : NULL;

            if (en != NULL && en->kind == SP_NODE_STR_LIT) {
                char *pbuf = sp_arena_alloc(arena, en->text_len + 1);

                if (pbuf == NULL) {
                    sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0,
                                "require: path");
                    return false;
                }
                memcpy(pbuf, en->text, en->text_len);
                pbuf[en->text_len] = '\0';
                if (!sp_require_resolve(arena, diag, prog, pbuf,
                                        en->text_len)) {
                    return false;
                }
            }
        }
    }
    return true;
}

/* CP-74 (require "path") au runtime : si le fichier a été résolu au
 * chargement, exécute juste son niveau supérieur ; sinon (require
 * dynamique, ex. dans une méthode) charge + résout + fait grandir le
 * tableau de classes runtime. */
bool sp_eval_require(SpArena *arena, SpDiag *diag, SpProgram *prog,
                     SpClass ***klasses_io, const char *path, size_t len)
{
    SpRequiredFile *r;
    size_t i;

    if (arena == NULL || diag == NULL || prog == NULL || klasses_io == NULL ||
        path == NULL) {
        return false;
    }
    r = require_find(prog, path, len);
    if (r == NULL) {
        /* require dynamique (ex. dans une méthode) : chargement complet
         * maintenant, puis on fait grandir le tableau de classes runtime
         * si le fichier a ajouté des classes. */
        if (!sp_require_resolve(arena, diag, prog, path, len)) {
            return false;
        }
        r = require_find(prog, path, len);
        if (r == NULL) {
            return false;
        }
        if (prog->class_count > prog->klasses_built) {
            SpClass **nk = sp_arena_alloc_array(arena, prog->class_count,
                                                sizeof(SpClass *));

            if (nk == NULL) {
                sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0,
                            "require: klasses");
                return false;
            }
            for (i = 0; i < prog->klasses_built; i++) {
                nk[i] = (*klasses_io)[i];
            }
            for (i = prog->klasses_built; i < prog->class_count; i++) {
                const SpClassInfo *ci = &prog->classes[i];

                nk[i] = sp_class_new(arena, ci->name,
                                     ci->super >= 0 ? nk[(size_t)ci->super]
                                                    : NULL);
                if (nk[i] == NULL) {
                    sp_diag_set(diag, SP_ERR_OUT_OF_MEMORY, 0, 0,
                                "require: classe runtime");
                    return false;
                }
            }
            *klasses_io = nk;
            prog->klasses_built = prog->class_count;
        }
    }
    return require_exec_top(arena, diag, prog, *klasses_io, r->ast, r->prog);
}

/* Objet principal : self du programme, sans méthode utilisateur,
 * porte les @ivar de premier niveau. */
static bool make_principal(SpEval *ev)
{
    uint32_t name = 0;
    SpClass *klass = NULL;

    if (!sp_intern(&ev->prog->names, intern_arena(ev), "Object", 6, &name)) {
        if (ev->prog->names.count >= SP_MAX_INTERNED_NAMES) {
            fail_at(ev, SP_ERR_LIMIT, 0, 0,
                    "limite de noms internes atteinte (max %zu)",
                    SP_MAX_INTERNED_NAMES);
        } else {
            fail_at(ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                    "budget d'arene epuise (self principal)");
        }
        return false;
    }
    klass = sp_class_new(ev->arena, name, NULL);
    if (klass == NULL) {
        fail_at(ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                "budget d'arene epuise (self principal)");
        return false;
    }
    ev->principal = sp_object_new(ev->arena, klass);
    if (ev->principal == NULL) {
        fail_at(ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                "budget d'arene epuise (self principal)");
        return false;
    }
    return true;
}

bool sp_eval_program(SpArena *arena, SpDiag *diag, SpAst *ast,
                     SpProgram *prog, const SpEvalLimits *limits)
{
    SpEval ev;
    SpFrame *root = NULL;
    SpNodeId c;
    SpAstNode *prog_node;

    if (arena == NULL || diag == NULL || ast == NULL || prog == NULL) {
        return false;
    }
    if (diag->has_error) {
        /* contrat de eval.h : exécution sur diagnostic vierge ; un
         * diagnostic préexistant n'est jamais écrasé (première erreur
         * gagne) et rien n'est exécuté. */
        return false;
    }
    memset(&ev, 0, sizeof(ev));
    ev.arena = arena;
    ev.diag = diag;
    ev.ast = ast;
    ev.prog = prog;
    ev.actors = g_actor_sys;      /* CP-20 */
    sp_eval_set_prog_context(prog, &ev.klasses); /* CP-74 */
    ev.current_actor = g_current_actor;
    if (limits != NULL) {
        ev.limits = *limits;
    } else {
        ev.limits.max_steps = SP_DEFAULT_MAX_STEPS;
        ev.limits.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
    }
    if (ev.limits.max_call_depth == 0) {
        fail_at(&ev, SP_ERR_INTERNAL, 0, 0,
                "profondeur d'appel nulle (options)");
        return false;
    }

    prog_node = sp_ast_get(ast, prog->program_node);
    if (prog_node == NULL || prog_node->kind != SP_NODE_PROGRAM) {
        fail_at(&ev, SP_ERR_INTERNAL, 0, 0, "programme absent");
        return false;
    }
    /* CP-11 : littéraux chaîne des contrats, préparés UNE fois
     * (SpString stables ; aucune structure transitoire en pile).
     * --contracts=off ne paie ni la table ni les clauses. */
    if (!ev.limits.contracts_disabled &&
        !sp_contract_prepare(arena, diag, ast, prog, &ev.contract_lits,
                             &ev.contract_lit_count)) {
        return false;
    }
    if (!make_principal(&ev)) {
        return false;
    }
    /* classes runtime : mêmes index que prog->classes ; le parent est
     * toujours défini avant l'enfant (resolver), donc klasses[super]
     * existe déjà. Un objet utilisateur référence ces SpClass. */
    if (prog->class_count > 0) {
        size_t i;

        ev.klasses = sp_arena_alloc_array(arena, prog->class_count,
                                          sizeof(SpClass *));
        if (ev.klasses == NULL) {
            fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                    "budget d'arene epuise (classes)");
            return false;
        }
        for (i = 0; i < prog->class_count; i++) {
            const SpClassInfo *ci = &prog->classes[i];
            SpClass *k;

            if (ci->super >= (int32_t)i) {
                fail_at(&ev, SP_ERR_INTERNAL, 0, 0,
                        "ordre de classes incoherent (resolver)");
                return false;
            }
            k = sp_class_new(arena, ci->name,
                             ci->super >= 0 ? ev.klasses[(size_t)ci->super]
                                            : NULL);
            if (k == NULL) {
                fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                        "budget d'arene epuise (classes)");
                return false;
            }
            ev.klasses[i] = k;
        }
        prog->klasses_built = prog->class_count; /* CP-74 */
    }

    ev.call_depth = 1; /* frame racine */
    if (!sp_frame_new(arena, NULL, ev.principal, prog->top_local_count,
                      &root)) {
        fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                "budget d'arene epuise (frame racine)");
        return false;
    }
    ev.frame = root;

    for (c = prog_node->first_child; c != SP_NODE_INVALID;
         c = next_sib(&ev, c)) {
        SpAstNode *cn = sp_ast_get(ast, c);
        SpFlowKind flow = SP_FLOW_VALUE;
        SpValue value = sp_value_nil();

        if (cn == NULL) {
            fail_at(&ev, SP_ERR_INTERNAL, 0, 0, "table AST incoherente");
            return false;
        }
        if (cn->kind == SP_NODE_CLASS_DEF) {
            continue; /* enregistré au resolver ; rien à exécuter */
        }
        if (!eval_stmt(&ev, c, &flow, &value)) {
            return false; /* erreur : la suite n'est jamais exécutée */
        }
        if (flow != SP_FLOW_VALUE) {
            /* le resolver refuse return/break/next hors contexte ;
             * atteindre ici serait un bug */
            fail_at(&ev, SP_ERR_INTERNAL, 0, 0,
                    "flux de controle non resolu au premier niveau");
            return false;
        }
    }
    return true;
}

/* CP-20 — exécute la méthode d'instance `method_name` de la classe
 * `class_name` dans la VM d'un acteur : instancie la classe (self =
 * l'objet) puis appelle la méthode. */
bool sp_eval_run_actor(SpArena *arena, SpDiag *diag, SpAst *ast,
                       SpProgram *prog, const SpEvalLimits *limits,
                       const char *class_name, const char *method_name,
                       SpActorSystem *sys, SpActor *actor)
{
    SpEval ev;
    SpFrame *root = NULL;
    uint32_t class_sym = 0;
    uint32_t method_sym = 0;
    int32_t ci;
    int32_t mi;
    SpObject *obj;
    SpValue out = sp_value_nil();
    size_t i;

    if (arena == NULL || diag == NULL || ast == NULL || prog == NULL ||
        class_name == NULL || method_name == NULL) {
        return false;
    }
    if (diag->has_error) {
        return false;
    }
    memset(&ev, 0, sizeof(ev));
    ev.arena = arena;
    ev.diag = diag;
    ev.ast = ast;
    ev.prog = prog;
    ev.actors = sys;
    ev.current_actor = actor;
    if (limits != NULL) {
        ev.limits = *limits;
    } else {
        ev.limits.max_steps = SP_DEFAULT_MAX_STEPS;
        ev.limits.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
    }
    if (ev.limits.max_call_depth == 0) {
        fail_at(&ev, SP_ERR_INTERNAL, 0, 0,
                "profondeur d'appel nulle (options)");
        return false;
    }
    if (!ev.limits.contracts_disabled &&
        !sp_contract_prepare(arena, diag, ast, prog, &ev.contract_lits,
                             &ev.contract_lit_count)) {
        return false;
    }
    if (!make_principal(&ev)) {
        return false;
    }
    if (prog->class_count > 0) {
        ev.klasses = sp_arena_alloc_array(arena, prog->class_count,
                                          sizeof(SpClass *));
        if (ev.klasses == NULL) {
            fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                    "budget d'arene epuise (classes)");
            return false;
        }
        for (i = 0; i < prog->class_count; i++) {
            const SpClassInfo *ci_info = &prog->classes[i];
            SpClass *k = sp_class_new(arena, ci_info->name,
                                      ci_info->super >= 0
                                          ? ev.klasses[(size_t)ci_info->super]
                                          : NULL);
            if (k == NULL) {
                fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                        "budget d'arene epuise (classes)");
                return false;
            }
            ev.klasses[i] = k;
        }
    }
    ev.call_depth = 1;
    if (!sp_frame_new(arena, NULL, ev.principal, prog->top_local_count,
                      &root)) {
        fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                "budget d'arene epuise (frame racine)");
        return false;
    }
    ev.frame = root;

    /* classe puis méthode, par noms internés (CP-20). */
    if (!sp_intern(&prog->names, arena, class_name, strlen(class_name),
                   &class_sym)) {
        fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0, "internage classe");
        return false;
    }
    if (!sp_intern(&prog->names, arena, method_name, strlen(method_name),
                   &method_sym)) {
        fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0, "internage methode");
        return false;
    }
    ci = sp_resolve_class_by_name(prog, class_sym);
    if (ci < 0) {
        fail_at(&ev, SP_ERR_NAME, 0, 0, "classe acteur '%s' inconnue",
                class_name);
        return false;
    }
    mi = sp_resolve_find_method(prog, ci, method_sym, NULL);
    if (mi < 0) {
        fail_at(&ev, SP_ERR_NAME, 0, 0,
                "methode acteur '%s' inconnue dans '%s'", method_name,
                class_name);
        return false;
    }
    obj = sp_object_new(arena, ev.klasses[(size_t)ci]);
    if (obj == NULL) {
        fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                "budget d'arene epuise (instance acteur)");
        return false;
    }
    return call_method(&ev, &prog->methods[(size_t)mi], obj, NULL, 0, &out,
                       NULL, false);
}

/* CP-26 — exécute un littéral de bloc dans la VM d'un acteur-bloc
 * (spawned par Array#each, DISCOVERY.md §16.2 point 5) : le message
 * dépilé est le paramètre du bloc (0 param = ignoré ; 1 param =
 * message ; 2 params = message tableau [élément, index], liaison
 * positionnelle). self = l'objet principal de la VM acteur. Le corps
 * est en portée pure (CP-24) : frame de bloc autonome, aucune lecture
 * du frame racine hormis self. */
bool sp_eval_run_block(SpArena *arena, SpDiag *diag, SpAst *ast,
                       SpProgram *prog, const SpEvalLimits *limits,
                       SpNodeId block_node, SpValue message,
                       SpActorSystem *sys, SpActor *actor)
{
    SpEval ev;
    SpFrame *root = NULL;
    const SpAstNode *bn;
    size_t param_count;
    size_t local_count;
    SpNodeId body;
    SpFrame *bframe = NULL;
    SpValue params[2];
    size_t i;
    SpFlowKind flow = SP_FLOW_VALUE;
    SpValue value = sp_value_nil();
    bool ok;

    if (arena == NULL || diag == NULL || ast == NULL || prog == NULL) {
        return false;
    }
    if (diag->has_error) {
        return false;
    }
    memset(&ev, 0, sizeof(ev));
    ev.arena = arena;
    ev.diag = diag;
    ev.ast = ast;
    ev.prog = prog;
    ev.actors = sys;
    ev.current_actor = actor;
    if (limits != NULL) {
        ev.limits = *limits;
    } else {
        ev.limits.max_steps = SP_DEFAULT_MAX_STEPS;
        ev.limits.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
    }
    if (ev.limits.max_call_depth == 0) {
        fail_at(&ev, SP_ERR_INTERNAL, 0, 0,
                "profondeur d'appel nulle (options)");
        return false;
    }
    if (!ev.limits.contracts_disabled &&
        !sp_contract_prepare(arena, diag, ast, prog, &ev.contract_lits,
                             &ev.contract_lit_count)) {
        return false;
    }
    if (!make_principal(&ev)) {
        return false;
    }
    if (prog->class_count > 0) {
        ev.klasses = sp_arena_alloc_array(arena, prog->class_count,
                                          sizeof(SpClass *));
        if (ev.klasses == NULL) {
            fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                    "budget d'arene epuise (classes)");
            return false;
        }
        for (i = 0; i < prog->class_count; i++) {
            const SpClassInfo *ci_info = &prog->classes[i];
            SpClass *k = sp_class_new(arena, ci_info->name,
                                      ci_info->super >= 0
                                          ? ev.klasses[(size_t)ci_info->super]
                                          : NULL);
            if (k == NULL) {
                fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                        "budget d'arene epuise (classes)");
                return false;
            }
            ev.klasses[i] = k;
        }
    }
    ev.call_depth = 1;
    if (!sp_frame_new(arena, NULL, ev.principal, prog->top_local_count,
                      &root)) {
        fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                "budget d'arene epuise (frame racine)");
        return false;
    }
    ev.frame = root;

    bn = sp_ast_get(ast, block_node);
    if (bn == NULL || bn->kind != SP_NODE_BLOCK_LIT) {
        fail_at(&ev, SP_ERR_INTERNAL, 0, 0, "acteur-bloc sans bloc");
        return false;
    }
    param_count = bn->op;
    local_count = (size_t)bn->ival;
    body = bn->last_child; /* le parser pose le BLOCK corps en dernier */
    if (body == SP_NODE_INVALID) {
        fail_at(&ev, SP_ERR_INTERNAL, 0, 0, "bloc sans corps");
        return false;
    }
    if (param_count > 2) {
        /* défense : Array#each refuse déjà > 2 paramètres (CP-26) */
        fail_at(&ev, SP_ERR_ARITY, 0, 0,
                "acteur-bloc : 0, 1 ou 2 parametres max, %zu fourni(s)",
                param_count);
        return false;
    }
    /* liaison des paramètres depuis le message */
    if (param_count == 1) {
        params[0] = message;
    } else if (param_count == 2) {
        SpArray *marr = NULL;

        if (!sp_value_as_array(message, &marr) ||
            sp_array_length(marr) < 2) {
            fail_at(&ev, SP_ERR_ARITY, 0, 0,
                    "acteur-bloc a 2 parametres : message tableau "
                    "[element, index] attendu");
            return false;
        }
        for (i = 0; i < 2; i++) {
            if (sp_array_get(marr, (int64_t)i, &params[i]) !=
                SP_INDEX_OK) {
                fail_at(&ev, SP_ERR_INTERNAL, 0, 0,
                        "message acteur-bloc illisible (interne)");
                return false;
            }
        }
    }
    if (!sp_frame_new(arena, root, ev.principal, param_count + local_count,
                      &bframe)) {
        fail_at(&ev, SP_ERR_OUT_OF_MEMORY, 0, 0,
                "budget d'arene epuise (frame de bloc acteur)");
        return false;
    }
    for (i = 0; i < param_count; i++) {
        if (!sp_frame_set(bframe, i, params[i])) {
            fail_at(&ev, SP_ERR_INTERNAL, 0, 0,
                    "slot de parametre de bloc invalide");
            return false;
        }
    }
    ev.frame = bframe;
    ev.call_depth = 2;
    ev.depth++;
    ok = eval_block(&ev, body, &flow, &value);
    ev.depth--;
    ev.frame = root;
    ev.call_depth = 1;
    if (!ok) {
        return false;
    }
    if (flow != SP_FLOW_VALUE) {
        /* le resolver refuse return/break/next dans un bloc (CP-24) */
        fail_at(&ev, SP_ERR_INTERNAL, 0, 0,
                "flux de controle hors bloc (resolver)");
        return false;
    }
    return true; /* la valeur du bloc est ignorée par l'acteur */
}
