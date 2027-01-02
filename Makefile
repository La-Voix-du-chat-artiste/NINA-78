# Makefile — NINA-78
# Cibles : all, test, test-asan, fuzz, clean.
# `make test` ne dépend ni de Python ni de CRuby.

CC        ?= cc
CSTD      ?= -std=c17
CFLAGS    ?= -O2 -g -flto   # CP-34 : LTO inline les appels cross-TU
                            # du marcheur d'AST (sp_ast_get, sp_frame_get) :
                            # boucle 100k 11 ms -> 8 ms
WARN      := -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror \
             -Wstrict-prototypes -Wmissing-prototypes
SANFLAGS  := -fsanitize=address,undefined -fno-omit-frame-pointer

BUILD     ?= build
LIB       := $(BUILD)/libNINA-78.a
BIN       := $(BUILD)/NINA-78

# CP-81 : backend LLVM optionnel (make NINA78_LLVM=1). Sans la variable,
# src/llvmaot.c n'est pas compilé et `compile --llvm` renvoie une erreur.
LLVM_CONFIG ?= /opt/homebrew/opt/llvm/bin/llvm-config
ifeq ($(NINA78_LLVM),1)
LLVM_SRC     := src/llvmaot.c
LLVM_CFLAGS  := $(shell $(LLVM_CONFIG) --cflags | sed 's/-std=[^ ]*//') -DSP_HAVE_LLVM=1
LLVM_LDFLAGS := $(shell $(LLVM_CONFIG) --ldflags --libs --system-libs)
else
LLVM_SRC     :=
LLVM_CFLAGS  :=
LLVM_LDFLAGS :=
endif

# CP-82 : TLS optionnel (OpenSSL systeme). Sans NINA78_TLS=1, src/tls.c
# est compile en stubs et le binaire reste autonome.
ifeq ($(NINA78_TLS),1)
TLS_CFLAGS  := $(shell pkg-config --cflags openssl 2>/dev/null) -DSP_HAVE_TLS=1
TLS_LDFLAGS := $(shell pkg-config --libs openssl 2>/dev/null || echo -lssl -lcrypto)
else
TLS_CFLAGS  :=
TLS_LDFLAGS :=
endif

# Optional native macOS backend. The default build remains headless and does
# not compile or link AppKit. Use a separate BUILD directory for native runs.
ifeq ($(NINA78_GFX_MACOS),1)
GFX_MACOS_SRC     := src/gfx_macos.m
GFX_MACOS_CFLAGS  := -DSP_HAVE_GFX_MACOS=1
GFX_MACOS_LDFLAGS := -framework AppKit -framework Foundation -framework CoreGraphics
else
GFX_MACOS_SRC     :=
GFX_MACOS_CFLAGS  :=
GFX_MACOS_LDFLAGS :=
endif

# Optional SDL3 host backend (NINA78_GFX_SDL=1): one SDL window/presenter for
# macOS, Linux and Windows. Mutually exclusive with the AppKit backend.
# Override SDL3_PREFIX (or SDL3_CFLAGS/SDL3_LDFLAGS) to point at another SDL3.
ifeq ($(NINA78_GFX_SDL),1)
ifneq ($(NINA78_GFX_MACOS),1)
SDL3_PREFIX   ?= /opt/homebrew/opt/sdl3
SDL3_CFLAGS   ?= -isystem $(SDL3_PREFIX)/include
SDL3_LDFLAGS  ?= -L$(SDL3_PREFIX)/lib -Wl,-rpath,$(SDL3_PREFIX)/lib -lSDL3
GFX_SDL_SRC     := src/gfx_sdl.c
GFX_SDL_CFLAGS  := $(SDL3_CFLAGS) -DSP_HAVE_GFX_SDL=1
GFX_SDL_LDFLAGS := $(SDL3_LDFLAGS)
else
$(error NINA78_GFX_SDL=1 and NINA78_GFX_MACOS=1 are mutually exclusive)
endif
else
GFX_SDL_SRC     :=
GFX_SDL_CFLAGS  :=
GFX_SDL_LDFLAGS :=
endif
LINK_LIBS := $(LLVM_LDFLAGS) $(TLS_LDFLAGS) $(GFX_MACOS_LDFLAGS) $(GFX_SDL_LDFLAGS)

