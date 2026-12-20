/* vm.c — cycle de vie de la VM, lecture de source, parsing de limites.
 * Les diagnostics vivent dans diag.c ; l'allocation dans arena.c.
 *
 * Lecture de source : deux chemins, un seul fopen.
 *  1. fichier régulier seekable : taille connue -> allocation unique ;
 *  2. flux non seekable : lecture par morceaux (arène), recopie finale.
 * Dans les deux cas : limite SP_MAX_SOURCE_BYTES, fclose sur tout chemin,
 * erreur de lecture = SP_ERR_USAGE, dépassement = SP_ERR_LIMIT.
 */
#include "vm.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "checked.h"
#include "gfx_internal.h"

#include "eval.h"

bool sp_vm_init(SpVm *vm, const SpVmOptions *opts, const char *source_path)
{
    if (vm == NULL) {
        return false;
    }
    memset(vm, 0, sizeof(*vm));
    if (opts != NULL) {
        vm->opts = *opts;
    } else {
        vm->opts.contracts = SP_CONTRACTS_ALL;
        vm->opts.heap_bytes = SP_DEFAULT_HEAP_BYTES;
        vm->opts.heap_max_bytes = SP_DEFAULT_HEAP_MAX_BYTES;
        vm->opts.actor_heap_bytes = 0;
        vm->opts.max_call_depth = SP_DEFAULT_MAX_CALL_DEPTH;
        vm->opts.max_steps = SP_DEFAULT_MAX_STEPS;
        vm->opts.dump_ast = false;
        vm->opts.io_reactor = false;
        vm->opts.threads = 1;
    }
    vm->opts.dump_ast = vm->opts.dump_ast != 0;
    vm->opts.io_reactor = vm->opts.io_reactor != 0;
    vm->opts.infer = vm->opts.infer != 0;
    if (vm->opts.heap_max_bytes == 0) {
        vm->opts.heap_max_bytes = vm->opts.heap_bytes;
    }
    if (vm->opts.threads == 0) {
        vm->opts.threads = 1;
    }
    if (vm->opts.heap_bytes == 0 || vm->opts.max_call_depth == 0) {
        return false;
    }
    if (!sp_arena_init(&vm->arena, vm->opts.heap_bytes)) {
        return false;
    }
    /* CP-64 : croissance automatique 64 Mo -> heap_max_bytes (256 Mo
     * par défaut) ; --heap-bytes=N fige le plafond (max == budget). */
    sp_arena_set_max(&vm->arena,
                     vm->opts.heap_max_bytes < vm->opts.heap_bytes
                         ? vm->opts.heap_bytes
                         : vm->opts.heap_max_bytes);
    vm->source_path = source_path;
    return true;
}

void sp_vm_destroy(SpVm *vm)
{
    if (vm == NULL || vm->destroyed) {
        return;
    }
    GFX_cleanup_arena(&vm->arena);
    sp_arena_destroy(&vm->arena); /* rend le source et tout le reste */
    memset(vm, 0, sizeof(*vm));
    vm->destroyed = true;
}

bool sp_vm_ok(const SpVm *vm)
{
    return vm != NULL && !vm->diag.has_error;
}

void sp_vm_set_error(SpVm *vm, SpErrorCode code, uint32_t line, uint32_t col,
                     const char *fmt, ...)
{
    va_list ap;

    if (vm == NULL) {
        return;
    }
    va_start(ap, fmt);
    sp_diag_set_v(&vm->diag, code, line, col, fmt, ap);
    va_end(ap);
}

/* Publie une source déjà allouée dans l'arène (aucune copie). */
static void set_source(SpVm *vm, char *src, size_t len)
{
    if (len == 0) {
        vm->source = NULL; /* fichier vide : accepté */
    } else {
        src[len] = '\0';
        vm->source = src;
    }
    vm->source_len = len;
    vm->source_loaded = true;
}

/* Chemin 1 : fichier seekable. READ_FALLBACK si la taille n'est pas
 * connaissable (pipe, périphérique) ; READ_FAIL si l'erreur est réelle. */
