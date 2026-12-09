/* ast.c — table de noeuds AST (CP-06). Voir ast.h pour les règles. */
#include <string.h>

#include "ast.h"
#include "lexer.h" /* sp_token_kind_name pour les dumps */

bool sp_ast_init(SpAst *ast, SpArena *arena)
{
    if (ast == NULL) {
        return false;
    }
    memset(ast, 0, sizeof(*ast));
    ast->arena = arena;
    return true;
}

SpAstNode *sp_ast_get(SpAst *ast, SpNodeId id)
{
    SpAstBlock *block;
    size_t block_index;
    size_t slot;

    if (ast == NULL || id == SP_NODE_INVALID || id >= SP_MAX_NODES) {
        return NULL;
    }
    block_index = (size_t)id / SP_AST_BLOCK_NODES;
    block = ast->blocks[block_index];
    if (block == NULL) {
        return NULL;
    }
    slot = (size_t)id % SP_AST_BLOCK_NODES;
    return &block->nodes[slot];
}

SpNodeId sp_ast_new(SpAst *ast, SpNodeKind kind, uint32_t line,
                    uint32_t col, size_t offset)
{
    SpAstBlock *block;
    SpAstNode *n;
    size_t block_index;
    size_t slot;
    SpNodeId id;

    if (ast == NULL || ast->arena == NULL ||
        ast->node_count >= SP_MAX_NODES) {
        return SP_NODE_INVALID;
    }
    id = (SpNodeId)ast->node_count;
    block_index = ast->node_count / SP_AST_BLOCK_NODES;
    block = ast->blocks[block_index];
    if (block == NULL) {
        block = sp_arena_alloc(ast->arena, sizeof(SpAstBlock));
        if (block == NULL) {
            return SP_NODE_INVALID;
        }
        ast->blocks[block_index] = block;
    }
    ast->node_count++;
    slot = (size_t)id % SP_AST_BLOCK_NODES;
    n = &block->nodes[slot];
    memset(n, 0, sizeof(*n));
    n->kind = kind;
    n->line = line;
    n->col = col;
    /* Le source est plafonné à SP_MAX_SOURCE_BYTES (16 MiB) : la
     * troncature ci-dessous ne peut pas perdre d'information. */
    n->offset = (uint32_t)offset;
    n->first_child = SP_NODE_INVALID;
    n->last_child = SP_NODE_INVALID;
    n->next_sibling = SP_NODE_INVALID;
    n->block = SP_NODE_INVALID; /* CP-23 : pas de bloc attaché */
    return id;
}

void sp_ast_set_len(SpAst *ast, SpNodeId id, size_t len)
{
    SpAstNode *n = sp_ast_get(ast, id);

    if (n != NULL) {
        n->len = (len > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)len;
    }
}

void sp_ast_set_text(SpAst *ast, SpNodeId id, const char *bytes,
                     size_t len)
{
    SpAstNode *n = sp_ast_get(ast, id);

    if (n != NULL) {
        n->text = bytes;
        n->text_len = (uint32_t)len;
    }
}

bool sp_ast_add_child(SpAst *ast, SpNodeId parent, SpNodeId child)
{
    SpAstNode *p = sp_ast_get(ast, parent);
    SpAstNode *c = sp_ast_get(ast, child);

    if (p == NULL || c == NULL) {
        return false;
    }
    c->next_sibling = SP_NODE_INVALID;
    if (p->first_child == SP_NODE_INVALID) {
        p->first_child = child;
    } else {
        SpAstNode *last = sp_ast_get(ast, p->last_child);

        if (last == NULL) {
            return false;
        }
        last->next_sibling = child;
    }
    p->last_child = child;
    return true;
}

SpNodeId sp_ast_child(const SpAst *ast, const SpAstNode *n, size_t i)
{
    SpNodeId id;
    size_t k;

    if (ast == NULL || n == NULL) {
        return SP_NODE_INVALID;
    }
    id = n->first_child;
    for (k = 0; k < i && id != SP_NODE_INVALID; k++) {
        const SpAstNode *c = sp_ast_get((SpAst *)ast, id);

        if (c == NULL) {
            return SP_NODE_INVALID;
        }
        id = c->next_sibling;
    }
    return id;
}

size_t sp_ast_node_count(const SpAst *ast)
{
    return (ast != NULL) ? ast->node_count : 0;
}

