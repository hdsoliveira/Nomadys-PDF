// Search of the documentation. window.SEARCH (search-index.js, made by build.py)
// holds one entry per section: u address, p page, h heading, t text.
{
  const box = document.getElementById("q"), out = document.getElementById("hits"),
        count = document.getElementById("count"), side = box.closest(".side");
  box.addEventListener("input", () => {
    const words = box.value.toLowerCase().split(/\s+/).filter(Boolean);
    side.classList.toggle("searching", words.length > 0);
    out.replaceChildren();
    count.textContent = "";
    if (!words.length) return;
    const found = [];
    for (const e of SEARCH) {
      const head = (e.p + " " + e.h).toLowerCase(), all = head + " " + e.t.toLowerCase();
      if (words.every((w) => all.includes(w)))
        found.push([words.filter((w) => head.includes(w)).length, e]);
    }
    found.sort((a, b) => b[0] - a[0]);
    count.textContent = found.length ? `${found.length} result${found.length > 1 ? "s" : ""}` : "Nothing found. Try another word.";
    for (const [, e] of found) {
      const li = document.createElement("li"), a = document.createElement("a"),
            title = document.createElement("strong"), text = document.createElement("span");
      a.href = e.u;
      title.textContent = e.h === e.p ? e.p : `${e.p} › ${e.h}`;
      const at = Math.max(0, e.t.toLowerCase().indexOf(words[0]) - 30);
      text.textContent = (at ? "…" : "") + e.t.slice(at, at + 100) + "…";
      a.append(title, text);
      li.append(a);
      out.append(li);
    }
  });
  const clear = () => { box.value = ""; box.dispatchEvent(new Event("input")); };
  box.addEventListener("keydown", (ev) => {
    if (ev.key === "Enter") out.querySelector("a")?.click();
    if (ev.key === "Escape") clear();
  });
  out.addEventListener("click", clear); // a result on this same page: give the menu back
  document.addEventListener("keydown", (ev) => {
    if (ev.key === "/" && ev.target !== box && !ev.ctrlKey && !ev.metaKey) {
      ev.preventDefault();
      box.focus();
    }
  });
}
