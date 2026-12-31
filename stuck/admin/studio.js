// Stück Studio admin UI (M4) : prompt -> job polling -> patch proposal ->
// apply workspace -> preview iframe -> publish/rollback. Same-origin fetch
// with CSRF meta; model output is rendered with textContent only.
(function () {
  var meta = document.querySelector('meta[name="csrf-token"]');
  var csrf = meta ? meta.getAttribute("content") : "";
  var jobId = "";
  var draftId = "";
  var pollTimer = null;
  var lastPatch = null;

  function byId(id) { return document.getElementById(id); }
  function setText(id, value) {
    var el = byId(id);
    if (el) el.textContent = value;
  }
  function clearChildren(el) {
    if (!el) return;
    while (el.firstChild) el.removeChild(el.firstChild);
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
  function showError(res, fallback) {
    var d = res && res.data ? res.data : {};
    var msg = (d.error || fallback || "error") + " (HTTP " + (res ? res.status : "?") + ")";
    if (d.errors && d.errors.length) msg += "\n" + d.errors.join("\n");
    if (d.detail) msg += "\n" + d.detail;
    setText("studio-error", msg);
  }
  function loadQuota() {
    api("GET", "/admin/api/studio/quota").then(function (res) {
      if (res.data && res.data.ok) {
        var q = res.data.quota;
        setText("studio-quota", q.used + " / " + q.limit + " jobs today (remaining " + q.remaining + ")");
      }
    }).catch(function () {});
  }
  function addConversation(role, text) {
    var box = byId("studio-conversation");
    if (!box) return;
    var item = document.createElement("article");
    item.className = "turn";
    var h = document.createElement("strong");
    h.textContent = role + ": ";
    var p = document.createElement("span");
    p.textContent = text;
    item.appendChild(h);
    item.appendChild(p);
    box.appendChild(item);
  }
  function renderPatch(result) {
    lastPatch = result;
    setText("studio-summary", result.summary || "");
    var box = byId("studio-operations");
    clearChildren(box);
    var ops = result.operations || [];
    if (!ops.length) {
      box.textContent = "No operations.";
    } else {
      var ul = document.createElement("ul");
      ops.forEach(function (op) {
        var li = document.createElement("li");
        var label = op.op + " " + op.path + " (" + (op.content ? op.content.length : 0) + " bytes)";
        li.appendChild(document.createTextNode(label));
        if (op.content) {
          var det = document.createElement("details");
          var sum = document.createElement("summary");
          sum.textContent = "content";
          var pre = document.createElement("pre");
          pre.textContent = op.content;
          det.appendChild(sum);
          det.appendChild(pre);
          li.appendChild(det);
        }
        ul.appendChild(li);
      });
      box.appendChild(ul);
    }
    var applyBtn = byId("studio-apply-btn");
    if (applyBtn) applyBtn.disabled = false;
    var newBtn = byId("studio-newdraft-btn");
    if (newBtn) newBtn.disabled = false;
  }
  function pollJob() {
    if (!jobId) return;
    api("GET", "/admin/api/studio/jobs/" + encodeURIComponent(jobId)).then(function (res) {
      if (!res.data || !res.data.ok) {
        showError(res, "job poll failed");
        setText("studio-status", "Error.");
        jobId = "";
        return;
      }
      setText("studio-status", "Job " + jobId + ": " + res.data.status);
      if (res.data.status === "done") {
        jobId = "";
        if (pollTimer) { clearTimeout(pollTimer); pollTimer = null; }
        var result = res.data.result || {};
        addConversation("assistant", result.summary || "(patch)");
        renderPatch(result);
        setText("studio-error", "");
      } else if (res.data.status === "error" || res.data.status === "cancelled") {
        jobId = "";
        if (pollTimer) { clearTimeout(pollTimer); pollTimer = null; }
        var err = res.data.result || {};
        setText("studio-error", (err.error || res.data.status) + (err.detail ? ": " + err.detail : ""));
      } else {
        pollTimer = setTimeout(pollJob, 500);
      }
    }).catch(function (e) {
      showError({ status: 0, data: { error: String(e) } }, "job poll error");
      pollTimer = setTimeout(pollJob, 1000);
    });
  }
  function sendPrompt(ev) {
    if (ev) ev.preventDefault();
    var promptEl = byId("studio-prompt");
    var prompt = promptEl ? promptEl.value : "";
    setText("studio-error", "");
    setText("studio-status", "Submitting job...");
    addConversation("user", prompt);
    api("POST", "/admin/api/studio/jobs", { prompt: prompt }).then(function (res) {
      if (!res.data || !res.data.ok) {
        showError(res, "job creation failed");
        setText("studio-status", "Error.");
        return;
      }
      jobId = res.data.id;
      setText("studio-status", "Job " + jobId + ": " + res.data.status);
      loadQuota();
      if (promptEl) promptEl.value = "";
      pollJob();
    }).catch(function (e) {
      showError({ status: 0, data: { error: String(e) } }, "job creation error");
    });
  }
  function cancelJob() {
    if (!jobId) return;
    api("POST", "/admin/api/studio/jobs/" + encodeURIComponent(jobId) + "/cancel", {})
      .then(function (res) {
        if (res.data && res.data.ok) setText("studio-status", "Job " + jobId + ": cancelled");
        else showError(res, "cancel failed");
      });
  }
  function applyPatch() {
    if (!lastPatch) return;
    setText("studio-error", "");
    var body = { job_id: jobId || "", summary: lastPatch.summary || "", operations: lastPatch.operations || [] };
    if (jobId) delete body.operations;
    // If the job was already consumed above (jobId cleared), re-apply using the
    // stored job id from the result meta if present, else explicit operations.
    var jobRef = lastPatch.meta && lastPatch.meta.job_id ? lastPatch.meta.job_id : "";
    if (draftId && draftId !== "none") body.draft_id = draftId;
    if (jobRef) {
      body.job_id = jobRef;
      delete body.operations;
    }
    api("POST", "/admin/api/studio/apply", body).then(function (res) {
      if (!res.data || !res.data.ok) {
        showError(res, "apply failed");
        return;
      }
      draftId = res.data.draft_id;
      setText("studio-draft-id", draftId);
      setText("studio-apply-result", JSON.stringify(res.data, null, 2));
      var pv = byId("studio-preview-btn");
      if (pv) pv.disabled = false;
      var pub = byId("studio-publish-btn");
      if (pub) pub.disabled = false;
    }).catch(function (e) {
      showError({ status: 0, data: { error: String(e) } }, "apply error");
    });
  }
  function newDraft() {
    draftId = "";
    setText("studio-draft-id", "none");
    setText("studio-apply-result", "");
    setText("studio-preview-url", "");
    var frame = byId("studio-preview-frame");
    if (frame) frame.removeAttribute("src");
    var pv = byId("studio-preview-btn");
    if (pv) pv.disabled = true;
    var pub = byId("studio-publish-btn");
    if (pub) pub.disabled = true;
  }
  function makePreview() {
    if (!draftId) return;
    var slugEl = byId("studio-preview-slug");
    var slug = slugEl ? slugEl.value.trim() : "";
    api("POST", "/admin/api/studio/preview", { draft_id: draftId, slug: slug }).then(function (res) {
      if (!res.data || !res.data.ok) {
        showError(res, "preview failed");
        return;
      }
      setText("studio-preview-url", res.data.url + " (expires " + res.data.expires + ")");
      var frame = byId("studio-preview-frame");
      if (frame) frame.setAttribute("src", res.data.url);
    }).catch(function (e) {
      showError({ status: 0, data: { error: String(e) } }, "preview error");
    });
  }
  function publishDraft() {
    if (!draftId) return;
    api("POST", "/admin/api/studio/publish", { draft_id: draftId }).then(function (res) {
      if (!res.data || !res.data.ok) {
        showError(res, "publish failed");
        return;
      }
      setText("studio-publish-result", JSON.stringify(res.data, null, 2));
    }).catch(function (e) {
      showError({ status: 0, data: { error: String(e) } }, "publish error");
    });
  }
  function rollback() {
    if (!window.confirm("Rollback to previous published revision?")) return;
    api("POST", "/admin/api/rollback", {}).then(function (res) {
      if (!res.data || !res.data.ok) {
        showError(res, "rollback failed");
        return;
      }
      setText("studio-publish-result", JSON.stringify(res.data, null, 2));
    }).catch(function (e) {
      showError({ status: 0, data: { error: String(e) } }, "rollback error");
    });
  }

  var form = byId("studio-form");
  if (form) form.addEventListener("submit", sendPrompt);
  if (byId("studio-cancel-btn")) byId("studio-cancel-btn").addEventListener("click", cancelJob);
  if (byId("studio-apply-btn")) byId("studio-apply-btn").addEventListener("click", applyPatch);
  if (byId("studio-newdraft-btn")) byId("studio-newdraft-btn").addEventListener("click", newDraft);
  if (byId("studio-preview-btn")) byId("studio-preview-btn").addEventListener("click", makePreview);
  if (byId("studio-publish-btn")) byId("studio-publish-btn").addEventListener("click", publishDraft);
  if (byId("studio-rollback-btn")) byId("studio-rollback-btn").addEventListener("click", rollback);
  loadQuota();
})();
