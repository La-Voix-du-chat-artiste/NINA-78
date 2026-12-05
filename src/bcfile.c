/* bcfile.c — CP-40 : sérialisation .nbc (voir bcfile.h). */
#include <stdio.h>
#include <string.h>

#include "bcfile.h"

static bool w_u32(FILE *f, uint32_t v)
{
    return fwrite(&v, sizeof(v), 1, f) == 1;
}

static bool w_bytes(FILE *f, const void *p, size_t n)
{
    return n == 0 || fwrite(p, 1, n, f) == n;
}

static bool r_u32(FILE *f, uint32_t *v)
{
    return fread(v, sizeof(*v), 1, f) == 1;
}

static bool r_bytes(FILE *f, void *p, size_t n)
{
    return n == 0 || fread(p, 1, n, f) == n;
}

bool sp_bc_save(const char *path, const SpBytecode *bc,
                const SpProgram *prog, SpDiag *diag)
{
    FILE *f = fopen(path, "wb");
    size_t i;

    if (f == NULL) {
        sp_diag_set(diag, SP_ERR_IO, 0, 0, "ecriture .nbc impossible");
        return false;
    }
    bool ok = w_bytes(f, "NBC1", 4) && w_u32(f, 1);
    /* noms */
    ok = ok && w_u32(f, (uint32_t)prog->names.count);
    for (i = 0; ok && i < prog->names.count; i++) {
        ok = w_u32(f, (uint32_t)prog->names.entries[i].len) &&
             w_bytes(f, prog->names.entries[i].bytes,
                     prog->names.entries[i].len);
    }
    /* classes */
    ok = ok && w_u32(f, (uint32_t)prog->class_count);
    for (i = 0; ok && i < prog->class_count; i++) {
        const SpClassInfo *ci = &prog->classes[i];

        ok = w_u32(f, ci->name) && w_u32(f, (uint32_t)ci->super) &&
             w_u32(f, (uint32_t)ci->method_first) &&
             w_u32(f, (uint32_t)ci->method_count) &&
             w_u32(f, (uint32_t)ci->invariant_first) &&
             w_u32(f, (uint32_t)ci->invariant_count);
    }
    /* méthodes */
    ok = ok && w_u32(f, (uint32_t)prog->method_count);
    for (i = 0; ok && i < prog->method_count; i++) {
        const SpMethodInfo *mi = &prog->methods[i];

        ok = w_u32(f, mi->name) && w_u32(f, (uint32_t)mi->owner) &&
             w_u32(f, (uint32_t)mi->param_count) &&
             w_u32(f, (uint32_t)mi->local_count);
    }
    ok = ok && w_u32(f, (uint32_t)prog->top_local_count);
    /* code */
    ok = ok && w_u32(f, (uint32_t)bc->code_len) &&
         w_bytes(f, bc->code, bc->code_len * sizeof(uint32_t));
    /* constantes chaînes (symboles) */
    ok = ok && w_u32(f, (uint32_t)bc->str_count) &&
         w_bytes(f, bc->str_const, bc->str_count * sizeof(uint32_t));
    /* method_pc */
    ok = ok && w_u32(f, (uint32_t)bc->method_pc_count) &&
         w_bytes(f, bc->method_pc, bc->method_pc_count * sizeof(uint32_t));
    /* blocs (CP-43) */
    ok = ok && w_u32(f, (uint32_t)bc->block_count) &&
         w_bytes(f, bc->block_pcs, bc->block_count * sizeof(uint32_t)) &&
         w_bytes(f, bc->block_params, bc->block_count * sizeof(uint32_t)) &&
         w_bytes(f, bc->block_locals, bc->block_count * sizeof(uint32_t));
    /* debug */
    ok = ok && w_u32(f, (uint32_t)bc->dbg_len) &&
         w_bytes(f, bc->lines, bc->dbg_len * sizeof(uint32_t)) &&
         w_bytes(f, bc->cols, bc->dbg_len * sizeof(uint32_t));
    if (fclose(f) != 0) {
        ok = false;
    }
    if (!ok) {
        sp_diag_set(diag, SP_ERR_IO, 0, 0, "ecriture .nbc incomplete");
    }
    return ok;
}