typedef enum {
    READ_OK,
    READ_FALLBACK,
    READ_FAIL
} SpReadOutcome;

static SpReadOutcome read_seekable(SpVm *vm, FILE *f)
{
    long size;
    size_t len;
    unsigned char *buf;
    size_t off = 0;

    if (fseek(f, 0, SEEK_END) != 0) {
        clearerr(f);
        return READ_FALLBACK;
    }
    size = ftell(f);
    if (size < 0) {
        clearerr(f);
        return READ_FALLBACK;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        clearerr(f);
        return READ_FALLBACK;
    }

    /* size est un long positif ; la limite tient dans un long partout. */
    if (size > (long)SP_MAX_SOURCE_BYTES) {
        sp_vm_set_error(vm, SP_ERR_LIMIT, 0, 0,
                        "source trop grand (limite %zu octets)",
                        SP_MAX_SOURCE_BYTES);
        return READ_FAIL;
    }
    len = (size_t)size;

    /* Un octet de plus pour la terminaison, alloué dans l'arène. */
    {
        size_t alloc_size;

        if (sp_checked_add_size(len, 1, &alloc_size) != SP_ARITH_OK) {
            sp_vm_set_error(vm, SP_ERR_LIMIT, 0, 0, "source trop grand");
            return READ_FAIL;
        }
        buf = sp_arena_alloc_array(&vm->arena, alloc_size,
                                   sizeof(unsigned char));
    }
    if (buf == NULL) {
        sp_vm_set_error(vm, SP_ERR_OUT_OF_MEMORY, 0, 0,
                        "budget d'arene epuise pendant la lecture");
        return READ_FAIL;
    }
    while (off < len) {
        size_t request = len - off;
        size_t got = fread(buf + off, 1, request, f);

        off += got;
        /* Lecture partielle (fin de fichier OU erreur) : on s'arrête
         * ici. Reprendre une lecture après un échec placerait le flux
         * en position indéterminée (C17 7.21.8.1) ; le test ci-dessous
         * distingue EOF et ferror. */
        if (got < request) {
            break;
        }
    }
    if (off < len || ferror(f)) {
        sp_vm_set_error(vm, SP_ERR_USAGE, 0, 0, "lecture impossible");
        return READ_FAIL;
    }
    /* Le fichier ne doit pas avoir grandi entre ftell et fread. */
    {
        unsigned char extra;

        if (fread(&extra, 1, 1, f) > 0) {
            sp_vm_set_error(vm, SP_ERR_USAGE, 0, 0,
                            "fichier modifie pendant la lecture");
            return READ_FAIL;
        }
        if (ferror(f)) {
            sp_vm_set_error(vm, SP_ERR_USAGE, 0, 0, "lecture impossible");
            return READ_FAIL;
        }
    }
    set_source(vm, (char *)buf, len);
    return READ_OK;
}

/* Chemin 2 : flux non seekable, lecture par morceaux. Chaque morceau et
 * les tableaux d'adresses/longueurs vivent dans l'arène (monotone). */
