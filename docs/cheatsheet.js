/* Makes the boxes of a cheat sheet from plain lines: "keys | what they do", or a line alone.
 * `x` is a key and {x} is something to write. Lines that begin with > are an example as it is. */
const safe = s => s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
const signs = s => safe(s).replace(/`([^`]+)`|\{([^{}]+)\}/g, (all, key, text) => key ? `<kbd>${key}</kbd>` : `<code>${text}</code>`).replace(/\*\*([^*]+)\*\*/g, "<b>$1</b>");
for (const from of document.querySelectorAll("script[type='text/plain']")) {
  const box = document.createElement("section");
  box.className = "box " + from.className;
  if (from.dataset.keys) box.style.setProperty("--k", from.dataset.keys);
  let html = `<h2>${signs(from.title)}</h2>`, example = [];
  const end = () => { if (example.length) html += `<pre>${safe(example.join("\n"))}</pre>`; example = []; };
  for (const line of from.textContent.trim().split("\n")) {
    if (line.startsWith(">")) { example.push(line.slice(2)); continue; }
    end();
    const at = line.indexOf(" | ");
    html += at < 0 ? `<div class="line">${signs(line)}</div>` : `<div class="row"><div class="keys">${signs(line.slice(0, at))}</div><div>${signs(line.slice(at + 3))}</div></div>`;
  }
  end();
  box.innerHTML = html;
  from.replaceWith(box);
}