bool sp_bc_load(SpArena *arena, const char *path, SpBytecode *bc,
                SpProgram *prog, SpDiag *diag)
{
    FILE *f = fopen(path, "rb");
    char magic[4];
    uint32_t ver, n, i;

    memset(bc, 0, sizeof(*bc));
    memset(prog, 0, sizeof(*prog));
    if (f == NULL) {
        sp_diag_set(diag, SP_ERR_IO, 0, 0, "lecture .nbc impossible");
        return false;
    }
    bool ok = r_bytes(f, magic, 4) && memcmp(magic, "NBC1", 4) == 0 &&
              r_u32(f, &ver) && ver == 1;
    if (!ok) {
        sp_diag_set(diag, SP_ERR_IO, 0, 0, "format .nbc invalide");
        (void)fclose(f);
        return false;
    }
    /* noms */
    ok = r_u32(f, &n);
    sp_intern_init(&prog->names);
    for (i = 0; ok && i < n; i++) {
        uint32_t len;
        char *buf;

        ok = r_u32(f, &len);
        buf = sp_arena_alloc(arena, len + 1);
        ok = ok && buf != NULL && r_bytes(f, buf, len);
        if (ok) {
            uint32_t sym;

            ok = sp_intern(&prog->names, arena, buf, len, &sym) &&
                 sym == i;
        }
    }
    /* classes */
    ok = ok && r_u32(f, &n);
    prog->class_count = n;
    prog->classes = sp_arena_alloc(arena, (n ? n : 1) * sizeof(SpClassInfo));
    ok = ok && prog->classes != NULL;
    for (i = 0; ok && i < n; i++) {
        SpClassInfo *ci = &prog->classes[i];
        uint32_t v[6];

        ok = r_bytes(f, v, sizeof(v));
        if (ok) {
            ci->name = v[0];
            ci->super = (int32_t)v[1];
            ci->method_first = v[2];
            ci->method_count = v[3];
            ci->invariant_first = v[4];
            ci->invariant_count = v[5];
            ci->node = SP_NODE_INVALID; /* pas d'AST en mode bytecode */
        }
    }
    /* méthodes */
    ok = ok && r_u32(f, &n);
    prog->method_count = n;
    prog->methods = sp_arena_alloc(arena, (n ? n : 1) * sizeof(SpMethodInfo));
    ok = ok && prog->methods != NULL;
    for (i = 0; ok && i < n; i++) {
        SpMethodInfo *mi = &prog->methods[i];
        uint32_t v[4];

        ok = r_bytes(f, v, sizeof(v));
        if (ok) {
            mi->name = v[0];
            mi->owner = (int32_t)v[1];
            mi->param_count = v[2];
            mi->local_count = v[3];
            mi->node = SP_NODE_INVALID;
        }
    }
    ok = ok && r_u32(f, &n);
    prog->top_local_count = n;
    /* code */
    ok = ok && r_u32(f, &n);
    bc->code_len = n;
    bc->code_cap = n;
    bc->code = sp_arena_alloc(arena, (n ? n : 1) * sizeof(uint32_t));
    ok = ok && bc->code != NULL && r_bytes(f, bc->code, n * sizeof(uint32_t));
    /* str consts */
    ok = ok && r_u32(f, &n);
    bc->str_count = n;
    bc->str_cap = n;
    bc->str_const = sp_arena_alloc(arena, (n ? n : 1) * sizeof(uint32_t));
    ok = ok && bc->str_const != NULL &&
         r_bytes(f, bc->str_const, n * sizeof(uint32_t));
    /* method_pc */
    ok = ok && r_u32(f, &n);
    bc->method_pc_count = n;
    bc->method_pc = sp_arena_alloc(arena, (n ? n : 1) * sizeof(uint32_t));
    ok = ok && bc->method_pc != NULL &&
         r_bytes(f, bc->method_pc, n * sizeof(uint32_t));
    /* blocs (CP-43) */
    ok = ok && r_u32(f, &n);
    bc->block_count = n;
    bc->block_cap = n;
    bc->block_pcs = sp_arena_alloc(arena, (n ? n : 1) * sizeof(uint32_t));
    bc->block_params = sp_arena_alloc(arena, (n ? n : 1) * sizeof(uint32_t));
    bc->block_locals = sp_arena_alloc(arena, (n ? n : 1) * sizeof(uint32_t));
    ok = ok && bc->block_pcs != NULL && bc->block_params != NULL &&
         bc->block_locals != NULL &&
         r_bytes(f, bc->block_pcs, n * sizeof(uint32_t)) &&
         r_bytes(f, bc->block_params, n * sizeof(uint32_t)) &&
         r_bytes(f, bc->block_locals, n * sizeof(uint32_t));
    /* debug */
    ok = ok && r_u32(f, &n);
    bc->dbg_len = n;
    bc->dbg_cap = n;
    bc->lines = sp_arena_alloc(arena, (n ? n : 1) * sizeof(uint32_t));
    bc->cols = sp_arena_alloc(arena, (n ? n : 1) * sizeof(uint32_t));
    ok = ok && bc->lines != NULL && bc->cols != NULL &&
         r_bytes(f, bc->lines, n * sizeof(uint32_t)) &&
         r_bytes(f, bc->cols, n * sizeof(uint32_t));
    (void)fclose(f);
    if (!ok) {
        sp_diag_set(diag, SP_ERR_IO, 0, 0, "lecture .nbc incomplete");
    }
    return ok;
}
