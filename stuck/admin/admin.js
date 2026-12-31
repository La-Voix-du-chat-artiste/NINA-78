// Stück admin shell minimal (M2): load pages list with fetch, CSRF meta.
(function () {
  var list = document.getElementById("pages-list");
  if (!list || !window.fetch) return;
  var meta = document.querySelector('meta[name="csrf-token"]');
  var csrf = meta ? meta.getAttribute("content") : "";
  fetch(list.getAttribute("data-src") || "/admin/api/pages", {credentials: "same-origin"})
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
      list.setAttribute("data-csrf", csrf);
    })
    .catch(function (e) { list.textContent = "Error: " + e; });
})();
