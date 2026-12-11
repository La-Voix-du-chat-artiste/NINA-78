# RUCKBICK_CLI_CODING_PLAN — CLI `ruckblick` (CP-75)

Design source : `DISCOVERY.md` §42, skeleton à contrats
`examples/ruckblick.nina`. Objectif : un CLI fonctionnel
`NINA-78 examples/ruckblick.nina <cmd> ...` avec add / interactive / rm /
get / set, sur graphe persistant + `.ghist` (CP-71) + push/pull (CP-73).

## 1. Nouveaux builtins C (manquent au CLI)

- `args()` -> Array de String : arguments CLI après le script. Ajout de
  `prog_argc`/`prog_argv` dans `SpVmOptions` (vm.h), renseignés dans
  `main.c` (parse_args), exposé via un global ou champ VM ; builtin
  `args` (SP_RECV_NONE, 0 arg) dans builtins.c.
- `list_dir(path)` -> Array de String (noms, sans "." / ".."),
  opendir/readdir (dirent.h), arène. Erreur -> SP_ERR_IO.
- `read_line()` -> String ou nil (EOF) : fgets sur stdin, sans le '\n'.

## 2. `examples/ruckblick.nina` (implémentation des squelettes)

- `Repo` : `@graph = Graph.open(path)` en initialize ;
  - `add_file(path)` : read_file -> File node (label "File", prop
    "path") + un Line node par ligne (`content.split("\n")`) + arêtes
    HAS_FILE / HAS_LINE ; staging = simple ivar @staged (Array de paths).
  - `add_path(path)` : si list_dir(path) réussit -> récursion dossier,
    sinon add_file.
  - `rm_path(path)` : find("File") -> drop des nœuds dont "path" == path.
  - `interactive` : diff(0, watermark) -> liste des fichiers modifiés,
    prompt y/n via read_line.
  - `commit(branch, author)` : g.commit(branch, author, deltas du staging),
    @staged = [].
  - `push(remote)` : commit si staging non vide, puis frames
    `g.diff(0, g.watermark)` packées -> tcp_write vers remote (host:port).
  - `pull(remote)` : tcp_connect, envoie watermark, reçoit frames,
    re-committe chacune.
  - `clone(project, remote)` : pull dans un nouveau path.
  - `checkout(branch)` : duplication des Line nodes (prop "branch").
- `Cli#dispatch(args)` : "add" -> add_path sur chaque arg ;
  "interactive" ; "rm" ; "get" (0 arg = pull, 1 arg = clone/checkout) ;
  "set" (push, "+branch" = commit sur branch puis push).
- Contrats du squelette conservés (ils passent déjà au resolve).

## 3. Tests

- `tests/run_ruckblick_cli.sh` : scénario de bout en bout — add d'un
  dossier fixture, commit, history, rm, get/pull local, set/push vers un
  serveur local (CP-73), interactive avec stdin piped (printf 'y\n').
- `make test`, golden CLI/bytecode/natif, check-alloc.

## 4. Hors scope

- Vrai diff ligne à ligne (MVP : fichier entier en prop "content" des
  Line, un nœud par ligne).
- Authentification remote, packfiles.