const char *sp_node_kind_name(SpNodeKind kind)
{
    switch (kind) {
    case SP_NODE_PROGRAM:     return "program";
    case SP_NODE_CLASS_DEF:   return "class_def";
    case SP_NODE_METHOD_DEF:  return "method_def";
    case SP_NODE_PARAM:       return "param";
    case SP_NODE_CONTRACT:    return "contract";
    case SP_NODE_BLOCK:       return "block";
    case SP_NODE_IF:          return "if";
    case SP_NODE_WHILE:       return "while";
    case SP_NODE_RETURN:      return "return";
    case SP_NODE_BREAK:       return "break";
    case SP_NODE_NEXT:        return "next";
    case SP_NODE_EXPR_STMT:   return "expr_stmt";
    case SP_NODE_INT_LIT:     return "int_lit";
    case SP_NODE_DEC_LIT:     return "dec_lit"; /* CP-48 */
    case SP_NODE_FLOAT_LIT:   return "float_lit"; /* CP-60 */
    case SP_NODE_STR_LIT:     return "str_lit";
    case SP_NODE_NIL_LIT:     return "nil";
    case SP_NODE_TRUE_LIT:    return "true";
    case SP_NODE_FALSE_LIT:   return "false";
    case SP_NODE_SELF:        return "self";
    case SP_NODE_RESULT:      return "result";
    case SP_NODE_OLD:         return "old";
    case SP_NODE_IVAR_REF:    return "ivar_ref";
    case SP_NODE_CLASS_REF:   return "class_ref";
    case SP_NODE_NAME:        return "name";
    case SP_NODE_CALL:        return "call";
    case SP_NODE_METHOD_CALL: return "method_call";
    case SP_NODE_INDEX:       return "index";
    case SP_NODE_ARRAY_LIT:   return "array_lit";
    case SP_NODE_HASH_LIT:    return "hash_lit"; /* CP-49 */
    case SP_NODE_UNARY:       return "unary";
    case SP_NODE_BINARY:      return "binary";
    case SP_NODE_ASSIGN:      return "assign";
    case SP_NODE_OP_ASSIGN:   return "op_assign";
    case SP_NODE_BLOCK_LIT:   return "block_lit";
    default:                  return "?";
    }
}

/* --- Dump borné --------------------------------------------------- */

static size_t g_dump_lines;

static void dump_pad(FILE *out, size_t depth)
{
    size_t i;

    for (i = 0; i < depth; i++) {
        fputs("  ", out);
    }
}

static void dump_text(FILE *out, const char *bytes, size_t len)
{
    size_t i;

    fputc('"', out);
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)bytes[i];

        if (c == '\n') {
            fputs("\\n", out);
        } else if (c == '\t') {
            fputs("\\t", out);
        } else if (c == '\\') {
            fputs("\\\\", out);
        } else if (c == '"') {
            fputs("\\\"", out);
        } else if (c < 0x20 || c > 0x7E) {
            fprintf(out, "\\x%02X", c);
        } else {
            fputc((char)c, out);
        }
    }
    fputc('"', out);
}

static void dump_node(const SpAst *ast, SpNodeId id, size_t depth,
                      size_t max_lines, FILE *out)
{
    const SpAstNode *n;
    SpNodeId child;

    if (id == SP_NODE_INVALID || depth > SP_MAX_SYNTAX_DEPTH ||
        g_dump_lines >= max_lines) {
        return;
    }
    n = sp_ast_get((SpAst *)ast, id);
    if (n == NULL) {
        return;
    }
    dump_pad(out, depth);
    fprintf(out, "%s", sp_node_kind_name(n->kind));
    switch (n->kind) {
    case SP_NODE_CLASS_DEF:
    case SP_NODE_METHOD_DEF:
    case SP_NODE_PARAM:
    case SP_NODE_IVAR_REF:
    case SP_NODE_CLASS_REF:
    case SP_NODE_NAME:
    case SP_NODE_CALL:
    case SP_NODE_METHOD_CALL:
        if (n->text != NULL) {
            fprintf(out, " %.*s", (int)n->text_len, n->text);
        }
        break;
    case SP_NODE_CONTRACT:
        fprintf(out, " %s", sp_token_kind_name((SpTokenKind)n->op));
        if (n->text != NULL) {
            fprintf(out, " %.*s", (int)n->text_len, n->text);
        }
        break;
    case SP_NODE_INT_LIT:
        fprintf(out, " %lld", (long long)n->ival);
        break;
    case SP_NODE_DEC_LIT: /* CP-48 */
        fprintf(out, " %lld(dec)", (long long)n->ival);
        break;
    case SP_NODE_FLOAT_LIT: /* CP-60 */
        fprintf(out, " %.17g(f)", n->fval);
        break;
    case SP_NODE_STR_LIT:
        fputs(" ", out);
        dump_text(out, n->text, n->text_len);
        break;
    case SP_NODE_UNARY:
    case SP_NODE_BINARY:
    case SP_NODE_ASSIGN:
    case SP_NODE_OP_ASSIGN:
        fprintf(out, " %s", sp_token_kind_name((SpTokenKind)n->op));
        break;
    default:
        break;
    }
    fprintf(out, "  @%u:%u\n", n->line, n->col);
    g_dump_lines++;
    child = n->first_child;
    while (child != SP_NODE_INVALID) {
        const SpAstNode *cn;

        dump_node(ast, child, depth + 1, max_lines, out);
        if (g_dump_lines >= max_lines) {
            break;
        }
        cn = sp_ast_get((SpAst *)ast, child);
        if (cn == NULL) {
            break; /* table incohérente : jamais de déréférencement */
        }
        child = cn->next_sibling;
    }
    /* CP-23 : bloc attaché à un appel, dumpé après les enfants. */
    if (n->block != SP_NODE_INVALID && g_dump_lines < max_lines) {
        dump_node(ast, n->block, depth + 1, max_lines, out);
    }
}

size_t sp_ast_dump(const SpAst *ast, FILE *out, size_t max_lines)
{
    g_dump_lines = 0;
    if (ast == NULL || out == NULL) {
        return 0;
    }
    if (ast->node_count > 0) {
        dump_node(ast, 0, 0, max_lines, out);
    }
    return g_dump_lines;
}