static bool read_stream(SpVm *vm, FILE *f)
{
    unsigned char **chunks = NULL;
    size_t *lens = NULL;
    size_t meta_cap = 0;
    size_t chunk_count = 0;
    size_t total = 0;
    size_t i;
    unsigned char *src;

    for (;;) {
        unsigned char buf[8192];
        size_t got = fread(buf, 1, sizeof(buf), f);

        if (got > 0) {
            unsigned char *chunk;

            if (total > SP_MAX_SOURCE_BYTES ||
                got > SP_MAX_SOURCE_BYTES - total) {
                sp_vm_set_error(vm, SP_ERR_LIMIT, 0, 0,
                                "source trop grand (limite %zu octets)",
                                SP_MAX_SOURCE_BYTES);
                return false;
            }
            if (chunk_count == meta_cap) {
                size_t new_cap;
                unsigned char **grown_chunks;
                size_t *grown_lens;

                if (meta_cap == 0) {
                    new_cap = 16;
                } else if (sp_checked_mul_size(meta_cap, 2, &new_cap) !=
                           SP_ARITH_OK) {
                    sp_vm_set_error(vm, SP_ERR_OUT_OF_MEMORY, 0, 0,
                                    "budget d'arene epuise");
                    return false;
                }
                grown_chunks = sp_arena_alloc_array(&vm->arena, new_cap,
                                                    sizeof(*grown_chunks));
                grown_lens = sp_arena_alloc_array(&vm->arena, new_cap,
                                                  sizeof(*grown_lens));
                if (grown_chunks == NULL || grown_lens == NULL) {
                    sp_vm_set_error(vm, SP_ERR_OUT_OF_MEMORY, 0, 0,
                                    "budget d'arene epuise");
                    return false;
                }
                if (chunks != NULL) {
                    memcpy(grown_chunks, chunks,
                           chunk_count * sizeof(*grown_chunks));
                    memcpy(grown_lens, lens,
                           chunk_count * sizeof(*grown_lens));
                }
                chunks = grown_chunks;
                lens = grown_lens;
                meta_cap = new_cap;
            }
            chunk = sp_arena_alloc_array(&vm->arena, got,
                                         sizeof(unsigned char));
            if (chunk == NULL) {
                sp_vm_set_error(vm, SP_ERR_OUT_OF_MEMORY, 0, 0,
                                "budget d'arene epuise pendant la lecture");
                return false;
            }
            memcpy(chunk, buf, got);
            chunks[chunk_count] = chunk;
            lens[chunk_count] = got;
            chunk_count++;
            total += got;
        }
        if (got < sizeof(buf)) {
            if (ferror(f)) {
                sp_vm_set_error(vm, SP_ERR_USAGE, 0, 0, "lecture impossible");
                return false;
            }
            break; /* EOF propre */
        }
    }

    if (total == 0) {
        set_source(vm, NULL, 0);
        return true;
    }
    {
        size_t alloc_size;

        if (sp_checked_add_size(total, 1, &alloc_size) != SP_ARITH_OK) {
            sp_vm_set_error(vm, SP_ERR_LIMIT, 0, 0, "source trop grand");
            return false;
        }
        src = sp_arena_alloc_array(&vm->arena, alloc_size,
                                   sizeof(unsigned char));
    }
    if (src == NULL) {
        sp_vm_set_error(vm, SP_ERR_OUT_OF_MEMORY, 0, 0,
                        "budget d'arene epuise pendant la lecture");
        return false;
    }
    {
        size_t off = 0;

        for (i = 0; i < chunk_count; i++) {
            memcpy(src + off, chunks[i], lens[i]);
            off += lens[i];
        }
    }
    set_source(vm, (char *)src, total);
    return true;
}

bool sp_vm_read_file(SpVm *vm, const char *path)
{
    FILE *f;
    bool ok;

    if (vm == NULL || path == NULL) {
        return false;
    }
    if (vm->source_loaded) {
        /* Un seul chargement par VM ; les relectures orphelineraient
         * l'ancienne source dans l'arène monotone. */
        sp_vm_set_error(vm, SP_ERR_INTERNAL, 0, 0,
                        "source deja chargee dans cette VM");
        return false;
    }
    f = fopen(path, "rb");
    if (f == NULL) {
        sp_vm_set_error(vm, SP_ERR_USAGE, 0, 0,
                        "fichier introuvable ou illisible");
        return false;
    }

    ok = false;
    {
        SpReadOutcome outcome = read_seekable(vm, f);

        if (outcome == READ_OK) {
            ok = true;
        } else if (outcome == READ_FALLBACK) {
            ok = read_stream(vm, f);
        }
    }
    if (fclose(f) != 0 && ok) {
        sp_vm_set_error(vm, SP_ERR_USAGE, 0, 0, "fermeture impossible");
        ok = false;
    }
    return ok;
}

/* CP-32 : source déjà en mémoire (compilateur embarqué) — copie dans
 * l'arène, même contrat qu'sp_vm_read_file (un seul chargement). */
