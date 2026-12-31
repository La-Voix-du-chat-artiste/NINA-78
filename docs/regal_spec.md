# SPEC REGAL — mini-framework web « Rack-like » pour NINA-78 (CP-31)

Inspiré de la [SPEC Rack](https://rack.github.io/rack/main/SPEC_rdoc.html),
adapté à NINA-78 (pas de `def self`, les objets ne passent pas entre
acteurs). Regal utilise volontairement des `headers` en `Array` de paires
plutôt qu'un Hash ; le langage dispose depuis CP-49 d'un `Hash`, d'un
`require` top-level (CP-74) et de builtins JSON/HTTP/FS pour Stück, mais
Regal reste compatible avec les scripts concaténés existants (voir
`plans/STUCK_CODING_PLAN.md`).

## 1. Contrat d'application

Une application REGAL est une **classe** `class MonApp < RegalApp` qui
implémente :

```
call(env) -> [status, headers, body]
```

- `status` : entier (ex. `200`, `404`).
- `headers` : `Array` de paires `["Nom", "valeur"]` (choix Regal ; Hash existe depuis CP-49 mais Regal garde ce format).
- `body` : `Array` de `String` — répond à `each`, comme le body Rack.
- `env` : objet `Request` (§2).

## 2. L'env (`Request`)

| méthode Rack | méthode REGAL | contenu |
|---|---|---|
| `REQUEST_METHOD` | `env.method` | `"GET"`, `"POST"`, ... |
| `PATH_INFO` | `env.path` | `"/echo"` |
| `QUERY_STRING` | `env.query` | `"x=1"` (sans le `?`) |
| `SERVER_PROTOCOL` | `env.version` | `"HTTP/1.1"` |
| headers | `env.header("Host")` | recherche linéaire, `nil` si absent |
| `rack.input` | `env.input` | descripteur TCP (entier) |
| — | `env.raw` | requête HTTP brute |

## 3. Le serveur (`RegalServer`)

```
server = RegalServer.new("MonApp", 8080)
server.serve
```

Boucle `tcp_accept` bloquante ; **un acteur par connexion** :
`actor_spawn("MonApp", "handle")` + `actor_send(h, fd)` + `actor_drain()`.
La classe app hérite de `RegalApp#handle` : lecture (65 536 octets max),
parsing, `call(env)`, sérialisation `HTTP/1.1 <status> <reason>` +
`Content-Length` + headers + body, `tcp_close`.

## 3. `String#split(sep)` (CP-31)

Nouveau builtin : `"a,b".split(",")` -> `["a", "b"]`. Séparateur littéral
1+ octets, sans regex ; champs vides conservés (`"a,b,"` -> 3 champs) ;
`"".split(sep)` -> `[]` ; séparateur vide -> `SP_ERR_UNSUPPORTED`.

## 4. Limitations propres à REGAL

- Pas de Hash dans l'API Regal : headers en `Array` de paires, lookup
  linéaire (`LIM-042`), même si `Hash` existe depuis CP-49 ; les couches
  Stück utilisent Hash/JSON via les nouveaux builtins.
- Valeur d'header tronquée au premier `':'` après le nom (`LIM-042`).
- `require` top-level existe depuis CP-74, mais les tests Regal
  concatènent encore `examples/regal.rb` + `examples/regal_app.rb`
  (LIM-043) et les connexions bloquantes restent un paquet `tcp_read`
  sans parseur de Content-Length (Stück ajoute `http_read_request`).
- Sockets bloquants, un seul thread OS (LIM-041).
- CP-55 : **keep-alive HTTP/1.1** — la connexion reste ouverte tant que le
  client n'envoie pas `Connection: close` (plafond 100 requêtes/connexion) ;
  test : `tests/run_regal_ka.sh` + `tests/regal_keepalive.rb`.

## 5. MVC « à la Camping » (CP-58, DISCOVERY.md §27)

- `RegalApp#route(method, path, action)` : table de routes (Array de
  triplets). `RegalApp#dispatch(env)` -> nom d'action (String) ou nil —
  pas de dispatch dynamique (pas de `send`) : l'app surcharge `call`.
- `RegalApp#call(env)` par défaut -> 404 + `view_404(env)`.
- Vues : méthodes `view_*` -> String ; builtin `String#html_escape`.
- Modèles : classes avec `invariant` ; stockage en Array de paires
  (les objets ne passent pas entre acteurs, `each` compris).
- Démo : `examples/regal_mvc_app.rb` + `tests/run_regal_mvc.sh`.
