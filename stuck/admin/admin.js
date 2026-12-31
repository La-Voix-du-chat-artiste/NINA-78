// Stück admin shell (M2/M3): pages list, snippets CRUD/editor/revisions/
// preview/import/export/safe-mode/error log. No inline script (CSP self).
(function () {
  var csrfMeta = document.querySelector('meta[name="csrf-token"]');
  var csrf = csrfMeta ? csrfMeta.getAttribute("content") : "";
  var snippetsCache = [];
  var selectedSlug = "";
  var safeMode = false;

  function byId(id) { return document.getElementById(id); }

  function setText(id, value) {
    var el = byId(id);
    if (el) el.textContent = value;
  }

  function api(method, url, body) {
    var opts = { method: method, credentials: "same-origin", headers: {} };
    if (method !== "GET") opts.headers["X-CSRF-Token"] = csrf;
    if (body !== undefined && body !== null) {
      opts.headers["Content-Type"] = "application/json";
      opts.body = JSON.stringify(body);
    }
    return fetch(url, opts).then(function (r) {
      return r.json().then(function (data) {
        return { status: r.status, data: data };
      }).catch(function () {
        return { status: r.status, data: { ok: false, error: "invalid_json" } };
      });
    });
  }

  function showErrors(prefix, res) {
    var d = res.data || {};
    var msg = prefix + " (HTTP " + res.status + "): " + (d.error || "error");
    if (d.errors && d.errors.length) msg += "\n" + d.errors.join("\n");
    if (d.warnings && d.warnings.length) msg += "\nwarnings: " + d.warnings.join("; ");
    setText("snippet-result", msg);
  }

  // ---- pages (M2) -------------------------------------------------
  function loadPages() {
    var list = byId("pages-list");
    if (!list || !window.fetch) return;
    fetch(list.getAttribute("data-src") || "/admin/api/pages", { credentials: "same-origin" })
      .then(function (r) { return r.json(); })
      .then(function (data) {
        if (!data.ok) { list.textContent = "Error: " + data.error; return; }
        list.textContent = "";
        var ul = document.createElement("ul");
        data.pages.forEach(function (p) {
          var li = document.createElement("li");
          li.textContent = p.slug + " — " + p.title + (p.has_draft ? " (draft)" : "");
          ul.appendChild(li);
        });
        list.appendChild(ul);
      })
      .catch(function (e) { list.textContent = "Error: " + e; });
  }

  // ---- safe mode --------------------------------------------------
  function updateSafeMode(enabled) {
    safeMode = !!enabled;
    var label = safeMode ? "ON (snippets disabled)" : "normal";
    setText("safe-mode-status", label);
    setText("safe-mode-status-2", label);
  }

  function loadSession() {
    if (!window.fetch) return;
    api("GET", "/admin/api/session").then(function (res) {
      if (res.data && res.data.ok) updateSafeMode(res.data.safe_mode);
    }).catch(function () {});
  }

  function toggleSafeMode() {
    api("POST", "/admin/api/safe-mode", { enabled: !safeMode }).then(function (res) {
      if (res.data && res.data.ok) {
        updateSafeMode(res.data.enabled);
        loadSnippets();
      } else {
        setText("snippet-result", "Safe mode error: " + (res.data.error || res.status));
      }
    });
  }

  // ---- snippets list ---------------------------------------------
  function renderSnippets() {
    var list = byId("snippets-list");
    if (!list) return;
    var filterEl = byId("snippets-filter");
    var q = filterEl ? filterEl.value.trim().toLowerCase() : "";
    list.textContent = "";
    var ul = document.createElement("ul");
    snippetsCache.forEach(function (m) {
      var hay = (m.slug + " " + m.title + " " + m.kind + " " + m.placement).toLowerCase();
      if (q && hay.indexOf(q) < 0) return;
      var li = document.createElement("li");
      li.appendChild(document.createTextNode(
        m.slug + " — " + m.title + " [" + m.kind + "/" + m.placement + " p=" + m.priority +
        (m.active ? " active" : " inactive") + " rev=" + m.revision + "] "));
      var bEdit = document.createElement("button");
      bEdit.type = "button"; bEdit.textContent = "Edit";
      bEdit.addEventListener("click", function () { editSnippet(m.slug); });
      var bToggle = document.createElement("button");
      bToggle.type = "button"; bToggle.textContent = m.active ? "Disable" : "Enable";
      bToggle.addEventListener("click", function () { toggleSnippet(m.slug, m.active); });
      var bRev = document.createElement("button");
      bRev.type = "button"; bRev.textContent = "Revisions";
      bRev.addEventListener("click", function () { selectedSlug = m.slug; loadRevisions(m.slug); });
      var bDel = document.createElement("button");
      bDel.type = "button"; bDel.textContent = "Delete";
      bDel.addEventListener("click", function () { deleteSnippet(m.slug); });
      li.appendChild(bEdit); li.appendChild(document.createTextNode(" "));
      li.appendChild(bToggle); li.appendChild(document.createTextNode(" "));
      li.appendChild(bRev); li.appendChild(document.createTextNode(" "));
      li.appendChild(bDel);
      ul.appendChild(li);
    });
    list.appendChild(ul);
  }

  function loadSnippets() {
    if (!window.fetch) return;
    api("GET", "/admin/api/snippets").then(function (res) {
      if (!res.data || !res.data.ok) {
        byId("snippets-list").textContent = "Error: " + (res.data && res.data.error || res.status);
        return;
      }
      snippetsCache = res.data.snippets || [];
      updateSafeMode(res.data.safe_mode);
      renderSnippets();
    }).catch(function (e) { byId("snippets-list").textContent = "Error: " + e; });
  }

  // ---- form / editor ---------------------------------------------
  function formDoc() {
    var f = byId("snippet-form");
    var condText = f.elements.conditions.value.trim();
    var cond = {};
    if (condText !== "") {
      try { cond = JSON.parse(condText); } catch (e) {
        throw new Error("conditions: JSON invalide (" + e.message + ")");
      }
    }
    var prio = parseInt(f.elements.priority.value, 10);
    if (isNaN(prio)) prio = 10;
    return {
      slug: f.elements.slug.value.trim(),
      title: f.elements.title.value,
      description: f.elements.description.value,
      kind: f.elements.kind.value,
      placement: f.elements.placement.value,
      priority: prio,
      active: !!f.elements.active.checked,
      conditions: cond,
      code: f.elements.code.value
    };
  }

  function fillForm(m, code) {
    var f = byId("snippet-form");
    f.elements.slug.value = m.slug || "";
    f.elements.title.value = m.title || "";
    f.elements.description.value = m.description || "";
    f.elements.kind.value = m.kind || "html";
    f.elements.placement.value = m.placement || "head";
    f.elements.priority.value = (m.priority === undefined ? 10 : m.priority);
    f.elements.active.checked = m.active === undefined ? true : !!m.active;
    f.elements.conditions.value = JSON.stringify(m.conditions || {});
    f.elements.code.value = code || "";
    setText("snippet-editor-title", "Edit snippet: " + (m.slug || ""));
    setText("snippet-result", "");
    setText("snippet-preview", "");
  }

  function resetForm() {
    fillForm({ slug: "", title: "", kind: "html", placement: "head", priority: 10, active: true, conditions: {} }, "");
    setText("snippet-editor-title", "New snippet");
    selectedSlug = "";
    setText("snippet-revisions", "");
    setText("snippet-diff", "");
  }

  function editSnippet(slug) {
    api("GET", "/admin/api/snippets/" + encodeURIComponent(slug)).then(function (res) {
      if (!res.data || !res.data.ok) {
        setText("snippet-result", "Load error: " + (res.data && res.data.error || res.status));
        return;
      }
      fillForm(res.data.meta, res.data.code);
      selectedSlug = slug;
      loadRevisions(slug);
    });
  }

  function saveSnippet(ev) {
    if (ev) ev.preventDefault();
    var doc;
    try { doc = formDoc(); } catch (e) { setText("snippet-result", e.message); return; }
    api("POST", "/admin/api/snippets", doc).then(function (res) {
      if (res.data && res.data.ok) {
        selectedSlug = doc.slug;
        setText("snippet-result", "Saved " + doc.slug + " rev " + res.data.meta.revision);
        loadSnippets();
        loadRevisions(doc.slug);
      } else {
        showErrors("Save", res);
        loadErrors();
      }
    });
  }

  function toggleSnippet(slug, currentActive) {
    api("POST", "/admin/api/snippets/" + encodeURIComponent(slug) + "/toggle", { active: !currentActive })
      .then(function (res) {
        if (!res.data || !res.data.ok) {
          setText("snippet-result", "Toggle error: " + (res.data && res.data.error || res.status));
          return;
        }
        setText("snippet-result", slug + " active=" + res.data.meta.active);
        loadSnippets();
      });
  }

  function deleteSnippet(slug) {
    if (!window.confirm("Delete snippet " + slug + " ? (revisions are kept)")) return;
    api("DELETE", "/admin/api/snippets/" + encodeURIComponent(slug)).then(function (res) {
      if (!res.data || !res.data.ok) {
        setText("snippet-result", "Delete error: " + (res.data && res.data.error || res.status));
        return;
      }
      setText("snippet-result", "Deleted " + slug);
      if (selectedSlug === slug) resetForm();
      loadSnippets();
    });
  }

  function loadRevisions(slug) {
    var box = byId("snippet-revisions");
    if (!box || !slug) return;
    api("GET", "/admin/api/snippets/" + encodeURIComponent(slug) + "/revisions").then(function (res) {
      box.textContent = "";
      if (!res.data || !res.data.ok) {
        box.textContent = "Revisions error: " + (res.data && res.data.error || res.status);
        return;
      }
      var revs = res.data.revisions || [];
      if (!revs.length) { box.textContent = "No revisions."; return; }
      var ul = document.createElement("ul");
      revs.forEach(function (m, idx) {
        var li = document.createElement("li");
        li.appendChild(document.createTextNode(
          "rev " + m.revision + " — " + (m.updated_at || "") + " — " + (m.title || "")));
        var bView = document.createElement("button");
        bView.type = "button"; bView.textContent = "Load";
        bView.addEventListener("click", function () {
          api("GET", "/admin/api/snippets/" + encodeURIComponent(slug) + "/revisions/" + m.revision)
            .then(function (r) {
              if (r.data && r.data.ok) fillForm(r.data.meta, r.data.code);
            });
        });
        var bRestore = document.createElement("button");
        bRestore.type = "button"; bRestore.textContent = "Restore";
        bRestore.addEventListener("click", function () { restoreRevision(slug, m.revision); });
        li.appendChild(document.createTextNode(" "));
        li.appendChild(bView);
        li.appendChild(document.createTextNode(" "));
        li.appendChild(bRestore);
        if (idx + 1 < revs.length) {
          var prev = revs[idx + 1].revision;
          var bDiff = document.createElement("button");
          bDiff.type = "button"; bDiff.textContent = "Diff " + prev + "→" + m.revision;
          bDiff.addEventListener("click", function () { loadDiff(slug, prev, m.revision); });
          li.appendChild(document.createTextNode(" "));
          li.appendChild(bDiff);
        }
        ul.appendChild(li);
      });
      box.appendChild(ul);
    });
  }

  function loadDiff(slug, fromRev, toRev) {
    api("GET", "/admin/api/snippets/" + encodeURIComponent(slug) + "/diff?from=" + fromRev + "&to=" + toRev)
      .then(function (res) {
        if (res.data && res.data.ok) setText("snippet-diff", res.data.diff);
        else setText("snippet-diff", "Diff error: " + (res.data && res.data.error || res.status));
      });
  }

  function restoreRevision(slug, rev) {
    api("POST", "/admin/api/snippets/" + encodeURIComponent(slug) + "/restore", { rev: rev })
      .then(function (res) {
        if (!res.data || !res.data.ok) {
          showErrors("Restore", res);
          return;
        }
        setText("snippet-result", "Restored " + slug + " from rev " + rev + " as rev " + res.data.meta.revision);
        loadSnippets();
        editSnippet(slug);
      });
  }

  function previewSnippet() {
    var doc;
    try { doc = formDoc(); } catch (e) { setText("snippet-preview", e.message); return; }
    api("POST", "/admin/api/snippets/preview", doc).then(function (res) {
      if (res.data && res.data.ok) setText("snippet-preview", res.data.html);
      else showErrors("Preview", res);
    });
  }

  // ---- import / export / errors ----------------------------------
  function exportSnippets() {
    api("GET", "/admin/api/snippets/export").then(function (res) {
      var out = byId("snippets-export-out");
      if (out) out.value = JSON.stringify(res.data, null, 2);
    });
  }

  function importSnippets() {
    var input = byId("snippets-import-in");
    var bundle;
    try { bundle = JSON.parse(input ? input.value : ""); }
    catch (e) { setText("snippets-import-result", "JSON invalide: " + e.message); return; }
    api("POST", "/admin/api/snippets/import", bundle).then(function (res) {
      setText("snippets-import-result", JSON.stringify(res.data, null, 2));
      loadSnippets();
    });
  }

  function loadErrors() {
    api("GET", "/admin/api/snippets/errors").then(function (res) {
      if (res.data && res.data.ok) setText("snippets-errors", res.data.log || "(empty)");
    });
  }

  // ---- wiring -----------------------------------------------------
  var form = byId("snippet-form");
  if (form) form.addEventListener("submit", saveSnippet);
  var filterEl = byId("snippets-filter");
  if (filterEl) filterEl.addEventListener("input", renderSnippets);
  if (byId("safe-mode-toggle")) byId("safe-mode-toggle").addEventListener("click", toggleSafeMode);
  if (byId("snippet-new-btn")) byId("snippet-new-btn").addEventListener("click", resetForm);
  if (byId("snippet-preview-btn")) byId("snippet-preview-btn").addEventListener("click", previewSnippet);
  if (byId("snippets-export-btn")) byId("snippets-export-btn").addEventListener("click", exportSnippets);
  if (byId("snippets-import-btn")) byId("snippets-import-btn").addEventListener("click", importSnippets);
  if (byId("snippets-errors-btn")) byId("snippets-errors-btn").addEventListener("click", loadErrors);

  loadPages();
  loadSession();
  loadSnippets();
  loadErrors();
})();
