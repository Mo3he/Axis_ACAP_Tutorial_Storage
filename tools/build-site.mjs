#!/usr/bin/env node
// Build the tutorial website in docs/ from Markdown.
//
//   npm run site            (or: node tools/build-site.mjs)
//
// Inputs
//   site/site.json             site title, repo, hero text, track list
//   site/start.md              the "Start here" landing page
//   lessons/NN-name/README.md  one page per lesson (front matter + Markdown)
//   lessons/NN-name/images/    WebP images used by that lesson
//   lessons/NN-name/exercise.json  makes the lesson's exercise/ (tools/exercises.mjs)
//   site/base.css              the shared look of axis.mohome.net project pages
//   site/tutorial.css          styles for lesson pages
//
// Output: docs/ (served at https://axis.mohome.net/<repo>/). Commit it.
//
// Markdown extras (all still readable on GitHub):
//   > [!NOTE] / [!TIP] / [!WARNING] / [!IMPORTANT]   callout boxes
//   <!-- tabs:os --> ... ### Linux ... ### macOS ... <!-- /tabs -->
//       each "###" heading inside becomes a tab; the reader's choice is
//       remembered per group ("os", "runtime", ...) across pages.

import crypto from "node:crypto";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { Marked } from "marked";
import { makeExercises } from "./exercises.mjs";

// A short hash of a file's content, added to its URL (?v=...). A changed
// image, stylesheet or script gets a new URL, so browsers never show a stale
// cached copy.
const versionOf = (file) => crypto.createHash("sha256").update(fs.readFileSync(file)).digest("hex").slice(0, 10);

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const OUT = path.join(ROOT, "docs");
const SITE = "https://axis.mohome.net";
const config = JSON.parse(fs.readFileSync(path.join(ROOT, "site/site.json"), "utf8"));
const repoName = config.repo.split("/")[1];
const gh = `https://github.com/${config.repo}`;

const esc = (s) =>
  String(s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);

