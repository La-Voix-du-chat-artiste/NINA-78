/* embed.c — CP-32 : pipeline d'exécution partagé CLI / compilateur.
 *
 * Le CLI (main.c) lit le fichier et appelle sp_run_source() ; les
 * exécutables générés par `NINA-78 compile` embarquent la source dans
 * un tableau C et appellent la même fonction. Un seul pipeline, donc
 * aucune divergence de comportement entre `NINA-78 app.rb` et
 * l'exécutable compilé.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "actor.h"
#include "aot.h"
#include "bcvm.h"
#include "codegen.h"
#include "embed.h"
#include "native_arm64.h"
#include "scheduler.h"

int sp_run_source(const char *source, const char *name,
                  const SpVmOptions *opts, bool dump_ast)
{
    return sp_run_source_mode(source, name, opts, dump_ast, false);
}

/* CP-79 : idem + enregistre la table AOT avant le run (DISCOVERY §48). */
int sp_run_source_aot(const char *source, const char *name,
                       const SpVmOptions *opts, bool dump_ast,
                       const SpAotMethod *aot_table, size_t aot_count)
{
    sp_aot_register(aot_table, aot_count);
    return sp_run_source_mode(source, name, opts, dump_ast, false);
}

int sp_run_source_mode(const char *source, const char *name,
                       const SpVmOptions *opts, bool dump_ast,
                       bool bytecode)
{
    return sp_run_source_native(source, name, opts, dump_ast, bytecode,
                                false);
}

static bool program_has_contracts(const SpProgram *prog)
{
    size_t i;

    if (prog == NULL) {
        return false;
    }
    if (prog->invariant_count > 0) {
        return true;
    }
    for (i = 0; i < prog->method_count; i++) {
        const SpMethodInfo *mi = &prog->methods[i];
        const SpAst *mast = mi->ast;
        const SpAstNode *mn;
        SpNodeId c;

        if (mast == NULL) {
            return true; /* conservative: never weaken an unknown contract */
        }
        mn = sp_ast_get((SpAst *)mast, mi->node);
        if (mn == NULL) {
            return true;
        }
        for (c = mn->first_child; c != SP_NODE_INVALID;
             c = sp_ast_get((SpAst *)mast, c)->next_sibling) {
            const SpAstNode *cn = sp_ast_get((SpAst *)mast, c);

            if (cn != NULL && cn->kind == SP_NODE_CONTRACT &&
                (cn->op == (uint32_t)SP_TOK_KW_REQUIRE ||
                 cn->op == (uint32_t)SP_TOK_KW_ENSURE)) {
                return true;
            }
        }
    }
    return false;
}