LIB_SRC   := src/vm.c src/checked.c src/arena.c src/diag.c src/lexer.c \
             src/ast.c src/parser.c src/resolve.c src/value.c src/object.c \
             src/env.c src/builtins.c src/contract.c src/eval.c \
             src/mailbox.c src/actor.c src/scheduler.c src/embed.c \
             src/codegen.c src/bcvm.c src/bcfile.c src/decimal.c src/hash.c \
             src/graph.c src/masgpack.c src/property.c src/vector.c \
             src/bytes.c src/gfx.c src/mach.c src/surface.c $(GFX_SDL_SRC) \
             src/aot.c \
             src/tls.c \
             src/native_arm64.c \
             $(LLVM_SRC) \
             src/crypto/sha256.c src/crypto/pbkdf2.c \
             src/crypto/aes256gcm.c src/crypto/rand.c
MAIN_SRC  := src/main.c
LIB_OBJ   := $(LIB_SRC:src/%.c=$(BUILD)/%.o) $(GFX_MACOS_SRC:src/%.m=$(BUILD)/%.o)
MAIN_OBJ  := $(BUILD)/main.o

ALL_CFLAGS := $(CSTD) $(CFLAGS) $(WARN) -Isrc -MMD -MP $(LLVM_CFLAGS) $(TLS_CFLAGS) $(GFX_MACOS_CFLAGS) $(GFX_SDL_CFLAGS)
DEPS       := $(wildcard $(BUILD)/*.d)

.PHONY: all test test-asan test-stuck test-stuck-tls test-macos test-sdl test-rv32 check-alloc fuzz test-compilers print-lib-src clean

all: $(BIN) $(LIB)

UTESTS    := $(BUILD)/vm_test $(BUILD)/checked_test $(BUILD)/arena_test \
             $(BUILD)/diag_test $(BUILD)/value_test $(BUILD)/object_test \
             $(BUILD)/lexer_test $(BUILD)/parser_test $(BUILD)/resolve_test \
             $(BUILD)/eval_test $(BUILD)/class_test $(BUILD)/builtins_test \
             $(BUILD)/contract_test $(BUILD)/mailbox_test \
             $(BUILD)/actor_test $(BUILD)/value_copy_test \
             $(BUILD)/scheduler_test $(BUILD)/bytes_test $(BUILD)/gfx_test \
             $(BUILD)/mach_test $(BUILD)/mach_ipc_test $(BUILD)/surface_test
SAFETY    := $(BUILD)/safety_checked_boundaries $(BUILD)/safety_oom \
             $(BUILD)/safety_bounds $(BUILD)/safety_fuzz_lexer \
             $(BUILD)/safety_fuzz_parser $(BUILD)/safety_flow \
             $(BUILD)/safety_step_limit $(BUILD)/safety_oom_inject \
             $(BUILD)/safety_fuzz_eval $(BUILD)/safety_index \
             $(BUILD)/safety_actor

$(BUILD):
	mkdir -p $@

$(BUILD)/%.o: src/%.c | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(ALL_CFLAGS) -c $< -o $@

$(BUILD)/%.o: src/%.m | $(BUILD)
	@mkdir -p $(dir $@)
	$(CC) $(filter-out $(CSTD),$(ALL_CFLAGS)) -std=gnu17 -x objective-c -c $< -o $@

$(LIB): $(LIB_OBJ)
	ar rcs $@ $^

$(MAIN_OBJ): src/main.c | $(BUILD)
	$(CC) $(ALL_CFLAGS) -DSP_BUILD_LIB='"$(LIB)"' -DSP_BUILD_LINK_LIBS='"$(LINK_LIBS)"' -c $< -o $@

$(BIN): $(MAIN_OBJ) $(LIB)
	$(CC) $(ALL_CFLAGS) $(MAIN_OBJ) $(LIB) $(LINK_LIBS) -o $@

$(BUILD)/%_test: tests/unit/%_test.c tests/test.h $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) -Itests $< $(LIB) $(LINK_LIBS) -o $@

ifeq ($(NINA78_GFX_MACOS),1)
$(BUILD)/native_gfx_macos: tests/native_gfx_macos.c $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) $< $(LIB) $(LINK_LIBS) -o $@

test-macos: $(BIN) $(BUILD)/native_gfx_macos
	./$(BUILD)/native_gfx_macos
endif

ifeq ($(NINA78_GFX_SDL),1)
$(BUILD)/native_gfx_sdl: tests/native_gfx_sdl.c $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) $< $(LIB) $(LINK_LIBS) -o $@

test-sdl: $(BIN) $(BUILD)/native_gfx_sdl
	./$(BUILD)/native_gfx_sdl
endif

# NeXS31 RV32 target-profile gate (requires zig + qemu-system-riscv32).
test-rv32:
	sh tests/run_rv32.sh

$(BUILD)/safety_checked_boundaries: tests/safety/checked_boundaries.c tests/test.h $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) -Itests $< $(LIB) $(LINK_LIBS) -o $@

$(BUILD)/safety_oom: tests/safety/oom_test.c tests/test.h $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) -Itests $< $(LIB) $(LINK_LIBS) -o $@

$(BUILD)/safety_bounds: tests/safety/bounds_test.c tests/test.h $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) -Itests $< $(LIB) $(LINK_LIBS) -o $@

$(BUILD)/safety_fuzz_lexer: tests/fuzz/fuzz_lexer.c tests/test.h $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) -Itests $< $(LIB) $(LINK_LIBS) -o $@

$(BUILD)/safety_flow: tests/safety/flow_test.c tests/test.h $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) -Itests $< $(LIB) $(LINK_LIBS) -o $@

$(BUILD)/safety_step_limit: tests/safety/step_limit_test.c tests/test.h $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) -Itests $< $(LIB) $(LINK_LIBS) -o $@

$(BUILD)/safety_index: tests/safety/index_test.c tests/test.h $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) -Itests $< $(LIB) $(LINK_LIBS) -o $@

$(BUILD)/safety_fuzz_parser: tests/fuzz/fuzz_parser.c tests/test.h $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) -Itests $< $(LIB) $(LINK_LIBS) -o $@

$(BUILD)/safety_oom_inject: tests/safety/oom_inject_test.c tests/test.h $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) -Itests $< $(LIB) $(LINK_LIBS) -o $@

$(BUILD)/safety_fuzz_eval: tests/fuzz/fuzz_eval.c tests/test.h $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) -Itests $< $(LIB) $(LINK_LIBS) -o $@

$(BUILD)/safety_actor: tests/safety/actor_safety_test.c tests/test.h $(LIB) | $(BUILD)
	$(CC) $(ALL_CFLAGS) -Itests $< $(LIB) $(LINK_LIBS) -o $@

test: $(BIN) $(LIB) $(UTESTS) $(SAFETY) check-alloc
	sh tests/run_unit.sh
	sh tests/run_safety.sh
	sh tests/run_golden.sh

# Liste des sources de la bibliothèque (consommée par tests/run_fuzz.sh
# pour ne jamais dupliquer la liste dans le script).
print-lib-src:
	@echo $(LIB_SRC)

# Porte de sortie CP-03/CP-13 : aucune allocation mémoire hors de arena.c.
check-alloc:
	@if grep -nE '(^|[^A-Za-z0-9_])(malloc|calloc|realloc|aligned_alloc|strdup|asprintf|open_memstream|getline|free)[[:space:]]*\(' src/*.c \
	    | grep -v -e '^src/arena\.c:' -e '^src/main\.c:'; then \
	    echo "ECHEC check-alloc : allocation hors arena.c" >&2; exit 1; \
	else \
	    echo "check-alloc : OK (allocation uniquement dans arena.c)"; \
	fi

# Recompiler tout avec sanitizers ; LSan est actif par défaut avec ASan
# quand la plateforme le supporte (voir issues.md ISS-011 / RSK-009).
# Stück M5 aggregate gate (offline shell tests; binds loopback test ports,
# so it is deliberately separate from the default `make test`).
test-stuck: $(BIN) $(LIB)
	sh tests/run_stuck_contracts.sh
	sh tests/run_stuck_core.sh
	sh tests/run_stuck_snippets.sh
	sh tests/run_stuck_studio.sh
	sh tests/run_stuck_security.sh
	sh tests/run_stuck_housekeeping.sh

# Stück TLS provider gate (S5.4): builds NINA78_TLS=1 + default binaries,
# runs the compiled worker against a local HTTPS mock provider (self-signed
# CA via NINA78_HTTP_CA), checks auth/context/no key leak/untrusted CA/no
# plaintext fallback. Needs openssl + python3 (offline loopback only).
test-stuck-tls:
	sh tests/run_stuck_tls.sh

test-asan:
	$(MAKE) clean BUILD=build-asan
	$(MAKE) test BUILD=build-asan SP_BUILD=build-asan CFLAGS="$(CFLAGS) $(SANFLAGS)"

# Fuzzing CP-13 (E-012) : libFuzzer sur lexer/parser/éval avec corpus
# et repli déterministe (tests/run_fuzz.sh). Les harnais déterministes
# du lexer et du parser tournent déjà dans `make test`.
fuzz:
	sh tests/run_fuzz.sh

# CP-13 point 6 : même code, deux compilateurs x deux modes, -Werror.
# Détection honnête : sur macOS `gcc` est souvent un shim Apple clang ;
# dans ce cas on cherche un vrai GCC (gcc-14..gcc-11) et on le signale,
# plutôt que de rejouer clang sous le nom gcc.
test-compilers:
	@set -e; \
	gcc_cc=""; \
	for c in gcc gcc-14 gcc-13 gcc-12 gcc-11; do \
	  command -v $$c >/dev/null 2>&1 || continue; \
	  if $$c --version 2>/dev/null | head -1 | grep -qi 'Apple clang'; then continue; fi; \
	  gcc_cc=$$c; break; \
	done; \
	if [ -z "$$gcc_cc" ]; then \
	  echo "NOTE test-compilers : aucun GCC reel detecte (gcc = shim Apple clang) ; configurations clang seulement"; \
	fi; \
	clang_cc=""; \
	if command -v clang >/dev/null 2>&1; then clang_cc=clang; fi; \
	if [ -z "$$gcc_cc" ] && [ -z "$$clang_cc" ]; then \
	  echo "ECHEC test-compilers : aucun compilateur disponible"; exit 1; \
	fi; \
	for cc in $$gcc_cc $$clang_cc; do \
	  for mode in dbg rel; do \
	    dir="build-$$cc-$$mode"; \
	    rm -rf "$$dir"; \
	    echo "== $$cc ($$mode) =="; \
	    if [ "$$mode" = dbg ]; then f="-O0 -g"; else f="-O2"; fi; \
	    $(MAKE) all test BUILD="$$dir" SP_BUILD="$$dir" CC="$$cc" \
	      CFLAGS="$$f" >/dev/null || { \
	      echo "ECHEC test-compilers : $$cc $$mode"; exit 1; }; \
	  done; \
	done; \
	for cc in $$gcc_cc $$clang_cc; do \
	  rm -rf "build-$$cc-dbg" "build-$$cc-rel"; \
	done; \
	echo "test-compilers : TOUT OK ($${gcc_cc:-sans GCC} + $${clang_cc:-sans clang} x debug/release, -Werror)"

clean:
	rm -rf build build-asan

# Dépendances d'en-têtes générées par -MMD (objets et binaires de test).
-include $(DEPS)
