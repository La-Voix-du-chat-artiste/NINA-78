# REGAL_MVC_CODING_PLAN — MVC « à la Camping » pour REGAL (CP-58)

Source : `DISCOVERY.md` §27. REGAL reste Rack-like au niveau serveur ;
on ajoute une couche MVC au niveau application, sans métaprogrammation.

## 1. Sémantique

- `RegalApp#route(method, path, action)` : enregistre
  `["GET", "/hello", "hello"]` dans une table de routes (Array de
  triplets, arène de l'app). `action` = nom de méthode d'instance.
- `RegalApp#dispatch(env)` : dispatch linéaire (méthode + path) ->
  **nom d'action** (String) ou nil. Pas de `send` en NINA-78 : l'app
  surcharge `call(env)`, fait le `if/elsif` sur le nom d'action ;
  aucune route -> `404` avec `view_404`.
- Vues : méthodes `view_<name>(...)` -> String. Helper builtin
  `html_escape(s)` (CP-58) : `&` `<` `>` `"` -> entités HTML.
- Modèles : classes avec `invariant` (DbC), stockés dans un Array
  de l'app (ex. `@posts`).
- `RegalServer` inchangé : un acteur par connexion, keep-alive CP-55.

## 2. Changements

| Fichier | Changement |
|---|---|
| `examples/regal.rb` | `RegalApp` : ivar `@routes`, méthode `route`, `call` avec dispatch + 404, `view_404` par défaut |
| `src/builtins.c` + `src/resolve.c` | builtin `html_escape(s)` (SP_RECV_STRING) |
| `examples/regal_mvc_app.rb` | démo MVC : modèle `Post` (invariant), routes GET/POST `/posts`, vues `view_index`/`view_post` |
| `tests/actor/regal_mvc.rb` + `.expect` | golden : dispatch GET, 404, html_escape |
| `tests/run_regal_mvc.sh` | serveur démo + curl (comme `run_regal.sh`) |
| `docs/regal_spec.md` §5, `DEVLOG.md` CP-58, `README.md` (note _why) | doc |

## 3. Vérification

`make test`, `run_golden_bc.sh`, `make test-asan`, `check-alloc`,
`sh tests/run_regal_mvc.sh` (curl 200 + 404), bench req/s inchangé
(REGAL vs puma, `tests/run_reqsec_bench.sh`).