int sp_run_source_native(const char *source, const char *name,
                         const SpVmOptions *opts, bool dump_ast,
                         bool bytecode, bool native_arm64)
{
    SpVm vm;
    SpProgram prog_table;
    SpActorSystem actor_sys;
    SpAst ast;
    SpNodeId program = SP_NODE_INVALID;
    SpErrorCode code;

    if (!sp_vm_init(&vm, opts, name)) {
        fprintf(stderr, "%s: SP_ERR_INTERNAL: initialisation VM impossible\n",
                name);
        return sp_exit_code(SP_ERR_INTERNAL);
    }
    if (!sp_actor_system_init(&actor_sys, &vm)) {
        fprintf(stderr, "%s: SP_ERR_INTERNAL: initialisation acteurs impossible\n",
                name);
        sp_vm_destroy(&vm);
        return sp_exit_code(SP_ERR_INTERNAL);
    }
    vm.actor_sys = &actor_sys;

    if (!sp_vm_read_source(&vm, source)) {
        code = vm.diag.code;
        sp_diag_print(stderr, name, &vm.diag);
        sp_actor_system_destroy(&actor_sys);
        sp_vm_destroy(&vm);
        return sp_exit_code(code);
    }
    if (!sp_ast_init(&ast, &vm.arena)) {
        sp_vm_set_error(&vm, SP_ERR_INTERNAL, 0, 0,
                        "initialisation de l'AST impossible");
        sp_diag_print(stderr, name, &vm.diag);
        sp_actor_system_destroy(&actor_sys);
        sp_vm_destroy(&vm);
        return sp_exit_code(SP_ERR_INTERNAL);
    }
    if (!sp_vm_parse(&vm, &ast, &program) ||
        !sp_vm_resolve(&vm, &ast, program, &prog_table)) {
        code = vm.diag.code;
        sp_diag_print(stderr, name, &vm.diag);
        sp_actor_system_destroy(&actor_sys);
        sp_vm_destroy(&vm);
        return sp_exit_code(code);
    }
    /* CP-51 : AST + programme partagés read-only avec tous les acteurs
     * (DISCOVERY.md §25) — l'éval ne mutate jamais l'AST après resolve. */
    actor_sys.shared_ast = &ast;
    actor_sys.shared_prog = &prog_table;
    /* CP-51 : les chaînes littérales sont internées dans l'arène du
     * superviseur, partagée read-only par toutes les VMs d'acteurs. */
    prog_table.lit_arena = &vm.arena;
    prog_table.lit_arena_ready = true;
    if (dump_ast) {
        sp_ast_dump(&ast, stdout, SP_MAX_NODES);
        sp_actor_system_destroy(&actor_sys);
        sp_vm_destroy(&vm);
        return sp_exit_code(SP_ERR_NONE);
    }
    /* Bytecode historically omitted method/class contracts. Never silently
     * execute that weaker semantics: use the checked AST evaluator when a
     * contract-bearing program is requested with contracts enabled. */
    if (bytecode &&
        !(opts->contracts != SP_CONTRACTS_OFF &&
          program_has_contracts(&prog_table))) {
        /* CP-38/39 : codegen + VM bytecode (hors acteurs, LIM-047) */
        SpBytecode bc;
        SpEvalLimits lim;
        bool ok;

        if (!sp_codegen_emit(&vm.arena, &vm.diag, &ast, program,
                             &prog_table, &bc, opts->infer)) {
            code = vm.diag.code;
            (void)fflush(stdout);
            sp_diag_print(stderr, name, &vm.diag);
            sp_actor_system_destroy(&actor_sys);
            sp_vm_destroy(&vm);
            return sp_exit_code(code);
        }
        lim.max_steps = opts->max_steps;
        lim.max_call_depth = opts->max_call_depth;
        lim.contracts_disabled = opts->contracts == SP_CONTRACTS_OFF;
        if (native_arm64) {
            /* CP-68 : tentative native aarch64 ; 1 = sous-ensemble
             * insuffisant, 2 = fallback demandé -> VM bytecode. */
            int nrc = sp_native_arm64_run(&vm.arena, &vm.diag, &bc,
                                          &prog_table, lim.max_steps);
            if (nrc == 0) {
                ok = true;
            } else {
                ok = sp_bc_run_ex(&vm.arena, &vm.diag, &bc, &prog_table,
                                  &lim, &actor_sys);
            }
        } else {
            ok = sp_bc_run_ex(&vm.arena, &vm.diag, &bc, &prog_table, &lim,
                              &actor_sys); /* CP-43 : acteurs en bytecode */
        }
        if (!ok) {
            code = vm.diag.code;
            (void)fflush(stdout);
            sp_diag_print(stderr, name, &vm.diag);
            sp_actor_system_destroy(&actor_sys);
            sp_vm_destroy(&vm);
            return sp_exit_code(code);
        }
        /* CP-43 : drain du scheduler coopératif (comme le mode AST) */
        if (sp_registry_count(&actor_sys.reg) > 0) {
            SpSchedStatus sched = sp_scheduler_run(&actor_sys, sp_actor_step);

            (void)fflush(stdout);
            if (sched == SP_SCHED_CRASH) {
                sp_diag_print(stderr, name, &actor_sys.first_crash_diag);
                sp_actor_system_destroy(&actor_sys);
                sp_vm_destroy(&vm);
                return sp_exit_code(actor_sys.first_crash);
            }
            if (sched == SP_SCHED_LIMIT) {
                sp_vm_set_error(&vm, SP_ERR_LIMIT, 0, 0,
                                "acteur bloque ou tours max du scheduler "
                                "atteints");
                sp_diag_print(stderr, name, &vm.diag);
                sp_actor_system_destroy(&actor_sys);
                sp_vm_destroy(&vm);
                return sp_exit_code(SP_ERR_LIMIT);
            }
        }
        if (fflush(stdout) != 0) {
            sp_vm_set_error(&vm, SP_ERR_IO, 0, 0,
                            "erreur d'ecriture sur la sortie du programme");
            sp_diag_print(stderr, name, &vm.diag);
            sp_actor_system_destroy(&actor_sys);
            sp_vm_destroy(&vm);
            return sp_exit_code(SP_ERR_IO);
        }
        sp_actor_system_destroy(&actor_sys);
        sp_vm_destroy(&vm);
        return sp_exit_code(SP_ERR_NONE);
    }
    if (!sp_vm_run(&vm, &ast, program, &prog_table)) {
        code = vm.diag.code;
        (void)fflush(stdout);
        sp_diag_print(stderr, name, &vm.diag);
        sp_actor_system_destroy(&actor_sys);
        sp_vm_destroy(&vm);
        return sp_exit_code(code);
    }
    if (fflush(stdout) != 0) {
        sp_vm_set_error(&vm, SP_ERR_IO, 0, 0,
                        "erreur d'ecriture sur la sortie du programme");
        sp_diag_print(stderr, name, &vm.diag);
        sp_actor_system_destroy(&actor_sys);
        sp_vm_destroy(&vm);
        return sp_exit_code(SP_ERR_IO);
    }
    if (sp_registry_count(&actor_sys.reg) > 0) {
        SpSchedStatus sched = sp_scheduler_run(&actor_sys, sp_actor_step);

        (void)fflush(stdout);
        if (sched == SP_SCHED_CRASH) {
            sp_diag_print(stderr, name, &actor_sys.first_crash_diag);
            sp_actor_system_destroy(&actor_sys);
            sp_vm_destroy(&vm);
            return sp_exit_code(actor_sys.first_crash);
        }
        if (sched == SP_SCHED_LIMIT) {
            sp_vm_set_error(&vm, SP_ERR_LIMIT, 0, 0,
                            "acteur bloque ou tours max du scheduler atteints");
            sp_diag_print(stderr, name, &vm.diag);
            sp_actor_system_destroy(&actor_sys);
            sp_vm_destroy(&vm);
            return sp_exit_code(SP_ERR_LIMIT);
        }
    }

    sp_actor_system_destroy(&actor_sys);
    sp_vm_destroy(&vm);
    return sp_exit_code(SP_ERR_NONE);
}