const slugify = (text) =>
  text
    .toLowerCase()
    .replace(/<[^>]+>/g, "")
    .replace(/&#39;|&apos;|'/g, "")
    .replace(/&[a-z]+;/g, "")
    .replace(/[^a-z0-9]+/g, "-")
    .replace(/^-|-$/g, "");

function frontMatter(source) {
  const match = source.match(/^---\n([\s\S]*?)\n---\n/);
  if (!match) return { meta: {}, body: source };
  const meta = {};
  for (const line of match[1].split("\n")) {
    const kv = line.match(/^(\w+):\s*(.*)$/);
    if (kv) meta[kv[1]] = kv[2].trim();
  }
  return { meta, body: source.slice(match[0].length) };
}

// Every cam.sh command in a lesson must come with the curl request it sends,
// so readers can see and learn the real API: either in tabs with a "curl"
// panel, or (inside lists, where tabs don't work) in the next code block.
function checkCurlShown(markdown, file) {
  const outside = markdown.replace(/<!-- tabs:\w+ -->[\s\S]*?<!-- \/tabs -->/g, (t) => (/^### curl$/m.test(t) ? "" : t));
  const blocks = [...outside.matchAll(/^[ \t]*```sh\n([\s\S]*?)^[ \t]*```$/gm)];
  blocks.forEach((b, i) => {
    if (!/^\s*cam\.sh /m.test(b[1])) return;
    const next = blocks[i + 1];
    const close = next && next.index - (b.index + b[0].length) < 400 && /\bcurl\b/.test(next[1]);
    if (!close) throw new Error(`${file}: cam.sh block without its curl version:\n${b[1]}`);
  });
}

// Turn "<!-- tabs:group -->" blocks into tab panels before Markdown parsing.
function tabs(markdown, render) {
  return markdown.replace(/<!-- tabs:(\w+) -->\n([\s\S]*?)<!-- \/tabs -->/g, (_, group, inner) => {
    const panels = inner.split(/^### (.+)$/m).slice(1);
    let buttons = "";
    let bodies = "";
    for (let i = 0; i < panels.length; i += 2) {
      const label = panels[i].trim();
      const key = slugify(label);
      buttons += `<button type="button" role="tab" data-tab="${key}" aria-selected="${i === 0}">${esc(label)}</button>`;
      bodies += `<div class="tab-panel" role="tabpanel" data-tab="${key}"${i === 0 ? "" : " hidden"}>${render(panels[i + 1])}</div>`;
    }
    return `<div class="tabs" data-group="${group}"><div class="tab-list" role="tablist">${buttons}</div>${bodies}</div>\n`;
  });
}

function markdownRenderer(linkMap, imageDir = null) {
  const marked = new Marked({ gfm: true });
  marked.use({
    renderer: {
      heading({ tokens, depth }) {
        const text = this.parser.parseInline(tokens);
        const id = slugify(text);
        if (depth === 1) return ""; // the page title comes from front matter
        return `<h${depth} id="${id}"><a class="anchor" href="#${id}" aria-hidden="true">#</a>${text}</h${depth}>\n`;
      },
      blockquote({ tokens }) {
        const body = this.parser.parse(tokens);
        const alert = body.match(/^<p>\[!(NOTE|TIP|WARNING|IMPORTANT|CAUTION)\]\s*/);
        if (!alert) return `<blockquote>${body}</blockquote>\n`;
        const kind = alert[1].toLowerCase();
        const title = { note: "Note", tip: "Tip", warning: "Warning", important: "Important", caution: "Caution" }[kind];
        return `<div class="callout ${kind}"><strong>${title}</strong>${body.replace(alert[0], "<p>")}</div>\n`;
      },
      link({ href, title, tokens }) {
        const text = this.parser.parseInline(tokens);
        const target = linkMap(href);
        const external = /^https?:/.test(target) && !target.startsWith(SITE);
        return `<a href="${esc(target)}"${title ? ` title="${esc(title)}"` : ""}${external ? ' target="_blank" rel="noopener"' : ""}>${text}</a>`;
      },
      // A paragraph that is only an image becomes a bare <figure>: a figure
      // inside <p> isn't valid HTML.
      paragraph({ tokens }) {
        const body = this.parser.parseInline(tokens);
        const onlyImage = tokens.filter((t) => !(t.type === "text" && !t.text.trim())).every((t) => t.type === "image");
        return onlyImage ? `${body}\n` : `<p>${body}</p>\n`;
      },
      image({ href, title, text }) {
        // A diagram drawn as images/name.svg is embedded, so it follows the
        // light and dark theme. The .webp next to it is what GitHub shows.
        const svg = imageDir && /^images\/[\w-]+\.webp$/.test(href) && path.join(imageDir, href.replace(/\.webp$/, ".svg"));
        if (svg && fs.existsSync(svg)) {
          const inline = fs
            .readFileSync(svg, "utf8")
            .replace(/<style>[\s\S]*?<\/style>/, "")
            .replace(/<svg /, '<svg class="diagram-svg" ');
          return `<figure class="diagram">${inline}${title ? `<figcaption>${esc(title)}</figcaption>` : ""}</figure>`;
        }
        let src = href;
        if (imageDir && !/^[a-z]+:/i.test(href)) {
          const file = path.join(imageDir, href);
          if (!fs.existsSync(file)) throw new Error(`Missing image: ${path.relative(ROOT, file)}`);
          src = `${href}?v=${versionOf(file)}`;
        }
        return `<figure><img src="${esc(src)}" alt="${esc(text)}" loading="lazy">${title ? `<figcaption>${esc(title)}</figcaption>` : ""}</figure>`;
      },
      // Keep short inline code such as `Error: 27` on one line.
      codespan({ text }) {
        const html = esc(text);
        return `<code>${text.length <= 24 ? html.replace(/ /g, "&nbsp;") : html}</code>`;
      },
      code({ text, lang }) {
        if (lang === "tree") return renderTree(text);
        if (lang === "sequence") return renderSequence(text);
        const label = lang ? `<span class="lang">${esc(lang)}</span>` : "";
        return `<div class="code">${label}<button type="button" class="copy" aria-label="Copy code">Copy</button><pre><code>${esc(text)}</code></pre></div>\n`;
      },
    },
  });
  const render = (md) => marked.parse(tabs(md, (inner) => marked.parse(inner)));
  return render;
}

const TREE_ICONS = {
  folder: '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 6.5A1.5 1.5 0 0 1 4.5 5h4.1l2 2h8.9A1.5 1.5 0 0 1 21 8.5v9a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 1.5 0 0 1 3 17.5z"/></svg>',
  file: '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M6 3h8l4 4v13a1 1 0 0 1-1 1H6a1 1 0 0 1-1-1V4a1 1 0 0 1 1-1zm7 1.5V8h3.5"/></svg>',
  package: '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 2 3 6.5v11L12 22l9-4.5v-11zm0 2.2 6.6 3.3L12 10.8 5.4 7.5zM5 9.2l6 3v7.4l-6-3zm8 10.4v-7.4l6-3v7.4z"/></svg>',
};

// A ```tree block is the usual box-drawing tree (readable as-is on GitHub):
//   name/          description
//   ├── child      description
// Each level is four characters wide. Names ending in "/" are folders. A
// description starting with "(built)" marks output you don't edit.
function renderTree(text) {
  const rows = text
    .replace(/\n$/, "")
    .split("\n")
    .map((line) => {
      const prefix = line.match(/^[│├└─\s]*/)[0];
      const [, name, desc = ""] = line.slice(prefix.length).match(/^(\S+(?: \S+)*?)(?:\s{2,}(.*))?$/) || [, line.trim()];
      return { depth: Math.round(prefix.length / 4), name, desc };
    });
  const html = rows
    .map(({ depth, name, desc }) => {
      const folder = name.endsWith("/");
      const built = /^\(built\)\s*/.test(desc);
      const kind = folder ? "folder" : name.endsWith(".eap") ? "package" : "file";
      const text = desc.replace(/^\(built\)\s*/, "");
      return `<li class="${kind}${built ? " built" : ""}" style="--d:${depth}"><span class="tree-name"><span class="tree-indent"></span>${TREE_ICONS[kind]}<code>${esc(name)}</code></span><span class="tree-desc">${esc(text)}${built ? ' <em>created by the build</em>' : ""}</span></li>`;
    })
    .join("");
  return `<ul class="tree" aria-label="Folder structure">${html}</ul>\n`;
}

// A ```sequence block describes who talks to whom, one step per line:
//   Browser | Camera | App [listens on 127.0.0.1:2300]
//   # Opening the page                   (a divider with a title)
//   Browser -> Camera: GET /index.html
//   Camera: checks the login             (a note on one participant)
//   App --> Browser: the answer          (--> is a reply, drawn dashed)
// The first line names the participants in order; [text] is a subtitle.
// Text in `backticks` is shown as code.
function renderSequence(text) {
  const lines = text.split("\n").map((l) => l.trim()).filter(Boolean);
  const lanes = lines
    .shift()
    .split("|")
    .map((l) => {
      const m = l.trim().match(/^(.*?)\s*(?:\[(.*)\])?$/);
      return { name: m[1], sub: m[2] || "" };
    });
  const names = lanes.map((l) => l.name).sort((x, y) => y.length - x.length);
  // Returns [lane index, rest of the text] when text starts with a participant name.
  const startsWithLane = (t) => {
    const name = names.find((nm) => t.startsWith(nm));
    return name ? [lanes.findIndex((l) => l.name === name), t.slice(name.length).trim()] : null;
  };
  const inline = (t) => esc(t).replace(/`([^`]+)`/g, "<code>$1</code>");
  const steps = [];
  let number = 0;
  for (const line of lines) {
    const fail = () => {
      throw new Error(`sequence: cannot read "${line}" (participants: ${lanes.map((l) => l.name).join(", ")})`);
    };
    if (line.startsWith("#")) {
      steps.push({ kind: "divider", label: line.replace(/^#\s*/, "") });
      continue;
    }
    const from = startsWithLane(line) || fail();
    const arrow = from[1].match(/^(-->|->)\s*(.*)$/);
    if (arrow) {
      const to = startsWithLane(arrow[2]) || fail();
      if (!to[1].startsWith(":")) fail();
      steps.push({ kind: "message", from: from[0], to: to[0], reply: arrow[1] === "-->", label: to[1].slice(1).trim(), n: ++number });
    } else if (from[1].startsWith(":")) {
      steps.push({ kind: "note", at: from[0], label: from[1].slice(1).trim(), n: ++number });
    } else {
      fail();
    }
  }
  const n = lanes.length;
  const lifelines = lanes
    .map((_, i) => `linear-gradient(var(--border), var(--border)) calc(${(i + 0.5) / n} * 100% - 1px) 0 / 2px 100% no-repeat`)
    .join(", ");
  const head = lanes
    .map((l, i) => `<div class="seq-lane" style="grid-column:${i + 1}">${inline(l.name)}${l.sub ? `<small>${inline(l.sub)}</small>` : ""}</div>`)
    .join("");
  const body = steps
    .map((st) => {
      if (st.kind === "divider") return `<div class="seq-divider" style="grid-column:1 / -1"><span>${inline(st.label)}</span></div>`;
      const num = `<span class="seq-num">${st.n}</span>`;
      if (st.kind === "note") {
        return `<div class="seq-note" style="grid-column:${st.at + 1}">${num}<span>${inline(st.label)}</span></div>`;
      }
      const a = Math.min(st.from, st.to);
      const b = Math.max(st.from, st.to);
      const dir = st.to > st.from ? "right" : "left";
      return `<div class="seq-msg ${dir}${st.reply ? " reply" : ""}" style="grid-column:${a + 1} / ${b + 2};--span:${b - a + 1}"><div class="seq-label">${num}<span>${inline(st.label)}</span></div><div class="seq-arrow"></div></div>`;
    })
    .join("");
  const plain = steps
    .filter((st) => st.kind !== "divider")
    .map((st) => `${st.n}. ${st.kind === "note" ? `${lanes[st.at].name}: ` : `${lanes[st.from].name} to ${lanes[st.to].name}: `}${st.label.replace(/`/g, "")}`)
    .join(" ");
  return `<figure class="seq" style="--lanes:${n}" role="img" aria-label="${esc(plain)}"><div class="seq-grid" style="background:${lifelines}">${head}${body}</div></figure>\n`;
}

function loadLessons() {
  const dir = path.join(ROOT, "lessons");
  return fs
    .readdirSync(dir)
    .filter((name) => /^\d\d-/.test(name) && fs.existsSync(path.join(dir, name, "README.md")))
    .sort()
    .map((name) => {
      const { meta, body } = frontMatter(fs.readFileSync(path.join(dir, name, "README.md"), "utf8"));
      checkCurlShown(body, `lessons/${name}/README.md`);
      return { name, number: Number(name.slice(0, 2)), meta, body, dir: path.join(dir, name) };
    });
}

// Links written for GitHub (../02-x/README.md, ../../app/main.c) become site links.
function linkMapper(fromLesson) {
  return (href) => {
    if (/^(https?:|mailto:|#)/.test(href)) return href;
    const [target, hash = ""] = href.split("#");
    const anchor = hash ? `#${hash}` : "";
    const lessonReadme = target.match(/^(?:\.\.\/)?(\d\d-[\w-]+)\/(?:README\.md)?$/);
    if (lessonReadme) return `${fromLesson ? "../" : ""}${lessonReadme[1]}/${anchor}`;
    if (target === "README.md" || target === "") return anchor || "./";
    if (/^images\//.test(target)) return target + anchor;
    // Anything else is a file in the repository: link to it on GitHub.
    const base = fromLesson ? `lessons/${fromLesson}/` : "";
    const resolved = path.posix.normalize(base + target);
    if (resolved === "README.md") return (fromLesson ? "../" : "./") + anchor;
    const kind = target.endsWith("/") ? "tree" : "blob";
    return `${gh}/${kind}/main/${resolved}${anchor}`;
  };
}

const ICONS = {
  sun: '<svg id="iconSun" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="12" cy="12" r="5"/><line x1="12" y1="1" x2="12" y2="3"/><line x1="12" y1="21" x2="12" y2="23"/><line x1="4.22" y1="4.22" x2="5.64" y2="5.64"/><line x1="18.36" y1="18.36" x2="19.78" y2="19.78"/><line x1="1" y1="12" x2="3" y2="12"/><line x1="21" y1="12" x2="23" y2="12"/><line x1="4.22" y1="19.78" x2="5.64" y2="18.36"/><line x1="18.36" y1="5.64" x2="19.78" y2="4.22"/></svg>',
  moon: '<svg id="iconMoon" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" style="display:none" aria-hidden="true"><path d="M21 12.79A9 9 0 1 1 11.21 3 7 7 0 0 0 21 12.79z"/></svg>',
};

// Back link, one level up: lesson -> this set's start page; a track's start
// page -> the tutorials home; the tutorials home -> the project hub.
function crumbFor(depth) {
  if (depth) return ["../", config.shortTitle];
  const isHub = !config.hub || config.hub.repo === config.repo;
  return isHub ? [`${SITE}/#learn`, "All projects"] : [`${SITE}/${config.hub.repo.split("/")[1]}/`, "All tutorials"];
}

function page({ title, description, depth, body, canonical }) {
  // Each page has its own card in images/.
  const card = `${canonical}images/og-image.jpg`;
  const up = depth ? "../" : "";
  return `<!DOCTYPE html>
<html lang="en"${config.hue ? ` style="--hue:${Number(config.hue)}"` : ""}>
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>${esc(title)}</title>
  <meta name="description" content="${esc(description)}">
  <link rel="canonical" href="${canonical}">
  <meta property="og:type" content="website">
  <meta property="og:url" content="${canonical}">
  <meta property="og:title" content="${esc(title)}">
  <meta property="og:description" content="${esc(description)}">
  <meta property="og:image" content="${card}">
  <meta property="og:image:type" content="image/jpeg">
  <meta property="og:image:width" content="1200">
  <meta property="og:image:height" content="630">
  <meta name="twitter:card" content="summary_large_image">
  <meta name="twitter:image" content="${card}">
  <link rel="stylesheet" href="${up}assets/base.css?v=${versionOf(path.join(ROOT, "site/base.css"))}">
  <link rel="stylesheet" href="${up}assets/tutorial.css?v=${versionOf(path.join(ROOT, "site/tutorial.css"))}">
</head>
<body>
  <div class="top"><div class="wrap">
  <nav>
    <a class="crumb" href="${crumbFor(depth)[0]}">&larr; ${esc(crumbFor(depth)[1])}</a>
    <div class="links">
      ${config.hub && config.repo !== config.hub.repo ? `<a href="${SITE}/${config.hub.repo.split("/")[1]}/" class="opt">All tutorials</a>` : ""}
      <a href="/about/" class="opt">About &amp; contact</a>
      <a href="${gh}" target="_blank" rel="noopener">GitHub</a>
      <button class="theme-toggle" id="themeToggle" type="button" aria-label="Toggle light and dark theme">
        ${ICONS.sun}
        ${ICONS.moon}
      </button>
    </div>
  </nav>
${body}
  <footer>
    <div class="footer-links">
      <a href="${gh}" target="_blank" rel="noopener">GitHub</a>
      <a href="${gh}/issues" target="_blank" rel="noopener">Report an issue</a>
      <a href="/about/">About &amp; contact</a>
      <a href="${SITE}/">All projects</a>
      <a href="https://github.com/sponsors/Mo3he" target="_blank" rel="noopener">Sponsor</a>
      <a href="https://buymeacoffee.com/mo3he" target="_blank" rel="noopener">Buy Me a Coffee</a>
    </div>
    <p>&copy; Weston Blieden &middot; BSD 3-Clause</p>
    <p class="fine">Independent, community-developed tutorials. Not an official Axis product and not affiliated with, endorsed by, or supported by Axis Communications AB.</p>
  </footer>
  <script src="${up}assets/tutorial.js?v=${versionOf(path.join(ROOT, "site/tutorial.js"))}"></script>
</body>
</html>
`;
}

function sidebar(lessons, current, depth, sections = []) {
  const up = depth ? "../" : "";
  const items = lessons
    .map((l) => {
      const here = l.name === current;
      const link = `<a href="${up}${l.name}/"${here ? ' aria-current="page"' : ""}><span class="num">${l.number}</span>${esc(l.meta.title || l.name)}</a>`;
      const toc =
        here && sections.length
          ? `<ol class="toc">${sections.map((s) => `<li><a href="#${s.id}">${s.title}</a></li>`).join("")}</ol>`
          : "";
      return `<li${here ? ' class="current"' : ""}>${link}${toc}</li>`;
    })
    .join("");
  return `<aside class="lesson-nav" aria-label="Lessons">
      <a class="track-home" href="${up}./">${esc(config.shortTitle)}</a>
      <ol>${items}</ol>
    </aside>`;
}

async function renderDiagrams() {
  const { default: sharp } = await import("sharp");
  for (const name of fs.readdirSync(path.join(ROOT, "lessons"))) {
    const dir = path.join(ROOT, "lessons", name, "images");
    if (!fs.existsSync(dir)) continue;
    for (const file of fs.readdirSync(dir).filter((f) => f.endsWith(".svg"))) {
      const svg = path.join(dir, file);
      const webp = svg.replace(/\.svg$/, ".webp");
      if (fs.existsSync(webp) && fs.statSync(webp).mtimeMs >= fs.statSync(svg).mtimeMs) continue;
      await sharp(svg, { density: 192 }).flatten({ background: "#ffffff" }).webp({ quality: 90 }).toFile(webp);
      console.log("rendered", path.relative(ROOT, webp));
    }
  }
}

function build() {
  const lessons = loadLessons();
  fs.rmSync(OUT, { recursive: true, force: true });
  fs.mkdirSync(path.join(OUT, "assets"), { recursive: true });
  for (const file of ["base.css", "tutorial.css", "tutorial.js"]) {
    fs.copyFileSync(path.join(ROOT, "site", file), path.join(OUT, "assets", file));
  }
  const siteImages = path.join(ROOT, "site/images");
  if (fs.existsSync(siteImages)) fs.cpSync(siteImages, path.join(OUT, "images"), { recursive: true });

  // Lesson pages
  lessons.forEach((lesson, i) => {
    const render = markdownRenderer(linkMapper(lesson.name), lesson.dir);
    const content = render(lesson.body);
    const sections = [...content.matchAll(/<h2 id="([^"]+)"><a [^>]*>#<\/a>(.*?)<\/h2>/g)].map((m) => ({
      id: m[1],
      title: m[2].replace(/<[^>]+>/g, ""),
    }));
    const prev = lessons[i - 1];
    const next = lessons[i + 1];
    const meta = lesson.meta;
    const facts = [
      meta.time && `<span>&#9201; ${esc(meta.time)}</span>`,
      meta.needs && `<span>Needs: ${esc(meta.needs)}</span>`,
      meta.code && `<a href="${gh}/tree/main/lessons/${lesson.name}" target="_blank" rel="noopener">Code on GitHub</a>`,
    ]
      .filter(Boolean)
      .join("");
    const pager = `<nav class="pager" aria-label="Lesson navigation">
        ${prev ? `<a class="prev" href="../${prev.name}/"><small>Previous</small>${esc(prev.meta.title)}</a>` : "<span></span>"}
        ${next ? `<a class="next" href="../${next.name}/"><small>Next</small>${esc(next.meta.title)}</a>` : config.after ? `<a class="next" href="${esc(config.after.href)}"><small>Next</small>${esc(config.after.title)}</a>` : "<span></span>"}
      </nav>`;
    const body = `  <header class="lesson-hero">
    <div class="kicker"><span class="k">${esc(config.shortTitle)} &middot; Lesson ${lesson.number}</span></div>
    <h1>${esc(meta.title)}</h1>
    <p>${esc(meta.summary || "")}</p>
    <div class="facts">${facts}</div>
  </header>
  </div></div>
  <main class="wrap lesson">
    ${sidebar(lessons, lesson.name, 1, sections)}
    <article class="prose">
${content}
      ${pager}
    </article>
  </main>`;
    const dir = path.join(OUT, lesson.name);
    fs.mkdirSync(dir, { recursive: true });
    const images = path.join(lesson.dir, "images");
    if (fs.existsSync(images)) fs.cpSync(images, path.join(dir, "images"), { recursive: true });
    fs.writeFileSync(
      path.join(dir, "index.html"),
      page({
        title: `${meta.title} | ${config.shortTitle}`,
        description: meta.summary || config.description,
        depth: 1,
        canonical: `${SITE}/${repoName}/${lesson.name}/`,
        body,
      }),
    );
  });

  // Landing page
  const render = markdownRenderer(linkMapper(null));
  const start = frontMatter(fs.readFileSync(path.join(ROOT, "site/start.md"), "utf8"));
  const cards = lessons
    .map(
      (l) => `<li><a href="${l.name}/"><span class="num">${l.number}</span><strong>${esc(l.meta.title)}</strong><span>${esc(l.meta.summary || "")}</span>${l.meta.time ? `<small>${esc(l.meta.time)}</small>` : ""}</a></li>`,
    )
    .join("\n");
  const tracks = (config.tracks || [])
    .map((t) => {
      const soon = t.status === "soon";
      const inner = `<strong>${esc(t.title)}</strong><span>${esc(t.summary)}</span><small>${soon ? "Coming soon" : esc(t.lessons || "")}</small>`;
      return soon ? `<li class="soon"><div>${inner}</div></li>` : `<li${t.hue ? ` style="--hue:${Number(t.hue)}"` : ""}><a href="${esc(t.href)}">${inner}</a></li>`;
    })
    .join("\n");
  const landing = `  <header class="hero">
    <div class="kicker"><span class="k">${esc(config.kicker)}</span></div>
    <h1>${config.heroTitle}</h1>
    <p>${esc(config.description)}</p>
    <p class="notice"><strong>Disclaimer:</strong> Independent, community-developed tutorials. Not an official Axis product and not affiliated with, endorsed by, or supported by Axis Communications AB.</p>
    <div class="hero-buttons">
      <a href="${lessons[0] ? lessons[0].name + "/" : "#"}" class="btn btn-primary">${esc(config.startButton || "Start lesson 0")}</a>
      <a href="${gh}" class="btn btn-outline" target="_blank" rel="noopener">Code on GitHub</a>
    </div>
  </header>
  </div></div>
  <main class="wrap landing">
    <article class="prose wide">
${render(start.body)}
    </article>
    <section class="path" id="lessons">
      <h2>${esc(config.lessonsHeading || "Lessons")}</h2>
      <ol class="lesson-cards">
${cards}
      </ol>
    </section>
    ${tracks ? `<section class="path" id="tracks"><h2>${esc(config.tracksHeading || "Then pick a track")}</h2><ul class="track-cards">${tracks}</ul></section>` : ""}
  </main>`;
  fs.writeFileSync(
    path.join(OUT, "index.html"),
    page({ title: config.title, description: config.description, depth: 0, canonical: `${SITE}/${repoName}/`, body: landing }),
  );

  const count = lessons.length + 1;
  checkLinks();
  console.log(`Built ${count} pages into docs/`);
}

// Fail the build when a link points at a page or #anchor that doesn't exist.
function checkLinks() {
  const pages = new Map();
  const walk = (dir) => {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
      const full = path.join(dir, entry.name);
      if (entry.isDirectory()) walk(full);
      else if (entry.name === "index.html") pages.set(full, fs.readFileSync(full, "utf8"));
    }
  };
  walk(OUT);
  const ids = (html) => new Set([...html.matchAll(/ id="([^"]+)"/g)].map((m) => m[1]));
  const problems = [];
  for (const [file, html] of pages) {
    for (const [, href] of html.matchAll(/href="([^"]+)"/g)) {
      if (/^(https?:|mailto:|\/)/.test(href)) continue;
      const [withQuery, hash] = href.split("#");
      const target = withQuery.split("?")[0];
      const targetFile = target ? path.resolve(path.dirname(file), target, "index.html") : file;
      if (!pages.has(targetFile)) {
        if (target && fs.existsSync(path.resolve(path.dirname(file), target))) continue;
        problems.push(`${path.relative(OUT, file)}: ${href} (no such page)`);
      } else if (hash && !ids(pages.get(targetFile)).has(hash)) {
        problems.push(`${path.relative(OUT, file)}: ${href} (no such anchor)`);
      }
    }
  }
  if (problems.length) {
    console.error("Broken links:\n  " + problems.join("\n  "));
    process.exit(1);
  }
}

makeExercises();
await renderDiagrams();
build();
