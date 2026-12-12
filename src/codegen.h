/* codegen.h — CP-38 : AST résolu -> bytecode stack-machine (CP-37).
 *
 * Le bytecode est un tableau plat de u32 : chaque instruction est un
 * opcode suivi de ses opérandes inline (constante, nom, slot, saut
 * relatif en u32). La sémantique est strictement celle de eval.c.
 */
#ifndef SP_CODEGEN_H
#define SP_CODEGEN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "ast.h"
#include "diag.h"
#include "resolve.h"

typedef enum {
    OP_PUSH_INT = 0,   /* u64 i64 */
    OP_PUSH_STR,       /* u32 const idx */
    OP_PUSH_NIL,
    OP_PUSH_TRUE,
    OP_PUSH_FALSE,
    OP_PUSH_SELF,
    OP_LOAD_LOCAL,     /* u32 slot */
    OP_STORE_LOCAL,    /* u32 slot */
    OP_LOAD_IVAR,      /* u32 name idx */
    OP_STORE_IVAR,     /* u32 name idx */
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD,
    OP_LT, OP_LE, OP_GT, OP_GE, OP_EQ, OP_NE,
    OP_NEG, OP_NOT,
    OP_JMP,            /* u32 delta (relatif, depuis l'opcode suivant) */
    OP_JMP_IF_FALSE,   /* u32 delta */
    OP_JMP_IF_TRUE,    /* u32 delta */
    OP_RETURN,         /* pop valeur */
    OP_BREAK,          /* u32 delta signé -> fin de boucle */
    OP_NEXT,           /* u32 delta signé -> début de boucle */
    OP_POP,
    OP_DUP,
    OP_DUP2,           /* duplique les 2 sommets (a[i] op= v) */
    OP_INDEX_SET,      /* recv idx value -> stocke, pousse value */
    OP_NEW,            /* u32 class idx, u32 argc */
    OP_SEND,           /* u32 name sym, u32 argc (récepteur dépilé avant args) */
    OP_SEND_BLOCK,     /* idem + bloc dépilé en dernier (Array#each) */
    OP_INDEX,
    OP_ARRAY_LIT,      /* u32 n */
    OP_BLOCK_LIT,      /* u32 block id (index de sous-programme) */
    OP_DEF_CLASS,      /* u32 name idx, u32 super idx (-1 = racine), u32 method range */
    OP_DEF_METHOD,     /* u32 class idx, u32 name idx, u32 param count, u32 local count, u32 body pc-range via sauts */
    OP_ACTOR_SPAWN,    /* u32 class name idx, u32 method name idx */
    OP_ACTOR_SEND,     /* u32 actor id */
    OP_ACTOR_RECEIVE,
    OP_ACTOR_DRAIN,
    OP_HALT,
    OP_PUSH_DEC,       /* CP-48 : u64 mantissa décimale (échelle 10^9) */
    OP_HASH_LIT,       /* CP-49 : u32 n paires (2n valeurs sur la pile) */
    OP_PUSH_FLOAT,     /* CP-60 : u64 bits du double IEEE 754 */
    /* CP-80 : opcodes spécialisés émis sous --infer quand les 2 opérandes
     * sont inférés INT (I64) ou DOUBLE (F64) ; le bcvm vérifie quand même
     * les tags à l'exécution et retombe sur l'opcode générique sinon. */
    OP_ADD_I64, OP_SUB_I64, OP_MUL_I64,
    OP_LT_I64, OP_LE_I64, OP_GT_I64, OP_GE_I64, OP_EQ_I64,
    OP_ADD_F64, OP_SUB_F64, OP_MUL_F64,
    OP_KIND_COUNT
} SpOp;

typedef struct SpBytecode {
    uint32_t *code;        /* arène */
    size_t code_len;
    size_t code_cap;
    int64_t *ints;         /* pool d'entiers, arène */
    size_t int_count, int_cap;
    uint32_t *str_const;   /* pool de chaînes -> index dans names, arène */
    size_t str_count, str_cap;
    uint32_t *names;       /* pool de noms (offsets dans name_bytes) */
    size_t name_count, name_cap;
    char *name_bytes;      /* arène */
    size_t name_bytes_len, name_bytes_cap;
    uint32_t *lines;       /* table debug : une entrée par instruction */
    uint32_t *cols;
    size_t dbg_len, dbg_cap;
    uint32_t *method_pc;   /* par méthode de prog->methods : pc du corps */
    size_t method_pc_count;
    uint32_t *block_pcs;   /* CP-43 : pc des corps de blocs */
    uint32_t *block_params;/* CP-43 : paramètres de chaque bloc */
    uint32_t *block_locals;/* CP-43 : locales de chaque bloc */
    size_t block_count, block_cap;
} SpBytecode;

/* Traduit le programme résolu en bytecode. false -> diagnostic.
 * CP-80 : infer=true -> opcodes spécialisés I64/F64 quand les opérandes
 * sont inférés (slot_types de SpMethodInfo). */
bool sp_codegen_emit(SpArena *arena, SpDiag *diag, SpAst *ast,
                     SpNodeId program, SpProgram *prog, SpBytecode *out,
                     bool infer);

#endif