bool sp_vm_read_source(SpVm *vm, const char *src)
{
    size_t len;
    char *buf;

    if (vm == NULL || src == NULL) {
        return false;
    }
    if (vm->source_loaded) {
        sp_vm_set_error(vm, SP_ERR_INTERNAL, 0, 0,
                        "source deja chargee dans cette VM");
        return false;
    }
    len = strlen(src);
    buf = sp_arena_alloc(&vm->arena, len + 1);
    if (buf == NULL) {
        sp_vm_set_error(vm, SP_ERR_OUT_OF_MEMORY, 0, 0,
                        "budget d'arene epuise (read_source)");
        return false;
    }
    memcpy(buf, src, len);
    set_source(vm, buf, len);
    return true;
}

bool sp_parse_size(const char *s, size_t *out)
{
    size_t value = 0;
    const char *p;

    if (s == NULL || out == NULL || s[0] == '\0') {
        return false;
    }
    for (p = s; *p != '\0'; p++) {
        size_t digit;
        if (*p < '0' || *p > '9') {
            return false;
        }
        digit = (size_t)(*p - '0');
        if (value > (SIZE_MAX - digit) / 10u) {
            return false; /* dépassement de SIZE_MAX */
        }
        value = value * 10u + digit;
    }
    *out = value;
    return true;
}

bool sp_vm_parse(SpVm *vm, SpAst *ast, SpNodeId *program_out)
{
    SpParser parser;

    if (vm == NULL || ast == NULL || program_out == NULL) {
        return false;
    }
    if (!vm->source_loaded) {
        sp_vm_set_error(vm, SP_ERR_INTERNAL, 0, 0,
                        "source non chargee (sp_vm_read_file)");
        return false;
    }
    /* fichier vide : source == NULL mais accepté (vm.h) ; le lexer
     * exige un pointeur non NULL, un littéral statique convient (len
     * 0 ne lit jamais un octet) */
    {
        static const char k_empty[] = "";
        const char *src = vm->source_len > 0 ? vm->source : k_empty;

        if (!sp_parser_init(&parser, src, vm->source_len, &vm->arena,
                            &vm->diag, ast)) {
            if (!vm->diag.has_error) {
                sp_vm_set_error(vm, SP_ERR_INTERNAL, 0, 0,
                                "initialisation du parser impossible");
            }
            return false;
        }
    }
    if (!sp_parser_run(&parser, program_out)) {
        return false;
    }
    return true;
}

bool sp_vm_resolve(SpVm *vm, SpAst *ast, SpNodeId node,
                   SpProgram *program)
{
    if (vm == NULL || ast == NULL || program == NULL) {
        return false;
    }
    /* CP-74 : require de premier niveau chargés (résolus en append)
     * AVANT le resolve du programme principal, pour que leurs classes
     * soient visibles ; le resolve principal se fait en append aussi. */
    memset(program, 0, sizeof(*program));
    if (!sp_intern_init(&program->names)) {
        sp_vm_set_error(vm, SP_ERR_INTERNAL, 0, 0, "intern init");
        return false;
    }
    if (!sp_require_scan_toplevel(&vm->arena, &vm->diag, ast, node,
                                 program)) {
        return false;
    }
    sp_resolve_set_infer(vm->opts.infer); /* CP-80 */
    return sp_resolve_into(&vm->arena, &vm->diag, ast, node, program);
}
/* CP-08 : exécution du programme résolu. */
bool sp_vm_run(SpVm *vm, SpAst *ast, SpNodeId program, SpProgram *prog)
{
    SpEvalLimits limits;

    if (vm == NULL || ast == NULL || prog == NULL) {
        return false;
    }
    if (program != prog->program_node) {
        sp_vm_set_error(vm, SP_ERR_INTERNAL, 0, 0,
                        "noeud programme incoherent");
        return false;
    }
    limits.max_steps = vm->opts.max_steps;
    limits.max_call_depth = vm->opts.max_call_depth;
    limits.contracts_disabled = vm->opts.contracts == SP_CONTRACTS_OFF;
    sp_eval_attach_actors(vm->actor_sys, vm->current_actor); /* CP-20 */
    return sp_eval_program(&vm->arena, &vm->diag, ast, prog, &limits);
}
